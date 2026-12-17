"""Plan, then explicitly retry one recorded or operator-rejected Production candidate."""
import argparse
import copy
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import sys
import tempfile
from types import SimpleNamespace
import uuid

import device_preflight as video_device
import prepared_generation as generation
import prepared_opening_bridge as opening
import production_readiness as readiness
from production_evidence import MAX_CLIP
from reviewed_final_inputs import MAX_DOC, JOB_PATH

FLAGS = dict(final_published=False, ready_to_assemble=False)
REASONS = ("motion", "identity", "lip-sync", "continuity", "other")
TAKE = re.compile(r"prepared-shot-[a-f0-9]{32}")
PINS = readiness.PINS


def serialized(doc):
    return (json.dumps(doc, ensure_ascii=False, sort_keys=True, allow_nan=False,
                       separators=(",", ":")) + "\n").encode()


def digest(doc):
    return hashlib.sha256(serialized(doc)).hexdigest()


def read_original(options):
    matched = JOB_PATH.fullmatch(options.job)
    if not matched:
        raise generation.Invalid("Select exactly production-jobs/<job>/job.json")
    path = readiness._path(options.project, options.job)
    job = readiness._doc(path, options.job_sha256, MAX_DOC)
    if not isinstance(job, dict):
        raise generation.Invalid("Original job receipt must be an object")
    readiness._schema(job, "oddtake-create-video-job")
    if (job["job_id"] != matched[1] or job["bindings_sha256"] != options.bindings_sha256
            or job.get("final_published") is not False or job.get("ready_to_assemble") is not False):
        raise generation.Invalid("The original job, approved ledger or review state does not match")
    settings = readiness._path(options.project, path.with_name("settings.json").relative_to(options.project).as_posix())
    data = generation.pinned_bytes(settings, readiness._sha(job["settings_sha256"]), MAX_DOC)
    return path.parent, job, data


def verify_media(project, path, expected):
    source = readiness._path(project, path)
    expected = readiness._sha(expected)
    # Stream bounded bytes; neither copy old media nor infer visual approval.
    h, length = hashlib.sha256(), 0
    with source.open("rb") as file:
        while chunk := file.read(1024 * 1024):
            if length == 0 and chunk[4:8] != b"ftyp":
                raise generation.Invalid("A persisted candidate or proof is not a standalone MP4")
            length += len(chunk)
            if length > MAX_CLIP:
                raise generation.Invalid("A retained source exceeds its bounded verification")
            h.update(chunk)
    if not length or h.hexdigest() != expected:
        raise generation.Invalid("Original source hash changed: " + source.name)


def candidate(project, directory, source, movie, movie_sha, native, expected_plan):
    rel = PurePosixPath(source)
    if (rel.as_posix() != source or rel.name != "candidate.json" or not TAKE.fullmatch(rel.parent.name)
            or rel.parent.parent.as_posix() != directory.relative_to(project).as_posix()
            or (rel.parent / "candidate.mp4").as_posix() != movie):
        raise generation.Invalid("Candidate receipt must belong to this exact job and shot")
    path = readiness._path(project, source)
    with path.open("rb") as file:
        data = file.read(512 * 1024 + 1)
    if not 0 < len(data) <= 512 * 1024:
        raise generation.Invalid("Original candidate receipt is oversized or empty")
    doc = json.loads(data, object_pairs_hook=readiness._pairs)
    if not isinstance(doc, dict):
        raise generation.Invalid("Original candidate receipt must be an object")
    readiness._schema(doc, "oddtake-unapproved-shot-candidate")
    readiness._scene_pins(doc, native)
    if (doc.get("final_published") is not False or doc.get("ready_to_assemble") is not False
            or doc.get("candidate_path") != "candidate.mp4" or doc.get("candidate_sha256") != movie_sha
            or doc.get("shot") != expected_plan or doc.get("output") != native["generation_settings"]["output"]):
        raise generation.Invalid("Original candidate does not bind the same exact shot, cast, trim and settings")
    verify_media(project, movie, movie_sha)
    return hashlib.sha256(data).hexdigest()


