"""Translate pinned human-reviewed Create video candidates into unchanged native v3 inputs."""
import hashlib
import re
import shutil
from pathlib import Path, PurePosixPath

from character_reference import _base_root
from prepared_generation import FLOOR, RESERVE, Invalid, pinned_bytes
from production_readiness import PINS, _doc, _fields, _path, _scene_pins, _schema, _sha, inspect

JOB_PATH = re.compile(r"production-jobs/([a-f0-9]{32})/job\.json")
MAX_DOC = 256 * 1024
MAX_VIDEO = 256 * 1024 * 1024
MAX_TOTAL = 1536 * 1024 * 1024


def input_path(project, selected):
    path = Path(selected).absolute()
    if not path.is_relative_to(project):
        raise Invalid("Select an exact project-local job or review record")
    return _path(project, path.relative_to(project).as_posix())


def read_job(options):
    options.project = _base_root(options.project)
    path = input_path(options.project, options.job)
    matched = JOB_PATH.fullmatch(path.relative_to(options.project).as_posix())
    if not matched:
        raise Invalid("Select the exact production-jobs/<job>/job.json")
    job = _doc(path, options.job_sha256, MAX_DOC)
    _schema(job, "oddtake-create-video-job")
    if (job.get("job_id") != matched[1] or job.get("package_id") != options.package
            or job.get("provenance_sha256") != options.receipt_sha256
            or job.get("bindings_sha256") != options.bindings_sha256 or job.get("status") != "needs_review"
            or job.get("final_published") is not False or job.get("ready_to_assemble") is not False):
        raise Invalid("Only a complete unapproved queue job for this exact receipt and ledger can be reviewed")
    settings = _path(options.project, (path.parent / "settings.json").relative_to(options.project).as_posix())
    data = pinned_bytes(settings, _sha(job.get("settings_sha256")), MAX_DOC)
    return path.parent, job, data


def span(value, maximum, minimum=0):
    if (not isinstance(value, list) or len(value) != 2 or any(type(x) is not int for x in value)
            or not minimum <= value[0] < value[1] <= maximum):
        raise Invalid("A reviewed half-open frame or sample range is outside the exact source trim")
    return value


def read_review(options, native, job):
    path = input_path(options.project, options.reviews)
    review = _doc(path, options.reviews_sha256, MAX_DOC)
    required = ("schema", "version", *PINS, "job_sha256", "settings_sha256", "bindings_sha256",
                "reviewed_sound_sha256", "reviewed_sound", "shots", "acting_readiness")
    _fields(review, required, ("opening",))
    _schema(review, "oddtake-production-final-review")
    _scene_pins(review, native)
    if (review["job_sha256"] != options.job_sha256 or review["settings_sha256"] != job["settings_sha256"]
            or review["bindings_sha256"] != options.bindings_sha256):
        raise Invalid("Final review must pin the exact job, settings and reviewed-input ledger")
    if review["reviewed_sound_sha256"] != native["review_audio"]["sha256"] or review["reviewed_sound"] is not True:
        raise Invalid("Review the actual locked dry soundtrack before final assembly")
    if not isinstance(review["shots"], dict) or set(review["shots"]) != {s["id"] for s in native["timeline"]["slots"]}:
        raise Invalid("Final review needs an explicit approval for every exact authored shot")
    return review


def reviewed_markers(approval, slot, timeline, selection):
    actual = approval["source_cues"]
    indices = slot["cue_indices"]
    if not isinstance(actual, list) or len(actual) != len(indices) or not indices:
        raise Invalid(f"{slot['id']} needs one measured source cue per intended spoken line")
    result, rate, samples_per_frame = [], 24000, 1000
    low, high = [frame * samples_per_frame for frame in selection]
    offset = (slot["frame_range"][0] - selection[0]) * samples_per_frame
    previous = low
    for row, index in zip(actual, indices):
        _fields(row, ("cue_id", "source_samples"))
        cue = timeline["cues"][index]
        if row["cue_id"] != cue["id"]:
            raise Invalid(f"{slot['id']} source cue must name the exact intended prepared line")
        begin, end = span(row["source_samples"], high, low)
        if begin < previous:
            raise Invalid(f"{slot['id']} measured source cues overlap; native v3 does not support overlapping speech")
        previous = end
        if any(abs(measured + offset - edited) > samples_per_frame
               for measured, edited in zip((begin, end), cue["samples"])):
            raise Invalid(f"{slot['id']} measured lip timing differs from its locked audio by more than one frame")
        result.append({"cue": index, "start": begin/rate, "end": end/rate})
    return result


