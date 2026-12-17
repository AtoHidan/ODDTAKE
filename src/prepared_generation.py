"""Prepared-package generation boundary: strict binding, then one unapproved take."""
import argparse
from contextlib import contextmanager
import hashlib
import io
import json
import os
from pathlib import Path
from types import SimpleNamespace
import re
import shutil
import stat
import subprocess
import sys
import uuid
import wave

import device_preflight as video_device
from ltx_stage_timings import ShotTimings
from production_scene_worker import scene_preparation_worker

HIDDEN = getattr(subprocess, "CREATE_NO_WINDOW", 0)
FLOOR = 50 * 1024**3
RESERVE = 2 * 1024**3
HASH = re.compile(r"[0-9a-f]{64}")
SHOT = re.compile(r"[a-z0-9_][a-z0-9_-]{0,63}")
RATE = 24000
SAMPLES_PER_FRAME = 1000


class Invalid(ValueError):
    pass


class ProviderError(RuntimeError):
    pass


def pinned_bytes(path, expected, limit):
    """Use one byte snapshot for hashing and consumption. No reread of the WAV."""
    path = Path(path)
    attrs = path.lstat()
    if not stat.S_ISREG(attrs.st_mode) or getattr(attrs, "st_file_attributes", 0) & 0x400:
        raise Invalid("The selected source must be an ordinary local file")
    with path.open("rb") as source:
        data = source.read(limit + 1)
    if len(data) > limit or hashlib.sha256(data).hexdigest() != expected:
        raise Invalid("Source bytes changed since verification: " + path.name)
    return data


def qualify(root, options):
    try:
        checker = scene_preparation_worker(root)
    except (OSError, ValueError) as err:
        raise Invalid("The native prepared-generation checker is missing or invalid.") from err
    result = subprocess.run(
        [str(checker), "qualify-generation", str(options.project), options.package, "--receipt-sha256",
         options.receipt_sha256, "--settings", str(options.settings)],
        capture_output=True, encoding="utf-8", timeout=60, creationflags=HIDDEN,
    )
    if result.returncode != 3:
        raise Invalid(result.stderr.strip() or "The pinned package or settings were not verified")
    native = json.loads(result.stdout)
    if (native.get("schema"), native.get("version"), native.get("package_verified"),
            native.get("provenance_sha256")) != ("oddtake-prepared-film-handoff", 1, True, options.receipt_sha256):
        raise Invalid("The installed checker did not positively verify the pinned package")
    if "generation_settings" not in native:
        raise Invalid("The installed native checker is too old for prepared generation")
    return native