def one_seed(plan, alternative):
    recipe = copy.deepcopy(plan)
    args = recipe["native_take"]["settings_args"]
    positions = [i + 1 for i, key in enumerate(args) if key == "--seed"]
    if len(positions) != 1 or positions[0] >= len(args) or not re.fullmatch(r"[0-9]{1,10}", args[positions[0]]):
        raise generation.Invalid("Exact native seed missing; no default or seed guess")
    index = positions[0]
    old = int(args[index])
    if not 0 <= old <= 2147483647:
        raise generation.Invalid("Native seed is outside the retry policy")
    seed = (old + 1) % 2147483648 if alternative else old
    if alternative:
        args[index] = str(seed)
    return recipe, old, seed


def plan(root, options, work):
    original_dir, job, settings = read_original(options)
    request = SimpleNamespace(project=options.project, package=job["package_id"],
                              receipt_sha256=readiness._sha(job["provenance_sha256"]),
                              settings=work / "settings.json",
                              bindings=readiness._path(options.project, options.bindings),
                              bindings_sha256=options.bindings_sha256)
    if request.settings.exists():
        if request.settings.read_bytes() != settings:
            raise generation.Invalid("The exact original settings changed during retry")
    else:
        request.settings.write_bytes(settings)
    snapshot = {}
    ready = readiness.inspect(root, request, snapshot)
    native = snapshot["native"]
    readiness._scene_pins(job, native)
    device = snapshot["video_device"]
    if device is not None and (problem := device.blocker()):
        raise generation.Invalid(problem["message"])
    if (ready["status"] != "inputs_ready" or ready["global_blockers"]
            or any(job.get(key) != ready.get(key) for key in ("style", "output", "delivery"))):
        raise generation.Invalid("Original prepared inputs, references or output no longer qualify; no retry started")
    rows = ready["shots"]
    bound = {row["id"]: row for row in snapshot["generation"]["shots"]}
    keys = [row["id"] for row in rows]
    if options.shot not in keys:
        raise generation.Invalid("Choose one exact shot from the original prepared scene")
    index = keys.index(options.shot)
    target = rows[index]
    if target["status"] != "candidate_ready":
        raise generation.Invalid("Only a generated candidate shot can be retried; this exact proof/source remains retained")
    records = job.get("shots")
    if not isinstance(records, list) or not all(isinstance(old, dict) for old in records):
        raise generation.Invalid("Original queue has no verified shot journal")
    rejection = job["status"] == "needs_review"
    if rejection:
        if len(records) != len(rows) or not options.rejected_sha256 or not options.reason:
            raise generation.Invalid("Choose the exact rejected candidate SHA-256 and a review reason")
        if records[index].get("candidate_sha256") != options.rejected_sha256:
            raise generation.Invalid("Operator review did not select this exact original candidate")
    elif (job["status"] != "failed" or job.get("failed_shot") != options.shot
          or not isinstance(job.get("next"), dict) or job["next"].get("code") != "candidate_provider_failed" or len(records) != index
          or options.rejected_sha256 is not None or options.reason is not None):
        raise generation.Invalid("Only a recorded provider failure at the next unfinished shot qualifies; repair invalid inputs separately")

    retained, pending, rejected = [], [], None
    for i, row in enumerate(rows):
        expect = {"shot_id": row["id"], "index": i + 1, "total": len(rows),
                  **{field: row[field] for field in ("kind", "editorial_frames", "speaker")}}
        if i >= len(records):
            if i != index:
                # Readiness has already verified the bound evidence bytes and
                # exact trim even when Create stopped before recording it.
                if row["status"] == "reviewed_source_bound":
                    retained.append({**expect, "status": "verified_evidence_from_original_ledger",
                                     "evidence": row["evidence"]})
                else:
                    pending.append(expect)
            continue
        old = records[i]
        if any(old.get(key) != value for key, value in expect.items()):
            raise generation.Invalid("Persisted queue order or authored shot timing changed")
        if row["status"] == "reviewed_source_bound":
            if old.get("status") != "reviewed_source_retained" or old.get("evidence") != row["evidence"]:
                raise generation.Invalid("Persisted reviewed proof no longer matches the original ledger")
            retained.append({**expect, "status": "reviewed_source_retained", "evidence": row["evidence"]})
        elif row["status"] == "candidate_ready" and old.get("status") == "candidate_needs_review":
            if old.get("approval") != "review_required":
                raise generation.Invalid("Candidate does not carry the original unapproved review state")
            receipt_sha = candidate(options.project, original_dir, old["candidate_receipt"], old["candidate_path"],
                                    old["candidate_sha256"], native, bound[row["id"]])
            item = {**expect, "status": "candidate_needs_review", "candidate_receipt": old["candidate_receipt"],
                    "candidate_receipt_sha256": receipt_sha, "candidate_path": old["candidate_path"],
                    "candidate_sha256": old["candidate_sha256"], "approval": "review_required"}
            if i == index:
                rejected = item
            else:
                retained.append(item)
        else:
            raise generation.Invalid("Persisted shot is not an exact candidate or a retained reviewed proof")

    recipe, original_seed, retry_seed = one_seed(bound[options.shot], rejection)
    instruction = {"source": "explicit_operator_rejection" if rejection else "recorded_provider_failure",
                   "reason": options.reason if rejection else "candidate_provider_failed",
                   "rejected_candidate": rejected}
    if device is None or device.target is None:
        raise generation.Invalid("The exact local video adapter was not verified; no retry started")
    adapter, label = device.target
    document = {"schema": "oddtake-targeted-shot-retry-plan", "version": 1, **FLAGS,
                "generation_device": {"backend": adapter, "name": label},
                **{k: native[k] for k in PINS}, "original_job": options.job,
                "original_job_sha256": options.job_sha256, "settings_sha256": job["settings_sha256"],
                "bindings": {"path": options.bindings, "sha256": options.bindings_sha256},
                "scene_plan_sha256": native["scene_plan_sha256"], "sealed_review_audio": native["review_audio"],
                "working_output": job["output"], "delivery": job.get("delivery"), "instruction": instruction,
                "shot": recipe, "original_seed": original_seed, "retry_seed": retry_seed,
                "retained": retained, "pending_untouched": pending}
    if options.shot in snapshot["opening"]:
        document["native_opening_sha256"] = digest(snapshot["opening"][options.shot].native_result)
    return document, request, snapshot


