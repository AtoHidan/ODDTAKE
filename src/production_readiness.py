"""Explicit, read-only Production check. Never generate, approve, or assemble."""
import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath, PureWindowsPath
import stat
import subprocess
import sys
import tempfile

import device_preflight as video_device

from prepared_generation import (HASH, Invalid, make_plan, pinned_bytes, qualify, read_references,
                                 reference_selector, runtime_missing)
from production_evidence import DecoderMissing, check_motion

REVIEW_ERRORS = (ValueError, KeyError, TypeError, OSError, ImportError, subprocess.SubprocessError)
MAX_DOC = 64 * 1024
PINS = ("project_id", "package_id", "provenance_sha256")


def _pairs(items):
    result = {}
    for key, value in items:
        if key in result:
            raise Invalid("Duplicate approval field: " + key)
        result[key] = value
    return result


def _fields(data, required, optional=()):
    if not isinstance(data, dict) or not set(required) <= data.keys() <= set(required) | set(optional):
        raise Invalid("Unexpected fields in reviewed input document")


def _schema(value, schema):
    if (value.get("schema") != schema or type(value.get("version")) is not int or value["version"] != 1):
        raise Invalid(f"Use a version-one {schema} document")


def _sha(value):
    if not isinstance(value, str) or not HASH.fullmatch(value):
        raise Invalid("Review bindings require an exact lowercase SHA-256")
    return value


def _doc(path, sha, cap=MAX_DOC):
    payload = pinned_bytes(path, _sha(sha), cap)
    return json.loads(payload.decode("utf-8-sig"), object_pairs_hook=_pairs)


def _path(project, value):
    if not isinstance(value, str) or not 1 <= len(value) <= 400 or any(ord(c) < 32 for c in value):
        raise Invalid("Reviewed input paths must be local and relative to the project")
    relative = PurePosixPath(value)
    if (relative.as_posix() != value or relative.is_absolute() or not relative.parts
            or any(part in (".", "..") or part.endswith((" ", ".")) or PureWindowsPath(part).is_reserved()
                   or set(part) & set(':\\<>|?*"') for part in relative.parts)):
        raise Invalid("External or redirected reviewed input paths are not allowed")
    path = project
    for i, leaf in enumerate(relative.parts):
        path /= leaf
        info = path.lstat()
        regular = (stat.S_ISREG(info.st_mode) and info.st_nlink == 1) if i == len(relative.parts) - 1 else stat.S_ISDIR(info.st_mode)
        if not regular or getattr(info, "st_file_attributes", 0) & 0x400:
            raise Invalid("Reviewed inputs must be ordinary files inside the selected project")
    return path


def _target(project, row):
    _fields(row, ("path", "sha256"))
    return _path(project, row["path"]), _sha(row["sha256"])


def _scene_pins(data, native):
    if any(data.get(key) != native[key] for key in PINS):
        raise Invalid("Reviewed inputs belong to a different project or prepared receipt")


def load_bindings(options, native):
    if not options.bindings:
        return {}
    selected = options.bindings.absolute()
    if not selected.is_relative_to(options.project):
        raise Invalid("The reviewed-input ledger must be inside the selected project")
    ledger = _doc(_path(options.project, selected.relative_to(options.project).as_posix()), options.bindings_sha256)
    return validate_bindings(ledger, native)


def validate_bindings(ledger, native):
    _fields(ledger, ("schema", "version", *PINS), ("references", "opening", "evidence"))
    _schema(ledger, "oddtake-production-bindings")
    _scene_pins(ledger, native)
    evidence = ledger.get("evidence", {})
    allowed = {entry["id"] for entry in native["timeline"]["slots"] if entry["kind"] == "insert"}
    if not isinstance(evidence, dict) or not evidence.keys() <= allowed:
        raise Invalid("Evidence approval must name an exact reserved proof-insert shot")
    if "opening" in ledger and not any(entry["kind"] == "intro" for entry in native["timeline"]["slots"]):
        raise Invalid("This prepared package has no reserved silent opening to bind")
    return ledger


def _style_hash(style):
    # Same canonical style as the trusted settings plan and reference binder.
    return hashlib.sha256(json.dumps(style, ensure_ascii=False, allow_nan=False, sort_keys=True,
                                     separators=(",", ":")).encode("utf-8")).hexdigest()


