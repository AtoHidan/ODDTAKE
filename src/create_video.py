"""Explicit Create video stage: run a verified candidate queue, never auto-publish."""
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

import device_preflight as video_device
import prepared_generation as generation
import prepared_opening_bridge as opening
import production_readiness as readiness
from production_evidence import MAX_CLIP

EVENTS = "oddtake-create-video-event"
PINS = readiness.PINS
FAILURES = (*readiness.REVIEW_ERRORS, generation.ProviderError)
REVIEW_REQUIRED = (
    "Review opening motion and continuity on the exact candidate bytes.",
    "Review each speaker take and record actual aligned source-cue offsets.",
    "Bind the reviewed source hashes, trims and acting evidence to the native v3 assembly manifest.",
)


def emit(event, identities, **fields):
    print(json.dumps({"schema": EVENTS, "version": 1, "event": event, **identities,
                      "final_published": False, **fields}, ensure_ascii=True), flush=True)


def seal_settings(path, expected=None):
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or getattr(info, "st_file_attributes", 0) & 0x400:
        raise generation.Invalid("Choose an ordinary local output-settings file")
    with path.open("rb") as stream:
        data = stream.read(readiness.MAX_DOC + 1)
    if not 0 < len(data) <= readiness.MAX_DOC:
        raise generation.Invalid("Choose bounded, nonempty output settings")
    digest = hashlib.sha256(data).hexdigest()
    if expected is not None and readiness._sha(expected) != digest:
        raise generation.Invalid("The selected output settings changed before Create video")
    return data, digest


def new_job(project):
    base = project / "production-jobs"
    base.mkdir(exist_ok=True)
    info = base.lstat()
    if (base.resolve() != base or not stat.S_ISDIR(info.st_mode)
            or getattr(info, "st_file_attributes", 0) & 0x400):
        raise generation.Invalid("Production jobs must stay inside the selected project, without redirects")
    path = base / uuid.uuid4().hex
    path.mkdir()
    return path


def job_state(path, state):
    scratch = path / ("job-" + uuid.uuid4().hex + ".tmp")
    with scratch.open("x", encoding="utf-8") as file:
        json.dump(state, file, ensure_ascii=False, indent=2)
        file.write("\n")
        file.flush()
        os.fsync(file.fileno())
    # Both files are under the exclusive fresh job directory. Existing jobs
    # are never selected/written by this command.
    os.replace(scratch, path / "job.json")


def validated_candidate(project, job, receipt, shot, identities):
    common = ("candidate.json", "candidate.mp4")
    if (not receipt.is_relative_to(job) or receipt.name != common[0]
            or receipt.parent.parent != job):
        raise generation.ProviderError("Provider did not return a receipt inside this project job")
    relative = receipt.relative_to(project).as_posix()
    verified = readiness._path(project, relative)
    with verified.open("rb") as file:
        content = file.read(512 * 1024 + 1)
    if len(content) > 512 * 1024:
        raise generation.ProviderError("Generated candidate receipt is oversized")
    data = json.loads(content, object_pairs_hook=readiness._pairs)
    if (data.get("schema") != "oddtake-unapproved-shot-candidate" or data.get("version") != 1
            or any(data.get(key) != identities[key] for key in PINS)
            or data.get("final_published") is not False or data.get("ready_to_assemble") is not False
            or data.get("shot", {}).get("id") != shot["id"]
            or data.get("candidate_path") != common[1]):
        raise generation.ProviderError("Generated candidate has unexpected shot, package or review state")
    movie = verified.with_name(common[1])
    movie_rel = movie.relative_to(project).as_posix()
    movie = readiness._path(project, movie_rel)
    with movie.open("rb") as file:
        expected = readiness._sha(data.get("candidate_sha256"))
        if hashlib.file_digest(file, "sha256").hexdigest() != expected or not movie.stat().st_size:
            raise generation.ProviderError("Generated candidate bytes do not match the candidate receipt")
    return {"candidate_receipt": relative, "candidate_path": movie_rel, "candidate_sha256": expected,
            "approval": "review_required"}


def blocked(readiness_report):
    return [{"id": shot["id"], "kind": shot["kind"], "next": shot["next"]}
            for shot in readiness_report["shots"] if shot["status"] == "blocked"]


