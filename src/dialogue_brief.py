"""Parse a bounded writing brief without asking the model to infer its format."""

from dataclasses import dataclass
import re


MAX_MAIN_CHARS = 2000
MAX_DIRECTION_CHARS = 1600
MARKER = "Editing direction (optional):"
DEFAULT_CAST = ("Leon", "Mara")
_MARKER = re.compile(r"^[ \t]*Editing direction[ \t]*\(optional\)[ \t]*:[ \t]*", re.I | re.M)
_SMALL = dict(zip(
    "zero one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen seventeen eighteen nineteen".split(),
    range(20),
))
_TENS = dict(zip("twenty thirty forty fifty sixty seventy eighty ninety".split(), range(20, 100, 10)))
_ONE = "(?:" + "|".join(tuple(_SMALL)[1:10]) + ")"
_SMALL_WORD = "(?:" + "|".join(reversed(_SMALL)) + ")"
_TENS_WORD = "(?:" + "|".join(_TENS) + r")(?:[ \t-]+" + _ONE + ")?"
_UNDER_100 = "(?:" + _TENS_WORD + "|" + _SMALL_WORD + ")"
_WORD_AMOUNT = _ONE + r"[ \t-]+hundred(?:[ \t-]+(?:and[ \t-]+)?" + _UNDER_100 + ")?"
_AMOUNT = r"(?:\d{1,6}|" + _WORD_AMOUNT + "|" + _UNDER_100 + "|an?)"
_UNIT = r"(?:seconds?|secs?|minutes?|mins?|hours?|hrs?)"
_QUANTITY = r"(?P<amount>" + _AMOUNT + r")[ \t\-–]*(?P<unit>" + _UNIT + r")\b"
_STANDALONE_DURATION = re.compile(
    r"^[ \t]*(?:(?:long|short)[ \t]+(?:conversation|scene|dialogue|script)[ \t,.:]+|"
    r"(?:target(?:[ \t]+(?:runtime|duration|length))?|runtime|duration)[ \t]*[:=]?[ \t]*)?"
    r"(?:(?:around|about|roughly|approximately)[ \t]+)?" + _QUANTITY + r"[ \t.!]*$", re.I | re.M,
)
_MODIFIED_SUBJECT = re.compile(
    r"\b" + _QUANTITY + r"[ \t\-–]+(?:scene|conversation|script|dialogue|skit|draft)\b", re.I,
)
_OPENING_DURATION = re.compile(
    r"^[ \t]*(?:(?:write|make|create)[ \t]+)?(?:(?:a|an)[ \t]+)?"
    + _QUANTITY + r"(?:[\-–]long)?[ \t\-–]+"
    r"(?:(?:animated|dark|deadpan|dry|light|live-action|quiet|romantic|short|silent|slapstick)[ \t]+){0,3}"
    r"(?:comedy|drama|farce|film|horror|scene|sketch|thriller|video)\b", re.I,
)
_EXPLICIT_DURATION = re.compile(
    r"\b(?:make|keep|aim[ \t]+for)[ \t]+(?:it[ \t]+|(?:the[ \t]+)?"
    r"(?:scene|conversation|script|dialogue)[ \t]+)?"
    r"(?:(?:around|about|roughly|approximately)[ \t]+)?" + _QUANTITY, re.I,
)
_SPOKEN_LINE = r"(?:the\s+)?(?:last|final)\s+(?:spoken\s+)?line\b"
_FINAL_LINE = r"(?:the\s+)?(?:last|final)\s+(?:spoken\s+)?(?:word|line)\b"
_END_VERB = r"(?:deliver|say|read|speak|get|have)"
_END_VERB_FINITE = r"(?:delivers?|says?|reads?|speaks?|gets?|has|have)"
# Only quoted spans are masked for intent recognition; the model still receives
# the unmodified brief, including any exact words the user explicitly supplies.
_QUOTED_SPEECH = re.compile(
    r"""(?:\x60{3}[\s\S]*?\x60{3}|\x60[^\x60]*\x60|"[^"]*"|\u201c[^\u201d]*\u201d"""
    r"""|(?<!\w)'(?:[^']|(?<=\w)'(?=\w))*'(?!\w)"""
    r"""|\u2018(?:[^\u2019]|(?<=\w)\u2019(?=\w))*\u2019(?!\w)"""
    r"""|(?<!\w)\x60(?:[^\x60']|(?<=\w)'(?=\w))*')"""
)
_QUOTE_MARK = "\x01"  # not allowed as input by _plain
_CLAUSE_START = r"(?:^|[.!?;\n])[ \t]*(?:please\s+)?(?:then\s+)?"
_PREFIX = re.compile(
    r"\b(?:each|every)\s+(?:sentence|reply|line|turn)\s+(?:starting|starts?|beginning|begins?)"
    r"\s+with\s+(?:(?:a|direct|the)\s+){0,2}[\"“]([A-Za-z][A-Za-z' -]{0,18})[\"”]",
    re.I,
)
def actor_pattern(cast):
    """Match the longest available display name at a word boundary."""
    names = "|".join(re.escape(name) for name in sorted(cast, key=len, reverse=True))
    return r"(?<!\w)(" + names + r")(?!\w)"