def match_evidence(root, project, native, report, row, slot, ledger_item):
    approval_item = _target(project, ledger_item)
    review = _doc(*approval_item)
    fields = ("schema", "version", *PINS, "shot_id", "style", "style_snapshot_sha256", "moving_source",
              "source_frames", "review")
    _fields(review, fields)
    _schema(review, "oddtake-production-evidence-approval")
    _scene_pins(review, native)
    if (review["shot_id"] != slot["id"] or review["style"] != row["style"]
            or review["style_snapshot_sha256"] != _style_hash(report["style"])):
        raise Invalid("Evidence review does not bind this reserved shot and exact prepared look")
    attested = review["review"]
    _fields(attested, ("prop", "legible_lines", "readable_throughout", "accepted"))
    if (attested["accepted"] is not True or attested["readable_throughout"] is not True
            or attested["prop"] != slot["evidence_prop"] or attested["legible_lines"] != slot["required_legible_lines"]):
        raise Invalid("The review must explicitly pass the exact required prop and lines throughout the selected range")
    span = review["source_frames"]
    count = slot["frames"]
    if (not isinstance(span, list) or len(span) != 2 or any(type(i) is not int for i in span)
            or not 0 <= span[0] <= 240 or span[1] - span[0] != count or not 2 <= count <= 120):
        raise Invalid("The reviewed source range must cover exactly the reserved proof frames without retiming")
    source, source_sha = _target(project, review["moving_source"])
    measured = check_motion(root, source, source_sha, span, report["output"])
    return {"approval_sha256": approval_item[1], "source_frames": span, "legible_lines": attested["legible_lines"],
            "source_project_path": source.relative_to(project).as_posix(),
            "prop": attested["prop"], "technical_check": measured}


def _next(row, code, message, status="blocked", detail=None):
    row["status"] = status
    row["next"] = {"code": code, "message": message}
    if detail:
        row["next"]["detail"] = detail


def _detail(error, project, root):
    return " ".join(str(error).replace(str(project), "this project").replace(str(root), "ODDTAKE")
                    .replace(tempfile.gettempdir(), "temporary checker folder").split())[:220]


def motion_provider_status(opening_missing, dialogue_missing):
    """Report installed inputs only, even before individual shots have references."""
    unavailable = bool(opening_missing or dialogue_missing)
    return {
        "provider": "ltx-dgl",
        "status": "missing_inputs" if unavailable else "inputs_present_unqualified",
        "opening_missing": opening_missing,
        "dialogue_missing": dialogue_missing,
        "alternate_motion_provider_selected": False,
        "message": (
            "New motion cannot be generated for shots with missing LTX inputs. Keep the saved script "
            "and reviewed voices; inspect stills and audio, or bind available reviewed moving footage "
            "to the exact shots. Stills are not video candidates. No replacement model was selected."
            if unavailable else
            "Local motion inputs are present. Device support, shot bindings and motion quality still need checking."
        ),
    }


def inspect(root, options, captured=None, *, check_generation_device=True):
    native = qualify(root, options)
    return inspect_verified(root, options, native, load_bindings(options, native), captured,
                            check_generation_device=check_generation_device)