def make_plan(native, reference_for=None):
    """Produce user-facing dry-run data. reference_for returns a verified in-memory binding."""
    technical = native["generation_settings"]
    timeline = native["timeline"]
    output = technical["output"]
    report = {
        "schema": "oddtake-prepared-generation", "version": 1,
        "package_verified": True, "project_id": native["project_id"], "package_id": native["package_id"],
        "provenance_sha256": native["provenance_sha256"], "scene_plan_sha256": native["scene_plan_sha256"],
        "style": technical["style"], "engine": technical["engine"], "output": output, "motion": technical["motion"],
        "original_dry_audio": native["review_audio"], "final_published": False, "ready_to_assemble": False,
        "shots": [],
    }
    if "style_atlas_version" in technical:
        report["style_atlas_version"] = technical["style_atlas_version"]
    if "delivery" in technical:
        report["delivery"] = technical["delivery"]
    tracks = native["review_audio"]
    if not (timeline["frame_rate"] == output["fps"] == 24 and tracks["sample_rate_hz"] == RATE
            and tracks["sample_count"] == timeline["frame_count"] * SAMPLES_PER_FRAME
            and output["locked_frames"] == timeline["frame_count"]):
        raise Invalid("Prepared generation requires the exact locked 24 fps / 24 kHz timeline")
    verified = {}
    if len(timeline["slots"]) != len(technical["shots"]):
        raise Invalid("Render settings did not cover the same verified montage")
    for slot, direction in zip(timeline["slots"], technical["shots"]):
        key = slot["id"]
        begin, end = slot["frame_range"]
        if not SHOT.fullmatch(key) or (key, begin, end) != (
            direction["id"], direction["start_frame"], direction["end_frame"],
        ):
            raise Invalid("Render settings did not match the verified shot identity or duration")
        planned = {
            "id": key, "kind": slot["kind"], "editorial_frames": [begin, end], "style": direction["style"],
            "camera": slot["authored_camera"], "action": slot["authored_action"],
            "speaker_id": slot.get("actor_id"), "speaker": slot.get("actor"),
            "blockers": [],
        }
        if "style_recipe" in direction:
            planned["style_recipe"] = direction["style_recipe"]
        report["shots"].append(planned)
        blockers = planned["blockers"]
        def block(code):
            blockers.append(code)

        if end - begin < 2:
            block("slot-too-short-to-assemble")
            continue
        if technical["engine"] != "ltx-local-take":
            block("engine-does-not-generate-candidates")
            continue
        take = direction.get("local_take_request")
        if not take:
            block("shot-exceeds-single-native-take-limit")
            continue
        planned["native_take"] = {
            "frames": take["source_frames"], "width": take["target_width"], "height": take["target_height"],
            "fps": take["native_fps"], "mode": take["mode"], "settings_args": take["argv_options"],
            "source_select_frames": [0, end - begin],
        }
        if slot["kind"] == "intro":
            block("strict-whole-frame-opening-plan-required")
            continue
        if slot["kind"] == "insert":
            planned["must_read"] = slot.get("required_legible_lines", [])
            block("readable-evidence-take-required")
            continue
        if slot["kind"] != "dialogue":
            block("qualified-silent-performance-provider-required")
            continue
        if not slot.get("actor_id"):
            block("single-visible-speaker-required")
            continue
        if take["mode"] != "draft":
            block("locked-dialogue-refine-not-implemented")
        planned["provider"] = "ltx-dgl-locked-audio-draft"
        lines = []
        markers = slot["required_source_cues_relative_samples"]
        if len(markers) != len(slot["cue_indices"]) or not markers:
            raise Invalid("The verified dialogue slot did not supply exact PCM markers")
        for marker, index in zip(markers, slot["cue_indices"]):
            line = timeline["cues"][index]
            relative = [n - begin * SAMPLES_PER_FRAME for n in line["samples"]]
            if ((line["speaker_id"], line["shot_id"], marker["cue"], marker["relative_samples"])
                    != (slot["actor_id"], key, index, relative)
                    or not 0 <= relative[0] < relative[1] <= (end - begin) * SAMPLES_PER_FRAME):
                raise Invalid("Speaker or sample markers no longer match their prepared shot")
            lines.append({"text": line["say"], "relative_samples": relative})
        planned["audio_conditioning"] = {
            "source_sha256": tracks["sha256"],
            "scene_samples": [begin * SAMPLES_PER_FRAME, end * SAMPLES_PER_FRAME],
            "guide_samples": take["source_frames"] * SAMPLES_PER_FRAME,
            "lines": lines, "output_contains_generated_audio": False,
        }
        if reference_for is None:
            block("approved-style-matched-reference-required")
            continue
        # Pass authored art and actor direction as data, then record exactly
        # the prompt certified by the approved reference binder.
        action = (
            f'Single continuous portrait of {slot["actor"]} only. '
            f'{take["direction"]} Follow the locked recorded speech guide; '
            'articulate only during its voiced spans. Keep camera, plate, visible cast, identity, '
            'costume and eyeline; no cut or inserted figure.'
        )
        binding = reference_for(key, planned["style"], output["width"], output["height"], action)
        if binding is None:
            block("approved-style-matched-reference-required")
            continue
        if binding.speaker != slot["actor_id"] or tuple(binding.visible_cast) != (slot["actor_id"],):
            block("approved-reference-does-not-show-only-the-intended-speaker")
            continue
        planned["reference"] = binding.receipt
        planned["provider_direction"] = binding.prompt
        if len(planned["provider_direction"].encode("utf-8")) > 4000:
            block("shot-direction-exceeds-provider-budget")
        if not blockers:
            verified[key] = binding
    return report, verified


