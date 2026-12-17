"""Time a small dialogue scene from recorded lines, not estimated reading speed."""

import math


def cut_plan(turns, *, reveal_before, duration, show_seconds=0.85, reaction_seconds=1.0):
    """Make a continuous edit on the existing audio timeline.

    Keep the speaker in view throughout each line. Adjacent lines from the
    same person can share a shot. Reserve the insert and reaction for silence.
    """
    if not 3 <= reveal_before <= len(turns):
        raise ValueError("The reveal must follow at least two turns, with a reply after it.")
    if not math.isfinite(duration) or not math.isfinite(show_seconds) or not math.isfinite(reaction_seconds):
        raise ValueError("Timing must be finite.")
    if show_seconds <= 0 or reaction_seconds <= 0:
        raise ValueError("Both visual holds must have positive durations.")

    previous = 0.0
    voices = {turn["speaker"] for turn in turns}
    if len(voices) != 2:
        raise ValueError("This cut requires two distinct speakers.")
    for turn in turns:
        start, end = turn["start"], turn["end"]
        if not (previous <= start < end <= duration):
            raise ValueError("Dialogue cues must be ordered, positive and inside the soundtrack.")
        previous = end

    evidence_at = turns[reveal_before - 2]["end"]
    answer_at = turns[reveal_before - 1]["start"]
    if answer_at - evidence_at < show_seconds - 1e-6:
        raise ValueError("Leave a silent beat long enough to show the turn.")
    tail_at = turns[-1]["end"]
    if duration - tail_at < reaction_seconds - 1e-6:
        raise ValueError("Leave a quiet hold after the last line.")
    listener = next(actor for actor in voices if actor != turns[-1]["speaker"])
    beats = [(0.0, "wide", None)] if turns[0]["start"] > 0 else []
    for index, turn in enumerate(turns, 1):
        if index == reveal_before:
            beats.append((evidence_at, "evidence", None))
        coverage = ("medium", turn["speaker"])
        if not beats or beats[-1][1:] != coverage:
            beats.append((turn["start"], *coverage))
    beats.append((tail_at, "reaction", listener))
    return [
        dict(start=round(at, 6), end=round(end, 6), framing=framing, actor=actor)
        for (at, framing, actor), end in zip(beats, [b[0] for b in beats[1:]] + [duration])
    ]
