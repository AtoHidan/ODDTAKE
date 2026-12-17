"""Deterministic checks for text that does not belong in spoken dialogue.

These detect explicit production instructions and common text joins. They do
not determine whether a scene makes sense or earns its visual payoff.
"""

import re


_CAMERA_DIRECTION = re.compile(
    r"(?:^|[.!?]\s+)(?:(?:then|now)\s+)?(?:"
    r"(?:the\s+)?camera\s+(?:pans?\s+(?:to|across|over)|zooms?\s+in\s+on|"
    r"(?:pulls?\s+(?:back|out)|tilts?\s+(?:up|down))\s+to\s+(?:show|reveal)|reveals?|lingers?\s+on|"
    r"(?:focuses|focus|(?:is\s+)?focusing)\s+on\s+the\s+(?:current\s+)?(?:speaker|"
    r"character\s+(?:who|that)\s+is\s+(?:speaking|talking)))"
    r"|(?:a|the)\s+(?:close[ -]?up|wide shot|over-the-shoulder shot)\s+(?:shows?|reveals?|frames?)"
    r"|(?:we\s+)?cut\s+to\s+(?:(?:a|an|the)\s+)?(?:close[ -]?up|wide shot|insert shot|reaction shot)"
    r"|(?:we\s+)?fade\s+to\s+black|the\s+scene\s+opens?\s+on)\b",
    re.IGNORECASE,
)

# Require a word on both sides, so ordinary decimals, spaced initials, and
# intentional ellipses are not mistaken for glued prose.
_JOINED_SENTENCES = re.compile(r"(?<=[A-Za-z])[!?](?=[A-Za-z])|(?<=[A-Za-z]{2})\.(?=[A-Za-z]{2})")
_JOINED_WORDS = re.compile(
    r"\b(?:behind|beside|beneath|underneath|against|between|above|below|around|toward|through|under)"
    r"(?:me|you|him|her|them|us)\b", re.IGNORECASE,
)


# Attribute each quotation locally: a sign may display words while a nearby
# character speaks different words, even in the same visual action.
_QUOTED_SPAN = re.compile(r'"[^"\n]+"|\u201c[^\u201d\n]+\u201d')
_SENTENCE_BREAK = re.compile(r"[.!?]\s+|[.!?][\"\u201d]\s+|\n")
_ALOUD = re.compile(r"\b(?:aloud|out\s+loud)\b", re.IGNORECASE)
_SPEECH_TAG = re.compile(
    r"\b(?:says?|said|asks?|asked|tells?|told|repl(?:ies|ied)|shouts?|whispers?|"
    r"answers?|answered|reads?|recites?|announces?|adds?|insists?|objects?)"
    r"\b[^.!?;:\"\u201c\u201d\n]{0,48}[:;,]?\s*$", re.IGNORECASE,
)
_WRITTEN_INTRO = re.compile(
    r"\b(?:signs?|labels?|notices?|placard|poster|banner|screen|display|receipt|"
    r"ticket|form|plaque|tag|sticker|lettering|letter|letterboard|memo|printout|"
    r"headline|stamp|menu|invoice|statement|ledger|page|certificate|card|"
    r"tombstone|graffiti)\b"
    r"(?:\s+(?:beside|near|above|below|behind|on|by|over|under|at|in)"
    r"(?:\s+[\w'-]+){1,6})?"
    r"(?:\s*,?\s*(?:which|that)\b)?\s+"
    r"(?:reads?|says?|shows?|displays?|displaying|showing|marked|labeled|labelled|"
    r"spells?\s+out|is\s+marked|is\s+labeled|is\s+labelled)\s*[:,]?\s*$",
    re.IGNORECASE,
)


def visual_action_issue(text, cast=()):
    """Flag quoted speech, not a quotation attributed to visible writing."""
    if not isinstance(text, str) or not text.strip():
        return ""
    # Cast membership is deliberately irrelevant: a clerk or PA can talk too.
    for quote in _QUOTED_SPAN.finditer(text):
        prefix = _SENTENCE_BREAK.split(text[:quote.start()])[-1]
        if _WRITTEN_INTRO.search(prefix) and not _ALOUD.search(prefix):
            continue
        if _SPEECH_TAG.search(prefix) or _ALOUD.search(prefix) or prefix.rstrip().endswith(":"):
            return ("Visual action cannot be quoted speech. Show the behavior, and keep "
                    "its words out of the action field.")
    return ""


def spoken_turn_issue(text):
    """Return a targeted redraft note, or no objection to this line's form."""
    if _CAMERA_DIRECTION.search(text):
        return "Put camera directions in the visual action fields, not in spoken dialogue."
    if _JOINED_SENTENCES.search(text) or _JOINED_WORDS.search(text):
        return "Separate words and sentences so the line reads naturally aloud."
    return ""
