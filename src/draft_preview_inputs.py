"""Read the exact completed candidate queue and prepare a draft-only transport."""
from dataclasses import dataclass
import hashlib
import io
import json
from pathlib import Path, PurePosixPath
import re
import shutil
import wave

from character_reference import _base_root
from prepared_generation import FLOOR, RESERVE, Invalid, pinned_bytes
from production_readiness import _doc, _pairs, _path, _scene_pins, _schema, _sha, inspect

JOB = re.compile(r"production-jobs/([a-f0-9]{32})/job\.json")
TAKE = re.compile(r"prepared-shot-[a-f0-9]{32}")
MAX_CLIP = 160 * 1024 * 1024
MAX_SNAPSHOT = 1024 * 1024 * 1024
RATE = 24000
FPS = 24
PER_FRAME = RATE // FPS


@dataclass(frozen=True)
class Source:
    id: str
    kind: str
    frames: tuple
    editorial: tuple
    original: Path
    snapshot: Path
    media_sha256: str
    decoded_count: int | None
    speaker: str | None


def project_file(project, selected):
    path = Path(selected).absolute()
    if not path.is_relative_to(project):
        raise Invalid("Draft preview needs exact ordinary files inside the selected project")
    return _path(project, path.relative_to(project).as_posix())


def read_job(options):
    options.project = _base_root(options.project)
    path = project_file(options.project, options.job)
    matched = JOB.fullmatch(path.relative_to(options.project).as_posix())
    if not matched:
        raise Invalid("Select an exact production-jobs/<job>/job.json")
    job = _doc(path, options.job_sha256, 256 * 1024)
    _schema(job, "oddtake-create-video-job")
    if (job.get("job_id") != matched[1] or job.get("package_id") != options.package
            or job.get("provenance_sha256") != options.receipt_sha256
            or job.get("bindings_sha256") != options.bindings_sha256 or job.get("status") != "needs_review"
            or job.get("final_published") is not False or job.get("ready_to_assemble") is not False):
        raise Invalid("Complete all shots in the exact unapproved Create Video job before making its draft")
    settings = project_file(options.project, path.parent / "settings.json")
    return path.parent, job, pinned_bytes(settings, _sha(job.get("settings_sha256")), 64 * 1024)


def read_pcm(contents, expected_samples):
    with wave.open(io.BytesIO(contents), "rb") as sound:
        if sound.getparams()[:4] != (1, 2, RATE, expected_samples):
            raise Invalid("Prepared audio must still be the exact sealed 24 kHz mono PCM16")
        pcm = sound.readframes(expected_samples)
    if len(pcm) != 2 * expected_samples:
        raise Invalid("A recorded audio range is truncated")
    return pcm


def dialogue_transport(project, receipt_path, doc, planned, original_pcm):
    guide = planned["audio_conditioning"]
    take = planned["native_take"]
    if doc["shot"].get("audio_conditioning") != guide or guide["guide_samples"] != take["frames"] * PER_FRAME:
        raise Invalid("Candidate does not reproduce the exact recorded dialogue-guide contract")
    recorded = project_file(project, receipt_path.with_name("guide.wav"))
    contents = pinned_bytes(recorded, _sha(doc.get("guide_wav_sha256")), 512 * 1024)
    start, end = guide["scene_samples"]
    samples = guide["guide_samples"]
    head = original_pcm[2 * start:2 * end]
    audio = read_pcm(contents, samples)
    if audio != head + bytes(2 * (samples - end + start)):
        raise Invalid("Candidate guide does not contain the exact prepared PCM and only its declared silent tail")


def opening_transport(project, receipt_path, doc, planned, bound):
    take = planned["native_take"]
    if (doc["shot"].get("opening") != bound.receipt or not take.get("provider_trims_delivery")
            or take["generated_delivery_frames"] != bound.native_result["source_generation"]["delivery_frames"]):
        raise Invalid("Opening candidate does not bind the already-trimmed whole-frame delivery")
    recipe = project_file(project, receipt_path.with_name("native-opening.json"))
    exact = _doc(recipe, _sha(doc.get("opening_plan_sha256")), 64 * 1024)
    if exact != bound.native_result:
        raise Invalid("Opening candidate recipe changed from the sealed whole-frame opening")