def read_references(options, native):
    if not options.references:
        return None
    binder = Path(__file__).with_name("character_reference.py")
    if (not binder.is_file() or getattr(binder.lstat(), "st_file_attributes", 0) & 0x400):
        raise Invalid("The approved project-reference binder is not installed; no image fallback")
    from character_reference import read_plan
    style = native["generation_settings"]["style"]
    expected = {slot["id"]: slot.get("actor_id") for slot in native["timeline"]["slots"]}
    approved = read_plan(options.references, project_root=options.project, expected_style=style,
                         expected_shots=expected, expected_plan_sha256=options.reference_sha256)
    speakers = {cue["speaker_id"]: cue["speaker"] for cue in native["timeline"]["cues"]}
    participating = {actor_id for shot in approved.shots.values() for actor_id in shot.visible_cast}
    if any(approved.cast[key].name != speakers[key] for key in participating & speakers.keys()):
        raise Invalid("The reviewed reference cast name does not match the same prepared speaker ID")
    return approved


def reference_selector(options, native, approved=None):
    approved = approved or read_references(options, native)
    if approved is None:
        return None
    from character_reference import bind

    def get(key, look, width, height, action):
        if key not in approved.shots:
            return None
        if approved.style_id != look:
            raise Invalid("The approved plate is not in this shot's exact prepared look")
        anchored = approved.shots[key]
        bound = bind(approved, key, width, height, action)
        return SimpleNamespace(speaker=anchored.speaker, visible_cast=anchored.visible_cast, bound=bound,
                               prompt=bound.prompt, receipt=bound.receipt)

    return get


def make_guide(source, audio, destination):
    # The checked input is standard PCM16; use bytes without a volume, timing or resample edit.
    start, stop = audio["scene_samples"]
    total = audio["guide_samples"]
    with wave.open(io.BytesIO(source), "rb") as wave_in:
        if wave_in.getparams()[:3] != (1, 2, RATE) or not 0 <= start < stop <= wave_in.getnframes():
            raise Invalid("Pinned audio does not reproduce the required exact PCM range")
        wave_in.setpos(start)
        selected = wave_in.readframes(stop - start)
    if len(selected) != (stop - start) * 2 or total < stop - start:
        raise Invalid("Locked audio guide was shorter than the required speech")
    with destination.open("xb") as file, wave.open(file, "wb") as stream:
        stream.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
        stream.writeframes(selected + b"\0" * ((total - stop + start) * 2))


def dgl_args(root, work, shot):
    take = shot["native_take"]
    opts = take["settings_args"]
    settings = dict(zip(opts[0::2], opts[1::2]))
    if (set(settings) != {"--frames", "--width", "--height", "--seed", "--vram"}
            or len(opts) != 10 or take["mode"] != "draft"):
        raise Invalid("No validated draft DGL arguments; no fallback to another mode")
    return [str(root / "deps/vulkan/sd-cli.exe"), "-M", "dgl",
            "--script", str(root / "src/prepared_dialogue.dgl"),
            "--max-vram", settings["--vram"], "--attn-type", "off,diffusion=flash", "--autodl", "off",
            "--dgl-arg", "width=" + settings["--width"], "--dgl-arg", "height=" + settings["--height"],
            "--dgl-arg", "frames=" + settings["--frames"], "--dgl-arg", "seed=" + settings["--seed"],
            "--dgl-arg", "first_path=" + (work / "reference.png").as_posix(),
            "--dgl-arg", "encoded_path=" + (work / "guide.npy").as_posix(),
            "--dgl-arg", "output_path=" + (work / "raw.avi").as_posix(),
            "--dgl-input", "shot_prompt=" + shot["provider_direction"]]


@contextmanager
def execution_lock(root):
    import msvcrt
    with (root / "temp/studio.lock").open("a+b") as lock:
        try:
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        except OSError as error:
            raise ProviderError("One film is already active. No candidate was started.") from error
        yield


def provider_idle():
    # The legacy projector and separate direct-take launcher do not share
    # every lock; refuse to overlap an already visible GPU generation process.
    tool = Path(os.environ["SystemRoot"]) / "System32/tasklist.exe"
    result = subprocess.run([str(tool), "/FI", "IMAGENAME eq sd-cli.exe", "/FO", "CSV", "/NH"],
                            capture_output=True, timeout=10, creationflags=HIDDEN)
    if result.returncode:
        raise ProviderError("Could not verify that the local generation provider is idle")
    if b'"sd-cli.exe"' in result.stdout.lower():
        raise ProviderError("A local motion-provider process is already active. No candidate was started.")


