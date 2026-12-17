"""Synthesize complete named-cast turn WAVs and publish only verified timing inputs."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import wave

from delivery import CUES, INTENSITIES, parse
from production_scene_worker import scene_preparation_worker
from prepared_generation import FLOOR, HIDDEN, Invalid, ProviderError, execution_lock, pinned_bytes

SCHEMA = "oddtake-named-voice-turns"
INPUT = "oddtake-named-voice-plan"
PROVIDER = "qwen-customvoice"
HASH = re.compile(r"[0-9a-f]{64}")
PRESET = re.compile(r"[A-Za-z0-9_-]{1,48}")
FILES = ("config.json", "vocab.json", "merges.txt", "text_embed.onnx", "codec_embed.onnx", "talker_cache.onnx",
         "code_predictor.onnx", "residual_embed.onnx", "tok_decoder.onnx")
MAX_TURNS = 24
RATE = 24000
MAX_SCENE_SAMPLES = 180 * RATE
RESERVE = 128 * 1024**2
FLAGS = dict(approved=False, ready=False, render_started=False, final_published=False,
             speaker_and_words_audibly_verified=False, audible_review_required=True,
             complete_turn_wavs_present=False)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def pairs(rows):
    out = {}
    for key, value in rows:
        if key in out:
            raise Invalid("The voice plan contains a duplicate field.")
        out[key] = value
    return out


def fields(obj, required, extra=()):
    if not isinstance(obj, dict) or not set(required) <= obj.keys() <= set(required) | set(extra):
        raise Invalid("The local voice plan is missing a required field or contains an unsupported field.")


def plain(text, limit):
    if (not isinstance(text, str) or not 1 <= len(text) <= limit or text != text.strip() or
            any(ord(ch) < 32 or ord(ch) == 127 for ch in text)):
        raise Invalid("Voice direction and camera fields need plain, nonempty text.")


def local(path, *, folder=False):
    """Do not follow redirecting file or directory components."""
    path = Path(os.path.abspath(path))
    if os.name == "nt" and (len(path.drive) != 2 or path.drive[1] != ":"):
        raise Invalid("Choose a local voice bundle and project.")
    for component in (*reversed(path.parents), path):
        st = component.lstat()
        expected = stat.S_ISDIR if folder or component != path else stat.S_ISREG
        if not expected(st.st_mode) or getattr(st, "st_file_attributes", 0) & 0x400:
            raise Invalid("Voice inputs must be ordinary local files and folders.")
    return path


def native(root, expected, *args):
    try:
        helper = scene_preparation_worker(root)
    except (OSError, ValueError) as err:
        raise Invalid("The native voice handoff tool is missing or invalid.") from err
    process = subprocess.run([str(helper), *map(str, args)], cwd=root, capture_output=True,
                             encoding="utf-8", timeout=40, creationflags=HIDDEN)
    if process.returncode != expected:
        msg = process.stderr.strip().splitlines()
        raise Invalid((msg[0] if msg else "The native voice handoff did not verify.")[:350])
    return json.loads(process.stdout, object_pairs_hook=pairs)


def load_plan(root, options):
    project = local(options.project, folder=True)
    stage = native(root, 3, "check-turn-recordings", project, options.draft_id)
    if (stage.get("status"), stage.get("schema"), stage.get("source_version"),
            stage.get("approved"), stage.get("ready")) != (
                "missing-bound-turn-recordings", "oddtake-production-turn-recordings", 2, False, False):
        raise Invalid("Select an unapproved named Stage draft with one to five characters.")
    origin = {}
    if options.from_staged:
        from named_voice_stage_plan import from_staged
        assignment, assignment_sha, origin = from_staged(
            project, stage, options, local=local, pairs=pairs, plain=plain, sha=sha)
    else:
        if not options.assignment_sha256 or not HASH.fullmatch(options.assignment_sha256):
            raise Invalid("Provide the exact voice plan checksum.")
        raw = pinned_bytes(local(options.assignment), options.assignment_sha256, 256 * 1024)
        assignment = json.loads(raw.decode("utf-8-sig"), object_pairs_hook=pairs)
        assignment_sha = options.assignment_sha256
    fields(assignment, ("schema", "version", "project_id", "draft_id", "script_sha256",
                        "voices", "scene", "turns"), ("silent_beats",))
    if assignment["schema"] != INPUT or type(assignment["version"]) is not int or assignment["version"] != 1:
        raise Invalid("Unsupported named voice plan version.")
    for key in ("project_id", "draft_id", "script_sha256"):
        if assignment[key] != stage[key]:
            raise Invalid("The staged script or project changed. Reopen it before generating voices.")

    cast = assignment["voices"]
    actors = {item["id"] for item in stage["cast"]}
    if not isinstance(cast, dict) or cast.keys() != actors or not 1 <= len(actors) <= 5:
        raise Invalid("Explicitly assign a local named voice preset to every selected Cast member.")
    for value in cast.values():
        fields(value, ("provider", "preset"))
        if value["provider"] != PROVIDER or not isinstance(value["preset"], str) or not PRESET.fullmatch(value["preset"]):
            raise Invalid("Select an installed Qwen CustomVoice preset. No default or remote provider is used.")
    if len({v["preset"] for v in cast.values()}) != len(actors):
        raise Invalid("Choose a distinct named voice preset for each selected actor.")

    scene = assignment["scene"]
    fields(scene, ("setting",), ("visual_reveal",))
    plain(scene["setting"], 2000)
    if "visual_reveal" in scene:
        reveal = scene["visual_reveal"]
        fields(reveal, ("prop", "legible_lines"))
        plain(reveal["prop"], 500)
        if not isinstance(reveal["legible_lines"], list) or not 1 <= len(reveal["legible_lines"]) <= 12:
            raise Invalid("Provide the exact text that the moving evidence must show.")
        for text in reveal["legible_lines"]:
            plain(text, 500)
    beats = assignment.get("silent_beats", [])
    if not isinstance(beats, list) or len(beats) > len(stage["needed_turns"]) + 1:
        raise Invalid("Select no more than one explicit silent beat per turn boundary.")
    seen = set()
    for beat in beats:
        fields(beat, ("after_turn", "frames", "camera", "action"))
        if (type(beat["after_turn"]) is not int or not 0 <= beat["after_turn"] <= len(stage["needed_turns"]) or
                beat["after_turn"] in seen or type(beat["frames"]) is not int or not 1 <= beat["frames"] <= 4320):
            raise Invalid("Silent beats require unique whole-frame turn boundaries.")
        seen.add(beat["after_turn"])
        plain(beat["camera"], 500)
        plain(beat["action"], 2000)

    raw_turns = assignment["turns"]
    if not isinstance(raw_turns, list) or not 1 <= len(raw_turns) == len(stage["needed_turns"]) <= MAX_TURNS:
        raise Invalid("Provide a complete ordered direction for each turn, at most 24 per voice pass.")
    turns = []
    for authored, source in zip(raw_turns, stage["needed_turns"]):
        fields(authored, ("turn_index", "camera", "action"), ("delivery", "context", "intensity"))
        if type(authored["turn_index"]) is not int or authored["turn_index"] != source["turn_index"]:
            raise Invalid("Voice direction no longer matches the staged turn order.")
        plain(authored["camera"], 500)
        plain(authored["action"], 2000)
        if authored.get("delivery", "neutral") not in CUES or authored.get("intensity", "natural") not in INTENSITIES:
            raise Invalid("Select an explicit supported acting cue and intensity.")
        if "context" in authored:
            plain(authored["context"], 500)
        direction = {k: authored[k] for k in ("delivery", "context", "intensity") if k in authored}
        spoken = parse(dict(say=source["transcript"], speaker=source["speaker"], **direction))
        if spoken["say"] != source["transcript"].strip():
            raise Invalid("Move acting cue text out of spoken words and into the delivery direction.")
        turns.append((source, authored, spoken))

    models = local(options.models or root / "assets/acting", folder=True)
    for name in FILES:
        if not local(models / name).stat().st_size:
            raise Invalid("The selected local Qwen CustomVoice bundle is incomplete.")
    config = models / "config.json"
    if config.stat().st_size > 256 * 1024:
        raise Invalid("The local voice preset catalog is too large.")
    raw_config = config.read_bytes()
    presets = json.loads(raw_config, object_pairs_hook=pairs).get("talker_config", {}).get("spk_id", {})
    ids = [presets.get(value["preset"]) for value in cast.values()]
    if any(type(ident) is not int or ident < 0 for ident in ids) or len(set(ids)) != len(actors):
        raise Invalid("An assigned voice is missing or aliases another selected actor's local preset.")
    return project, stage, assignment, turns, models, sha(raw_config), assignment_sha, origin


def render_full_turn(provider, path, voice, spoken):
    import numpy as np

    data, rate = provider.create(spoken["say"], voice, spoken["delivery"], context=spoken.get("context"),
                                 performance="situational", intensity=spoken.get("intensity", "natural"))
    data = np.asarray(data, dtype=np.float64)
    if (rate != RATE or data.ndim != 1 or not 0 < data.size <= 12 * RATE or
            not np.isfinite(data).all() or np.max(np.abs(data)) >= 1.0 or
            np.count_nonzero(np.abs(data) >= 262 / 32767) < 16):
        raise ProviderError("Local voice output is clipped, missing, inaudible, or not complete 24 kHz mono.")
    # Quantize once, never change the sample count, crop a tail, time-stretch,
    # pad a take, or conceal a full-scale clipped sample.
    pcm = np.rint(data * 32767).astype("<i2")
    with wave.open(str(path), "wb") as file:
        file.setparams((1, 2, RATE, 0, "NONE", ""))
        file.writeframes(pcm.tobytes())
    return int(data.size), sha(path.read_bytes())


def execute(root, options):
    project, stage, assignment, turns, models, config_hash, assignment_sha, origin = load_plan(root, options)
    report = dict(schema=SCHEMA, version=1, **FLAGS, project_id=stage["project_id"], draft_id=stage["draft_id"],
                  script_sha256=stage["script_sha256"], assignment_sha256=assignment_sha,
                  voice_catalog_sha256=config_hash, voices=assignment["voices"], turn_count=len(turns),
                  status="ready_to_synthesize")
    if origin:
        report["staged_direction"] = origin
        report["voice_plan"] = assignment
    if not options.generate:
        return report
    scratch_root = local(root / "temp", folder=True)
    if any(shutil.disk_usage(path).free < FLOOR + RESERVE for path in (project, scratch_root)):
        raise Invalid("Not enough local storage to keep 50 GiB free after this voice pass.")
    with execution_lock(root):
        from qwen_voice import Voice

        provider = Voice(models)
        if sha((models / "config.json").read_bytes()) != config_hash:
            raise Invalid("The local voice preset catalog changed before generation.")
        pins = {k: report[k] for k in ("project_id", "draft_id", "script_sha256")}
        binding = dict(schema="oddtake-dialogue-turn-recordings", version=2, **pins, scene=assignment["scene"],
                       silent_beats=assignment.get("silent_beats", []), turns=[],
                       voice_generation={k: report[k] for k in ("assignment_sha256", "voice_catalog_sha256", "voices")})
        total = sum(beat["frames"] * 1000 for beat in binding["silent_beats"])
        with tempfile.TemporaryDirectory(prefix="oddtake-named-voice-", dir=scratch_root) as directory:
            scratch = Path(directory)
            for i, (source, authored, spoken) in enumerate(turns, 1):
                voice = assignment["voices"][source["speaker"]]["preset"]
                count, digest = render_full_turn(provider, scratch / f"turn-{i}.wav", voice, spoken)
                total += ((count + 999) // 1000) * 1000
                if total > MAX_SCENE_SAMPLES:
                    raise ProviderError("Full takes exceed a three-minute scene. Split between turns; no lines were trimmed.")
                binding["turns"].append(dict(turn_index=i, speaker=source["speaker"], transcript=source["transcript"],
                                             camera=authored["camera"], action=authored["action"],
                                             recording_sha256=digest))
            data = json.dumps(binding, ensure_ascii=False, allow_nan=False).encode("utf-8")
            path = scratch / "turn-bindings.json"
            path.write_bytes(data)
            sealed = native(root, 0, "publish-fresh-turn-recordings", project, options.draft_id, path, sha(data))
    if (sealed.get("status"), sealed.get("script_sha256"), sealed.get("sample_count"), sealed.get("approved"),
            sealed.get("ready"), sealed.get("speaker_and_words_audibly_verified")) != (
                "turn-recordings-published", stage["script_sha256"], total, False, False, False):
        raise Invalid("The native voice handoff did not return the expected full-turn receipt.")
    directory = Path("turn-recordings") / sealed["input_id"]
    receipt = local(project / directory / "recordings.json")
    if receipt.stat().st_size > 256 * 1024:
        raise Invalid("The sealed voice receipt is oversized.")
    payload = receipt.read_bytes()
    if json.loads(payload, object_pairs_hook=pairs) != sealed:
        raise Invalid("The saved voice receipt changed after the native seal.")
    report.update(status="voice_turns_awaiting_review", recordings=sealed,
                  recordings_receipt_sha256=sha(payload), complete_turn_wavs_present=True)
    return report


def cli(root, argv):
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--check", action="store_true", help="validate scope and installed presets without loading inference")
    mode.add_argument("--generate", action="store_true", help="run one local CPU provider and save complete turns")
    parser.add_argument("project", type=Path)
    parser.add_argument("draft_id")
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--assignment", type=Path, help="existing authored voice plan")
    source.add_argument("--from-staged", action="store_true", help="use the original pinned authored or writer draft")
    parser.add_argument("--stage-script-sha256", help="exact original staged script checksum")
    parser.add_argument("--setting", help="explicit scene setting for the staged draft")
    parser.add_argument("--voice", action="append", metavar="CAST_UUID=PRESET", help="one explicit choice per actor")
    parser.add_argument("--assignment-sha256")
    parser.add_argument("--models", type=Path, help="ordinary local directory of the existing Qwen CustomVoice bundle")
    args = parser.parse_args(argv)
    if (args.from_staged and (not args.stage_script_sha256 or not args.setting or args.assignment_sha256) or
            args.assignment and (not args.assignment_sha256 or args.stage_script_sha256 or args.setting or args.voice)):
        parser.error("Use a pinned assignment, or the pinned staged script with a setting and explicit voice choices.")
    try:
        # No model downloads, cloud fallback or network endpoint.
        os.environ.update(HF_HUB_OFFLINE="1", TRANSFORMERS_OFFLINE="1")
        result = execute(root, args)
        code = 0
    except (Invalid, OSError, UnicodeError, ValueError, KeyError, TypeError) as error:
        code = 2
        result = dict(schema=SCHEMA, version=1, **FLAGS, status="invalid", message=str(error)[:350])
    except (ProviderError, RuntimeError, ImportError, subprocess.TimeoutExpired) as error:
        code = 4
        result = dict(schema=SCHEMA, version=1, **FLAGS, status="voice_failed", message=str(error)[:350])
    print(json.dumps(result, ensure_ascii=True))
    return code


if __name__ == "__main__":
    sys.exit(cli(Path(__file__).resolve().parents[1], sys.argv[1:]))