def queued_candidate(options, job_dir, state, native, planned, original_pcm, captured):
    project = options.project
    key, kind = planned["id"], planned["kind"]
    if state.get("status") != "candidate_needs_review" or state.get("approval") != "review_required":
        raise Invalid(f"{key} does not have a completed unapproved candidate")
    relative = PurePosixPath(state["candidate_receipt"])
    base = job_dir.relative_to(project).as_posix()
    if (relative.parent.parent.as_posix() != base or relative.name != "candidate.json"
            or not TAKE.fullmatch(relative.parent.name)):
        raise Invalid(f"{key} candidate receipt is outside the exact job")
    receipt = _path(project, relative.as_posix())
    info = receipt.stat()
    if not 0 < info.st_size <= 512 * 1024:
        raise Invalid(f"{key} candidate receipt is missing or oversized")
    # Older immutable job receipts pin candidate media, not receipt bytes.
    # Revalidate every field we use against the fresh plan, and independently
    # hash/validate opening and audio transport rather than trusting its labels.
    with receipt.open("rb") as file:
        data = file.read(512 * 1024 + 1)
    if len(data) > 512 * 1024:
        raise Invalid("Candidate receipt changed size while being read")
    doc = json.loads(data, object_pairs_hook=_pairs)
    _schema(doc, "oddtake-unapproved-shot-candidate")
    _scene_pins(doc, native)
    media_rel = (relative.parent / "candidate.mp4").as_posix()
    expected = _sha(state.get("candidate_sha256"))
    if (doc.get("candidate_path") != "candidate.mp4" or state.get("candidate_path") != media_rel
            or doc.get("candidate_sha256") != expected or doc.get("ready_to_assemble") is not False
            or doc.get("final_published") is not False
            or doc.get("output") != native["generation_settings"]["output"]):
        raise Invalid(f"{key} was not generated as an unapproved candidate for the selected package")
    shot = doc["shot"]
    for field in ("id", "kind", "editorial_frames", "speaker", "style", "native_take", "reference"):
        if shot.get(field) != planned.get(field):
            raise Invalid(f"{key} candidate {field} differs from the exact authored trim or approved input")
    take = planned["native_take"]
    start, after = take["source_select_frames"]
    if start != 0 or after - start != planned["editorial_frames"][1] - planned["editorial_frames"][0]:
        raise Invalid("Draft cannot guess or apply a different source trim")
    frames = after if kind == "intro" else take["frames"]
    if kind == "intro":
        opening_transport(project, receipt, doc, planned, captured["opening"][key])
    elif kind == "dialogue":
        if key not in captured["dialogue"]:
            raise Invalid(f"{key} no longer binds the original speaker")
        dialogue_transport(project, receipt, doc, planned, original_pcm)
    else:
        raise Invalid(f"{key} has no supported candidate transport")
    return _path(project, media_rel), expected, (start, after), frames


def retained_insert(project, state, reviewed, slot):
    if state.get("status") != "reviewed_source_retained" or not reviewed.get("visual_source_bound"):
        raise Invalid(f"{slot['id']} needs its original reviewed moving proof insert")
    a,b = state["evidence"],reviewed["evidence"]
    source_sha = _sha(b["technical_check"]["source_sha256"])
    if (any(a.get(key) != b.get(key) for key in ("approval_sha256", "source_frames", "source_project_path",
                                                "legible_lines", "prop"))
            or a["technical_check"]["source_sha256"] != source_sha):
        raise Invalid("The retained proof footage, approved range or review bytes changed")
    start, end = b["source_frames"]
    if end - start != slot["frames"]:
        raise Invalid("Retained proof must cover the entire authored interval")
    return _path(project, b["source_project_path"]), source_sha, (start, end), None


