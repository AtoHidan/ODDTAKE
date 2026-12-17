"""Unmeasured dialogue timing estimates for editing, not recording alignment."""

import re


OPENING_MS = 350
EVIDENCE_MS = 850
REACTION_MS = 1150
BASE_GAP_MS = 200
# Nominal 171 words/minute. Round cumulative speech so long scenes do
# not accrue per-line rounding error. Punctuation adds bounded beats.
PACE_NUMERATOR = 20_000
PACE_DENOMINATOR = 57
_HESITATION = re.compile(r"\.{3}|\u2026|\s[\u2013\u2014]\s")
_END_MARKS = " \"'\u201d\u2019"


def _gap(previous, current, previous_count, current_count, changes_speaker):
    if _HESITATION.search(current) or _HESITATION.search(previous):
        return 355, "thought"
    if not changes_speaker:
        return 135, "continuation"
    if current_count <= 5 and previous_count <= 8:
        return 115, "quick-reply"
    if previous.rstrip(_END_MARKS).endswith("?"):
        return 285, "answer-beat"
    return BASE_GAP_MS, "turn"


def estimate(turns, reveal_before_turn):
    """Estimate timing from this dialogue and its three silent visual holds."""
    lengths = [len(turn["say"].split()) for turn in turns]
    if not turns or any(length <= 0 for length in lengths) or type(reveal_before_turn) is not int \
            or not 1 <= reveal_before_turn <= len(turns):
        legacy_total = sum(lengths) * PACE_NUMERATOR / PACE_DENOMINATOR
        legacy_total += OPENING_MS + EVIDENCE_MS + REACTION_MS + BASE_GAP_MS * max(0, len(turns) - 1)
        return round(legacy_total / 1000, 2), None

    cumulative_words, inserted_pauses, previous_end = 0, 0, 0
    rows = []
    for index, (turn, words_in_line) in enumerate(zip(turns, lengths), 1):
        if index == 1:
            pause, kind = OPENING_MS, "opening"
        else:
            previous = turns[index-2]
            pause, kind = _gap(previous["say"], turn["say"], lengths[index-2], words_in_line,
                               previous["speaker"] != turn["speaker"])
        reasons = [kind]
        if index == reveal_before_turn:
            pause += EVIDENCE_MS
            reasons.append("evidence-insert")
        inserted_pauses += pause
        start = inserted_pauses + round(cumulative_words * PACE_NUMERATOR / PACE_DENOMINATOR)
        cumulative_words += words_in_line
        # These are punctuation cues, not emotion inference or synthetic audio.
        text = turn["say"]
        inserted_pauses += min(330, 45 * sum(text.count(mark) for mark in ",;:")
                               + 150 * len(_HESITATION.findall(text)))
        end = inserted_pauses + round(cumulative_words * PACE_NUMERATOR / PACE_DENOMINATOR)
        rows.append(dict(turn_index=index, estimated_start_ms=start, estimated_end_ms=end,
                         estimated_pause_before_ms=start - previous_end, pause_reasons=reasons))
        previous_end = end

    duration = previous_end + REACTION_MS
    return round(duration / 1000, 2), dict(
        version=1, basis="text-only", estimated_duration_ms=duration,
        estimated_trailing_hold_ms=REACTION_MS, turns=rows,
    )
