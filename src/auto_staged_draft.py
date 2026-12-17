"""Read the exact staged named draft chosen for a new Auto Produce review.

Use the existing native recording inspection only: no recordings are created
here, no writer is called, and old visual notes are not used as shot directions.
"""
import json
from io import BytesIO
from pathlib import Path
import wave
import re

from delivery import validate_spoken_words
from prepared_generation import pinned_bytes
from project_dialogue_cast import _ordinary, _pairs, _uuid
from named_voice_turns import native

SHA = re.compile(r"[a-f0-9]{64}")
LIMIT = 256 * 1024
FIELDS = {"draft_id", "script_sha256", "metadata_sha256"}


def pins(value):
    if (not isinstance(value, dict) or set(value) != FIELDS
            or any(not isinstance(value[k], str) or not SHA.fullmatch(value[k])
                   for k in FIELDS - {"draft_id"})):
        raise ValueError("Choose the exact staged script in this project before previewing it.")
    _uuid(value["draft_id"])
    return dict(value)


def local_project(project):
    project = Path(project)
    if not project.is_absolute() or ".." in project.parts or str(project).startswith(("\\\\", "//")):
        raise ValueError("Choose an ordinary local named project for the staged script.")
    _uuid(project.name)
    for folder in (*reversed(project.parents), project):
        _ordinary(folder, directory=True)
    return project


def snapshot(project, source):
    """Fixed project-relative files, both digest-pinned; no external source path."""
    source = pins(source)
    project = local_project(project)
    folder = project / "production-drafts" / source["draft_id"]
    metadata, text = folder / "draft.json", folder / "dialogue.txt"
    try:
        for directory in (folder.parent, folder):
            _ordinary(directory, directory=True)
        _ordinary(metadata)
        _ordinary(text)
        raw = pinned_bytes(metadata, source["metadata_sha256"], LIMIT)
        script = pinned_bytes(text, source["script_sha256"], LIMIT)
    except (OSError, ValueError) as error:
        raise ValueError("The staged script or its receipt changed. Stage it again and prepare fresh previews.") from error
    return json.loads(raw.decode("utf-8-sig"), object_pairs_hook=_pairs), script