def new_revision(project):
    base = project / "production-shot-retries"
    base.mkdir(exist_ok=True)
    attrs = base.lstat()
    if (base.resolve() != base or not stat.S_ISDIR(attrs.st_mode)
            or getattr(attrs, "st_file_attributes", 0) & 0x400):
        raise generation.Invalid("Retry revisions must stay inside the selected project")
    uid = uuid.uuid4().hex
    revision = base / uid
    revision.mkdir()
    return revision


def store(path, data):
    with path.open("xb") as file:
        file.write(serialized(data))
        file.flush()
        os.fsync(file.fileno())


def runtime_provenance(root, opening_shot):
    """Fingerprint installed inputs without rereading the large weight files."""
    if os.name != "nt":
        return None
    import ctypes
    from ctypes import wintypes
    import msvcrt

    class FileBasicInfo(ctypes.Structure):
        _fields_ = [(name, ctypes.c_longlong) for name in
                    ("creation", "access", "write", "change")] + [("attrs", wintypes.DWORD)]

    info = ctypes.WinDLL("kernel32", use_last_error=True).GetFileInformationByHandleEx
    info.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
    info.restype = wintypes.BOOL
    missing = generation.runtime_missing(root, opening=opening_shot)
    if missing:
        return None
    paths = sorted(path for path in (root / "src").iterdir()
                   if path.suffix in {".py", ".dgl"})
    paths += sorted(path for path in (root / "deps/vulkan").iterdir()
                    if path.suffix.lower() in {".dll", ".exe"})
    paths += [root / "assets/ltx-test" / name for name in
              ("transformer.gguf", "encoder.gguf", "video-vae.safetensors", "audio-vae.safetensors")]
    if not opening_shot:
        paths += sorted((root / "cache/ltx-audio-cpu/packages/ltx-core/src").rglob("*.py"))
        paths += sorted(path for path in (root / "cache/audio-py/safetensors").rglob("*")
                        if path.is_file() and path.suffix in {".py", ".pyd"})
    rows = []
    try:
        for path in paths:
            with path.open("rb") as file:
                st = os.fstat(file.fileno())
                basic = FileBasicInfo()
                if not info(msvcrt.get_osfhandle(file.fileno()), 0, ctypes.byref(basic), ctypes.sizeof(basic)):
                    return None
                if not basic.change or not st.st_ino or not st.st_dev:
                    return None
                # Hash executable graph/policy code; use NTFS identity/change-time for weights.
                content = hashlib.sha256(file.read()).hexdigest() if path.suffix in {".py", ".dgl"} else None
                rows.append([path.relative_to(root).as_posix(), st.st_dev, st.st_ino,
                             st.st_size, basic.change, content])
    except OSError:
        return None
    return digest(rows)