def reviewed_acting(value, slots, hashes):
    _fields(value, ("version", "checks"))
    checks = value["checks"]
    if type(value["version"]) is not int or value["version"] != 1 or not isinstance(checks, list) or not 1 <= len(checks) <= 16:
        raise Invalid("Explicit native v3 acting review checks are required")
    by_id = {row["id"]: row for row in slots}
    prompt = coupled = False
    for entry in checks:
        _fields(entry, ("id", "kind", "slot", "source_sha256", "start_frame", "end_frame_exclusive",
                        "actor_region", "set_regions"), ("support_region",))
        key, kind = entry["slot"], entry["kind"]
        if key not in by_id or entry["source_sha256"] != hashes[key]:
            raise Invalid("Acting review must match its exact moving source SHA-256")
        slot = by_id[key]
        span([entry["start_frame"], entry["end_frame_exclusive"]], slot["frames"])
        if kind == "prompt_motion" and "support_region" not in entry:
            prompt |= key == slots[0]["id"]
        elif kind == "coupled_head" and "support_region" in entry and slot["kind"] in ("dialogue", "reaction"):
            coupled = True
        else:
            raise Invalid("Actor and neck/collar review must identify the matching supported acting check")
    if not prompt or not coupled:
        raise Invalid("Final review requires first-slot prompt motion and a measured coupled-head beat")
    # Native validates ROI geometry, separation, phases and decoded measurements.
    return value


def copy_media(source, destination, expected):
    digest = hashlib.sha256()
    count = 0
    with source.open("rb") as stream, destination.open("xb") as file:
        while chunk := stream.read(1024 * 1024):
            if count == 0 and chunk[4:8] != b"ftyp":
                raise Invalid("Reviewed moving media must use a standalone local MP4")
            count += len(chunk)
            if count > MAX_VIDEO:
                raise Invalid("One reviewed take grew outside the staging limit")
            digest.update(chunk)
            file.write(chunk)
    if not count or digest.hexdigest() != expected:
        raise Invalid(f"Reviewed moving source bytes changed: {source.name}")


def candidate_input(project, job_dir, state, approval, native, plan):
    rel = PurePosixPath(state["candidate_receipt"])
    base = job_dir.relative_to(project).as_posix()
    if (rel.parent.parent.as_posix() != base or rel.name != "candidate.json"
            or not re.fullmatch(r"prepared-shot-[a-f0-9]{32}", rel.parent.name)):
        raise Invalid("Candidate receipt must belong to this exact project job")
    path = _path(project, rel.as_posix())
    doc = _doc(path, approval["candidate_receipt_sha256"], 512 * 1024)
    _schema(doc, "oddtake-unapproved-shot-candidate")
    _scene_pins(doc, native)
    parent = rel.parent
    expected_rel = (parent / "candidate.mp4").as_posix()
    selection = plan["native_take"]["source_select_frames"]
    if (doc.get("final_published") is not False or doc.get("ready_to_assemble") is not False
            or doc.get("candidate_path") != "candidate.mp4" or state["candidate_path"] != expected_rel
            or approval["source_sha256"] != state["candidate_sha256"] or approval["source_sha256"] != doc["candidate_sha256"]
            or doc["shot"]["id"] != state["shot_id"] or doc["shot"]["kind"] != plan["kind"]
            or doc["shot"]["style"] != plan["style"] or doc["shot"]["editorial_frames"] != plan["editorial_frames"]
            or doc["shot"]["native_take"]["source_select_frames"] != selection
            or doc["shot"]["native_take"]["frames"] != plan["native_take"]["frames"]
            or doc["shot"]["reference"] != plan["reference"]
            or (plan["kind"] == "intro" and doc["shot"]["opening"] != plan["opening"])
            or doc["output"] != native["generation_settings"]["output"]):
        raise Invalid("Candidate, review and queue do not bind the same immutable shot/timing")
    maximum = selection[1] if plan["kind"] == "intro" else doc["shot"]["native_take"]["frames"]
    return _path(project, expected_rel), maximum