def _actor_name(cast, match):
    return next(name for name in cast if re.fullmatch(re.escape(name), match[1], re.I))


def _normalize(value):
    return value.replace("\r\n", "\n").replace("\r", "\n").strip()


def _plain(value, name):
    if not isinstance(value, str) or any((ord(c) < 32 and c not in "\t\r\n") or ord(c) == 127 for c in value):
        raise ValueError(f"{name} must be plain text.")
    value.encode("utf-8", errors="strict")
    return _normalize(value)


@dataclass(frozen=True)
class Brief:
    main: str
    direction: str
    request_text: str
    target_seconds: int | None
    final_speaker: str | None
    line_prefix: tuple[str, str] | None
    bound_scene: dict | None = None

    def for_writer(self):
        prompt = "Original premise: " + self.main + (
            "\nSeparate editing and staging instructions (preserve the user's scene constraints; never speak "
            "directions as dialogue):\n" + self.direction if self.direction else ""
        )
        if self.bound_scene is not None:
            if __package__:
                from .scene_brief import writer_context
            else:
                from scene_brief import writer_context
            prompt += "\nScene brief locked before dialogue:\n" + writer_context(self.bound_scene)
        return prompt


def _seconds(match):
    amount = match["amount"].casefold()
    if amount.isdecimal():
        n = int(amount)
    elif amount in ("a", "an"):
        n = 1
    else:
        n = current = 0
        for word in re.split(r"[\s-]+", amount):
            if word == "hundred":
                n += current * 100
                current = 0
            elif word != "and":
                current += _SMALL.get(word, _TENS.get(word, 0))
        n += current
    unit = match["unit"].casefold()
    return n * (3600 if unit.startswith("h") else 60 if unit.startswith("m") else 1)


def _duration(value):
    choices = [(m.start("amount"), _seconds(m)) for pattern in
               (_STANDALONE_DURATION, _MODIFIED_SUBJECT, _OPENING_DURATION, _EXPLICIT_DURATION)
               for m in pattern.finditer(value)]
    return max(choices)[1] if choices else None

