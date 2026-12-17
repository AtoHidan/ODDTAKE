"""Read-only final-review handoff from an exact, still unapproved draft.

No decoder/encoder, presenter, human attestations, or finalizer is invoked here.
Readiness may run its existing CPU source check (for bound inserts) and native
prepared-package inspects. This worker produces only the review UI's data.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys
import tempfile

from draft_preview_inputs import (
    FPS, MAX_CLIP, MAX_SNAPSHOT, PER_FRAME, exact_timeline, project_file, queued_candidate,
    read_job, read_pcm, retained_insert,
)
from prepared_generation import Invalid, pinned_bytes
from production_readiness import PINS, REVIEW_ERRORS, _detail, _doc, _scene_pins, _schema, _sha, inspect

SCHEMA = "oddtake-production-final-review-draft"
PREVIEW_RECEIPT = re.compile(r"draft-previews/([0-9a-f]{32})/preview\.json")
MAX_PLAYBACK = 256 * 1024 * 1024
MIN_ACT_FRAMES = max(2, (FPS + 3) // 6) + 3


def check_stream(path, expected, limit):
    """Hash a bounded local MP4; framing, motion and quality are not inferred."""
    if limit < 16:
        raise Invalid("Review source media exceeds the bounded aggregate budget")
    remaining = limit
    digest = hashlib.sha256()
    with path.open("rb") as media:
        first = media.read(16)
        if len(first) != 16 or first[4:8] != b"ftyp":
            raise Invalid("Review needs the pinned standalone MP4: " + path.name)
        digest.update(first)
        remaining -= len(first)
        while chunk := media.read(min(1024 * 1024, remaining + 1)):
            remaining -= len(chunk)
            if remaining < 0:
                raise Invalid("Review media exceeds its source budget: " + path.name)
            digest.update(chunk)
    if digest.hexdigest() != _sha(expected):
        raise Invalid("Review media changed: " + path.name)
    return limit - remaining


def selected_preview(options, job_dir, job, native):
    receipt = project_file(options.project, options.preview_receipt)
    if not receipt.is_relative_to(job_dir):
        raise Invalid("Choose the exact draft preview from this completed job")
    matched = PREVIEW_RECEIPT.fullmatch(receipt.relative_to(job_dir).as_posix())
    if not matched:
        raise Invalid("Choose the saved draft preview receipt, not a random manifest")
    record = _doc(receipt, options.preview_receipt_sha256, 1024 * 1024)
    _schema(record, "oddtake-draft-preview")
    _scene_pins(record, native)
    rel = receipt.relative_to(options.project).as_posix()
    media = (receipt.parent / "Draft preview.mp4").relative_to(options.project).as_posix()
    wav = native["review_audio"]
    output = job["output"]
    exact = {
        "preview_id": matched[1], "preview_receipt": rel, "preview_path": media,
        "job_id": job["job_id"], "job_sha256": options.job_sha256,
        "bindings_sha256": options.bindings_sha256, "settings_sha256": job["settings_sha256"],
        "width": output["width"], "height": output["height"],
        "frames": output["locked_frames"], "fps": FPS,
        "audio_review_sha256": wav["sha256"], "sealed_audio_samples": wav["sample_count"],
    }
    if (record.get("status") != "ready" or record.get("unapproved") is not True
            or record.get("lip_sync_reviewed") is not False or record.get("final_published") is not False
            or any(record.get(field) != required for field, required in exact.items())):
        raise Invalid("The preview does not bind this exact unapproved edit, settings and soundtrack")
    check_stream(project_file(options.project, options.project / media), record.get("preview_sha256"), MAX_PLAYBACK)
    return record


def candidate_receipt(options, state):
    """Hash the actual receipt instead of inventing a receipt approval."""
    path = project_file(options.project, options.project / state["candidate_receipt"])
    with path.open("rb") as file:
        data = file.read(512 * 1024 + 1)
    if not 0 < len(data) <= 512 * 1024:
        raise Invalid("Candidate receipt is missing or oversized")
    return hashlib.sha256(data).hexdigest()


def open_review_draft(root, options):
    job_dir, job, settings = read_job(options)
    captured = {}
    with tempfile.TemporaryDirectory(prefix="oddtake-review-draft-") as work:
        options.settings = Path(work) / "settings.json"
        options.settings.write_bytes(settings)
        ready = inspect(root, options, captured, check_generation_device=False)
    native = captured["native"]
    _scene_pins(job, native)
    if (ready["global_blockers"] or ready["output"] != job["output"] or ready["style"] != job["style"]
            or ready.get("delivery") != job.get("delivery")):
        raise Invalid("Review needs the original verified queue, with no changed settings or bindings")

    timeline = native["timeline"]
    wav = native["review_audio"]
    exact_timeline(timeline, wav)
    record = selected_preview(options, job_dir, job, native)
    pcm = read_pcm(pinned_bytes(project_file(options.project, options.project / wav["project_path"]),
                               wav["sha256"], 9 * 1024 * 1024), wav["sample_count"])
    slots = timeline["slots"]
    queue_rows, preview_rows = job.get("shots"), record.get("shots")
    planned_rows, ready_rows = captured["generation"]["shots"], ready["shots"]
    if (not slots or not isinstance(queue_rows, list) or not isinstance(preview_rows, list)
            or not len(slots) == len(queue_rows) == len(preview_rows) == len(planned_rows) == len(ready_rows)):
        raise Invalid("Review needs the complete exact shot list, not a queue fragment")

    shots, motion_charge = [], 0
    for slot, state, saved, planned, review in zip(slots, queue_rows, preview_rows, planned_rows, ready_rows):
        key, kind = slot["id"], slot["kind"]
        editorial = slot["frame_range"]
        if (state.get("shot_id") != key or state.get("kind") != kind or state.get("editorial_frames") != editorial
                or state.get("speaker") != slot.get("actor") or planned["id"] != key or review["id"] != key):
            raise Invalid("The review queue changed its shot order, speaker or cut ranges")
        if kind == "insert":
            source, sha, trim, _ = retained_insert(options.project, state, review, slot)
            source_lock = {"evidence_approval_sha256": review["evidence"]["approval_sha256"]}
        elif kind in ("intro", "dialogue"):
            if not review["reference_bound"] or (kind == "intro" and key not in captured["opening"]):
                raise Invalid(f"{key} lost the matching approved input reference")
            first_hash = candidate_receipt(options, state)
            source, sha, trim, _ = queued_candidate(options, job_dir, state, native, planned, pcm, captured)
            if candidate_receipt(options, state) != first_hash:
                raise Invalid(f"{key} candidate receipt changed during review setup")
            source_lock = {"candidate_receipt_sha256": first_hash}
        else:
            raise Invalid(f"{key} does not have a supported moving take in native export")

        if saved != {"id": key, "kind": kind, "speaker": slot.get("actor"), "editorial_frames": editorial,
                     "source_frames": list(trim), "source_sha256": sha}:
            raise Invalid(f"{key} draft playback does not bind the exact current take/trim")
        motion_charge += check_stream(source, sha, min(MAX_CLIP, MAX_SNAPSHOT - motion_charge))
        expected, pending = [], ["picture", "motion", "cadence"]
        if kind == "dialogue":
            pending.append("lip_sync")
            for index in slot["cue_indices"]:
                cue = timeline["cues"][index]
                shift = (trim[0] - editorial[0]) * PER_FRAME
                expected.append({"cue_id": cue["id"], "line": cue["say"], "target_source_samples":
                                 [mark + shift for mark in cue["samples"]], "observed_source_samples": None})
        # Source decode and motion measurements are not observations about anatomy.
        # Bind the blank inspection to these exact bytes and this exact source trim.
        artifact_observation = {
            "id": key, "source_sha256": sha, "source_frames": list(trim), **source_lock,
            "status": "needs_visual_review",
            "regions": {"eyes": None, "mouth": None, "visible_hands": None},
        }
        shots.append({**saved, **source_lock, "artifact_observation": artifact_observation, "source_project_path": source.relative_to(options.project).as_posix(),
                      "needs_observed_acceptance": pending, "cue_markers": expected})

    special = [{"kind": "soundtrack", "status": "needs_listening",
                "wav_sha256": wav["sha256"], "sample_rate_hz": wav["sample_rate_hz"]}]
    first = shots[0]
    max_first = min(FPS, slots[0]["frames"])
    coupled_slots = [slot["id"] for slot in slots if slot["kind"] == "dialogue" and slot["frames"] >= MIN_ACT_FRAMES]
    special += [
        {"kind": "prompt_motion", "status": "needs_observed_regions", "slot": first["id"],
         "range_constraints": {"start": 0, "min_end_exclusive": MIN_ACT_FRAMES, "max_end_exclusive": max_first},
         "required_regions": ["moving_feature", "fixed_set_anchor_1", "fixed_set_anchor_2"]},
        {"kind": "coupled_head", "status": "needs_observed_regions", "eligible_slots": coupled_slots,
         "range_constraints": {"min_frames": MIN_ACT_FRAMES, "max_frames": 3 * FPS},
         "required_regions": ["head", "adjacent_neck_or_collar", "fixed_set_anchor_1", "fixed_set_anchor_2"]},
    ]
    if captured["opening"]:
        if first["kind"] != "intro" or set(captured["opening"]) != {first["id"]}:
            raise Invalid("Opening review does not match the first exact whole-frame take")
        opening = captured["opening"][first["id"]]
        special.append({"kind": "whole_frame_opening", "status": "needs_visual_acceptance", "slot": first["id"],
                        "plate_sha256": _sha(opening.receipt["plate_sha256"]), "source_sha256": first["source_sha256"]})
    blockers = []
    if max_first < MIN_ACT_FRAMES:
        blockers.append("first_slot_too_short_for_prompt_motion")
    if not coupled_slots:
        blockers.append("no_supported_dialogue_beat_long_enough_for_coupled_head")

    return {"schema": SCHEMA, "version": 1, **{name: native[name] for name in PINS},
            "status": "blocked_edit" if blockers else "awaiting_observed_review",
            "final_review_ready": False, "final_published": False, "job_id": job["job_id"],
            "job_sha256": options.job_sha256, "bindings_sha256": options.bindings_sha256,
            "settings_sha256": job["settings_sha256"], "preview_receipt_sha256": options.preview_receipt_sha256,
            "preview_receipt": record["preview_receipt"], "preview_path": record["preview_path"],
            "preview_sha256": record["preview_sha256"], "fps": FPS,
            "shots": shots, "required_observations": special, "blockers": blockers}


def cli(root, argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("package")
    for flag in ("job", "bindings", "preview-receipt"):
        parser.add_argument("--" + flag, type=Path, required=True)
        parser.add_argument("--" + flag + "-sha256", required=True)
    parser.add_argument("--receipt-sha256", required=True)
    options = parser.parse_args(argv)
    try:
        for value in (options.receipt_sha256, options.job_sha256, options.bindings_sha256,
                      options.preview_receipt_sha256):
            _sha(value)
        output, code = open_review_draft(root, options), 0
    except REVIEW_ERRORS as error:
        output = {"schema": SCHEMA, "version": 1, "status": "invalid", "final_review_ready": False,
                  "final_published": False, "message": _detail(error, options.project, root)}
        code = 2
    print(json.dumps(output, ensure_ascii=True))
    return code


if __name__ == "__main__":
    sys.exit(cli(Path(__file__).resolve().parents[1], sys.argv[1:]))
