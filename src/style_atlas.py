"""Versioned art recipes shared with native render-settings; no media or engine settings."""
from functools import lru_cache
import hashlib
import json
from pathlib import Path
import re

VERSION = 1
SCHEMA = "oddtake-style-atlas-recipe"
KEY = re.compile(r"[a-z0-9][a-z0-9-]{0,63}\Z")
CUSTOM = re.compile(r"custom-[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}\Z")
ZERO = "custom-00000000-0000-0000-0000-000000000000"
COLUMNS = ("id", "name", "group", "art_direction", "subject", "environment", "light_color", "motion", "atlas_number")


@lru_cache(maxsize=1)
def _catalog():
    result = {}
    raw = Path(__file__).with_suffix(".def").read_text(encoding="utf-8")
    for line in raw.splitlines():
        if line.startswith("//") or not line:
            continue
        if not (line.startswith("ODDTAKE_STYLE(") and line.endswith(")")):
            raise ValueError("Invalid local Style Atlas catalogue entry")
        values = json.loads("[" + line[len("ODDTAKE_STYLE("):-1] + "]")
        if (len(values) != len(COLUMNS) or any(type(value) is not str or not value for value in values[:-1])
                or type(values[-1]) is not int or not 0 <= values[-1] <= 24
                or not KEY.fullmatch(values[0]) or values[0] in result):
            raise ValueError("Invalid or duplicated Style Atlas catalogue entry")
        result[values[0]] = dict(zip(COLUMNS, values))
    if ("ps2-cutscene" not in result or
            [row["atlas_number"] for row in result.values() if row["atlas_number"]] != list(range(1, 25))):
        raise ValueError("The installed Style Atlas catalogue is incomplete")
    return result


def preset_ids():
    return tuple(_catalog())


def is_custom(key):
    return isinstance(key, str) and key != ZERO and CUSTOM.fullmatch(key) is not None


def bounded_style_text(value, byte_limit):
    def permitted(n):
        return not (n < 0x20 or 0x7f <= n <= 0x9f or 0x200b <= n <= 0x200f
                    or 0x2028 <= n <= 0x202e or 0x2060 <= n <= 0x206f or n == 0xfeff)
    return (type(value) is str and value and not all(c.isspace() for c in value)
            and all(permitted(ord(c)) for c in value) and len(value.encode("utf-8")) <= byte_limit)


def binding(selection):
    """Only scene art, optionally containing one exact saved custom record."""
    if type(selection) is not dict or set(selection) not in ({"scene"}, {"scene", "custom"}):
        raise ValueError("Select exactly one Atlas scene style, without shot or output overrides")
    key = selection["scene"]
    if isinstance(key, str) and key in _catalog() and set(selection) == {"scene"}:
        row = dict(_catalog()[key])
        scope = "preset-surface-direction-only"
        snapshot = {"scene": key}
    elif is_custom(key):
        custom = selection.get("custom")
        if type(custom) is not list or len(custom) != 1 or type(custom[0]) is not dict:
            raise ValueError("An exact selected custom style snapshot is required")
        row = custom[0]
        if (set(row) != {"id", "name", "direction"} or row["id"] != key
                or not bounded_style_text(row["name"], 96) or not bounded_style_text(row["direction"], 1000)):
            raise ValueError("The custom Atlas record does not match the selected style ID or plain UTF-8 limits")
        snapshot = {"scene": key, "custom": [dict(row)]}
        row = dict(id=key, name=row["name"], group="Custom", art_direction=row["direction"],
                   subject="", environment="", light_color="", motion="", atlas_number=0)
        scope = "authored-surface-direction-only"
    else:
        raise ValueError("Choose a supported Style Atlas preset or exact custom snapshot")
    return {"style": snapshot, "recipe": {**row, "schema": SCHEMA, "version": VERSION, "scope": scope}}


def fingerprint(document):
    raw = json.dumps(document, sort_keys=True, ensure_ascii=False, allow_nan=False, indent=2).encode("utf-8")
    return hashlib.sha256(raw).hexdigest()


def verify(document, pin, expected_look):
    if (type(document) is not dict or set(document) != {"style", "recipe"} or
            fingerprint(document) != pin or binding(document["style"]) != document or
            document["style"]["scene"] != expected_look):
        raise ValueError("Style Atlas recipe does not match the frozen scene, version and exact direction")
    return document


def still_direction(value, *, immutable_subject=False):
    """Surface guidance only; precise cast/set geometry remains authored separately."""
    recipe = value["recipe"]
    if immutable_subject:
        scenes = " ".join(recipe[key] for key in ("environment", "light_color") if recipe[key])
        # Custom style direction stays as the user's art text. Treat it as
        # background-only and never use this path to edit foreground pixels.
        if not scenes:
            scenes = recipe["art_direction"]
        return f"Environment art direction only: {scenes} Do not change any approved foreground identity or mask."
    fields = ("art_direction", "subject", "environment", "light_color")
    body = " ".join(recipe[key] for key in fields if recipe[key])
    return f"Surface-only art direction: {body} Keep authored cast, face landmarks, proportions, clothing, prop and camera geometry."
