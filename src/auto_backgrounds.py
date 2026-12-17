"""Build a text-only empty environment request. Never launches a provider."""
from hashlib import sha256
import json

from auto_direction import background_direction, verify
from style_atlas import binding


def prepare(doc, expected_sha256, script, actors, style_selection, *,
            brief="", notes=None, scene_types=None):
    """Use the verified scene description; style never supplies subject or geometry."""
    checked = verify(doc, expected_sha256, script, actors, brief=brief,
                     notes=notes, scene_types=scene_types)
    empty_set = background_direction(checked)
    if not empty_set:
        raise ValueError("This coverage suggestion does not contain a directed background.")
    style = binding(style_selection)
    recipe = style["recipe"]
    palette = " ".join(recipe[key] for key in ("environment", "light_color") if recipe[key])
    if not palette:
        raise ValueError("Choose a built-in reviewed look for the empty background.")
    positive = (
        f"Empty set with no people. {empty_set} "
        f"Apply only this visual treatment: {palette} "
        "Keep the named set layout and landmarks. Do not invent a different location."
    )
    receipt = dict(schema="oddtake-auto-background", version=1, status="planned_only",
                   shot_plan_sha256=expected_sha256, scene_background=empty_set,
                   style=style["style"], width=1024, height=576,
                   provider="dreamshaper-8-local-text-only", positive=positive,
                   negative="people, faces, silhouettes, foreground actors, captions, logos",
                   provider_launched=False, picture_generated=False,
                   identity_conditioning_supported=False)
    serialized = json.dumps(receipt, sort_keys=True, ensure_ascii=False, separators=(",", ":"))
    return dict(receipt, request_sha256=sha256(serialized.encode("utf-8")).hexdigest())