def load(root, project, project_id, requested_cast, selection):
    source = pins(selection)
    meta, text = snapshot(project, source)
    if (not isinstance(meta, dict) or meta.get("schema") != "oddtake-production-draft"
            or type(meta.get("version")) is not int or meta["version"] != 1
            or type(meta.get("source_version")) is not int or meta["source_version"] != 2
            or meta.get("status") != "draft-staged" or meta.get("approved") is not False
            or meta.get("ready") is not False
            or _uuid(meta.get("project_id")) != _uuid(project_id)
            or _uuid(meta.get("draft_id")) != _uuid(source["draft_id"])):
        raise ValueError("Choose a staged draft belonging to this named project, not the gallery.")
    if meta.get("initial_script_sha256") != source["script_sha256"]:
        raise ValueError("The text changed after staging. Stage this script again to use your edits.")
    title = meta.get("title")
    if (not isinstance(title, str) or not title.strip() or len(title.encode("utf-16-le")) > 200
            or any(ord(c) < 32 or ord(c) == 127 for c in title)):
        raise ValueError("The staged script title is unreadable.")
    cast = meta.get("cast")
    if not isinstance(cast, list) or len(cast) != 2:
        raise ValueError("Quick scene previews need two named actors. For other cast sizes, use guided Production.")
    if not isinstance(requested_cast, list) or len(requested_cast) != 2:
        raise ValueError("Choose the two actors in the staged script's Cast order.")
    ids = [_uuid(actor.get("id")) for actor in cast if isinstance(actor, dict)]
    if len(set(ids)) != 2 or ids != [_uuid(uid) for uid in requested_cast]:
        raise ValueError("The chosen Cast does not match the two staged actors in order.")
    expected = {uid: actor.get("name") for uid, actor in zip(ids, cast)}
    result = native(root, 3, "check-turn-recordings", project, source["draft_id"])
    if (result.get("schema") != "oddtake-production-turn-recordings"
            or result.get("status") != "missing-bound-turn-recordings"
            or result.get("version") != 1 or result.get("source_version") != 2
            or result.get("approved") is not False or result.get("ready") is not False
            or _uuid(result.get("project_id")) != _uuid(project_id)
            or _uuid(result.get("draft_id")) != _uuid(source["draft_id"])
            or result.get("script_sha256") != source["script_sha256"] or result.get("cast") != cast
            or result.get("title") != title):
        raise ValueError("The native check does not match the selected draft and Cast. Stage it again.")
    turns = result.get("needed_turns")
    if not isinstance(turns, list) or not 1 <= len(turns) <= 24 or result.get("turn_count") != len(turns):
        raise ValueError("Quick scene previews need 2 to 24 staged dialogue lines.")
    words, speakers = [], []
    for number, row in enumerate(turns, 1):
        uid = _uuid(row.get("speaker")) if isinstance(row, dict) else None
        if uid not in expected or type(row.get("turn_index")) is not int or row["turn_index"] != number:
            raise ValueError(f"Staged line {number} does not match its saved speaker and position.")
        name, spoken = row.get("speaker_name"), row.get("transcript")
        if not isinstance(name, str) or name != expected[uid]:
            raise ValueError(f"Staged line {number} is not spoken by its exact selected Cast member.")
        try:
            validate_spoken_words(spoken)
        except ValueError as error:
            raise ValueError(f"Line {number}: use the words to speak, without bracketed acting notes.") from error
        words.append(spoken)
        speakers.append({"id": uid, "name": name})
    bindings = meta.get("initial_turn_bindings")
    if (not isinstance(bindings, list) or len(bindings) != len(speakers)
            or any(not isinstance(row, dict) or set(row) != {"turn_index", "speaker_id"}
                   or type(row["turn_index"]) is not int or row["turn_index"] != i
                   or _uuid(row["speaker_id"]) != speaker["id"]
                   for i,(row,speaker) in enumerate(zip(bindings,speakers),1))):
        raise ValueError("The staged actor bindings no longer match the exact spoken lines. Stage it again.")
    explicit=False
    if 'voice_cues' in meta:
        from auto_voice_cues import validate
        choices = validate(meta['voice_cues'], speakers)
        explicit = meta.get('source_kind') == 'authored-dialogue' and any('coverage' in t for t in choices)
    if {s["id"] for s in speakers} != set(ids) and not explicit:
        raise ValueError("The script must contain a spoken line for each of the two staged actors.")
    # Close the native check/snapshot race before dispatch; the actual text
    # consumed below is the validated native array, not a second file read.
    snapshot(project, source)
    script = dict(title=title, lines=words, speakers=speakers, staged_draft=source)
    if 'voice_cues' in meta:
        script['voice_cues'] = meta['voice_cues']
        if explicit:
            script['authored_coverage'] = True
    return script, text


# Match the native complete-turn input range, independent of render limits.
MAX_RECORDING_SAMPLES = 180 * 24000
MAX_WAVE = 2 * MAX_RECORDING_SAMPLES + 64 * 1024


