"""Compile sealed dialogue timing into explicit rig channel spans. No renderer."""
import hashlib
import json

from draft_preview_inputs import FPS, RATE, PER_FRAME, exact_timeline
from prepared_generation import Invalid
from rig_eligibility import _digest, _label


def compile_schedule(native, manifest):
    """Use only the verified native handoff and a locally bound rig manifest.

    Channel labels come from the manifest, not from dialogue or cast names.
    This is planning data, not proof that the rig or any channel works.
    """
    if (native.get("schema") != "oddtake-prepared-film-handoff"
            or native.get("package_verified") is not True
            or native.get("mode") != "dry-run" or not _digest(native.get("provenance_sha256"))):
        raise Invalid("Schedule requires a verified prepared handoff")
    timeline, audio = native["timeline"], native["review_audio"]
    exact_timeline(timeline, audio)
    if not _digest(audio.get("sha256")):
        raise Invalid("Missing sealed audio identity")
    if (type(manifest.get("version")) is not int or manifest["version"] != 1
            or manifest.get("presentation_sha256") != native["provenance_sha256"]
            or not isinstance(manifest.get("rigs"), dict)
            or not isinstance(manifest.get("shots"), dict)):
        raise Invalid("Rig manifest is not bound to this prepared scene")
    manifest_digest = hashlib.sha256(json.dumps(manifest, sort_keys=True, separators=(",", ":"),
                                                  ensure_ascii=False).encode("utf-8")).hexdigest()
    rigs, shot_bindings = manifest["rigs"], manifest["shots"]
    slots, cues = timeline["slots"], timeline["cues"]
    if set(shot_bindings) != {slot["id"] for slot in slots if slot["kind"] != "insert"}:
        raise Invalid("Bind each acting shot explicitly; proof inserts stay separate")
    assigned, result = [], []
    for slot in slots:
        id_, kind = slot["id"], slot["kind"]
        lo, hi = slot["frame_range"]
        indices = slot["cue_indices"]
        for index in indices:
            if type(index) is not int or not 0 <= index < len(cues):
                raise Invalid("Unknown dialogue cue")
        assigned.extend(indices)
        if kind == "insert":
            if indices:
                raise Invalid("Cannot retime dialogue into an insert")
            result.append(dict(id=id_, frames=[lo, hi], source="reviewed-insert-required", spans=[]))
            continue
        performers = shot_bindings[id_]
        if (not isinstance(performers, list) or not performers
                or not all(_label(actor) for actor in performers)
                or len(set(performers)) != len(performers)):
            raise Invalid("Each acting shot needs unique visible rig bindings")
        for actor in performers:
            entry = rigs.get(actor)
            if (not isinstance(entry, dict) or not _digest(entry.get("rig_sha256"))
                    or not _label(entry.get("idle"))):
                raise Invalid(f"Missing rig or idle channel for {actor}")
        spans, cursor = [], lo

        def add_span(start, end, cue=None):
            if start == end:
                return
            active = cue["speaker_id"] if cue else None
            role = "listen" if active else "idle"
            channels = []
            for actor in performers:
                actor_role = "speak" if actor == active else role
                channel = rigs[actor].get(actor_role)
                if not _label(channel):
                    raise Invalid(f"Rig lacks {actor_role} channel for {actor}")
                channels.append(dict(cast_id=actor, rig_sha256=rigs[actor]["rig_sha256"],
                                     role=actor_role, channel=channel))
            spans.append(dict(frames=[start, end], performers=channels,
                              cue={k: cue[k] for k in ("id", "speaker_id", "say", "samples")}
                              if cue else None))

        for index in indices:
            cue = cues[index]
            a, b = cue["samples"]
            start, end = a // PER_FRAME, (b + PER_FRAME - 1) // PER_FRAME
            if (cue["cover_frames"] != [start, end] or not cursor <= start < end <= hi
                    or cue["speaker_id"] not in performers):
                raise Invalid("A recorded line does not fit its visible rig and authored frames")
            add_span(cursor, start)
            add_span(start, end, cue)
            cursor = end
        add_span(cursor, hi)
        result.append(dict(id=id_, frames=[lo, hi], source="bound-rig-schedule", spans=spans))
    if assigned != list(range(len(cues))):
        raise Invalid("Every recorded cue must appear exactly once in order")
    return dict(schema="oddtake-rig-acting-schedule", version=1, fps=FPS, sample_rate=RATE,
                frames=timeline["frame_count"], audio_sha256=audio["sha256"],
                presentation_sha256=native["provenance_sha256"],
                rig_manifest_sha256=manifest_digest, shots=result,
                render_started=False, visually_approved=False)