def stage_clip(source, destination, expected):
    digest = hashlib.sha256()
    size = 0
    with source.open("rb") as incoming, destination.open("xb") as local:
        while block := incoming.read(1024 * 1024):
            if size == 0 and block[4:8] != b"ftyp":
                raise Invalid("Draft preview only uses validated standalone MP4 sources")
            size += len(block)
            if size > MAX_CLIP:
                raise Invalid("Preview source exceeds the bounded local staging size")
            digest.update(block)
            local.write(block)
    if not size or digest.hexdigest() != expected:
        raise Invalid(f"Draft source bytes changed: {source.name}")


def exact_timeline(timeline, review_audio):
    if (timeline["frame_rate"] != FPS or review_audio["sample_rate_hz"] != RATE
            or review_audio["sample_count"] != timeline["frame_count"] * PER_FRAME):
        raise Invalid("Draft transport needs the complete sealed 24 fps / 24 kHz timeline")
    previous = 0
    for cue in timeline["cues"]:
        start, end = cue["samples"]
        if not previous <= start < end <= review_audio["sample_count"]:
            raise Invalid("Overlapping or truncated dialogue is unsupported; no wording is clipped")
        previous = end
    boundary = 0
    for slot in timeline["slots"]:
        start, end = slot["frame_range"]
        if start != boundary or end-start != slot["frames"] or start >= end:
            raise Invalid("Draft cannot add, fill, or retime an editorial gap")
        boundary = end
    if boundary != timeline["frame_count"]:
        raise Invalid("Draft shot ranges do not cover the sealed timeline")


def assemble_inputs(root, options, job_dir, job, space):
    captured = {}
    ready = inspect(root, options, captured, check_generation_device=False)
    native = captured["native"]
    _scene_pins(job, native)
    if (ready["global_blockers"] or ready["output"] != job["output"] or ready["style"] != job["style"]
            or ready.get("delivery") != job.get("delivery")):
        raise Invalid("Preview must use the exact prepared timeline and sealed original working settings")
    audio = native["review_audio"]
    timeline = native["timeline"]
    exact_timeline(timeline, audio)
    clip = _path(options.project, audio["project_path"])
    contents = pinned_bytes(clip, audio["sha256"], 9 * 1024 * 1024)
    pcm = read_pcm(contents, audio["sample_count"])
    records = job.get("shots")
    if not isinstance(records, list) or len(records) != len(timeline["slots"]):
        raise Invalid("A partial Create Video job cannot become a draft preview")
    plans = captured["generation"]["shots"]
    sources = []
    for index,(slot, state, planned, reviewed) in enumerate(zip(timeline["slots"], records, plans, ready["shots"])):
        key, kind = slot["id"], slot["kind"]
        if (state.get("shot_id") != key or state.get("kind") != kind or state.get("editorial_frames") != slot["frame_range"]
                or state.get("speaker") != slot.get("actor")):
            raise Invalid("Draft queue changed authored shot order, speaker, or frame boundaries")
        try:
            if kind == "insert":
                source, sha, trim, frames = retained_insert(options.project, state, reviewed, slot)
            elif kind in ("intro", "dialogue"):
                if not reviewed["reference_bound"] or (kind == "intro" and key not in captured["opening"]):
                    raise Invalid("No longer has the exact approved input and generated recipe")
                source, sha, trim, frames = queued_candidate(options, job_dir, state, native, planned, pcm, captured)
            else:
                raise Invalid("No complete validated draft source is available")
        except (ValueError, KeyError, TypeError, OSError, wave.Error) as error:
            raise Invalid(f"{key}: {error}") from error
        sources.append(Source(key, kind, trim, tuple(slot["frame_range"]), source, space/f"shot-{index:02}.mp4",
                              sha, frames, slot.get("actor")))
    sizes = [item.original.stat().st_size for item in sources]
    if (any(not 0 < size <= MAX_CLIP for size in sizes) or sum(sizes) > MAX_SNAPSHOT
            or shutil.disk_usage(space).free < FLOOR + RESERVE + sum(sizes)):
        raise Invalid("Draft source snapshots exceed the local size budget or 50 GiB free-space floor")
    for item in sources:
        stage_clip(item.original, item.snapshot, item.media_sha256)
    (space / "sealed-review.wav").write_bytes(contents)
    return native, sources