def runtime_missing(root, opening=False):
    expected = [
        "deps/vulkan/sd-cli.exe", "assets/ltx-test/transformer.gguf", "assets/ltx-test/encoder.gguf",
        "assets/ltx-test/video-vae.safetensors", "assets/ltx-test/audio-vae.safetensors",
    ]
    if opening:
        expected += ["src/local_motion.py", "src/opening_source.dgl", "src/opening_source.py"]
    else:
        expected += ["src/prepared_dialogue.dgl", "src/prepared_guide_encoder.py",
                     "src/prepared_audio_session.py",
                     "cache/ltx-audio-cpu/packages/ltx-core/src/ltx_core/__init__.py",
                     "cache/audio-py/safetensors/__init__.py"]
    return [relative for relative in expected if not (root / relative).is_file()]


def new_candidate_run(root, job_dir=None):
    root_runs = job_dir if job_dir is not None else root / "runs"
    root_runs.mkdir(exist_ok=True)
    if root_runs.resolve() != root_runs or getattr(root_runs.lstat(), "st_file_attributes", 0) & 0x400:
        raise ProviderError("The generation directory must be a local, non-redirected job folder")
    work = root_runs / ("prepared-shot-" + uuid.uuid4().hex)
    work.mkdir()
    return work


def _candidate_source(options, report):
    audio = report["original_dry_audio"]
    source_path = options.project / audio["project_path"]
    source = pinned_bytes(source_path, audio["sha256"], 9 * 1024 * 1024)
    if source_path.resolve().parent != options.project / "prepared-scenes" / report["package_id"]:
        raise Invalid("The pinned WAV escaped the selected prepared package")
    return source


def _materialize_candidate(source, shot, binding, work):
    """Materialize the pinned reference and PCM only; no provider/model calls."""
    from character_reference import write_bound

    write_bound(binding.bound, work)
    make_guide(source, shot["audio_conditioning"], work / "guide.wav")


def stage_candidate(root, options, report, shot, binding, *, job_dir=None):
    source = _candidate_source(options, report)
    work = new_candidate_run(root, job_dir)
    _materialize_candidate(source, shot, binding, work)
    return work


def encode_staged_guide(root, work, run):
    """The one provider interface for staged PCM; caller owns process policy."""
    run([sys.executable, "-B", root / "src/prepared_guide_encoder.py", root,
         work / "guide.wav", work / "guide.npy"], "guide-encoder.log", 120)


def verify_candidate_cadence(decode_log, count, fps, work):
    """Catch timing gaps before assigning a candidate to a fixed-frame cut."""
    presentation = [line for line in decode_log.splitlines()
                    if "[Parsed_showinfo_" in line]
    time_base = re.findall(r"config in time_base:\s*(\d+)/(\d+)", "\n".join(presentation))
    frames = [re.search(r"\bn:\s*(\d+)\s+pts:\s*(-?\d+)\b", line)
              for line in presentation if " n:" in line]
    if len(time_base) != 1 or len(frames) != count or any(frame is None for frame in frames):
        raise ProviderError(f"Candidate has incomplete presentation timing: {work / 'decode.log'}")
    numerator, denominator = map(int, time_base[0])
    ticks_per_second = numerator * fps
    if not ticks_per_second or not denominator:
        raise ProviderError(f"Candidate has an invalid presentation time base: {work / 'decode.log'}")
    # Exact time bases need no rounding allowance. A coarse container time
    # base can alternate adjacent tick counts to represent 24 fps.
    tolerance = ticks_per_second if denominator % ticks_per_second else 0
    previous_pts = 0
    for index, frame in enumerate(frames):
        frame_index, pts = map(int, frame.groups())
        duration = re.search(r"\bduration:\s*(\d+)\b", frame.string)
        if (frame_index != index
                or abs(pts * ticks_per_second - index * denominator) > tolerance
                or (index and (pts <= previous_pts
                    or abs((pts - previous_pts) * ticks_per_second - denominator) > tolerance))
                or (duration and int(duration[1])
                    and abs(int(duration[1]) * ticks_per_second - denominator) > tolerance)):
            raise ProviderError(f"Candidate presentation cadence breaks at frame {index}: {work / 'decode.log'}")
        previous_pts = pts