def existing_success(project, locked, native, runtime):
    """Reuse only an intact, unapproved result for this exact retry plan."""
    if runtime is None:
        return None
    base = project / "production-shot-retries"
    if not base.exists():
        return None
    attrs = base.lstat()
    if (base.resolve() != base or not stat.S_ISDIR(attrs.st_mode)
            or getattr(attrs, "st_file_attributes", 0) & 0x400):
        raise generation.Invalid("Retry revisions must stay inside the selected project")
    sha = digest(locked)
    for entry in sorted(base.iterdir()):
        if not re.fullmatch(r"[a-f0-9]{32}", entry.name):
            continue
        rel = (entry / "retry.json").relative_to(project).as_posix()
        try:
            plan_rel = (entry / "plan.json").relative_to(project).as_posix()
            with readiness._path(project, plan_rel).open("rb") as file:
                if file.read(MAX_DOC + 1) != serialized(locked):
                    continue
            path = readiness._path(project, rel)
            with path.open("rb") as file:
                raw = file.read(MAX_DOC + 1)
            if not 0 < len(raw) <= MAX_DOC:
                continue
            record = json.loads(raw, object_pairs_hook=readiness._pairs)
            if not isinstance(record, dict):
                continue
            readiness._schema(record, "oddtake-targeted-shot-retry")
            if (record.get("status") != "candidate_needs_review"
                    or record.get("approval") != "review_required"
                    or record.get("plan_sha256") != sha
                    or record.get("runtime_sha256") != runtime
                    or record.get("original_job_sha256") != locked["original_job_sha256"]
                    or record.get("original_job") != locked["original_job"]
                    or record.get("shot_id") != locked["shot"]["id"]
                    or any(record.get(k) != locked[k] for k in PINS)
                    or any(record.get(k) is not v for k, v in FLAGS.items())):
                continue
            actual = candidate(project, entry, record["candidate_receipt"], record["candidate_path"],
                               readiness._sha(record["candidate_sha256"]), native, locked["shot"])
            if actual == record.get("candidate_receipt_sha256"):
                return {**record, "candidate_attempted": False, "render_started": False,
                        "reused_candidate": True, "revision_receipt": rel}
        except readiness.REVIEW_ERRORS:
            # Missing/deleted or modified candidates do not satisfy this request.
            continue
    return None