def inspect_verified(root, options, native, ledger, captured=None, *, check_generation_device=True):
    """Retain the same per-source validation for an explicitly assembled reviewed selection."""
    if ledger:
        validate_bindings(ledger, native)
    options.references = None
    references = selector = reference_error = None
    binding_errors = {}
    if "references" in ledger:
        try:
            options.references, options.reference_sha256 = _target(options.project, ledger["references"])
            # Check project-private ownership of the exact selected plate
            # before the shared reference decoder reads the image.
            reference_document = _doc(options.references, options.reference_sha256, 256 * 1024)
            plate_path = _path(options.project, reference_document["plate"]["path"])
            references = read_references(options, native)
            if references.plate_path != plate_path:
                raise Invalid("The approved plate did not remain inside the selected project")
            selector = reference_selector(options, native, references)
        except REVIEW_ERRORS as error:
            reference_error = _detail(error, options.project, root)

    def bind_one(key, look, width, height, action):
        try:
            return selector(key, look, width, height, action)
        except REVIEW_ERRORS as error:
            binding_errors[key] = _detail(error, options.project, root)
            return None

    generated, speaker_bindings = make_plan(native, bind_one if selector else None)
    opening_bindings = {}
    capability = None

    def candidate(row, code, message):
        nonlocal capability
        if not check_generation_device:
            _next(row, "cpu_source_binding_verified", "The source binding is verified. New generation was not checked.",
                  "cpu_source_bound")
            return
        if capability is None:
            capability = video_device.inspect(root)
        problem = capability.blocker()
        if problem:
            _next(row, problem["code"], problem["message"])
        else:
            _next(row, code, message, "candidate_ready")

    if len(native["timeline"]["slots"]) != len(generated["shots"]):
        raise Invalid("Production check did not reproduce the prepared shot list")

    silent_inputs = runtime_missing(root, opening=True) if check_generation_device else []
    speaker_inputs = runtime_missing(root) if check_generation_device else []
    rows = []
    for plan, slot in zip(generated["shots"], native["timeline"]["slots"]):
        kind, key = plan["kind"], plan["id"]
        row = {field: plan[field] for field in ("id", "kind", "editorial_frames", "speaker", "style")}
        row.update(reference_bound=False, visual_source_bound=False)
        rows.append(row)
        if kind == "intro":
            row["required_approval"] = "whole-frame-opening"
            take = plan.get("native_take")
            if not take or take["mode"] != "draft":
                _next(row, "opening_draft_required", "Use the local 24 fps Draft provider for the reserved opening.")
            elif reference_error:
                _next(row, "invalid_reference_binding", "Repair the selected reference plan.", detail=reference_error)
            elif references is None or key not in references.shots:
                _next(row, "opening_reference_required", "Bind this exact opening shot to the reviewed whole frame and cast.")
            else:
                try:
                    from character_reference import bind
                    anchor = references.shots[key]
                    actors = list(dict.fromkeys(cue["speaker_id"] for cue in native["timeline"]["cues"]))[:2]
                    if (len(actors) != 2 or set(anchor.visible_cast) != set(actors)
                            or anchor.crop != (0, 0, *references.size) or anchor.speaker is not None):
                        raise Invalid("The exact full-frame reference must show both intended actors before dialogue")
                    row["reference"] = bind(references, key, take["width"], take["height"], plan["action"]).receipt
                    row["reference_bound"] = True
                except REVIEW_ERRORS as error:
                    _next(row, "invalid_reference_binding", "Fix the reviewed whole-frame opening reference.",
                          detail=_detail(error, options.project, root))
                    continue
                if "opening" not in ledger:
                    _next(row, "opening_approval_required", "Review the opening beat and mark both faces and two background anchors.")
                elif not (root / "temp/native-dialogue-assembly/Release/dialogue-assembly.exe").is_file():
                    _next(row, "opening_checker_missing", "Install the local native opening checker before validating the opening.")
                else:
                    try:
                        from prepared_opening_bridge import bind_opening
                        options.opening_approval, options.opening_approval_sha256 = _target(options.project, ledger["opening"])
                        options.shot = key
                        binding = bind_opening(root, options, native, generated, references)
                        opening_bindings[key] = binding
                        row["opening"] = binding.receipt
                        row["native_take"] = plan["native_take"]
                        if silent_inputs:
                            _next(row, "opening_provider_missing", "Opening inputs are bound. Install the local opening provider to generate a candidate.")
                        else:
                            candidate(row, "generate_opening_candidate", "Opening inputs are bound. Generate one silent candidate, then review the motion.")
                    except REVIEW_ERRORS as error:
                        _next(row, "opening_approval_invalid", "Fix the opening approval or its reference, then check again.", detail=_detail(error, options.project, root))
        elif kind == "dialogue":
            row["required_approval"] = "style-matched-speaker-reference"
            row["reference_bound"] = "reference" in plan
            if row["reference_bound"]:
                row["reference"] = plan["reference"]
            blockers = plan["blockers"]
            if "locked-dialogue-refine-not-implemented" in blockers:
                _next(row, "draft_required", "Choose Draft. Guided dialogue does not support Refinement.")
            elif any(code in blockers for code in ("engine-does-not-generate-candidates", "shot-exceeds-single-native-take-limit",
                                                    "slot-too-short-to-assemble", "single-visible-speaker-required")):
                _next(row, "unsupported_speaker_shot", "This shot needs a supported frame range, one visible speaker, and the local take engine.")
            elif reference_error or key in binding_errors:
                _next(row, "invalid_reference_binding", "Fix the reviewed speaker reference, then check again.",
                      detail=reference_error or binding_errors[key])
            elif "approved-reference-does-not-show-only-the-intended-speaker" in blockers:
                _next(row, "wrong_visible_speaker", "Use a reviewed close-up of this speaker alone.")
            elif not row["reference_bound"]:
                _next(row, "speaker_reference_required", "Bind a reviewed in-scene reference of this speaker alone, in the chosen look.")
            elif blockers:
                _next(row, blockers[0], "Fix the remaining shot direction requirement before generating a candidate.")
            elif speaker_inputs:
                _next(row, "dialogue_provider_missing", "Speaker reference is bound. Install the local guided-dialogue provider to generate a candidate.")
            else:
                candidate(row, "generate_dialogue_candidate", "Speaker reference and recorded timing are bound. Generate one guided candidate, then review it.")
        elif kind == "insert":
            row["required_approval"] = "reviewed-moving-evidence"
            row["required_legible_lines"] = slot["required_legible_lines"]
            item = ledger.get("evidence", {}).get(key)
            if item is None:
                _next(row, "evidence_review_required", "Review a moving proof insert with the required readable lines, then bind it to this shot.")
            else:
                try:
                    row["evidence"] = match_evidence(root, options.project, native, generated, row, slot, item)
                    row["visual_source_bound"] = True
                    _next(row, "retain_for_assembly_review", "Reviewed evidence footage is bound. Keep it for final assembly review.", "reviewed_source_bound")
                except DecoderMissing:
                    _next(row, "video_decoder_missing", "Install the local decoder to verify the reviewed evidence range.")
                except REVIEW_ERRORS as error:
                    _next(row, "evidence_review_invalid", "Fix the reviewed moving evidence and verify it again.",
                          detail=_detail(error, options.project, root))
        else:
            _next(row, "silent_take_required", "Bind a separately reviewed moving reaction. No generic still or fallback is used.")

    structural = {
        "too_many_assembly_slots": "Reduce the number of authored shots before assembly.",
        "visual_evidence_slot_unresolved": "Reserve a specific silent shot for the worksheet's proof.",
        "visual_evidence_not_between_spoken_beats": "Place the proof insert between the prepared setup and response.",
    }
    global_blockers = [{"code": item["code"], "message": structural[item["code"]]}
                       for item in native["blockers"] if item["code"] in structural]
    if captured is not None:
        captured.update(native=native, generation=generated, dialogue=speaker_bindings,
                        opening=opening_bindings, video_device=capability)
    return {"schema": "oddtake-production-readiness", "version": 1, "mode": "read-only",
            **{key: native[key] for key in PINS}, "bindings_sha256": options.bindings_sha256,
            "output": generated["output"], "style": generated["style"], "package_verified": True,
            **({"local_video_capability": capability.report()} if capability is not None else {}),
            **({"motion_provider": motion_provider_status(silent_inputs, speaker_inputs)}
               if check_generation_device else {}),
            **({"delivery": generated["delivery"]} if "delivery" in generated else {}),
            "status": ("blocked" if global_blockers or any(row["status"] == "blocked" for row in rows)
                       else "inputs_ready" if check_generation_device else "cpu_sources_checked"),
            "global_blockers": global_blockers, "shots": rows,
            "render_started": False, "ready_to_assemble": False, "final_published": False}


def cli(root, argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("package")
    parser.add_argument("--receipt-sha256", required=True)
    parser.add_argument("--settings", type=Path, required=True)
    parser.add_argument("--bindings", type=Path)
    parser.add_argument("--bindings-sha256")
    args = parser.parse_args(argv)
    try:
        _sha(args.receipt_sha256)
        if (args.bindings is None) != (args.bindings_sha256 is None):
            raise Invalid("Choose both the reviewed-input ledger and its independent SHA-256")
        if args.bindings is not None:
            _sha(args.bindings_sha256)
        args.project = Path(os.path.abspath(args.project))
        args.settings = Path(os.path.abspath(args.settings))
        print(json.dumps(inspect(root, args), ensure_ascii=True))
        return 0
    except REVIEW_ERRORS as error:
        print(str(error), file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(cli(Path(__file__).resolve().parents[1], sys.argv[1:]))
