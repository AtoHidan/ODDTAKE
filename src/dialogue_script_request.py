"""Versioned file bridge for built-in or explicitly selected project dialogue."""

import json
import math
import msvcrt
import os
from pathlib import Path
import sys
import tempfile
import traceback


if __package__:
    from .dialogue_brief import parse_brief
else:
    from dialogue_brief import parse_brief


VERSION = 1
PROJECT_VERSION = 2
CAST = ("Leon", "Mara")
# Supports 2,000 + 1,600 Unicode characters even when JSON escapes
# supplementary characters as pairs of \u sequences.
_REQUEST_MAX_BYTES = 48 * 1024
_EXIT = {"draft": 0, "rejected": 3, "error": 2}


def _unique_pairs(pairs):
    obj = {}
    for key, value in pairs:
        if key in obj:
            raise ValueError(f"Duplicate request field: {key}")
        obj[key] = value
    return obj


def _read_request(path, project_dir=None, *, with_scene=False):
    with path.open("rb") as source:
        encoded = source.read(_REQUEST_MAX_BYTES + 1)
    if len(encoded) > _REQUEST_MAX_BYTES:
        raise ValueError("Script request exceeds 48 KiB.")
    value = json.loads(encoded.decode("utf-8-sig"), object_pairs_hook=_unique_pairs)
    expected = VERSION if project_dir is None else PROJECT_VERSION
    required = {"version", "cast", "premise"} | ({"project_id"} if project_dir is not None else set())
    if not isinstance(value, dict) or type(value.get("version")) is not int or value["version"] != expected:
        raise ValueError(f"Unsupported script request version for this route; expected {expected}.")
    extras = {"editing_direction"} | ({"scene_intent"} if project_dir is not None else set())
    if not required <= value.keys() or set(value) - required - extras:
        raise ValueError("Script request needs version, cast, premise and (for named projects) project_id.")
    if project_dir is None:
        if not isinstance(value["cast"], list) or len(value["cast"]) != 2 or set(
            name for name in value["cast"] if isinstance(name, str)
        ) != set(CAST):
            raise ValueError("The built-in writer supports Leon and Mara only.")
        scoped = None
    else:
        if __package__:
            from .project_dialogue_cast import open_project_cast
        else:
            from project_dialogue_cast import open_project_cast
        scoped = open_project_cast(project_dir, value["project_id"], value["cast"])
    brief = parse_brief(value["premise"], value.get("editing_direction", ""), cast=CAST if scoped is None else scoped.names)
    scene = None
    if "scene_intent" in value:
        intent = value["scene_intent"]
        if (type(intent) is not dict or set(intent) != {"mode", "scene_types"}
                or intent["mode"] not in ("authored", "automatic") or type(intent["scene_types"]) is not list
                or (intent["mode"] == "automatic" and brief.main != "Surprise me.")):
            raise ValueError("Invalid native scene intent.")
        if __package__:
            from .scene_brief import bind
        else:
            from scene_brief import bind
        import secrets
        auto = intent["mode"] == "automatic"
        scene = bind("" if auto else brief.main, brief.direction, intent["scene_types"],
                     seed=secrets.randbelow(2_000_000_000) if auto else 0, automatic=auto)
    return (brief.request_text, scoped, scene) if with_scene else (brief.request_text, scoped)


def _result(status, *, issues=(), title="", turns=(), shots=(), words=0, estimated_seconds=0.0,
            requested_seconds=None, estimated_timing=None, run_id=None, version=VERSION, scoped=None):
    result = {
        "version": version, "status": status, "approved": False,
        "title": title, "turns": list(turns), "issues": list(issues),
        "estimated_seconds": estimated_seconds, "words": words, "shots": list(shots),
    }
    if scoped is not None:
        result.update(scoped.metadata())
    if requested_seconds is not None:
        result["requested_seconds"] = requested_seconds
    if estimated_timing is not None:
        result["estimated_timing"] = estimated_timing
    if run_id is not None:
        result["run_id"] = run_id
    return result


