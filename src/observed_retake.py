"""Read-only validation of reported artifacts against the current exact draft.

This identifies evidence ranges, not independently renderable slices. It does
not accept clean takes, authorize a splice, or submit a render.
"""
import argparse
import json
from pathlib import Path
import sys

from draft_preview_inputs import project_file
from prepared_generation import Invalid
from production_readiness import REVIEW_ERRORS, _detail, _doc, _fields, _schema, _sha
from review_signoff_draft import open_review_draft
from reviewed_final_inputs import span

SCHEMA = "oddtake-observed-artifact-reports"
RESULT = "oddtake-observed-retake-ranges"
REGIONS = frozenset(("eyes", "mouth", "visible_hands"))
PINS = ("job_sha256", "settings_sha256", "bindings_sha256", "preview_receipt_sha256", "preview_sha256")


def retake_ranges(draft, review):
    _fields(review, ("schema", "version", *PINS, "reports"))
    _schema(review, SCHEMA)
    if any(_sha(review[key]) != draft[key] for key in PINS):
        raise Invalid("Artifact reports do not identify the current playback and recipe")
    reports = review["reports"]
    if not isinstance(reports, list) or not reports or len(reports) > 256:
        raise Invalid("Supply between one and 256 observed artifact reports")
    shots = {shot["id"]: shot for shot in draft["shots"]}
    rows = []
    seen = set()
    for entry in reports:
        _fields(entry, ("shot_id", "candidate_receipt_sha256", "source_sha256", "source_frames", "region"))
        if not isinstance(entry["shot_id"], str) or not isinstance(entry["region"], str):
            raise Invalid("An artifact report needs a shot ID and inspected region")
        shot = shots.get(entry["shot_id"])
        if shot is None or shot["kind"] != "dialogue" or entry["region"] not in REGIONS:
            raise Invalid("Select an exact dialogue take and eyes, mouth or visible hands")
        for key in ("source_sha256", "candidate_receipt_sha256"):
            if _sha(entry[key]) != shot[key]:
                raise Invalid("Artifact report identifies a stale candidate")
        start, stop = shot["source_frames"]
        begin, end = span(entry["source_frames"], stop, start)
        key = (entry["shot_id"], begin, end, entry["region"])
        if key in seen:
            raise Invalid("Duplicate artifact report for the same range and region")
        seen.add(key)
        offset = shot["editorial_frames"][0] - start
        rows.append({**entry, "editorial_frames": [begin + offset, end + offset],
                     "candidate_trim_source_frames": [start, stop],
                     "retake_scope": "review_exact_dialogue_shot_not_automatic_splice"})
    rows.sort(key=lambda row: (row["editorial_frames"], row["shot_id"], row["region"]))
    return {"schema": RESULT, "version": 1, **{key: draft[key] for key in PINS},
            "status": "needs_retake_review", "ranges": rows,
            "approval_granted": False, "render_started": False}


def cli(root, argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("package")
    for flag in ("job", "bindings", "preview-receipt", "observations"):
        parser.add_argument("--" + flag, type=Path, required=True)
        parser.add_argument("--" + flag + "-sha256", required=True)
    parser.add_argument("--receipt-sha256", required=True)
    options = parser.parse_args(argv)
    try:
        for key in ("job_sha256", "bindings_sha256", "preview_receipt_sha256",
                    "observations_sha256", "receipt_sha256"):
            _sha(getattr(options, key))
        draft = open_review_draft(root, options)
        review = _doc(project_file(options.project, options.observations), options.observations_sha256, 256 * 1024)
        output, code = retake_ranges(draft, review), 0
        output["observations_sha256"] = options.observations_sha256
    except REVIEW_ERRORS as error:
        output = {"schema": RESULT, "version": 1, "status": "invalid",
                  "approval_granted": False, "render_started": False,
                  "message": _detail(error, options.project, root)}
        code = 2
    print(json.dumps(output, ensure_ascii=True))
    return code


if __name__ == "__main__":
    sys.exit(cli(Path(__file__).resolve().parents[1], sys.argv[1:]))
