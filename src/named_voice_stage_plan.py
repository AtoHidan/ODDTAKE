"""Compile existing named writer anchors into an explicit local voice plan."""
import json
import math
from pathlib import Path
import re

from prepared_generation import Invalid, pinned_bytes

GUID = re.compile(r"[A-Fa-f0-9]{8}(?:-[A-Fa-f0-9]{4}){3}-[A-Fa-f0-9]{12}")


def from_staged(project, stage, scope, *, local, pairs, plain, sha):
    # The editable TXT may be changed after staging. Original writer shot
    # directions only apply to the exact original wording; use the explicit
    # assignment route for edited dialogue together with newly reviewed notes.
    if not GUID.fullmatch(stage["draft_id"]):
        raise Invalid("Select an exact staged Production draft ID.")
    if not scope.stage_script_sha256 or scope.stage_script_sha256 != stage["script_sha256"]:
        raise Invalid("Pin the exact staged script before using its shot directions.")
    path = local(project / "production-drafts" / stage["draft_id"], folder=True)
    metadata_path = local(path / "draft.json")
    if metadata_path.stat().st_size > 256 * 1024:
        raise Invalid("The staged writer metadata is oversized.")
    raw = metadata_path.read_bytes()
    meta = json.loads(raw, object_pairs_hook=pairs)
    if (meta["schema"], meta["version"], meta["source_version"], meta["project_id"], meta["draft_id"],
            meta["initial_script_sha256"], meta["cast"], meta["approved"], meta["ready"]) != (
            "oddtake-production-draft", 1, 2, stage["project_id"], stage["draft_id"],
            stage["script_sha256"], stage["cast"], False, False):
        raise Invalid("Original writer directions no longer match the selected draft; review updated directions first.")
    notes_hash = meta["initial_visual_notes_sha256"]
    if not isinstance(notes_hash, str) or not re.fullmatch(r"[a-f0-9]{64}", notes_hash):
        raise Invalid("The staged visual notes are not sealed.")
    notes = json.loads(pinned_bytes(local(path / "visual-notes.json"), notes_hash, 256 * 1024),
                       object_pairs_hook=pairs)
    if notes["schema"] != "oddtake-draft-visual-notes" or notes["version"] != 1:
        raise Invalid("The staged visual notes are not valid.")
    cast = stage["cast"]
    speakers = [actor["id"] for actor in cast]
    turns = stage["needed_turns"]
    plain(scope.setting, 2000)
    choices = {}
    for pair in scope.voice or ():
        key, sep, preset = pair.partition("=")
        if not sep or key not in speakers or key in choices:
            raise Invalid("Select one installed voice per exact Cast UUID; no name or duplicate binding.")
        choices[key] = {"provider": "qwen-customvoice", "preset": preset}

    origin = meta.get("source_kind")
    if origin == "authored-dialogue":
        if notes.get("source_kind") != origin or notes["anchors"] != []:
            raise Invalid("Authored dialogue requires its sealed, empty visual notes.")
        # Directions describe a candidate only. Do not invent a reveal, add
        # shots or change any spoken words. The native source remains truth.
        rows = [dict(turn_index=row["turn_index"], camera="On the speaking actor: " + row["speaker_name"],
                     action="Hold on the speaker for the complete spoken line.") for row in turns]
        result = dict(schema="oddtake-named-voice-plan", version=1, **{
            k: stage[k] for k in ("project_id", "draft_id", "script_sha256")}, voices=choices,
            scene={"setting": scope.setting}, turns=rows, silent_beats=[])
        data = json.dumps(result, ensure_ascii=False, allow_nan=False, sort_keys=True,
                          separators=(",", ":")).encode("utf-8")
        return result, sha(data), {"staged_metadata_sha256": sha(raw), "visual_notes_sha256": notes_hash,
                                   "visual_holds_are_authored_plans": False,
                                   "writer_speech_estimates_used": False,
                                   "evidence_still_or_moving_source_verified": False}
    if origin is not None or "source_kind" in notes or len(notes["anchors"]) != 4:
        raise Invalid("The staged writer's four shot anchors are not available.")
    opening, evidence, returned, reaction = notes["anchors"]
    frame = {1: "single", 2: "two_shot"}.get(len(cast), "group_shot")
    reveal = evidence["before_turn"]
    if (type(reveal) is not int or not 3 <= reveal <= len(turns) or
            opening["framing"] != frame or opening["before_turn"] != 1 or opening["subject_ids"] != speakers or
            evidence["framing"] != "evidence_insert" or returned["at_turn"] != reveal or
            returned["framing"] != "return_to_" + frame or returned["subject_ids"] != speakers or
            reaction["after_turn"] != len(turns) or
            reaction["framing"] != ("solo_reaction" if len(cast) == 1 else "listener_reaction") or
            len(reaction["subject_ids"]) != 1 or reaction["subject_ids"][0] not in speakers or
            (len(cast) > 1 and reaction["subject_ids"][0] == turns[-1]["speaker"])):
        raise Invalid("The exact opening, insert, return, and listener reaction no longer match the selected draft.")

    def action(anchor):
        # The writer anchor can be multiline; retain its words in the native
        # single-line visual field, never in the provider's spoken text.
        value = " ".join(anchor["action"].split())
        plain(value, 2000)
        return value

    def hold(anchor, boundary, camera):
        secs = anchor["hold_seconds"]
        if type(secs) not in (int, float) or not math.isfinite(secs) or not 0 < secs <= 60:
            raise Invalid("The writer's planned visual hold has no valid duration.")
        return dict(after_turn=boundary, frames=max(1, math.floor(secs * 24 + .5)), camera=camera,
                    action=action(anchor))

    name = next(a["name"] for a in cast if a["id"] == reaction["subject_ids"][0])
    rows = []
    for row in turns:
        who = row["speaker_name"]
        directions = {"camera": "On the speaking actor: " + who,
                      "action": "Hold on the speaker for the complete spoken line."}
        if row["turn_index"] == reveal:
            directions["camera"] += "; cut back from the evidence."
            if returned.get("action"):
                directions["action"] = action(returned)
        rows.append(dict(turn_index=row["turn_index"], **directions))
    result = dict(schema="oddtake-named-voice-plan", version=1, **{
        k: stage[k] for k in ("project_id", "draft_id", "script_sha256")}, voices=choices,
        scene={"setting": scope.setting}, turns=rows,
        silent_beats=[hold(opening, 0, "Opening: " + ", ".join(member["name"] for member in cast)),
                      hold(evidence, reveal - 1, "Evidence insert: show the authored action, without dialogue"),
                      hold(reaction, len(turns), "Stay on the final reaction: " + name)])
    data = json.dumps(result, ensure_ascii=False, allow_nan=False, sort_keys=True,
                      separators=(",", ":")).encode("utf-8")
    return result, sha(data), {"staged_metadata_sha256": sha(raw), "visual_notes_sha256": notes_hash,
                               "visual_holds_are_authored_plans": True,
                               "writer_speech_estimates_used": False,
                               "evidence_still_or_moving_source_verified": False}
