"""Bind a human-approved whole-frame opening to a verified prepared package."""
from dataclasses import dataclass
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from prepared_generation import HIDDEN, FLOOR, RESERVE, Invalid, ProviderError, pinned_bytes, new_candidate_run

APPROVAL_FIELDS = {
    "schema", "version", "project_id", "package_id", "provenance_sha256", "reference_plan_sha256",
    "plate_sha256", "shot_id", "intent", "beat", "actor_regions", "set_anchors",
}


def _pairs(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise Invalid("Duplicate field in opening approval: " + key)
        result[key] = value
    return result


def _bytes(options):
    path = options.opening_approval.absolute()
    if not path.is_relative_to(options.project) or ".." in path.parts:
        raise Invalid("Opening approval must be an ordinary file within the selected project")
    for parent in path.parents:
        if getattr(parent.lstat(), "st_file_attributes", 0) & 0x400 or parent.is_symlink():
            raise Invalid("Opening approval cannot follow redirected directories")
        if parent == options.project:
            break
    return pinned_bytes(path, options.opening_approval_sha256, 64 * 1024)


def _rect(values):
    if (not isinstance(values, list) or len(values) != 4
            or any(type(n) not in (int, float) or not 0 <= n <= 1 for n in values)
            or not (0 <= values[0] < values[2] <= 1 and 0 <= values[1] < values[3] <= 1)):
        raise Invalid("Opening needs bounded half-open normalized actor and set patches")
    return values


def _scaled(box, size):
    return [n / size[i % 2] for i, n in enumerate(box)]


def _cross(a, b):
    return a[0] < b[2] and a[2] > b[0] and a[1] < b[3] and a[3] > b[1]


def _approvals(options, native, references, slot, actors):
    approval = json.loads(_bytes(options).decode("utf-8-sig"), object_pairs_hook=_pairs)
    if (not isinstance(approval, dict) or set(approval) != APPROVAL_FIELDS
            or approval["schema"] != "oddtake-prepared-opening-approval"
            or type(approval["version"]) is not int or approval["version"] != 1):
        raise Invalid("Select an explicit oddtake-prepared-opening-approval v1 document")
    locks = {
        "project_id": native["project_id"], "package_id": native["package_id"],
        "provenance_sha256": native["provenance_sha256"], "reference_plan_sha256": references.plan_sha256,
        "plate_sha256": references.plate_sha256, "shot_id": slot["id"],
    }
    if any(approval[key] != value for key, value in locks.items()):
        raise Invalid("Opening approval does not bind this exact prepared receipt, reference plan, plate and reserved slot")
    intent, beat = approval["intent"], approval["beat"]
    if (intent not in ("notice", "challenge", "listen", "invite") or not isinstance(beat, str)
            or not beat.strip() or len(beat.encode("utf-8")) > 280
            or any(ord(c) < 32 or ord(c) == 127 for c in beat)):
        raise Invalid("Opening approval needs a supported intent and reviewed single-line concrete beat")
    entry = references.shots.get(slot["id"])
    if (entry is None or entry.speaker is not None or entry.crop != (0, 0, *references.size)
            or set(entry.visible_cast) != set(actors)):
        raise Invalid("Opening needs the approved whole frame showing exactly the two intended actors; no crop or substitution")
    if len(set(actors.values())) != 2 or "set" in actors.values():
        raise Invalid("The native planner requires two distinct visible cast names")
    if any(references.cast[key].name != name for key, name in actors.items()):
        raise Invalid("Opening cast names differ from the approved same-scene character plan")

    regions = approval["actor_regions"]
    if not isinstance(regions, dict) or set(regions) != set(actors):
        raise Invalid("Opening approval must annotate each exact cast ID once")
    named = {}
    for actor, name in actors.items():
        region = _rect(regions[actor])
        bounds = _scaled(references.cast[actor].face_box, references.size)
        center_x, center_y = (bounds[0] + bounds[2]) / 2, (bounds[1] + bounds[3]) / 2
        if not (region[0] <= center_x < region[2] and region[1] <= center_y < region[3]):
            raise Invalid("Opening actor patch misses its approved face: " + actor)
        named[name] = region
    anchors = approval["set_anchors"]
    if not isinstance(anchors, list) or len(anchors) != 2:
        raise Invalid("Opening approval requires two explicitly reviewed background patches")
    anchors = [_rect(region) for region in anchors]
    if any(_cross(anchor, _scaled(references.cast[actor].identity_box, references.size))
           for anchor in anchors for actor in actors):
        raise Invalid("Opening background patch crosses an approved cast region")
    named["set"] = anchors
    return {"plate": "opening-plate.png", "beat": beat, "intent": intent, "regions": named}, locks


def _json_file(path, data):
    with path.open("x", encoding="utf-8") as file:
        json.dump(data, file, ensure_ascii=False)


def _checked(command, root, purpose, timeout=30):
    result = subprocess.run([str(x) for x in command], cwd=root,
                            env={**os.environ, "HF_HUB_OFFLINE": "1", "TRANSFORMERS_OFFLINE": "1"},
                            capture_output=True, encoding="utf-8", errors="replace", timeout=timeout,
                            creationflags=HIDDEN)
    if result.returncode:
        raise Invalid(f"{purpose}: {result.stderr.strip() or result.stdout.strip() or result.returncode}")
    return result.stdout


def _motion_command(root, work, take):
    args = take["settings_args"]
    settings = dict(zip(args[::2], args[1::2]))
    if (take["mode"] != "draft" or len(args) != 8
            or set(settings) != {"--width", "--height", "--seed", "--vram"}):
        raise Invalid("The native silent-opening provider accepts draft only; no refinement or timing override")
    return [sys.executable, "-B", root / "src/local_motion.py", work / "opening-plate.png", work / "candidate.mp4",
            "--opening-plan", work / "native-opening.json", "--width", settings["--width"],
            "--height", settings["--height"], "--seed", settings["--seed"], "--vram", settings["--vram"]]


@dataclass(frozen=True)
class OpeningBinding:
    receipt: dict
    native_result: dict
    plate: bytes
    manifest: dict
    cues: list


def bind_opening(root, options, native, report, references):
    timeline = native["timeline"]
    slot = timeline["slots"][0]
    if (slot["kind"] != "intro" or slot["frame_range"][0] != 0 or slot["cue_indices"]
            or (options.shot is not None and options.shot != slot["id"])):
        raise Invalid("Choose the exact reserved first silent opening; dialogue will not be delayed to create one")
    opening = report["shots"][0]
    take = opening.get("native_take")
    if not take or take["mode"] != "draft":
        raise Invalid("The locked opening needs the local 24 fps draft provider")
    # The native opener, not generic take settings, owns its warm-up, delivery and tail.
    args = take["settings_args"]
    if len(args) != 10 or args[0] != "--frames":
        raise Invalid("Native draft settings did not provide the expected bounded take arguments")
    take["settings_args"] = args[2:]
    bound_cues = timeline["cues"]
    if not bound_cues:
        raise Invalid("The native opening requires its locked next dialogue beat")
    first = bound_cues[0]
    partner = next((cue for cue in bound_cues if cue["speaker_id"] != first["speaker_id"]), None)
    if partner is None or slot["frame_range"][1] > first["cover_frames"][0]:
        raise Invalid("The native opening needs two intended speakers and must finish before the first audible line")
    actors = {row["speaker_id"]: row["speaker"] for row in (first, partner)}
    spec, locks = _approvals(options, native, references, slot, actors)
    from character_reference import bind
    # Reuse the identical aspect and face/wardrobe visibility checks as the
    # speaker lane, but send the exact whole approved image bytes to the opener.
    framed = bind(references, slot["id"], take["width"], take["height"], opening["action"])
    plate = pinned_bytes(references.plate_path, references.plate_sha256, 32 * 1024 * 1024)
    review = native["review_audio"]
    pcm = pinned_bytes(options.project / review["project_path"], review["sha256"], 9 * 1024 * 1024)
    rate = review["sample_rate_hz"]
    cues = [{"speaker": cue["speaker"], "start": cue["samples"][0] / rate, "end": cue["samples"][1] / rate}
            for cue in bound_cues]
    manifest = {"fps": 24, "audio": "review.wav", "cues": "opening-cues.json", "opening_motion": spec,
                "slots": [{"id": item["id"], "kind": item["kind"], "frames": item["frames"]}
                          for item in timeline["slots"]]}
    native_exe = root / "temp/native-dialogue-assembly/Release/dialogue-assembly.exe"
    if not native_exe.is_file():
        raise Invalid("Native opening planner is not built; cannot use a generic intro substitute")
    # The existing native CLI is file-based. These bounded private snapshots
    # are removed in the same call and never touch project/runs/output.
    with tempfile.TemporaryDirectory(prefix="oddtake-opening-preflight-") as folder:
        work = Path(folder)
        (work / spec["plate"]).write_bytes(plate)
        (work / manifest["audio"]).write_bytes(pcm)
        _json_file(work / manifest["cues"], cues)
        _json_file(work / "opening-input.json", manifest)
        native_report = json.loads(_checked(
            [native_exe, "--plan-opening", work / "opening-input.json"], root, "Native opening planning failed"))
        recipe = native_report.get("source_generation", {})
        if (native_report.get("decision") != "whole_frame_silent_performance"
                or native_report.get("frames") != slot["frame_range"][1]
                or native_report.get("first_speaker") != first["speaker"]
                or native_report.get("first_speech_frame") != first["cover_frames"][0]
                or native_report.get("actor") != first["speaker"] or native_report.get("partner") != partner["speaker"]
                or recipe.get("slot_id") != slot["id"] or recipe.get("authored_frames") != slot["frame_range"]):
            raise Invalid("Native opening did not reproduce the exact prepared slot and first speaker timing")
        _json_file(work / "native-opening.json", native_report)
        provider = json.loads(_checked([*_motion_command(root, work, take), "--opening-dry-run"],
                                       root, "Opening provider input check failed"))
        if provider.get("status") != "opening_source_dry_run" or provider.get("render_started") is not False:
            raise Invalid("Opening provider did not return a no-render input check")
        if provider.get("recipe") != recipe:
            raise Invalid("Opening provider read a different native recipe")
    take.update(frames=recipe["generation_frames"], generated_delivery_frames=recipe["delivery_frames"],
                # Existing opening provider already trims the warm-up/tail.
                source_select_frames=[0, recipe["authored_frames"][1]], provider_trims_delivery=True)
    opening["provider"] = recipe["provider"]
    opening["reference"] = framed.receipt
    opening["opening"] = {**locks, "opening_approval_sha256": options.opening_approval_sha256,
                          "first_speech_frame": first["cover_frames"][0], "cast_ids": list(actors),
                          "intent": spec["intent"], "provider_preflight": provider["status"]}
    opening["blockers"].remove("strict-whole-frame-opening-plan-required")
    return OpeningBinding(opening["opening"], native_report, plate, manifest, cues)


def execute_opening(root, report, shot, bound, *, job_dir=None):
    if shutil.disk_usage(root).free < FLOOR + RESERVE:
        raise ProviderError("Not enough disk space for opening while keeping 50 GiB free")
    work = new_candidate_run(root, job_dir)
    (work / "opening-plate.png").write_bytes(bound.plate)
    _json_file(work / "native-opening.json", bound.native_result)
    _json_file(work / "opening-motion-input.json", bound.manifest["opening_motion"])
    _json_file(work / "opening-cues.json", bound.cues)
    path = work / "candidate.mp4"
    log = work / "opening-provider.log"
    try:
        log.write_text(_checked(_motion_command(root, work, shot["native_take"]), root,
                                "Opening provider failed", timeout=640), encoding="utf-8")
    except (Invalid, OSError, subprocess.SubprocessError) as error:
        log.write_text(str(error), encoding="utf-8")
        raise ProviderError(f"No opening candidate qualified; see {log}") from error
    if not path.is_file():
        raise ProviderError("Opening provider returned no candidate video")
    with path.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    receipt = {"schema": "oddtake-unapproved-shot-candidate", "version": 1,
               "project_id": report["project_id"], "package_id": report["package_id"],
               "provenance_sha256": report["provenance_sha256"], "candidate_path": path.name,
               "candidate_sha256": digest, "output": report["output"], "motion": report["motion"],
               "shot": shot, "opening_plan_sha256": hashlib.sha256((work / "native-opening.json").read_bytes()).hexdigest(),
               "review_required": ["acting of both figures", "whole-frame continuity and exact trim", "decoded cadence"],
               "ready_to_assemble": False, "final_published": False}
    _json_file(work / "candidate.json", receipt)
    return work / "candidate.json"