def assemble_inputs(root, options, job_dir, job, work):
    captured = {}
    ready = inspect(root, options, captured, check_generation_device=False)
    native = captured["native"]
    _scene_pins(job, native)
    if (job["output"] != ready["output"] or job["style"] != ready["style"]
            or job.get("delivery") != ready.get("delivery") or ready["global_blockers"]):
        raise Invalid("The final queue no longer matches the exact prepared editor or output settings")
    review = read_review(options, native, job)
    opened = captured["opening"]
    if bool(opened) != ("opening" in review):
        raise Invalid("A reserved opening needs its explicit whole-frame review and original approved plate")
    known_rows = {r["id"]: r for r in ready["shots"]}
    known_plans = {r["id"]: r for r in captured["generation"]["shots"]}
    timeline = native["timeline"]
    native_slots = timeline["slots"]
    records = job.get("shots")
    if not isinstance(records, list) or len(records) != len(native_slots):
        raise Invalid("Final review needs the complete exact candidate queue, not partial work")
    planned_outputs, source_paths, hashes = [], [], {}
    for ordinal, (slot, latest) in enumerate(zip(native_slots, records)):
        key, kind, edits = slot["id"], slot["kind"], slot["frame_range"]
        current, approved = known_rows[key], review["shots"][key]
        if (latest.get("shot_id") != key or latest.get("kind") != kind or latest.get("editorial_frames") != edits
                or latest.get("speaker") != slot.get("actor")):
            raise Invalid("Reviewed queue shot identity, speaker or frame boundaries changed")
        notes = ("picture", "motion", "cadence", *(("lip_sync",) if kind == "dialogue" else ()))
        role = ("evidence_approval_sha256",) if kind == "insert" else ("candidate_receipt_sha256",)
        _fields(approved, ("source_sha256", "source_frames", "review", *role,
                           *(("source_cues",) if kind == "dialogue" else ())))
        _fields(approved["review"], notes)
        if any(approved["review"][note] is not True for note in notes):
            raise Invalid(f"{key} lacks explicit accepted picture/motion/cadence or required speaking review")
        expected = _sha(approved["source_sha256"])
        if kind == "insert":
            if latest["status"] != "reviewed_source_retained" or not current["visual_source_bound"]:
                raise Invalid(f"{key} must still have its verified reviewed moving evidence")
            evidence = current["evidence"]
            tracked = latest["evidence"]
            if (approved["evidence_approval_sha256"] != evidence["approval_sha256"]
                    or approved["source_frames"] != evidence["source_frames"]
                    or any(tracked[field] != evidence[field]
                           for field in ("approval_sha256", "source_frames", "source_project_path"))
                    or tracked["technical_check"]["source_sha256"] != expected
                    or evidence["technical_check"]["source_sha256"] != expected):
                raise Invalid(f"{key} reviewed evidence hash or selected range changed")
            source, limit = _path(options.project, evidence["source_project_path"]), evidence["source_frames"][1]
        elif kind in ("intro", "dialogue"):
            if (latest["status"] != "candidate_needs_review" or not current["reference_bound"]
                    or (kind == "intro" and key not in opened)):
                raise Invalid(f"{key} lacks the matching whole-frame or speaking candidate/reference")
            source, limit = candidate_input(options.project, job_dir, latest, approved, native, known_plans[key])
        else:
            raise Invalid(f"{key} has no supported reviewed moving source in this queue")
        selection = span(approved["source_frames"], limit)
        length = edits[1] - edits[0]
        if selection[1] - selection[0] != length:
            raise Invalid(f"{key} reviewed trim changes the locked edit length")
        filename = f"take-{ordinal:02d}.mp4"
        item = {"id": key, "kind": kind, "source": filename, "source_start_frame": selection[0], "frames": length}
        if kind == "dialogue":
            item.update(actor=slot["actor"], source_cues=reviewed_markers(approved, slot, timeline, selection))
        planned_outputs.append(item)
        source_paths.append((source, work / filename, expected))
        hashes[key] = expected

    acting = reviewed_acting(review["acting_readiness"], planned_outputs, hashes)
    output = job["output"]
    delivery = ready.get("delivery")
    canvas = delivery or output
    manifest = {"assembly_version": 3, "fps": output["fps"], "width": canvas["width"], "height": canvas["height"],
                "audio": "review.wav", "cues": "cues.json", "slots": planned_outputs, "acting_readiness": acting}
    if delivery is not None:
        manifest["delivery"] = delivery
    if opened:
        key = planned_outputs[0]["id"]
        binding = opened[key]
        verdict = review["opening"]
        _fields(verdict, ("accepted", "method", "plate_sha256", "source_sha256"))
        expected = {"method": "whole_frame", "plate_sha256": binding.receipt["plate_sha256"], "source_sha256": hashes[key]}
        if verdict["accepted"] is not True or any(verdict[item] != expected[item] for item in expected):
            raise Invalid("Review the actual whole-frame opening, exact approved plate and source")
        manifest["opening_motion"] = {**binding.manifest["opening_motion"], "take": expected}
        (work / manifest["opening_motion"]["plate"]).write_bytes(binding.plate)

    sizes = [source.stat().st_size for source, _, _ in source_paths]
    if any(not 0 < size <= MAX_VIDEO for size in sizes) or sum(sizes) > MAX_TOTAL:
        raise Invalid("Reviewed sources exceed the private verification staging budget")
    if shutil.disk_usage(work).free < FLOOR + RESERVE + sum(sizes):
        raise Invalid("Not enough disk space for exact reviewed-source snapshots while keeping 50 GiB free")
    for args in source_paths:
        copy_media(*args)
    sound = native["review_audio"]
    pcm = pinned_bytes(_path(options.project, sound["project_path"]), sound["sha256"], 9 * 1024 * 1024)
    (work / "review.wav").write_bytes(pcm)
    dialogues = [{"speaker": cue["speaker"], "start": cue["samples"][0]/24000, "end": cue["samples"][1]/24000}
                 for cue in timeline["cues"]]
    return manifest, dialogues, native, [(source, expected) for source, _, expected in source_paths]