def load_bound_audio(root, project, script, binding_sha256):
    """Use only the explicit catalog binding native Stage re-verifies against the current draft.

    Its worksheet clock is review metadata. The current staged cue clock sets
    the final start. Copy complete dry turns, not silence/trim marks or stems.
    """
    if type(binding_sha256) is not str or not SHA.fullmatch(binding_sha256):
        raise ValueError("Select the checksum of an imported, complete voice binding.")
    project = local_project(project)
    selection = script["staged_draft"]
    meta,_ = snapshot(project, selection)
    checked = native(root, 0, "check-turn-recordings", project, selection["draft_id"], binding_sha256)
    turns = checked.get("turn_recordings")
    count = len(script["lines"])
    if (checked.get("schema") != "oddtake-production-turn-recordings"
            or checked.get("status") != "turn-recordings-verified"
            or checked.get("version") != 1 or checked.get("source_version") != 2
            or checked.get("approved") is not False or checked.get("ready") is not False
            or checked.get("timing_and_pcm_verified") is not True
            or checked.get("used_script_timing_estimates") is not False
            or checked.get("sample_rate_hz") != 24000
            or checked.get("bindings_sha256") != binding_sha256
            or _uuid(checked.get("project_id")) != _uuid(project.name)
            or _uuid(checked.get("draft_id")) != _uuid(selection["draft_id"])
            or checked.get("script_sha256") != selection["script_sha256"]
            or checked.get("title") != script["title"] or checked.get("cast") != meta["cast"]
            or not isinstance(turns, list) or not 1 <= count <= 24
            or checked.get("turn_count") != count or len(turns) != count):
        raise ValueError("The recorded voices no longer match the exact staged draft and Cast.")
    parts, seen, total = [], set(), 0
    for i,(turn,speaker) in enumerate(zip(turns,script["speakers"],strict=True),1):
        try:
            if (type(turn) is not dict or type(turn.get("turn_index")) is not int
                    or turn["turn_index"] != i or _uuid(turn.get("speaker")) != speaker["id"]
                    or turn.get("speaker_name") != speaker["name"]):
                raise ValueError("Voice binding does not match this exact actor and turn.")
            asset, samples = turn["asset"], turn["source_samples"]
            digest = asset["sha256"]
            if (type(digest) is not str or not SHA.fullmatch(digest) or digest in seen
                    or asset.get("project_path") != f"assets/{digest}.wav"
                    or type(asset.get("bytes")) is not int or not 0 < asset["bytes"] <= MAX_WAVE
                    or type(samples) is not list or len(samples) != 2
                    or any(type(n) is not int for n in samples)
                    or samples[0] != 0 or not 0 < samples[1] <= MAX_RECORDING_SAMPLES):
                raise ValueError("Choose one complete, untrimmed WAV from this project's imported assets.")
            assets = project/"assets"
            _ordinary(assets,directory=True)
            take = assets/f"{digest}.wav"
            _ordinary(take)
            raw = pinned_bytes(take,digest,MAX_WAVE)
            if (len(raw) != asset["bytes"]):
                raise ValueError("The imported WAV length changed.")
            with wave.open(BytesIO(raw),"rb") as sound:
                if ((sound.getnchannels(),sound.getsampwidth(),sound.getframerate(),sound.getnframes(),sound.getcomptype())
                        != (1,2,24000,samples[1],"NONE")):
                    raise ValueError("Use exact 24 kHz mono PCM16, not compressed or resampled audio.")
                pcm = sound.readframes(samples[1])
            if len(pcm) != 2*samples[1] or not any(pcm):
                raise ValueError("The bound WAV is incomplete or entirely silent.")
            total += samples[1]
            if total > MAX_RECORDING_SAMPLES:
                raise ValueError("These recorded turns exceed the maximum scene length.")
            parts.append(pcm)
            seen.add(digest)
        except (OSError, EOFError, wave.Error, IndexError, KeyError, TypeError, ValueError) as error:
            raise ValueError(f"Line {i}: cannot reuse the exact recorded voice. {error}") from error
    if total != checked.get("recorded_sample_count"):
        raise ValueError("The complete recorded sample count changed.")
    snapshot(project, selection)
    return checked,parts


def stage_bound_audio(folder, script, verified):
    """Pack a private dry source with exact per-line sample offsets for Auto Produce."""
    receipt, parts = verified
    folder.mkdir(exist_ok=False)
    cues, start = [], 0
    with wave.open(str(folder/"dialogue.wav"),"wb") as w:
        w.setparams((1,2,24000,0,"NONE","not compressed"))
        for words,speaker,pcm in zip(script["lines"],script["speakers"],parts,strict=True):
            end = start+len(pcm)//2
            cues.append(dict(speaker=speaker["name"],say=words.strip(),start=start/24000,end=end/24000))
            w.writeframes(pcm)
            start=end
    (folder/"cues.json").write_text(json.dumps(cues,ensure_ascii=False),encoding="utf8")
    (folder/"bound-recordings.json").write_text(json.dumps(receipt,ensure_ascii=False),encoding="utf8")