def run(root, options, identities):
    data, settings_sha = seal_settings(options.settings, options.settings_sha256)
    with tempfile.TemporaryDirectory(prefix="oddtake-create-settings-") as directory:
        # The original picker/settings file can be edited without changing
        # this job's explicit technical controls.
        options.settings = Path(directory) / "settings.json"
        options.settings.write_bytes(data)
        captured = {}
        ready = readiness.inspect(root, options, captured)
        identities.update({key: ready[key] for key in PINS}, settings_sha256=settings_sha,
                          bindings_sha256=ready["bindings_sha256"])
        needs = blocked(ready)
        globals_ = ready["global_blockers"]
        delivery = {"delivery": ready["delivery"]} if "delivery" in ready else {}
        setup = {key: ready[key] for key in ("local_video_capability",) if key in ready}
        emit("preflight", identities, status=ready["status"], blockers=needs, global_blockers=globals_,
             shot_count=len(ready["shots"]), output=ready["output"], render_started=False, **setup, **delivery)
        if needs or globals_ or ready["status"] != "inputs_ready":
            emit("terminal", identities, status="blocked", blockers=needs, global_blockers=globals_,
                 render_started=False, ready_to_assemble=False)
            return 3

        plans = {shot["id"]: shot for shot in captured["generation"]["shots"]}
        rows = ready["shots"]
        queued = {row["id"] for row in rows if row["status"] == "candidate_ready"}
        if (not queued or any(row["status"] not in ("candidate_ready", "reviewed_source_bound") for row in rows)
                or queued != set(captured["opening"]) | set(captured["dialogue"])):
            raise generation.Invalid("This sealed scene did not bind every candidate route; generation was not started")

        with generation.execution_lock(root):
            generation.provider_idle()
            # Recheck the sealed package, technical inputs and ledger after
            # acquiring the existing exclusive provider gate.
            verify = lambda: (generation.qualify(root, options) == captured["native"] and
                              bool(readiness.load_bindings(options, captured["native"])))
            if not verify():
                raise generation.Invalid("The sealed package, reviewed inputs, or settings changed before generation")
            if any(shutil.disk_usage(path).free < generation.FLOOR + generation.RESERVE
                   for path in (root, options.project)):
                remaining = [{"code": "storage_headroom_required",
                              "message": "Make room on the project and provider volumes to keep 50 GiB free."}]
                emit("terminal", identities, status="blocked", blockers=[], global_blockers=remaining,
                     render_started=False, ready_to_assemble=False)
                return 3
            checked_device = captured["video_device"]
            refreshed = video_device.recheck(root, checked_device)
            if problem := refreshed.blocker():
                emit("terminal", identities, status="blocked", blockers=[], global_blockers=[problem],
                     local_video_capability=refreshed.report(), render_started=False, ready_to_assemble=False)
                return 3
            job = new_job(options.project)
            (job / "settings.json").write_bytes(data)
            receipt = (job / "job.json").relative_to(options.project).as_posix()
            identities["job_id"] = job.name
            records = []
            state = {"schema": "oddtake-create-video-job", "version": 1, **identities, "status": "running",
                     "output": ready["output"], "style": ready["style"], "shots": records, **delivery,
                     "final_published": False, "ready_to_assemble": False}
            job_state(job, state)
            current = None
            device_failure = None
            check_before_next_candidate = False
            try:
                for index, row in enumerate(rows, 1):
                    current = row["id"]
                    event = {"shot_id": current, "kind": row["kind"], "index": index, "total": len(rows),
                             "editorial_frames": row["editorial_frames"], "speaker": row["speaker"]}
                    if current in queued:
                        if not verify():
                            raise generation.Invalid("The sealed package or reviewed ledger changed during this job")
                        generation.provider_idle()
                        if check_before_next_candidate:
                            refreshed = video_device.recheck(root, checked_device)
                            if device_failure := refreshed.blocker():
                                raise generation.ProviderError(device_failure["message"])
                        check_before_next_candidate = True
                        emit("shot_started", identities, **event, status="rendering_candidate")
                        plan = plans[current]
                        if current in captured["opening"]:
                            path = opening.execute_opening(root, captured["generation"], plan,
                                                           captured["opening"][current], job_dir=job)
                        else:
                            path = generation.execute_candidate(root, options, captured["generation"], plan,
                                                                captured["dialogue"][current], job_dir=job)
                        candidate = validated_candidate(options.project, job, path, plan, identities)
                        record = {**event, "status": "candidate_needs_review", **candidate}
                        records.append(record)
                        job_state(job, state)
                        emit("shot_candidate", identities, **record)
                    else:
                        ret = row["evidence"]
                        source = readiness._path(options.project, ret["source_project_path"])
                        generation.pinned_bytes(source, ret["technical_check"]["source_sha256"], MAX_CLIP)
                        record = {**event, "status": "reviewed_source_retained", "evidence": ret}
                        records.append(record)
                        job_state(job, state)
                        emit("shot_source_retained", identities, **record)
            except FAILURES as error:
                next_step = device_failure or {
                    "code": "candidate_provider_failed" if isinstance(error, generation.ProviderError)
                    else "pinned_input_or_candidate_invalid",
                    "message": readiness._detail(error, options.project, root),
                }
                state.update(status="failed", failed_shot=current, next=next_step, message=next_step["message"])
                try:
                    job_state(job, state)
                except OSError:
                    state["message"] += " The last job checkpoint could not be updated."
                emit("terminal", identities, status="failed", failed_shot=current, message=state["message"], next=next_step,
                     shots=records, job_receipt=receipt, ready_to_assemble=False)
                return 4
            state.update(status="needs_review", remaining_reviews=REVIEW_REQUIRED)
            job_state(job, state)
            emit("terminal", identities, status="needs_review", shots=records, job_receipt=receipt,
                 remaining_reviews=REVIEW_REQUIRED, ready_to_assemble=False)
            return 0


def cli(root, argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--start", action="store_true", required=True, help="explicitly start one candidate queue")
    parser.add_argument("project", type=Path)
    parser.add_argument("package")
    parser.add_argument("--receipt-sha256", required=True)
    parser.add_argument("--settings", type=Path, required=True)
    parser.add_argument("--settings-sha256")
    parser.add_argument("--bindings", type=Path, required=True)
    parser.add_argument("--bindings-sha256", required=True)
    options = parser.parse_args(argv)
    options.project = Path(os.path.abspath(options.project))
    options.settings = Path(os.path.abspath(options.settings))
    identities = {"package_id": options.package, "provenance_sha256": options.receipt_sha256}
    try:
        readiness._sha(options.receipt_sha256)
        readiness._sha(options.bindings_sha256)
        return run(root, options, identities)
    except FAILURES as error:
        status = "failed" if isinstance(error, generation.ProviderError) else "invalid"
        emit("terminal", identities, status=status, ready_to_assemble=False, render_started=False,
             message=readiness._detail(error, options.project, root))
        return 4 if status == "failed" else 2


if __name__ == "__main__":
    sys.exit(cli(Path(__file__).resolve().parents[1], sys.argv[1:]))