def _normalize(result, run_id, scoped=None):
    if not isinstance(result, dict) or result.get("status") not in {"draft", "rejected"}:
        raise ValueError("The writer returned an unsupported result.")
    title = result.get("title", "")
    turns = result.get("turns", [])
    issues = result.get("issues", [])
    shots = result.get("shots", [])
    words = result.get("words", 0)
    seconds = result.get("estimated_seconds", 0)
    requested = result.get("requested_seconds")
    reading = result.get("estimated_timing") if result["status"] == "draft" else None
    if reading is not None and not isinstance(reading, dict):
        raise ValueError("The writer returned a malformed draft timing estimate.")
    if requested is not None and (type(requested) is not int or requested < 0):
        raise ValueError("The writer returned a malformed requested duration.")
    if not isinstance(title, str) or not isinstance(turns, list) or not isinstance(issues, list) \
            or not all(isinstance(issue, str) for issue in issues) \
            or not isinstance(shots, list) or not all(isinstance(shot, dict) for shot in shots) \
            or type(words) is not int or words < 0 or type(seconds) not in {int, float} \
            or not math.isfinite(seconds) or seconds < 0:
        raise ValueError("The writer returned malformed draft metadata.")
    cast = CAST if scoped is None else scoped.names
    ids = {} if scoped is None else {name: uid for uid, name in scoped.actors}
    safe_turns = []
    for turn in turns:
        if not isinstance(turn, dict) or turn.get("speaker") not in cast \
                or not isinstance(turn.get("say"), str) or not turn["say"].strip():
            raise ValueError("The writer returned an unsupported speaker or empty line.")
        safe = {"speaker": turn["speaker"], "say": turn["say"]}
        if scoped is not None:
            safe["speaker_id"] = ids[turn["speaker"]]
        safe_turns.append(safe)
    if scoped is not None:
        safe_shots = []
        for shot in shots:
            safe = {key: value for key, value in shot.items() if key != "subject_ids"}
            if "subjects" in shot:
                labels = shot["subjects"]
                if (not isinstance(labels, list) or not 1 <= len(labels) <= len(cast)
                        or any(not isinstance(name, str) or name not in ids for name in labels)
                        or len(set(labels)) != len(labels)):
                    raise ValueError("The writer returned an unsupported shot subject.")
                safe["subject_ids"] = [ids[name] for name in labels]
            safe_shots.append(safe)
        shots = safe_shots
    status = result["status"]
    if status == "draft" and (not title.strip() or issues or {t["speaker"] for t in safe_turns} != set(cast)):
        raise ValueError("The writer returned a draft that is not reviewable.")
    if status == "rejected" and not issues:
        issues = ["The existing writer rejected this draft."]
    normalized = _result(status, title=title, turns=safe_turns, issues=issues, shots=shots,
                         words=words, estimated_seconds=seconds, requested_seconds=requested,
                         estimated_timing=reading, run_id=run_id,
                         version=VERSION if scoped is None else PROJECT_VERSION, scoped=scoped)
    # Turn a malformed provider value into a structured error, not a missing result file.
    json.dumps(normalized, ensure_ascii=False, allow_nan=False).encode("utf-8")
    return normalized


def _write_once(path, result):
    # Do not expose a half-written JSON or replace a competing result after preflight.
    # The stage and result are adjacent, so the existing Windows project volume supports this.
    path = path.absolute()
    staged = None
    try:
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", newline="\n",
                                         dir=path.parent, prefix=".oddtake-script-", suffix=".tmp",
                                         delete=False) as handle:
            staged = Path(handle.name)
            json.dump(result, handle, ensure_ascii=False, allow_nan=False, indent=2)
            handle.write("\n")
        os.link(staged, path)
    finally:
        if staged is not None:
            try:
                staged.unlink(missing_ok=True)
            except OSError:
                pass  # a verified result is still authoritative; never delete the result


def main(argv):
    if len(argv) != 2 and (len(argv) != 4 or argv[2] != "--project"):
        print("Usage: studio.py --dialogue-script REQUEST.json NEW-RESULT.json [--project PROJECT_DIR]",
              file=sys.stderr)
        return _EXIT["error"]
    request_path, result_path = map(Path, argv[:2])
    project = Path(argv[3]) if len(argv) == 4 else None
    version = VERSION if project is None else PROJECT_VERSION
    if os.path.lexists(result_path) or not result_path.parent.is_dir():
        print("Script result needs a new filename in an existing folder; no file was replaced.",
              file=sys.stderr)
        return _EXIT["error"]
    run = None
    scoped = None
    try:
        premise, scoped, scene = _read_request(request_path, project, with_scene=True)
    except (OSError, UnicodeError, ValueError, RecursionError) as exc:
        # Windows filesystem errors include absolute private locations. The local
        # UI needs the action to take, not the path the checker attempted.
        issue = "Could not open the selected project / Cast metadata or request file." if isinstance(exc, OSError) else str(exc)
        result = _result("error", version=version, issues=[f"Could not read the v{version} script request: {issue}"])
    else:
        try:
            with Path("temp/studio.lock").open("a+b") as lock:
                try:
                    msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
                except OSError:
                    result = _result("error", version=version, scoped=scoped,
                                     issues=["Another ODDTAKE job is running. Try again when it's done."])
                else:
                    run = Path(tempfile.mkdtemp(prefix="dialogue-script-", dir="runs"))
                    # Keep construction and invocation behind validation and the shared job lock.
                    # This is the same engine as the existing --relationship route, not a render.
                    if __package__:
                        from .relationship import write
                    else:
                        from relationship import write
                    if scoped is None:
                        result = _normalize(write(premise, run), run.name)
                    else:
                        if __package__:
                            from .project_dialogue_cast import ScopeChanged
                        else:
                            from project_dialogue_cast import ScopeChanged
                        try:
                            scoped.reconfirm()
                            options = {"cast": scoped.names, "project_id": scoped.project_id}
                            if scene is not None:
                                options["bound_scene"] = scene
                            candidate = write(premise, run, **options)
                            # Never expose a draft against an actor archived or
                            # renamed during a long write.
                            scoped.reconfirm()
                            result = _normalize(candidate, run.name, scoped)
                            if scene is not None:
                                result["scene_brief"] = scene
                        except ScopeChanged as exc:
                            result = _result("error", version=version, scoped=scoped,
                                             issues=[str(exc)], run_id=run.name)
        except Exception as exc:
            if run is not None:
                try:
                    (run / "bridge-error.log").write_text(traceback.format_exc(), encoding="utf-8")
                except OSError:
                    pass
            problem = ("The local script writer is missing a required runtime or file."
                       if isinstance(exc, (FileNotFoundError, ModuleNotFoundError))
                       else "The local script writer could not finish this request.")
            result = _result("error", version=version, scoped=scoped, issues=[problem],
                             run_id=run.name if run else None)
    try:
        _write_once(result_path, result)
    except (OSError, ValueError, UnicodeError) as exc:
        print(f"Could not publish script result: {exc}", file=sys.stderr)
        return _EXIT["error"]
    return _EXIT[result["status"]]
