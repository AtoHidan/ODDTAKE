"""Resolve already reviewed picture inputs into an immutable Production binding."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import sys
import tempfile
from types import SimpleNamespace
import uuid

from character_reference import MAX_PLAN, SCHEMA as REFERENCE, _base_root, canonical_json
from prepared_generation import FLOOR, Invalid, pinned_bytes, qualify
import production_readiness as ready

SCHEMA = "oddtake-reviewed-picture-inputs"
FLAGS = dict(render_started=False, generation_device_checked=False, candidate_approved=False,
             review_created=False, ready_to_assemble=False, final_published=False)
PACKAGE = re.compile(r"[a-fA-F0-9]{8}(?:-[a-fA-F0-9]{4}){3}-[a-fA-F0-9]{12}")


class CandidateNotReviewed(Invalid):
    pass


def pointer(project, value, kind):
    relative, pin = value
    path = ready._path(project, relative)
    doc = ready._doc(path, pin, MAX_PLAN if kind == REFERENCE else ready.MAX_DOC)
    if not isinstance(doc, dict):
        raise Invalid("Select an exact reviewed JSON object for the chosen picture input")
    if doc.get("schema") in {
        "oddtake-fresh-reference-request", "oddtake-fresh-reference-candidate", "oddtake-fresh-reference-geometry",
        "oddtake-unapproved-shot-candidate", "oddtake-production-timing-preview", "oddtake-draft-preview",
        "oddtake-prepared-plate-request", "oddtake-prepared-plate-candidate",
    }:
        raise CandidateNotReviewed(
            "A candidate, timing preview or geometry check is not a picture approval. "
            "Review the exact plate/cast, opening or moving evidence before binding it."
        )
    ready._schema(doc, kind)
    return dict(path=relative, sha256=pin), doc


def assemble(options, native):
    ledger = dict(schema="oddtake-production-bindings", version=1, **{k: native[k] for k in ready.PINS})
    if options.reference:
        ledger["references"], _ = pointer(options.project, options.reference, REFERENCE)
    if options.opening:
        ledger["opening"], opening = pointer(options.project, options.opening, "oddtake-prepared-opening-approval")
        ready._scene_pins(opening, native)
    if options.evidence:
        ledger["evidence"] = {}
        for shot, path, sha in options.evidence:
            if shot in ledger["evidence"]:
                raise Invalid("Choose one reviewed moving source for each exact proof shot")
            bound, review = pointer(options.project, (path, sha), "oddtake-production-evidence-approval")
            ready._scene_pins(review, native)
            if review.get("shot_id") != shot:
                raise Invalid("The selected evidence review belongs to another shot")
            ledger["evidence"][shot] = bound
    return ready.validate_bindings(ledger, native)


def relative_ledger(package, digest):
    if not PACKAGE.fullmatch(package):
        raise Invalid("Choose an exact native prepared scene package ID")
    return f"reviewed-picture-bindings/{package}/{ready._sha(digest)}/bindings.json"


def mkdir_safe(path):
    path.mkdir(exist_ok=True)
    attrs = path.lstat()
    if (path.resolve(strict=True) != path or not stat.S_ISDIR(attrs.st_mode)
            or getattr(attrs, "st_file_attributes", 0) & 0x400):
        raise Invalid("The saved input binding must be a non-redirected project folder")


def archive(project, relative, payload, digest):
    target = project / relative
    if os.path.lexists(target):
        pinned_bytes(ready._path(project, relative), digest, ready.MAX_DOC)
        return
    if shutil.disk_usage(project).free < FLOOR + 4 * ready.MAX_DOC:
        raise Invalid("Keep at least 50 GiB free before saving picture inputs")
    comp = project
    for part in Path(relative).parts[:-2]:
        comp = comp / part
        mkdir_safe(comp)
    staged = comp / (".bindings-" + uuid.uuid4().hex)
    staged.mkdir()
    temp = staged / "bindings.json"
    try:
        with temp.open("xb") as file:
            file.write(payload)
            file.flush()
            os.fsync(file.fileno())
        # Publish one complete immutable folder. Never replace an existing
        # binding, even if another check finished concurrently.
        try:
            staged.rename(target.parent)
        except FileExistsError:
            pinned_bytes(ready._path(project, relative), digest, ready.MAX_DOC)
    finally:
        if temp.is_file():
            temp.unlink()
        if staged.is_dir():
            staged.rmdir()


def report(root, options):
    project = _base_root(options.project)
    settings = pinned_bytes(options.settings, ready._sha(options.settings_sha256), ready.MAX_DOC)
    frozen = SimpleNamespace(project=project, package=options.package, receipt_sha256=options.receipt_sha256,
                             bindings=None, bindings_sha256=None)
    options.project = project
    with tempfile.TemporaryDirectory(prefix="oddtake-reviewed-picture-settings-") as directory:
        frozen.settings = Path(directory) / "settings.json"
        frozen.settings.write_bytes(settings)
        native = qualify(root, frozen)
        if (native.get("package_id") != options.package or not PACKAGE.fullmatch(options.package)):
            raise Invalid("Use the exact verified prepared package ID")
        if options.reuse:
            saved = relative_ledger(options.package, options.reuse)
            frozen.bindings = ready._path(project, saved)
            frozen.bindings_sha256 = options.reuse
            ledger = ready.load_bindings(frozen, native)
        else:
            ledger = assemble(options, native)
        state = ready.inspect_verified(root, frozen, native, ledger, check_generation_device=False)
        shots = [{k: row[k] for k in ("id", "kind", "status", "next", "editorial_frames", "speaker",
                                    "reference_bound", "visual_source_bound")} for row in state["shots"]]
        result = dict(schema=SCHEMA, version=1, **{k: native[k] for k in ready.PINS}, **FLAGS,
                      settings_sha256=options.settings_sha256, status="picture_inputs_incomplete",
                      working_output=state["output"], style=state["style"], shots=shots,
                      global_blockers=state["global_blockers"],
                      next_action="Review the exact missing or invalid sources shown for each shot.")
        if state["status"] != "cpu_sources_checked":
            return result
        # Evidence/source binding may be technically checked, but do not
        # claim a generate job is ready without the existing runtime check.
        if not any(shot["status"] == "cpu_source_bound" for shot in shots):
            raise Invalid("Prepared scenes need at least one bound generatable shot")
        result["status"] = "picture_inputs_verified"
        result["next_action"] = "Use normal generation readiness to check the local provider before starting."
        if options.reuse:
            result.update(status="picture_inputs_bound", bindings_path=saved, bindings_sha256=options.reuse,
                          reused=True)
        elif options.bind:
            # Closed schema, exact selected reviewed bytes. No picture edits,
            # proof-line substitutions or review creation at this step.
            payload = canonical_json(ledger) + b"\n"
            if len(payload) > ready.MAX_DOC:
                raise Invalid("Too many reviewed inputs for this local scene binding")
            digest = hashlib.sha256(payload).hexdigest()
            relative = relative_ledger(options.package, digest)
            archive(project, relative, payload, digest)
            result.update(status="picture_inputs_bound", bindings_path=relative, bindings_sha256=digest, reused=False)
        return result


def cli(root, argv):
    parser = argparse.ArgumentParser(description=__doc__)
    intent = parser.add_mutually_exclusive_group(required=True)
    intent.add_argument("--check", action="store_true", help="inspect current picture blockers without writing")
    intent.add_argument("--bind", action="store_true", help="bind the currently selected independently reviewed files")
    intent.add_argument("--reuse", metavar="BINDINGS_SHA256", help="recheck one saved named binding, never infer latest")
    parser.add_argument("project", type=Path)
    parser.add_argument("package")
    parser.add_argument("--receipt-sha256", required=True)
    parser.add_argument("--settings", type=Path, required=True)
    parser.add_argument("--settings-sha256", required=True)
    parser.add_argument("--reference", nargs=2, metavar=("PROJECT_RELATIVE_JSON", "SHA256"))
    parser.add_argument("--opening", nargs=2, metavar=("PROJECT_RELATIVE_JSON", "SHA256"))
    parser.add_argument("--evidence", nargs=3, metavar=("SHOT_ID", "PROJECT_RELATIVE_JSON", "SHA256"),
                        action="append", default=[])
    options = parser.parse_args(argv)
    options.project = Path(os.path.abspath(options.project))
    try:
        ready._sha(options.receipt_sha256)
        if options.reuse and (options.reference or options.opening or options.evidence):
            raise Invalid("Reuse the saved exact selection, or choose review files for a new binding")
        result = report(root, options)
        code = 3 if result["status"] == "picture_inputs_incomplete" else 0
    except CandidateNotReviewed as error:
        result = dict(schema=SCHEMA, version=1, **FLAGS, status="picture_inputs_incomplete",
                      code="candidate_review_required", next_action=str(error))
        code = 3
    except ready.REVIEW_ERRORS as error:
        result = dict(schema=SCHEMA, version=1, **FLAGS, status="invalid",
                      code="exact_picture_input_required", next_action=ready._detail(error, options.project, root))
        code = 2
    print(json.dumps(result, ensure_ascii=True))
    return code


if __name__ == "__main__":
    sys.exit(cli(Path(__file__).resolve().parents[1], sys.argv[1:]))
