"""Ask the current local writer for one replacement dialogue line.

The request names the whole scene so the writer has context. Only the chosen
line is returned; the caller keeps every other line, the speaker and the shot
notes unchanged.
"""

import json
import os
from pathlib import Path
import sys
import tempfile
import traceback


VERSION = 1
_MAX_BYTES = 48 * 1024
_MAX_LINES = 24
_MAX_SAY = 500


def _clean(value):
    return isinstance(value, str) and value.strip() != ""


def _read_request(path):
    with path.open("rb") as source:
        encoded = source.read(_MAX_BYTES + 1)
    if len(encoded) > _MAX_BYTES:
        raise ValueError("Rewrite request exceeds 48 KiB.")
    value = json.loads(encoded.decode("utf-8-sig"))
    if not isinstance(value, dict) or type(value.get("version")) is not int \
            or value["version"] != VERSION:
        raise ValueError("Unsupported rewrite request version; expected 1.")
    if set(value) != {"version", "line", "speaker", "say", "lines"}:
        raise ValueError("Rewrite request needs version, line, speaker, say and lines.")
    line = value["line"]
    lines = value["lines"]
    if type(line) is not int or not 1 <= line <= _MAX_LINES:
        raise ValueError("Choose one numbered dialogue line.")
    if not isinstance(lines, list) or not 1 <= len(lines) <= _MAX_LINES \
            or line > len(lines):
        raise ValueError("The rewrite needs the whole dialogue, up to 24 lines.")
    for row in lines:
        if not isinstance(row, dict) or set(row) != {"speaker", "say"} \
                or not _clean(row["speaker"]) or not _clean(row["say"]) \
                or len(row["speaker"]) > 80 or len(row["say"]) > _MAX_SAY:
            raise ValueError("The dialogue has an unsupported or empty line.")
    if not _clean(value["speaker"]) or not _clean(value["say"]):
        raise ValueError("The chosen line is empty.")
    return line, value["speaker"], value["say"], [(row["speaker"], row["say"]) for row in lines]


def _result(status, *, suggestion="", issue=None, line=None, run_id=None):
    result = {"version": VERSION, "status": status}
    if line is not None:
        result["line"] = line
    if suggestion:
        result["suggestion"] = suggestion
    if issue:
        result["issue"] = issue
    if run_id is not None:
        result["run_id"] = run_id
    return result


def _write_once(path, result):
    path = path.absolute()
    staged = None
    try:
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", newline="\n",
                                         dir=path.parent, prefix=".oddtake-rewrite-",
                                         suffix=".tmp", delete=False) as handle:
            staged = Path(handle.name)
            json.dump(result, handle, ensure_ascii=False, allow_nan=False, indent=2)
            handle.write("\n")
        os.link(staged, path)
    finally:
        if staged is not None:
            try:
                staged.unlink(missing_ok=True)
            except OSError:
                pass


def main(argv):
    if len(argv) != 2:
        print("Usage: studio.py --rewrite-line REQUEST.json NEW-RESULT.json",
              file=sys.stderr)
        return 2
    request_path, result_path = map(Path, argv)
    if os.path.lexists(result_path) or not result_path.parent.is_dir():
        print("Rewrite result needs a new filename in an existing folder; no file was replaced.",
              file=sys.stderr)
        return 2
    run = None
    try:
        line, speaker, say, lines = _read_request(request_path)
    except (OSError, UnicodeError, ValueError, RecursionError) as exc:
        issue = "Could not open the rewrite request file." if isinstance(exc, OSError) else str(exc)
        result = _result("error", issue=issue)
    else:
        try:
            with Path("temp/studio.lock").open("a+b") as lock:
                import msvcrt
                try:
                    msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
                except OSError:
                    result = _result("error", line=line,
                                     issue="Another ODDTAKE job is running. Try again when it's done.")
                else:
                    run = Path(tempfile.mkdtemp(prefix="dialogue-rewrite-", dir="runs"))
                    from relationship import rewrite_line
                    suggestion = rewrite_line(lines, line, speaker, say, run)
                    result = _result("ok", line=line, suggestion=suggestion, run_id=run.name)
        except Exception as exc:
            if run is not None:
                try:
                    (run / "bridge-error.log").write_text(traceback.format_exc(), encoding="utf-8")
                except OSError:
                    pass
            problem = "The local writer could not rewrite this line. Your script is unchanged."
            if isinstance(exc, (FileNotFoundError, ModuleNotFoundError)):
                problem = "The local writer is missing a required runtime or file. Your script is unchanged."
            result = _result("error", line=line, issue=problem,
                             run_id=run.name if run else None)
    try:
        _write_once(result_path, result)
    except (OSError, ValueError, UnicodeError) as exc:
        print(f"Could not publish rewrite result: {exc}", file=sys.stderr)
        return 2
    return 0 if result["status"] == "ok" else 2
