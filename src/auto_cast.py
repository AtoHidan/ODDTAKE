"""Bind automatic production to two exact named-project cast entries."""
import hashlib
import io
from pathlib import Path
import stat

from PIL import Image, ImageOps

from project_dialogue_cast import _load, _ordinary, _uuid, open_project_cast
import style_atlas


ROOT = Path(__file__).resolve().parents[1]
ATLAS_MANIFEST = ROOT / "gui/assets/style-previews/atlas-manifest.json"
VOICE_CONFIG = ROOT / "assets/acting/config.json"
ATLAS_VOICES = {"Leon": "ryan", "Mara": "serena"}
DEFAULT_VOICES = ("ryan", "serena")
MAX_SHEET_BYTES = 32 * 1024**2


def _read_sheet(folder, leaf):
    if leaf not in ("sheet.png", "sheet.jpg"):
        raise ValueError("Each selected actor needs their own Cast reference sheet.")
    _ordinary(folder, directory=True)
    path = folder / leaf
    before = _ordinary(path)
    if not 0 < before.st_size <= MAX_SHEET_BYTES:
        raise ValueError("The chosen Cast reference sheet is empty or oversized.")
    with path.open("rb") as stream:
        data = stream.read(MAX_SHEET_BYTES + 1)
    after = _ordinary(path)
    if (len(data) != before.st_size or (before.st_size, before.st_mtime_ns, before.st_ino)
            != (after.st_size, after.st_mtime_ns, after.st_ino)):
        raise ValueError("The chosen Cast reference sheet changed while loading.")
    with Image.open(io.BytesIO(data)) as image:
        expected = "PNG" if leaf.endswith(".png") else "JPEG"
        if (image.format != expected or getattr(image, "n_frames", 1) != 1
                or not all(64 <= side <= 8192 for side in image.size)):
            raise ValueError("The chosen Cast reference needs one valid PNG or JPEG frame.")
        image.load()
    return path, hashlib.sha256(data).hexdigest()


def _voice_catalog():
    # Qwen's config is an engine document and has no ODDTAKE version field.
    from named_voice_turns import pairs
    import json

    before = VOICE_CONFIG.lstat()
    if not stat.S_ISREG(before.st_mode) or getattr(before, "st_file_attributes", 0) & 0x400:
        raise ValueError("The installed Qwen preset catalog must be a local file.")
    with VOICE_CONFIG.open("rb") as stream:
        raw = stream.read(256 * 1024 + 1)
    after = VOICE_CONFIG.lstat()
    if (len(raw) != before.st_size or len(raw) > 256 * 1024
            or (after.st_ino, after.st_mtime_ns, after.st_size) != (before.st_ino, before.st_mtime_ns, before.st_size)):
        raise ValueError("The local Qwen voice preset catalog is oversized or changed.")
    catalog = json.loads(raw, object_pairs_hook=pairs).get("talker_config", {}).get("spk_id")
    if not isinstance(catalog, dict) or not catalog:
        raise ValueError("The local Qwen voice preset catalog is missing.")
    return catalog


def resolve_cast(project_dir, project_id, cast_ids, style, voices=None):
    """Return two ordered actors, their exact reference sheets, and Qwen presets."""
    if not isinstance(cast_ids, (list, tuple)) or len(cast_ids) != 2:
        raise ValueError("Choose exactly two active actors from this project's Cast.")
    if voices is not None and (not isinstance(voices, (list, tuple)) or len(voices) != 2
                               or any(not isinstance(voice, str) or not voice for voice in voices)):
        raise ValueError("Supply two local voice presets in the selected Cast order.")
    scoped = open_project_cast(Path(project_dir), project_id, list(cast_ids))
    library = scoped.root / "cast-library"
    records = {_uuid(row["id"]): row for row in _load(library / "cast.json")["characters"]}
    selected_style = style_atlas.binding({"scene": style} if isinstance(style, str) else style)
    atlas_identities = {}
    if voices is None:
        manifest = _load(ATLAS_MANIFEST)
        if manifest.get("schema") != "oddtake-style-preview-assets":
            raise ValueError("The installed Style Atlas identity manifest is invalid.")
        atlas_identities = {digest: name for name, digest in manifest["identity_reference_sha256"].items()
                            if name in ATLAS_VOICES}
    catalog = _voice_catalog()
    actors = []
    identities = []
    for actor_id, name in scoped.actors:
        record = records[_uuid(actor_id)]
        if record["name"] != name:
            raise ValueError("The selected Cast changed while resolving its assets.")
        reference, digest = _read_sheet(library / actor_id, record.get("sheet"))
        if record.get("reference_sha256", digest) != digest:
            raise ValueError(f"{name}'s reference no longer matches the saved Cast identity.")
        identities.append(ATLAS_VOICES.get(atlas_identities.get(digest)))
        actors.append(dict(id=actor_id, name=name, reference=reference, reference_sha256=digest,
                           style=selected_style["style"], style_recipe=selected_style["recipe"]))
    if actors[0]["reference_sha256"] == actors[1]["reference_sha256"]:
        raise ValueError("Each selected actor needs a different Cast reference.")
    available_defaults = iter(preset for preset in DEFAULT_VOICES if preset not in identities)
    voice_tokens = set()
    for index, actor in enumerate(actors):
        preset = voices[index] if voices is not None else identities[index] or next(available_defaults)
        token = catalog.get(preset)
        if type(token) is not int or token < 0:
            raise ValueError(f"{actor['name']}'s selected local voice preset is unavailable.")
        if token in voice_tokens:
            raise ValueError("Choose distinct local voice presets for the two actors.")
        voice_tokens.add(token)
        actor["voice"] = {"backend": "qwen", "voice": preset}
        actor["voice_selection"] = ("explicit" if voices is not None
                                    else "established_default" if identities[index]
                                    else "cast_order_default")
    scoped.reconfirm()
    return actors


def prepare_portrait(source_path, destination):
    """Isolate the left portrait on standard Cast sheets and preserve its proportions."""
    source_path, destination = Path(source_path), Path(destination)
    with Image.open(source_path) as source:
        image = ImageOps.exif_transpose(source).convert("RGB")
    width, height = image.size
    if 1.45 <= width / height <= 1.55:
        # The standard landscape turnaround sheet places its head-and-shoulders
        # panel in the left third and the three full-body views to its right.
        image = image.crop((0, 0, width // 3, round(height * 0.73)))
    portrait = ImageOps.contain(image, (512, 288), Image.Resampling.LANCZOS)
    canvas = Image.new("RGB", (512, 288), image.getpixel((0, 0)))
    canvas.paste(portrait, ((512 - portrait.width) // 2, (288 - portrait.height) // 2))
    with destination.open("xb") as file:
        canvas.save(file, format="PNG")
    return destination