def _final_speaker(value, cast, actor, *, editing=False):
    """Recognize explicit authoring directions, not who wins an in-world argument."""
    # Keep offsets for deterministic "last explicit direction wins". The
    # quote marker allows "End with Alex saying '...'" without searching the
    # quoted words themselves for apparent directives.
    visible = _QUOTED_SPEECH.sub(lambda m: _QUOTE_MARK + " " * (len(m[0]) - 1), value)
    at_end = r"(?:at the end|in the final exchange|for the ending)(?:[ \t]*,[ \t]*|[ \t]+)"
    sentence_end = r"(?=[ \t]*(?:[.!?;\n]|$))"
    # "Has the last word on the rota" describes control of a decision,
    # not a line of speech. Leave qualified idioms to the model, while
    # recognizing explicit spoken-line directions even inside longer notes.
    unqualified = r"(?:" + _SPOKEN_LINE + r"|" + _FINAL_LINE + sentence_end + r")"
    other_actor = (r"(?:[ \t]*[,;][ \t]*|[ \t]+)(?:and(?:/or)?|or)\b"
                   r"[ \t]*(?:,[ \t]*)?(?:(?:perhaps|maybe|possibly)\b[ \t]*(?:,[ \t]*)?)?" + actor)
    one_actor = actor + r"(?!" + other_actor + r")"
    standalone = _FINAL_LINE if editing or not re.search(r"[.!?;\n]\s*\S", visible) else _SPOKEN_LINE
    give = _CLAUSE_START + r"(?:give|assign)\s+"
    owner = r"\s+(?:goes to|belongs to|should come from)\s+"
    patterns = (
        # "Give the last spoken line to Noor" and "Have Noor say the last line".
        give + _SPOKEN_LINE + r"\s+to\s+" + one_actor,
        give + _FINAL_LINE + r"\s+to\s+" + one_actor + sentence_end,
        _CLAUSE_START + r"(?:let|have|make)\s+" + actor + r"\s+" + _END_VERB + r"\s+" + unqualified,
        _CLAUSE_START + r"I\s+want\s+" + actor + r"\s+to\s+" + _END_VERB + r"\s+" + unqualified,
        _CLAUSE_START + _SPOKEN_LINE + owner + one_actor,
        _CLAUSE_START + _FINAL_LINE + owner + one_actor + sentence_end,
        _CLAUSE_START + actor + r"\s+(?:must|should)\s+" + _END_VERB + r"\s+" + unqualified,
        _CLAUSE_START + at_end + actor + r"\s+(?:(?:must|should)\s+" + _END_VERB
        + r"|" + _END_VERB_FINITE + r")\s+" + unqualified,
        # Keep a standalone direction such as "RenAce gets the final word."
        _CLAUSE_START + actor + r"\s+" + _END_VERB_FINITE + r"\s+" + standalone + sentence_end,
        _CLAUSE_START + r"(?:end|finish|close)(?:\s+(?:(?:the|this)\s+)?"
        r"(?:scene|conversation|dialogue|script|skit))?\s+with\s+" + actor
        + r"\s+(?:delivering|saying|reading|speaking|getting|having)\b[ \t]*"
        + r"(?:" + unqualified + r"|[: ,]*" + _QUOTE_MARK + r")",
        # Common single-line request: "generate a script with Leon being the
        # main protagonist as well and delivers the last word". Bound the
        # intervening role phrase instead of scanning arbitrary narrative.
        _CLAUSE_START + r"(?:write|make|create|generate)\b[^.!?\n\x01]{0,95}?\bwith\s+"
        + actor + r"\s+(?:(?:being|as)\s+)?(?:the\s+)?(?:main\s+)?"
        r"(?:protagonist|lead|main character)\s+(?:(?:as well|too)\s+)?and\s+"
        + _END_VERB_FINITE + r"\s+" + r"(?:" + unqualified + r"|" + _FINAL_LINE
        + r"(?=[ \t]+while\b))",
    )
    last = max((m for pattern in patterns for m in re.finditer(pattern, visible, re.I)),
               key=lambda m: m.start(1), default=None)
    return _actor_name(cast, last) if last else None


def _prefix(value, cast, pattern):
    for line in reversed(value.splitlines()):
        matches = list(_PREFIX.finditer(line))
        for match in reversed(matches):
            # Bind to the last actor named in this same clause, not someone
            # mentioned first as their counterpart.
            clause = line[:match.start()].rsplit(".", 1)[-1]
            if re.search(r"\b(?:not|never|don't)\b", clause, re.I):
                continue
            actors = list(pattern.finditer(clause))
            prefix = match[1].strip()
            if actors and prefix and len(prefix.split()) <= 3:
                return _actor_name(cast, actors[-1]), prefix
    return None


def parse_brief(premise, editing_direction="", *, cast=DEFAULT_CAST):
    raw = _plain(premise, "Scene brief")
    extra = _plain(editing_direction, "Editing direction")
    marker = _MARKER.search(raw)
    main = raw[:marker.start()].strip() if marker else raw
    pasted_direction = raw[marker.end():].strip() if marker else ""
    if not 1 <= len(main) <= MAX_MAIN_CHARS:
        raise ValueError(f"Enter a scene brief of 1–{MAX_MAIN_CHARS:,} characters before any editing direction.")
    direction = pasted_direction if marker else extra
    if len(direction) > MAX_DIRECTION_CHARS:
        raise ValueError(f"Editing direction must be {MAX_DIRECTION_CHARS:,} characters or fewer.")
    # Keep the pasted request exact after line-ending/outer-whitespace
    # normalization. A dropdown value is appended once only if needed.
    request = raw if marker or not extra else main + "\n\n" + MARKER + " " + extra
    target = _duration(direction)
    if target is None:
        target = _duration(main)
    text = main + "\n" + direction
    actor = actor_pattern(cast)
    ending = _final_speaker(direction, cast, actor, editing=True) or _final_speaker(main, cast, actor)
    return Brief(main, direction, request, target, ending,
                 _prefix(text, cast, re.compile(actor, re.I)))
