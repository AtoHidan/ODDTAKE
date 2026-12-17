"""CPU-only storyboard/audio timing preview of a pinned prepared ODDTAKE scene."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import sys
import tempfile
import uuid

from character_reference import _base_root
from draft_preview import PreviewFailure, ffargs, invoke, movie_input, video_check
from draft_preview_inputs import FPS, exact_timeline, read_pcm
from prepared_generation import FLOOR, HIDDEN, Invalid, pinned_bytes
from production_evidence import decoder
from production_scene_worker import scene_preparation_worker
from production_readiness import PINS, REVIEW_ERRORS, _detail, _pairs, _path, _sha

CANVAS = (640, 360)
MAX_FRAMES = 24 * 180
MAX_WAV = 9 * 1024 * 1024
MAX_MOVIE = 32 * 1024 * 1024
RESERVE = 96 * 1024 * 1024
SCHEMA = "oddtake-production-timing-preview"
FLAGS = dict(visual_media_qualified=False, render_started=False, ready_to_assemble=False,
             unapproved=True, final_published=False)
REQUIREMENTS = {
    "intro": "Review a whole-frame opening with cast and set anchors.",
    "dialogue": "Review an in-scene reference of this speaker alone.",
    "insert": "Review moving proof footage with the required readable lines.",
    "silent": "Review a moving reaction for this shot.",
}


def qualify(root, options):
    """Use the same native verifier as Production without requesting render settings."""
    try:
        checker = scene_preparation_worker(root)
    except (OSError, ValueError) as err:
        raise Invalid("The local prepared-scene checker is missing or invalid") from err
    run = invoke(checker, ["qualify", str(options.project), options.package, "--receipt-sha256",
                           options.receipt_sha256], 60, root)
    if run.returncode != 3:
        raise Invalid(run.stderr.decode("utf-8", "replace").strip() or "The pinned scene did not verify")
    native = json.loads(run.stdout, object_pairs_hook=_pairs)
    if (
        native.get("schema") != "oddtake-prepared-film-handoff"
        or type(native.get("version")) is not int or native["version"] != 1
        or native.get("mode") != "dry-run" or native.get("status") != "blocked"
        or native.get("package_verified") is not True
        or native.get("package_id") != options.package
        or native.get("provenance_sha256") != options.receipt_sha256
        or any(native.get(key) is not False for key in ("render_started", "visual_media_qualified", "ready_to_assemble"))
    ):
        raise Invalid("The local checker did not positively verify the exact prepared scene")
    return native


def plan(native):
    timeline = native["timeline"]
    total = timeline["frame_count"]
    if type(total) is not int or not 1 <= total <= MAX_FRAMES:
        raise Invalid("Timing preview supports prepared scenes of up to three minutes")
    exact_timeline(timeline, native["review_audio"])
    shots, cards = [], []
    for slot in timeline["slots"]:
        a, b = slot["frame_range"]
        cue_indices = slot["cue_indices"]
        cues = [timeline["cues"][i] for i in cue_indices]
        windows = [c["cover_frames"] for c in cues]
        if any(not a <= x < y <= b for x, y in windows):
            raise Invalid("A recorded line must fit its authored storyboard shot")
        shot = dict(id=slot["id"], kind=slot["kind"], frames=[a, b],
                    speaker=slot.get("actor"), camera=slot["authored_camera"],
                    action=slot["authored_action"], picture="not_rendered",
                    before_generation=REQUIREMENTS.get(slot["kind"], REQUIREMENTS["silent"]),
                    cues=[{k: c[k] for k in ("speaker", "say", "samples", "cover_frames")} for c in cues])
        if "required_legible_lines" in slot:
            shot["required_legible_lines"] = slot["required_legible_lines"]
        shots.append(shot)
        cuts = sorted({a, b, *(f for window in windows for f in window)})
        for start, end in zip(cuts, cuts[1:]):
            active = [cue for cue in shot["cues"] if cue["cover_frames"][0] <= start < cue["cover_frames"][1]]
            if len(active) > 1:
                raise Invalid("Two lines occupy one storyboard frame; the preview will not choose or shift them")
            cards.append((start, end, len(shots) - 1, active[0] if active else None))
    result = dict(schema=SCHEMA, version=1, **{key: native[key] for key in PINS}, **FLAGS,
                  status="timing_plan", label="Timing preview only - no generated picture",
                  width=CANVAS[0], height=CANVAS[1], fps=FPS, frames=total, shots=shots,
                  original_audio_sha256=native["review_audio"]["sha256"],
                  sealed_audio_samples=native["review_audio"]["sample_count"])
    return result, cards


def font(size, bold=False):
    from PIL import ImageFont
    loc = Path(os.environ.get("WINDIR", "C:/Windows")) / "Fonts"
    try:
        return ImageFont.truetype(str(loc / ("segoeuib.ttf" if bold else "segoeui.ttf")), size)
    except OSError:
        return ImageFont.load_default(size=size)


def fit(draw, text, face, width, limit):
    """Usable short card text. Full shot/line data remains in the verified receipt."""
    text = " ".join(text.split())
    rows, carry = [], ""
    for word in text.split(" "):
        # Break uninterrupted strings without measuring unbounded suffixes.
        for start in range(0, len(word), 22) if draw.textlength(word, font=face) > width else (0,):
            item = word[start:start + 22] if draw.textlength(word, font=face) > width else word
            joined = (carry + " " + item).strip()
            if carry and draw.textlength(joined, font=face) > width:
                rows.append(carry)
                if len(rows) == limit:
                    tail = rows[-1]
                    while tail and draw.textlength(tail + "…", font=face) > width:
                        tail = tail[:-1]
                    rows[-1] = tail.rstrip() + "…"
                    return rows
                carry = item
            else:
                carry = joined
    return rows + ([carry] if carry else [])


def draw_card(path, result, card, fonts):
    from PIL import Image, ImageDraw
    small, label, title, words = fonts
    start, _, idx, cue = card
    shot = result["shots"][idx]
    image = Image.new("RGB", CANVAS, "#0b151e")
    d = ImageDraw.Draw(image)
    d.rectangle((0, 0, CANVAS[0], 38), fill="#1b393a")
    d.text((25, 10), "ODDTAKE  /  TIMING PREVIEW ONLY", font=label, fill="#91ebd7")
    d.text((615, 12), "NO GENERATED PICTURE", font=small, anchor="ra", fill="#c5e0dc")
    a, b = shot["frames"]
    d.text((25, 55), f"SHOT {idx + 1:02d}/{len(result['shots']):02d}   {a / FPS:.2f}–{b / FPS:.2f} s",
           font=label, fill="#92d9d2")
    kinds = {"intro":"Opening", "dialogue":"Dialogue", "insert":"Evidence insert"}
    d.text((25, 81), kinds.get(shot["kind"], "Reaction"), font=title, fill="#f3f8f8")
    camera = "Camera: " + shot["camera"]
    for row, text in enumerate(fit(d, camera, label, 582, 2)):
        d.text((25, 129 + 19 * row), text, font=label, fill="#dfebef")
    action = shot["action"] or "No action specified"
    if shot.get("required_legible_lines"):
        action = "Required on screen: " + " / ".join(shot["required_legible_lines"])
    for row, text in enumerate(fit(d, action, label, 582, 3)):
        d.text((25, 173 + 18 * row), text, font=label, fill="#b9c9d1")
    d.rounded_rectangle((24, 235, 615, 320), 9, fill="#142830", outline="#345058")
    d.text((37, 244), cue["speaker"] if cue else "No spoken line in this interval",
           font=small, fill="#91ebd7")
    if cue:
        for row, text in enumerate(fit(d, cue["say"], words, 563, 2)):
            d.text((37, 267 + 22 * row), text, font=words, fill="#f3f8f8")
    else:
        d.text((37, 268), shot["before_generation"], font=small, fill="#bed0d6")
    d.rounded_rectangle((24, 337, 615, 344), 3, fill="#294048")
    width = max(4, round(591 * start / result["frames"]))
    d.rounded_rectangle((24, 337, 24 + width, 344), 3, fill="#58c6b7")
    image.save(path)


def encode(tool, folder, result, cards, wav):
    fonts = (font(13), font(15, True), font(34, True), font(18))
    manifest = ["ffconcat version 1.0"]
    for i, card in enumerate(cards):
        leaf = f"card-{i:04d}.png"
        draw_card(folder / leaf, result, card, fonts)
        manifest.extend((f"file {leaf}", f"option framerate {FPS}",
                         f"duration {(card[1] - card[0]) / FPS:.9f}"))
    manifest.extend((f"file {leaf}", f"option framerate {FPS}"))
    path = folder / "storyboard.ffconcat"
    path.write_text("\n".join(manifest) + "\n", encoding="ascii")
    target = folder / "Timing preview - no generated picture.mp4"
    out = invoke(tool, [*ffargs(), "-v", "error", "-n", "-filter_threads", "1",
                       "-protocol_whitelist", "file,pipe", "-safe", "0", "-f", "concat", "-i", str(path),
                       "-f", "wav", "-protocol_whitelist", "file,pipe", "-i", str(wav),
                       "-map", "0:v:0", "-map", "1:a:0", "-vf", "fps=24,setsar=1,format=yuv420p",
                       "-frames:v", str(result["frames"]), "-c:v", "libx264", "-threads", "2",
                       "-preset", "veryfast", "-crf", "19", "-c:a", "aac", "-b:a", "96k",
                       "-movflags", "+faststart", "-map_metadata", "-1",
                       "-metadata", "title=ODDTAKE timing preview - no generated picture", str(target)],
                 90, folder)
    if out.returncode or not target.is_file() or not 0 < target.stat().st_size <= MAX_MOVIE:
        raise PreviewFailure("Could not encode the local timing preview")
    video_check(tool, target, folder, 0, result["frames"], CANVAS, "output")
    pcm = invoke(tool, [*ffargs(), "-v", "error", *movie_input(target), "-map", "0:a:0", "-vn",
                        "-c:a", "pcm_s16le", "-f", "s16le", "pipe:1"], 45, folder)
    samples = len(pcm.stdout) // 2
    if pcm.returncode or len(pcm.stdout) % 2 or not result["sealed_audio_samples"] <= samples <= result["sealed_audio_samples"] + 1023:
        raise PreviewFailure("The complete verified soundtrack did not survive timing preview encoding")
    return target, samples


def archive_path(project):
    archive = project / "timing-previews"
    archive.mkdir(exist_ok=True)
    attrs = archive.lstat()
    if not stat.S_ISDIR(attrs.st_mode) or getattr(attrs, "st_file_attributes", 0) & 0x400 or archive.resolve() != archive:
        raise Invalid("The timing preview folder must not redirect outside this project")
    return archive


def build(root, options):
    options.project = _base_root(options.project)
    native = qualify(root, options)
    report, cards = plan(native)
    if not options.generate:
        return report
    source = _path(options.project, native["review_audio"]["project_path"])
    contents = pinned_bytes(source, _sha(report["original_audio_sha256"]), MAX_WAV)
    read_pcm(contents, report["sealed_audio_samples"])
    tool = decoder(root)
    if shutil.disk_usage(options.project).free < FLOOR + RESERVE:
        raise Invalid("Not enough space to keep 50 GiB free after the timing preview")
    archive = archive_path(options.project)
    with tempfile.TemporaryDirectory(prefix=".staging-", dir=archive) as scratch:
        working = Path(scratch)
        wav = working / "audio.wav"
        wav.write_bytes(contents)
        target, samples = encode(tool, working, report, cards, wav)
        if qualify(root, options) != native:
            raise Invalid("The exact scene package changed before playback verification")
        token = uuid.uuid4().hex
        dest = archive / token
        if archive_path(options.project) != archive or os.path.lexists(dest) or not working.resolve().is_relative_to(archive):
            raise Invalid("The timing preview destination changed")
        rel = dest.relative_to(options.project).as_posix()
        report.update(status="timing_preview_ready", preview_id=token,
                      preview_path=rel + "/" + target.name, preview_receipt=rel + "/preview.json",
                      preview_sha256=hashlib.sha256(target.read_bytes()).hexdigest(), decoded_aac_samples=samples)
        payload = working / "verified"
        payload.mkdir()
        target.rename(payload / target.name)
        with (payload / "preview.json").open("x", encoding="utf-8") as file:
            json.dump(report, file, ensure_ascii=False, indent=2)
            file.write("\n")
        payload.rename(dest)
    return report


def cli(root, argv):
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--check", action="store_true", help="read-only exact shot timing and review requirements")
    mode.add_argument("--generate", action="store_true", help="make one explicitly labelled storyboard MP4")
    parser.add_argument("project", type=Path)
    parser.add_argument("package")
    parser.add_argument("--receipt-sha256", required=True)
    options = parser.parse_args(argv)
    options.project = Path(os.path.abspath(options.project))
    try:
        _sha(options.receipt_sha256)
        report = build(root, options)
        code = 0
    except (*REVIEW_ERRORS, PreviewFailure) as error:
        code = 4 if isinstance(error, PreviewFailure) else 2
        report = dict(schema=SCHEMA, version=1, **FLAGS, status="invalid" if code == 2 else "failed",
                      message=_detail(error, options.project, root))
    print(json.dumps(report, ensure_ascii=True))
    return code


if __name__ == "__main__":
    sys.exit(cli(Path(__file__).resolve().parents[1], sys.argv[1:]))
