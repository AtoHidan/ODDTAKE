"""Bind one text-only scene intention before writing or reuse exact staged dialogue.

No model calls, history reads or media providers. An authored free-text premise is
a constraint, not a machine-verified extraction of a location. For blank prompts
the seeded prompt ingredients are concrete and all come from the same scene.
"""
from hashlib import sha256
import json

ORDER = ("dialogue", "action", "cinematic", "montage", "custom")
GOALS = {
    "dialogue": "Make the exchange change what the characters can do; show listener reactions.",
    "action": "Link visible movement to the consequence, rather than adding unrelated action.",
    "cinematic": "Use motivated perspective and the space to reveal information.",
    "montage": "Focus on connected visual beats; do not skip spoken lines or reorder events.",
    "custom": "Honor the author's specific staging; fill only gaps.",
}
# Each location and empty set is paired with believable props/actions; no cast
# names, assigned screen sides or required relationships.
_STARTERS = (
    ("A ferry repair dock at dawn", "An empty dock, steel gangway, orange mooring posts, blue morning haze.",
     (("A dock delivery moved to the wrong slip.", "Compare the dock-number tag with the paper delivery manifest."),
      ("A spare latch will close on the wrong side.", "Turn the loose latch over beside the gangway and check its bolt holes."))),
    ("An observatory control room at dusk", "An empty circular control room, a dark window, an instrument desk, red work lights.",
     (("One of two identical cases holds the only calibrated lens.", "Find the calibration sticker under one case's handle and set it on the desk."),
      ("Two room logs disagree about a shutter test.", "Place both log sheets under the red lamp and point out the repeated timestamp."))),
    ("A hilltop trail shelter before rain", "An empty timber shelter, damp timber bench, a trail board, mist between fir trees.",
     (("The marked detour ends before the hikers' pickup point.", "Fold the route map to place the detour and pickup marker beside each other."),
      ("A closure notice conflicts with the route on the map.", "Take the old notice out of the trail board's sleeve and check the date underneath."))),
    ("An old theater's fly gallery after rehearsal", "An empty steel catwalk, tagged ropes, dim work lamps, a closed stage curtain.",
     (("A rope label makes two cues look interchangeable.", "Lay the rehearsal cue sheet beside the two rope tags before touching a cue."),
      ("A sound warning belongs to a different cue.", "Compare the warning printed on the back of a tag with the rehearsal notebook."))),
    ("A ceramics kiln room before loading", "An empty tile room, low kiln, workbench, chipped shelves, diffuse skylight.",
     (("Two crates carry the same delivery slip.", "Lift the removable clay tag from one crate to reveal the original stamp."),
      ("A spare tray is the wrong size for the kiln.", "Match the tray's wooden template to the shelf marks while the kiln is cold."))),
    ("A museum storage aisle before opening", "Empty rows of storage shelves, a padded cart, labeled drawers, cool fluorescent light.",
     (("Two objects have each other's inventory cards.", "Line up the base marks with the cards on the padded cart."),
      ("A crate might be tagged for the wrong room.", "Slide the route sheet into the transfer sleeve to reveal the mismatched room code."))),
    ("A bicycle workshop at closing time", "An empty shop bench, tools on pegboard, a wheel stand, warm light from a high window.",
     (("A replacement wheel came with the wrong hub width.", "Hold the existing axle against the spare hub at the workbench."),
      ("An invoice lists the wrong part as fitted.", "Match the discarded part's mark against the receipt beside the wheel stand."))),
    ("An empty station lost-property office near closing", "Glass service hatch, empty coat hooks, numbered cubbies, warm tube lighting.",
     (("A claim ticket matches two cubbies.", "Turn the paper ticket over and match its stamped date to the drawer labels."),
      ("A bag was sorted by arrival instead of departure.", "Move the date card next to the correct ledger column at the hatch."))),
)
_KEYS = frozenset(("schema", "version", "mode", "premise", "direction", "scene_types",
                   "location", "situation", "action", "background", "inherited", "warning"))


def types(values):
    if values is None:
        return []
    if (type(values) is not list or any(type(v) is not str or v not in ORDER for v in values)
            or len(values) != len(set(values))):
        raise ValueError("Choose known scene types once each, or leave all off for Auto.")
    return [v for v in ORDER if v in values]