def execute(root, options, initial, work):
    with generation.execution_lock(root):
        generation.provider_idle()
        locked, request, snapshot = plan(root, options, work)
        if digest(locked) != options.plan_sha256 or locked != initial:
            raise generation.Invalid("Exact retry plan changed; inspect it again before starting")
        opening_shot = options.shot in snapshot["opening"]
        runtime = runtime_provenance(root, opening_shot)
        reusable = (existing_success(options.project, locked, snapshot["native"], runtime)
                    if options.reuse_completed else None)
        if reusable is not None:
            return reusable
        if min(shutil.disk_usage(path).free for path in (root, options.project)) < generation.FLOOR + generation.RESERVE:
            raise generation.Invalid("Keep the required free disk headroom before starting a retry")
        refreshed = video_device.recheck(root, snapshot["video_device"])
        if problem := refreshed.blocker():
            raise generation.Invalid(problem["message"])
        revision = new_revision(options.project)
        store(revision / "plan.json", locked)
        recipe, run = locked["shot"], snapshot["generation"]
        try:
            if options.shot in snapshot["opening"]:
                receipt = opening.execute_opening(root, run, recipe, snapshot["opening"][options.shot], job_dir=revision)
            elif options.shot in snapshot["dialogue"]:
                receipt = generation.execute_candidate(root, request, run, recipe, snapshot["dialogue"][options.shot],
                                                       job_dir=revision)
            else:
                raise generation.Invalid("No exact original provider route exists for this retry")
            relative = receipt.relative_to(options.project).as_posix()
            movie = receipt.with_name("candidate.mp4").relative_to(options.project).as_posix()
            path = readiness._path(options.project, relative)
            with path.open("rb") as file:
                raw = file.read(512 * 1024 + 1)
            if not 0 < len(raw) <= 512 * 1024:
                raise generation.Invalid("Retry receipt is oversized or empty")
            record = json.loads(raw, object_pairs_hook=readiness._pairs)
            sha = readiness._sha(record["candidate_sha256"])
            rsha = candidate(options.project, revision, relative, movie, sha, snapshot["native"], recipe)
            fresh, _, _ = plan(root, options, work)
            if fresh != locked:
                raise generation.Invalid("Original package, candidate or proof changed during this retry")
            result = {"status": "candidate_needs_review", "candidate_attempted": True, "render_started": True, **FLAGS,
                      "candidate_receipt": relative, "candidate_receipt_sha256": rsha,
                      "candidate_path": movie, "candidate_sha256": sha,
                      "approval": "review_required"}
        except (*readiness.REVIEW_ERRORS, generation.ProviderError) as error:
            # A provider exception does not prove that inference actually started.
            result = {"status": "failed", "candidate_attempted": True, "render_started": None, **FLAGS,
                      "message": readiness._detail(error, options.project, root)}
        result.update(schema="oddtake-targeted-shot-retry", version=1, **{k: locked[k] for k in PINS},
                      plan_sha256=options.plan_sha256, shot_id=options.shot,
                      original_job_sha256=options.job_sha256, original_job=options.job)
        if runtime is not None and runtime == runtime_provenance(root, opening_shot):
            result["runtime_sha256"] = runtime
        store(revision / "retry.json", result)
        return {**result, "revision_receipt": (revision / "retry.json").relative_to(options.project).as_posix()}


def cli(root, argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("plan", "start"))
    parser.add_argument("project", type=Path)
    parser.add_argument("--job", required=True, help="Exact project-relative production-jobs/<id>/job.json")
    parser.add_argument("--job-sha256", required=True)
    parser.add_argument("--bindings", required=True, help="Exact original project-relative reviewed ledger")
    parser.add_argument("--bindings-sha256", required=True)
    parser.add_argument("--shot", required=True)
    parser.add_argument("--rejected-sha256")
    parser.add_argument("--reason", choices=REASONS)
    parser.add_argument("--plan-sha256")
    parser.add_argument("--reuse-completed", action="store_true",
                        help="reuse an exact intact retry instead of explicitly rendering another")
    options = parser.parse_args(argv)
    options.project = Path(os.path.abspath(options.project))
    try:
        if (options.project.resolve(strict=True) != options.project or not options.project.is_dir()
                or not generation.SHOT.fullmatch(options.shot)):
            raise generation.Invalid("Select a local project and one exact authored shot ID")
        for value in (options.job_sha256, options.bindings_sha256, options.rejected_sha256, options.plan_sha256):
            if value is not None:
                readiness._sha(value)
        if options.reuse_completed and options.action != "start":
            raise generation.Invalid("Only start may request reuse of a completed candidate")
        if (options.action == "start") != (options.plan_sha256 is not None):
            raise generation.Invalid("Start requires the independent SHA-256 from the exact read-only retry plan")
        with tempfile.TemporaryDirectory(prefix="oddtake-shot-retry-") as work:
            initial, _, _ = plan(root, options, Path(work))
            if options.action == "start":
                if digest(initial) != options.plan_sha256:
                    raise generation.Invalid("Exact retry plan changed; inspect it again before starting")
                result = execute(root, options, initial, Path(work))
                code = 0 if result["status"] == "candidate_needs_review" else 4
            else:
                result, code = {**initial, "status": "prepared_not_started", "render_started": False,
                                "plan_sha256": digest(initial)}, 0
    except (*readiness.REVIEW_ERRORS, generation.ProviderError) as error:
        result, code = {"schema": "oddtake-targeted-shot-retry", "version": 1, **FLAGS,
                        "status": "blocked", "render_started": False,
                        "message": readiness._detail(error, options.project, root)}, 3
    print(json.dumps(result, ensure_ascii=True))
    return code


if __name__ == "__main__":
    sys.exit(cli(Path(__file__).resolve().parents[1], sys.argv[1:]))