def encode_unapproved_candidate(ffmpeg, raw, work, take, run):
    """Reuse the exact native AVI encode/decode boundary without publishing a receipt."""
    pending, candidate = (work / "candidate-pending.mp4", work / "candidate.mp4")
    run([ffmpeg, "-nostdin", "-hide_banner", "-loglevel", "error", "-n", "-i", raw,
         "-map", "0:v:0", "-an", "-vf", "setsar=1", "-fps_mode", "passthrough", "-c:v", "libx264", "-preset", "fast",
         "-crf", "16", "-pix_fmt", "yuv420p", "-movflags", "+faststart", pending],
        "encode.log", 90)
    run([ffmpeg, "-nostdin", "-hide_banner", "-xerror", "-i", pending,
         "-map", "0:v:0", "-vf", "showinfo=checksum=0", "-fps_mode", "passthrough",
         "-nostats", "-progress", "pipe:1", "-f", "null", "-"],
        "decode.log", 60)
    verified = (work / "decode.log").read_text(encoding="utf-8", errors="replace")
    encoded = verified.partition("Stream mapping:")[0]
    size = f'{take["width"]}x{take["height"]}'
    frames = re.findall(r"^frame=\s*(\d+)\s*$", verified, re.M)
    if (not frames or int(frames[-1]) != take["frames"] or "progress=end" not in verified
            or not re.search(rf"Video: h264[^\n]*\b{size}\b[^\n]*\b24 fps\b", encoded)
            or re.search(r"^\s*Stream #\d+:\d+[^\n]*: Audio:", encoded, re.M)):
        raise ProviderError(f"Candidate failed frame count, size, cadence-metadata or silent-stream check: {work}")
    verify_candidate_cadence(verified, take["frames"], 24, work)
    pending.rename(candidate)
    return candidate


def execute_candidate(root, options, report, shot, binding, *, job_dir=None):
    """Generate to a private run only; preserve the exact editorial trim in metadata."""
    from imageio_ffmpeg import get_ffmpeg_exe

    if shutil.disk_usage(root).free < FLOOR + RESERVE:
        raise ProviderError("Not enough disk space to keep 50 GiB free")
    source = _candidate_source(options, report)
    work = new_candidate_run(root, job_dir)
    raw = work / "raw.avi"
    offline = {**os.environ, "HF_HUB_OFFLINE": "1", "TRANSFORMERS_OFFLINE": "1",
               "TEMP": str(work), "TMP": str(work)}
    timing = ShotTimings(work)

    def run(argv, log, timeout, phase):
        with timing.measure(phase, log), (work / log).open("xb") as log_file:
            try:
                subprocess.run([str(x) for x in argv], cwd=root, env=offline, stdout=log_file,
                               stderr=subprocess.STDOUT, check=True, timeout=timeout, creationflags=HIDDEN)
            except (subprocess.SubprocessError, OSError) as exc:
                raise ProviderError(f"Local provider step failed; see {work / log}") from exc

    with timing.measure("reference_and_guide"):
        _materialize_candidate(source, shot, binding, work)
    command = dgl_args(root, work, shot)
    run(command + ["--check"], "graph-check.log", 30, "graph_validation")
    encode_staged_guide(root, work, lambda argv, log, timeout: run(argv, log, timeout, "guide_encode"))
    run(command, "generation.log", 360, "generation")
    phases = {"encode.log": "video_export", "decode.log": "export_decode_verification"}
    candidate = encode_unapproved_candidate(get_ffmpeg_exe(), raw, work, shot["native_take"],
                                            lambda argv, log, timeout: run(argv, log, timeout, phases[log]))
    with candidate.open("rb") as stream:
        candidate_hash = hashlib.file_digest(stream, "sha256").hexdigest()
    receipt = {
        "schema": "oddtake-unapproved-shot-candidate", "version": 1,
        "project_id": report["project_id"], "package_id": report["package_id"],
        "provenance_sha256": report["provenance_sha256"], "candidate_sha256": candidate_hash,
        "output": report["output"], "motion": report["motion"],
        "candidate_path": candidate.name, "reference": binding.receipt, "shot": shot,
        "provider_graph_sha256": hashlib.sha256((root / "src/prepared_dialogue.dgl").read_bytes()).hexdigest(),
        "guide_wav_sha256": hashlib.sha256((work / "guide.wav").read_bytes()).hexdigest(),
        "review_required": ["decoded motion and cadence", "speaker identity and eyeline", "actual lip sync",
                            "eyes and mouth preserve their shape during speech", "visible hands/props preserve contact and shape",
                            "set/prop continuity", "exact trim and cue evidence"],
        "ready_to_assemble": False, "final_published": False,
    }
    with (work / "candidate.json").open("x", encoding="utf-8") as file:
        json.dump(receipt, file, ensure_ascii=False, indent=2)
    return work / "candidate.json"