def _text(value, limit, multiline=False):
    if (type(value) is not str or len(value) > limit
            or any(not c.isprintable() and not (multiline and c in "\t\r\n") for c in value)):
        raise ValueError("The scene brief contains unsupported text.")
    value.encode("utf-8", errors="strict")
    return value


def fingerprint(doc):
    return sha256(json.dumps(doc, ensure_ascii=False, sort_keys=True, separators=(",", ":"),
                             allow_nan=False).encode("utf-8")).hexdigest()


def verify(doc):
    if (type(doc) is not dict or set(doc) != _KEYS or doc["schema"] != "oddtake-scene-brief"
            or type(doc["version"]) is not int or doc["version"] != 1
            or doc["mode"] not in ("authored", "automatic", "staged")):
        raise ValueError("The saved scene brief has an unsupported format.")
    if doc["scene_types"] != types(doc["scene_types"]):
        raise ValueError("The saved scene types were not canonical.")
    _text(doc["premise"], 2000, True)
    _text(doc["direction"], 1600, True)
    for k in ("location", "situation", "action", "background", "warning"):
        _text(doc[k], 240)
    h = doc["inherited"]
    if h and (type(h) is not str or len(h) != 64 or any(c not in "0123456789abcdef" for c in h)):
        raise ValueError("The scene brief contains an invalid source hash.")
    if (type(h) is not str or (doc["mode"] != "staged" and (h or doc["warning"]))
            or (doc["mode"] == "authored" and (not doc["premise"].strip()
                or any(doc[k] for k in ("location", "situation", "action", "background"))))
            or (doc["mode"] == "automatic" and (doc["premise"] or not all(
                doc[k] for k in ("location", "situation", "action", "background"))))):
        raise ValueError("The scene brief doesn't match its origin.")
    return doc


def bind(premise, direction="", scene_types=None, *, seed=0, automatic=False,
         staged=False, inherited=None):
    if type(seed) is not int or seed < 0:
        raise ValueError("Invalid scene choice seed.")
    mode = "staged" if staged else "automatic" if automatic else "authored"
    out = dict(schema="oddtake-scene-brief", version=1, mode=mode,
               premise=premise, direction=direction, scene_types=types(scene_types),
               location="", situation="", action="", background="", inherited="", warning="")
    if mode == "automatic":
        location, background, choices = _STARTERS[seed % len(_STARTERS)]
        situation, action = choices[(seed // len(_STARTERS)) % len(choices)]
        out.update(location=location, background=background, situation=situation, action=action)
    if mode == "staged" and inherited is not None:
        inherited = verify(inherited)
        out["inherited"] = fingerprint(inherited)
        if scene_types is None:
            out["scene_types"] = list(inherited["scene_types"])
        if not premise and not direction:
            for k in ("premise", "direction", "location", "situation", "action", "background"):
                out[k] = inherited[k]
        elif any(inherited[k] for k in ("premise", "location", "direction")) and (
                (premise, direction) != (inherited["premise"], inherited["direction"])):
            # An updated text instruction is not proof of a semantic mismatch,
            # but it invalidates automatically reusing the original setting.
            out["warning"] = "Scene direction changed. Keep the saved dialogue; review it against the new direction."
    return verify(out)


def writer_context(doc):
    doc = verify(doc)
    goals = " ".join(GOALS[v] for v in doc["scene_types"])
    rules = (
        "Keep the place, immediate situation, props and action consistent from the opening through the payoff. "
        "Make the words respond to what the characters are actually doing. Don't speak staging instructions. "
        "Don't introduce a stock location or seating arrangement unrelated to the story."
    )
    if doc["mode"] == "automatic":
        anchor = (f"Location: {doc['location']}\nSituation: {doc['situation']}\n"
                  f"Visible starting action: {doc['action']}")
    else:
        anchor = ("The authored scene text is authoritative. Infer only details it leaves unspecified; "
                  "do not replace its location, action, people or stated decisions.")
    return "\n".join(filter(None, (anchor, goals, rules)))


def visual_context(doc):
    """Do not resolve semantic conflicts by editing dialogue or guessing explicit locations."""
    doc = verify(doc)
    return {k: doc[k] for k in ("mode", "premise", "direction", "location",
                               "situation", "action", "background", "warning") if doc[k]}
