"""Check or publish one explicitly reviewed project job through native assembly v3."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from prepared_generation import HIDDEN, Invalid, qualify
from production_evidence import decoder
from production_readiness import PINS, REVIEW_ERRORS, _detail, _doc, _sha, load_bindings
from reviewed_final_inputs import MAX_DOC, MAX_VIDEO, assemble_inputs, input_path, read_job


class Hold(Invalid):
    def __init__(self, message, checks=()):
        super().__init__(message)
        self.checks = checks


def json_file(path, data):
    with path.open("x", encoding="utf-8") as file:
        json.dump(data, file, ensure_ascii=False)


def native_call(root, ffmpeg, work, manifest, mode):
    exe = root / "temp/native-dialogue-assembly/Release/dialogue-assembly.exe"
    if not exe.is_file():
        raise Invalid("The current native assembly v3 checker is not built; no legacy fallback is used")
    args = [str(exe), str(manifest), str(mode)]
    env = {**os.environ, "ODDTAKE_FFMPEG": str(ffmpeg), "TEMP": str(work), "TMP": str(work)}
    result = subprocess.run(args, cwd=root, env=env, encoding="utf-8", errors="replace", capture_output=True,
                            timeout=600, creationflags=HIDDEN)
    if result.returncode == 3:
        detail = json.loads(result.stdout)
        raise Hold("Native v3 acting review held the selected take; no output published.",
                   detail.get("acting_readiness", []))
    if result.returncode != 0:
        raise Invalid(result.stderr.strip() or "Native v3 assembly rejected the reviewed input")
    return json.loads(result.stdout), result.stderr


def verify_report(result, manifest, output, status):
    if (result["status"] != status or result["visual_and_listening_review_required"] is not True
            or result.get("delivery") != manifest.get("delivery")
            or (result["frames"], result["width"], result["height"], result["fps"])
            != (output["locked_frames"], manifest["width"], manifest["height"], output["fps"])):
        raise Invalid("Native assembly did not verify the exact locked edit and output")
    checks = result["acting_readiness"]
    if len(checks) != len(manifest["acting_readiness"]["checks"]) or any(
        item["status"] != "no_planned_acting_fault_observed" for item in checks
    ):
        raise Invalid("Native assembly did not clear the requested v3 acting checks")
    if len(result["slots"]) != len(manifest["slots"]):
        raise Invalid("Native assembly returned a different shot list")
    begin = 0
    shots = []
    for expected, checked in zip(manifest["slots"], result["slots"]):
        if (checked["id"], checked["kind"], checked["start_frame"], checked["frames"],
                checked["source_start_frame"], checked["actor"], checked["aligned_source_cues"]) != (
                    expected["id"], expected["kind"], begin, expected["frames"], expected["source_start_frame"],
                    expected.get("actor"), [row["cue"] for row in expected.get("source_cues", [])]
                ):
            raise Invalid("Native assembly did not retain the approved shot trim, speaker and measured cues")
        begin += expected["frames"]
        shots.append({key: value for key, value in checked.items() if key != "source"})
    if "opening_motion" in manifest and result.get("opening", {}).get("motion_preflight") != "passed":
        raise Invalid("Native assembly did not clear the reviewed whole-frame opening")
    return {"frames": output["locked_frames"], "shots": shots, "acting_readiness": checks}


def execute(root, options, identity):
    job_dir, job, settings = read_job(options)
    final = job_dir / "Final video.mp4"
    if options.publish and os.path.lexists(final):
        raise Invalid("A final video already exists in this job; nothing will overwrite it")
    with tempfile.TemporaryDirectory(prefix=".oddtake-final-", dir=job_dir if options.publish else None) as temp:
        private = Path(temp)
        options.settings = private / "settings.json"
        options.settings.write_bytes(settings)
        manifest, cues, native, staged_pins = assemble_inputs(root, options, job_dir, job, private)
        final_output = {**job["output"], "width": manifest["width"], "height": manifest["height"]}
        identity.update({key: native[key] for key in PINS}, job_id=job["job_id"], output=final_output)
        if "delivery" in manifest:
            identity.update(delivery=manifest["delivery"], working_output=job["output"])
        entry = private / "reviewed-native-v3.json"
        json_file(private / "cues.json", cues)
        json_file(entry, manifest)
        ffmpeg = decoder(root)
        result, diagnostics = native_call(root, ffmpeg, private, entry, "--check-export")
        checked = verify_report(result, manifest, job["output"], "validated")
        repeats = [shot["id"] for shot in checked["shots"]
                   if shot.get("export_quality", {}).get("periodic_hold_interval_frames")]
        if repeats or "Cadence review:" in diagnostics:
            raise Hold("Native review detected recurring held frames in the approved source(s): " + ", ".join(repeats))
        if not options.publish:
            return {**checked, "status": "checked", "final_published": False, "awaiting_explicit_publish": True}

        staged = private / "verified-output.mp4"
        encoded, diagnostics = native_call(root, ffmpeg, private, entry, staged)
        verify_report(encoded, manifest, job["output"], "assembled")
        if "Cadence review:" in diagnostics:
            raise Hold("Native review flagged the privately encoded edit cadence; no output published")
        if not staged.is_file() or staged.stat().st_size == 0:
            raise Invalid("Native assembly reported success without a verified final file")
        with staged.open("rb") as file:
            sha = hashlib.file_digest(file, "sha256").hexdigest()
        # Private snapshots prevent check/decode races. Before linking the
        # final file, ensure the project and approvals still point at the
        # same sources rather than publishing an obsolete selected edit.
        if (qualify(root, options) != native or read_job(options)[1] != job
                or not load_bindings(options, native)):
            raise Invalid("The package, settings, job or reviewed-input ledger changed before publication")
        _doc(input_path(options.project, options.reviews), options.reviews_sha256, MAX_DOC)
        for source, expected in staged_pins:
            source = input_path(options.project, source)
            if not 0 < source.stat().st_size <= MAX_VIDEO:
                raise Invalid("A reviewed moving take changed before publication")
            with source.open("rb") as file:
                if hashlib.file_digest(file, "sha256").hexdigest() != expected:
                    raise Invalid("A reviewed moving take changed before publication")
        # The native encoder already decoded and verified staged H.264/AAC.
        # Publish one same-volume path atomically, never replacing an older cut.
        os.link(staged, final)
    return {**checked, "status": "published", "final_published": True,
            "project_path": final.relative_to(options.project).as_posix(), "sha256": sha,
            "visual_and_listening_review_required": True}


def cli(root, argv):
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--check", action="store_true")
    action.add_argument("--publish", action="store_true")
    parser.add_argument("project", type=Path)
    parser.add_argument("package")
    for flag in ("job", "bindings", "reviews"):
        parser.add_argument("--" + flag, type=Path, required=True)
        parser.add_argument("--" + flag + "-sha256", required=True)
    parser.add_argument("--receipt-sha256", required=True)
    opts = parser.parse_args(argv)
    identity = {"package_id": opts.package, "provenance_sha256": opts.receipt_sha256,
                "job_sha256": opts.job_sha256, "reviews_sha256": opts.reviews_sha256,
                "bindings_sha256": opts.bindings_sha256}
    try:
        for value in (opts.receipt_sha256, opts.job_sha256, opts.reviews_sha256, opts.bindings_sha256):
            _sha(value)
        result, code = execute(root, opts, identity), 0
    except Hold as hold:
        result, code = {"status": "held", "final_published": False, "message": str(hold), "acting_readiness": hold.checks}, 3
    except REVIEW_ERRORS as error:
        message = _detail(error, opts.project, root)
        if "overlap" in message.lower():
            message += " Authored interrupts and overlapping speech are not supported by this native v3 route; no wording was shortened."
        result, code = {"status": "invalid", "final_published": False, "message": message}, 2
    print(json.dumps({"schema": "oddtake-reviewed-final-result", "version": 1, **identity, **result}, ensure_ascii=True))
    return code


if __name__ == "__main__":
    sys.exit(cli(Path(__file__).resolve().parents[1], sys.argv[1:]))