def cli(root, argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("package")
    parser.add_argument("--receipt-sha256", required=True)
    parser.add_argument("--settings", type=Path, required=True)
    parser.add_argument("--references", type=Path)
    parser.add_argument("--reference-sha256")
    parser.add_argument("--opening-approval", type=Path)
    parser.add_argument("--opening-approval-sha256")
    parser.add_argument("--shot")
    parser.add_argument("--generate", action="store_true", help="explicitly start one bound local candidate")
    options = parser.parse_args(argv)
    if not HASH.fullmatch(options.receipt_sha256):
        parser.error("--receipt-sha256 needs the exact lowercase SHA-256 from Prepare scene")
    if options.reference_sha256 and (not options.references or not HASH.fullmatch(options.reference_sha256)):
        parser.error("--reference-sha256 needs a selected --references document and its lowercase SHA-256")
    if options.opening_approval or options.opening_approval_sha256:
        if (not options.opening_approval or not options.opening_approval_sha256
                or not HASH.fullmatch(options.opening_approval_sha256)
                or not options.references or not options.reference_sha256 or not options.shot):
            parser.error("Opening requires its exact --shot, the project-local approval and SHA-256, and the independently pinned reference plan")
    if options.generate and not options.shot:
        parser.error("--generate requires one exact authored --shot ID")
    if options.generate and options.references and not options.reference_sha256:
        parser.error("--generate with references requires the approval plan's independent --reference-sha256")
    try:
        # Keep a canonical absolute root. The native checker rejects redirected project directories.
        options.project = Path(os.path.abspath(options.project))
        options.settings = Path(os.path.abspath(options.settings))
        native = qualify(root, options)
        references = read_references(options, native)
        # A selected opening does not exercise unrelated dialogue crop/prompt
        # validation. Those candidates keep their separate approval gates.
        selector = None if options.opening_approval else reference_selector(options, native, references)
        report, bindings = make_plan(native, selector)
        opening = None
        if options.opening_approval:
            from prepared_opening_bridge import bind_opening
            opening = bind_opening(root, options, native, report, references)
        selected = [s for s in report["shots"] if not options.shot or s["id"] == options.shot]
        if not selected:
            raise Invalid("Choose an exact authored shot ID from the pinned package")
        missing = runtime_missing(root, opening=opening is not None)
        report["missing_local_provider_files"] = missing
        report.update(mode="execution" if options.generate else "dry-run", render_started=False,
                      status="blocked", requested_shot=options.shot)
        inputs_ready = bool(options.shot) and len(selected) == 1 and not selected[0]["blockers"] and not missing
        capability = None
        if inputs_ready:
            capability = video_device.inspect(root)
            report["local_video_capability"] = capability.report()
            report["local_video_device_blocker"] = capability.blocker()
        can_start = capability is not None and capability.blocker() is None
        if not options.generate:
            if can_start:
                report["status"] = "candidate-inputs-bound-not-approved"
            print(json.dumps(report, ensure_ascii=True))
            return 0 if can_start else 3
        if not can_start:
            print(json.dumps(report, ensure_ascii=True))
            return 3
        with execution_lock(root):
            provider_idle()
            # Reverify package/settings after obtaining the common launcher lock.
            if qualify(root, options) != native:
                raise Invalid("The pinned package or settings changed before generation")
            refreshed = video_device.recheck(root, capability)
            if problem := refreshed.blocker():
                report["local_video_capability"] = refreshed.report()
                report["local_video_device_blocker"] = problem
                print(json.dumps(report, ensure_ascii=True))
                return 3
            if opening is not None:
                from prepared_opening_bridge import execute_opening
                receipt = execute_opening(root, report, selected[0], opening)
            else:
                receipt = execute_candidate(root, options, report, selected[0], bindings[options.shot])
        report.update(status="candidate-created-review-required", render_started=True,
                      candidate_receipt=str(receipt))
        print(json.dumps(report, ensure_ascii=True))
        return 0
    except ProviderError as error:
        print(str(error), file=sys.stderr)
        return 4
    except (ValueError, TypeError, KeyError, OSError, ImportError, subprocess.SubprocessError) as error:
        print(str(error), file=sys.stderr)
        return 2
