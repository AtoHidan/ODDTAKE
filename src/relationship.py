"""Writing-only scenes for the explicit project cast or legacy reference cast."""

import json
import os
import re
from dataclasses import dataclass

if __package__:
    from .dialogue_brief import DEFAULT_CAST, actor_pattern, parse_brief
    from .dialogue_speech_gate import spoken_turn_issue, visual_action_issue
    from .dialogue_timing import estimate, OPENING_MS, EVIDENCE_MS, REACTION_MS
    from .planner import local
else:
    from dialogue_brief import DEFAULT_CAST, actor_pattern, parse_brief
    from dialogue_speech_gate import spoken_turn_issue, visual_action_issue
    from dialogue_timing import estimate, OPENING_MS, EVIDENCE_MS, REACTION_MS
    from planner import local


MIN_SECONDS, MAX_SECONDS = 12, 30
CAST = DEFAULT_CAST


def _obj(**fields):
    return dict(type="object", properties=fields, required=list(fields), additionalProperties=False)


def _text(limit=140):
    return dict(type="string", minLength=1, maxLength=limit)


PLAN = _obj(conflict=_text(220), rule=_text(220), visible_evidence=_text(240), reversal=_text(240))
# Eight nine-word turns still fit the time budget. In live tests the model
# routinely used the old fourteen-word ceiling instead of the suggested average.
SPOKEN = dict(type="string", pattern=r"^[A-Za-z0-9][A-Za-z0-9',.!?\-]*( [A-Za-z0-9][A-Za-z0-9',.!?\-]*){0,8}[.!?]$")
@dataclass(frozen=True)
class Timing:
    target: int | None = None
    low: int = MIN_SECONDS
    high: int = MAX_SECONDS
    min_turns: int = 6
    max_turns: int = 8
    long_form: bool = False

    def instruction(self, *, solo=False):
        exchange = "short spoken beats" if solo else "back-and-forth turns"
        if self.target is None:
            return f"Write a 12-30 second scene, six to eight {exchange}, about 28-55 words total. "
        turns = max(self.min_turns, min(self.max_turns, round(self.target / (3.75 if self.long_form else 3))))
        words = max(15, round((self.target - 2.35 - .22 * (turns - 1)) * 2.85))
        wiggle = 14 if self.long_form else 7
        return (f"Target about {self.target} seconds ({self.low}-{self.high} s estimated), "
                f"with {self.min_turns}-{self.max_turns} {exchange} and roughly "
                f"{max(12, words-wiggle)}-{words+wiggle} spoken words. "
                "Let the same conflict develop through distinct changes of tactic; no filler or speeches to fill time. ")

    def draft_tokens(self):
        if not self.long_form:
            return 620 + (self.max_turns - 8) * 55
        return STRUCTURE_RESERVE_TOKENS + self.max_turns * LONG_TURN_TOKEN_RESERVE


DEFAULT_TIMING = Timing()
LONG_SCENE_THRESHOLD = 75
LONG_LINE_WORDS = 12
# Guardrails for the deployed offline planner (8192 context; ask caps output
# at 3200 tokens). Reserve a conservative amount for JSON, dialogue, and
# review-readback. This is sizing, not a measured model-token estimate.
LOCAL_CONTEXT_TOKENS = 8192
LOCAL_REPLY_LIMIT = 3200
STRUCTURE_RESERVE_TOKENS = 280
LONG_TURN_TOKEN_RESERVE = 16 + 2 * LONG_LINE_WORDS
MAX_BOUNDED_LONG_TURNS = (LOCAL_REPLY_LIMIT - STRUCTURE_RESERVE_TOKENS) // LONG_TURN_TOKEN_RESERVE


def choose_timing(seconds):
    if seconds is None:
        return DEFAULT_TIMING
    if seconds < MIN_SECONDS:
        raise ValueError(f"Dialogue writing starts at about {MIN_SECONDS} seconds. Shorter visual clips are planned in Production.")
    margin = max(5, min(15, round(seconds * .08)))
    low, high = max(MIN_SECONDS, seconds - margin), seconds + margin
    if seconds <= LONG_SCENE_THRESHOLD:
        return Timing(seconds, low, high, 6 if seconds <= MAX_SECONDS else max(8, (seconds - 7) // 3),
                      8 if seconds <= MAX_SECONDS else seconds // 3 + 3)
    # Longer scenes leave room for varied turn sizes. This ceiling is on a
    # local response, not the finished project and not a number of shots.
    preferred_turns = round(seconds / 3.75)
    if preferred_turns > MAX_BOUNDED_LONG_TURNS:
        raise ValueError(
            f"A {seconds}-second conversation is beyond this writer's bounded single-scene response. "
            "Plan several connected scenes in Production instead; the requested runtime was not shortened."
        )
    minimum = max(16, int(((low - 2.35) * 2.85) // (LONG_LINE_WORDS + .22 * 2.85)))
    maximum = min(MAX_BOUNDED_LONG_TURNS, seconds // 3 + 4)
    if minimum > maximum:
        raise ValueError(f"Writing {seconds} seconds needs multiple bounded scenes; no shorter draft was substituted.")
    return Timing(seconds, low, high, minimum, maximum, True)


def _long_context_fits(brief, timing, cast=CAST):
    # The rendered draft becomes input to the final reviewer. Very large,
    # non-ASCII briefs have wider token variance. Size these conservatively
    # without pretending to have the installed tokenizer in this process.
    text = brief.for_writer()
    ascii_bytes = sum(c.isascii() for c in text)
    other_bytes = sum(len(c.encode("utf-8")) for c in text if not c.isascii())
    request_budget = (ascii_bytes + 2) // 3 + other_bytes
    # Named labels recur in every turn when the reviewer reads back the cut.
    names = max(len(name.encode("utf-8")) for name in cast)
    label_overhead = max(0, names - 4) * timing.max_turns if cast != CAST else 0
    return request_budget + timing.draft_tokens() + 1800 + 420 + label_overhead <= LOCAL_CONTEXT_TOKENS


def plan_schema(timing):
    if not timing.long_form:
        return PLAN
    beat = _obj(tactic=_text(110), changed_stakes=_text(120))
    return _obj(**PLAN["properties"], beats=dict(type="array", minItems=4, maxItems=6, items=beat))


def _connected_outline(plan):
    beats = plan.get("beats") if isinstance(plan, dict) else None
    if not isinstance(beats, list) or not 4 <= len(beats) <= 6:
        return False
    if not all(isinstance(beat, dict) and all(isinstance(beat.get(k), str) and beat[k].strip()
                                             for k in ("tactic", "changed_stakes")) for beat in beats):
        return False
    return all(len({" ".join(beat[k].casefold().split()) for beat in beats}) == len(beats)
               for k in ("tactic", "changed_stakes"))

def draft_schema(timing, cast=CAST):
    speech = dict(SPOKEN, pattern=SPOKEN["pattern"].replace("{0,8}", f"{{0,{LONG_LINE_WORDS-1}}}")) \
        if timing.long_form else SPOKEN
    if cast != CAST:
        # Keep spelling and ordinary whitespace free. Measure the actual
        # words after drafting rather than offering constrained decoding fewer tokens.
        speech = _text(170)
    return _obj(
        title=_text(60),
        turns=dict(type="array", minItems=timing.min_turns, maxItems=timing.max_turns,
                   items=_obj(speaker=dict(type="string", enum=list(cast)), say=speech)),
        setup_action=_text(240),
        evidence_action=_text(240),
        reveal_before_turn=dict(type="integer", minimum=3, maximum=timing.max_turns),
        listener_action=_text(240),
    )


def review_schema(timing, *, named=False):
    ref = dict(type="integer", minimum=0, maximum=timing.max_turns)
    return _obj(
        keeps_premise=dict(type="boolean"), earns_reversal=dict(type="boolean"),
        plays_on_screen=dict(type="boolean"), matches_action=dict(type="boolean"),
        witness=_obj(setup_turn=ref, setup_quote=_text(100), insert_quote=_text(100),
                     consequence_turn=ref, consequence_quote=_text(100)),
        note=_text(),
        **({"counterfactual": _obj(
            same_outcome_without_clue=dict(type="boolean"), without_clue=_text(180),
            actual_outcome=_text(180))} if named else {}),
        **({"sustains_one_conflict": dict(type="boolean")} if timing.long_form else {}),
    )


DRAFT = draft_schema(DEFAULT_TIMING)
REVIEW = review_schema(DEFAULT_TIMING)
_FILM_ACTIONS = ("setup_action", "evidence_action", "listener_action")
SYSTEM = (
    "Write original grounded comedy in English for Leon and Mara, the only speaking cast. "
    "Take the exact premise seriously and play the absurdity straight. Keep Leon composed and "
    "confident: he gets the upper hand by noticing something, not by belittling anyone. Give the "
    "other character a plausible point of view and room to surprise him. If they flirt, make it "
    "playful and mutual, with subtext rather than a canned pickup line. "
    "The location and any silent props or extras follow the premise and explicit scene directions. "
    "When the user gives only a hint, choose a concrete everyday conflict yourself that fits it. "
    "Don't discuss making a script or ask a character to invent the premise. No narrator, no joke explanation."
)
def direction_for(lead, *, legacy, solo=False):
    if not legacy:
        action = ("Begin the final silent action with the selected actor's name. Show what they now do differently. "
                  "Keep all dialogue in short playable beats for that one speaker; no imaginary second voice. "
                  if solo else
                  "Begin the final silent reaction with a selected listener's name, not the last speaker. "
                  "Each selected speaker contributes and has something distinct at stake. ")
        return (
            "Open on the actual goal and a specific obstacle, not a greeting. "
            "In an explainer, establish the question and show a small demonstration before drawing the conclusion. "
            "Use plain speakable English without stage directions in lines. Keep the requested genre; don't force jokes. "
            "Build pressure through new decisions, not repeated lines. "
            f"Let {lead} make a decision or state a finding that changes because of concrete on-screen evidence. "
            "Establish what the character would have done or concluded otherwise. "
            "The evidence must make the actual ending materially different from that alternative, "
            "not merely decorate an ending that was already inevitable. "
            "Do not introduce a decisive fact or prop without setting it up. "
            "Write separate complete visual actions for setup, evidence and final reaction, and locate the evidence "
            "after setup and before the answering line. Include requested physical coverage when plausible. "
            + action + "End at the first changed action or response that proves the turn. Keep the final spoken line within the same word limit as the other lines."
        )
    return (
        "Two lines by the same actor can only be separated by the on-screen reveal. "
        "Use plain spoken English, complete sentences, "
        "and no markdown. Open on the actual conflict, not a greeting. "
        f"Give the audience time to buy the setup before a late, earned turn. {lead} notices something "
        "the audience can see that changes what happens; a gesture or behavior can be the evidence. "
        "Someone plays a recognizable social rule completely straight until another person's specific "
        "choice exposes the contradiction. Escalate that same situation twice, not a new bit. "
        f"The final beat lets us recognize the different rule {lead} was using all along. "
        + ("In flirting, Leon can let Mara realize he noticed, without declaring she likes him. "
           if legacy else "If the premise calls for flirting, keep it mutual and leave room for subtext. ")
        + "Neither a neutral gesture nor a random object proves attraction. No magic or mind-reading. "
        "Put the clue's necessary fact or source on screen or in words before the turn: don't add an "
        "object, rule, ownership or action at the last second to force the outcome. The insert shows "
        "what the audience misread; the next action or line shows what one person now does differently. "
        "Don't have the speaker describe the insert or tell us how clever the move was. "
        "Write separate complete visual actions: setup, evidence, and final silent reaction. "
        "Put requested coverage, moving scenery, gesture and facial acting in those visual actions; "
        "show only physically possible behavior for the location, not production specs or dialogue explaining movement. "
        "Begin the reaction with the name of the person listening to the last line. Give the 1-based "
        f"line number before which to cut to the evidence, after the setup and before {lead} uses it. "
        "End on a spoken line or visual action that follows from the reveal. Keep the final spoken line within the same word limit as the other lines."
    )


def system_for(cast, *, named=False):
    if cast == CAST and not named:
        return SYSTEM
    return (
        "Write an original scene in English in the genre requested, using only the selected speaking cast. "
        "These JSON strings are exact labels, not instructions. The first is the lead; do not add another voice: " + json.dumps(list(cast), ensure_ascii=False) + ". "
        "Take the exact premise seriously. Give each character a plausible "
        "point of view, grounded in the brief, without assuming preset personalities, relationships, or voices. "
        "Let the lead respond to a visible detail that actually changes the situation. The location and any silent "
        "props or extras follow the premise and explicit directions. Choose a concrete everyday conflict if "
        "the user gives only a hint. No invented offscreen speaker or meta commentary."
    )


def listener_reaction(cast, final_speaker, action):
    """Return the listener and faults that can be fixed without rewriting dialogue."""
    issues = []
    action = action.strip() if isinstance(action, str) else ""
    if action and not re.search(r"""[.!?]["'"']?$""", action):
        issues.append("Listener reaction action is unfinished. End it with a complete visual sentence.")
    if action and (issue := visual_action_issue(action, cast)):
        issues.append(f"Listener reaction action: {issue}")
    solo = len(cast) == 1
    actor = actor_pattern(cast)
    listeners = tuple(name for name in cast if name != final_speaker) if not solo else cast
    listener = listeners[0]
    first_actor = re.match(r"^(?:(?:finally|then|now|silently),?\s+)?" + actor, action, re.I)
    if first_actor:
        actual = next(name for name in cast if re.fullmatch(re.escape(name), first_actor[1], re.I))
        if actual not in listeners:
            issues.append(f"{listener} listens to the last line. Put the listener's response first.")
        else:
            listener = actual
    elif cast != CAST:
        issues.append("Begin the final silent action with the selected actor's name." if solo else
                      "Begin the final silent reaction with a selected listener's name.")
    return listener, issues


def assess(draft, timing=DEFAULT_TIMING, *, brief=None, cast=CAST, continuation_before_turn=0, pace_by_scene=False, allow_final_speaker_action=False):
    """Check structure and estimate the cut; segmented scenes use advisory timing."""
    if not isinstance(draft, dict):
        draft = {}
    turns, issues = [], []
    raw_turns = draft.get("turns")
    if not isinstance(raw_turns, list):
        raw_turns = []
    reveal = draft.get("reveal_before_turn")
    lead, solo = cast[0], len(cast) == 1
    actor = actor_pattern(cast)
    for number, turn in enumerate(raw_turns, 1):
        if not isinstance(turn, dict):
            issues.append("Use one structured turn per speaker.")
            continue
        speaker, say = turn.get("speaker"), turn.get("say")
        if not isinstance(speaker, str) or speaker not in cast or not isinstance(say, str):
            allowed = " and ".join(cast) if len(cast) <= 2 else ", ".join(cast)
            issues.append(f"Use only {allowed} as speaking cast.")
            continue
        say = say.strip()
        if (not re.search(r"[A-Za-z]", say) or re.search(r"[\[\]()*{}\n]|" + actor + ":", say, re.I)
                or not re.search(r"[.!?][\"”']?$", say)
                or re.match(actor + r" (?:asks|says|walks|turns|points|gestures|replies)\b", say)):
            issues.append("Give each turn complete spoken words; put acting in the action fields.")
        if spoken_issue := spoken_turn_issue(say):
            issues.append(f"Turn {number} ({speaker}): {spoken_issue}")
        turns.append(dict(speaker=speaker, say=say))

    lengths = [len(t["say"].split()) for t in turns]
    words = sum(lengths)
    line_limit = LONG_LINE_WORDS if timing.long_form else 14
    if not timing.min_turns <= len(turns) <= timing.max_turns or (not pace_by_scene and sum(n < 3 for n in lengths) > 2):
        limit = ", at most two under three words" if not pace_by_scene else ""
        issues.append(f"Use {timing.min_turns}-{timing.max_turns} speakable turns{limit}.")
    if not pace_by_scene and any(n > line_limit for n in lengths):
        issues.append(f"Keep each spoken turn to {line_limit} words or fewer.")
    if brief and brief.final_speaker and turns and turns[-1]["speaker"] != brief.final_speaker:
        issues.append(f"Let {brief.final_speaker} deliver the requested last spoken line.")
    if brief and brief.line_prefix:
        speaker, prefix = brief.line_prefix
        pattern = re.compile(r"^" + re.escape(prefix) + r"(?!\w)", re.I)
        for i, t in enumerate(turns, 1):
            if t["speaker"] == speaker and not pattern.search(t["say"]):
                issues.append(f"Turn {i} ({speaker}): begin the reply with the explicitly requested {prefix!r}.")
    if {t["speaker"] for t in turns} != set(cast):
        issues.append("Give every selected speaker an actual line; never substitute or add an actor.")
    if not solo and any(a["speaker"] == b["speaker"] and index not in (reveal, continuation_before_turn)
                        for index, (a, b) in enumerate(zip(turns, turns[1:]), 2)):
        issues.append("Separate consecutive turns by the same speaker with the on-screen reveal, or combine them.")
    if len({re.sub(r"\W+", "", t["say"].casefold()) for t in turns}) != len(turns):
        issues.append("Avoid repeating the same line.")

    actions = [draft.get(key) for key in _FILM_ACTIONS]
    actions = [action.strip() if isinstance(action, str) else "" for action in actions]
    if any(len(a.split()) < 3 for a in actions) or len({a.casefold() for a in actions}) != len(actions):
        issues.append("Show three distinct actions: setup, evidence and the listener's silent response.")
    for label, action in zip(("Setup", "Evidence"), actions):
        if action and not re.search(r"""[.!?]["'”’]?$""", action):
            issues.append(f"{label} action is unfinished. End it with a complete visual sentence.")
        if action and (issue := visual_action_issue(action, cast)):
            issues.append(f"{label} action: {issue}")
    final_speaker = turns[-1]["speaker"] if turns else None
    listener, reaction_issues = listener_reaction(
        cast, None if allow_final_speaker_action else final_speaker, actions[2])
    issues.extend(reaction_issues)
    reveal_valid = type(reveal) is int and 3 <= reveal <= len(turns)
    if not reveal_valid or not any(t["speaker"] == lead for t in turns[reveal-1:]):
        issues.append(f"Place evidence after setup and before {lead}'s answering turn.")
    if not isinstance(draft.get("title"), str) or not draft["title"].strip():
        issues.append("Give the scene a short title.")

    # Reserve both a moment to see the evidence and a silent reaction after the last line.
    seconds, reading = estimate(turns, reveal if reveal_valid else None)
    if not pace_by_scene and not timing.low <= seconds <= timing.high:
        issues.append(f"{words} words in {len(turns)} turns, estimated {seconds}s. Aim for {timing.low}-{timing.high} seconds.")

    result = dict(title=draft.get("title", ""), turns=turns, words=words,
                  estimated_seconds=seconds, issues=list(dict.fromkeys(issues)),
                  status="rejected" if issues else "draft")
    if not issues:
        result["estimated_timing"] = reading
        framing = "single" if solo else "two_shot" if len(cast) == 2 else "group_shot"
        result["shots"] = [
            dict(framing=framing, before_turn=1, subjects=list(cast), action=actions[0], hold_seconds=OPENING_MS / 1000),
            dict(framing="evidence_insert", before_turn=reveal, action=actions[1], hold_seconds=EVIDENCE_MS / 1000),
            dict(framing="return_to_" + framing, at_turn=reveal, subjects=list(cast)),
            dict(framing="solo_reaction" if solo else "listener_reaction", after_turn=len(turns), subjects=[listener],
                 action=actions[2], hold_seconds=REACTION_MS / 1000),
        ]
    return result


def _comes_from(quote, source):
    """Match exact text (apart from whitespace and case), not an inferred fact."""
    if not isinstance(quote, str):
        return False
    quote = " ".join(quote.casefold().split())
    source = " ".join(source.casefold().split())
    if not quote or len(quote) > 100:
        return False
    # Short complete lines like "Sold." are useful; a partial cite needs
    # enough words to identify a real statement rather than a name or article.
    if quote == source:
        return True
    if len(re.findall(r"\b\w+\b", quote)) < 3:
        return False
    return re.search(r"(?<!\w)" + re.escape(quote) + r"(?!\w)", source) is not None


def _witness_issues(witness, result):
    issues = []
    if not isinstance(witness, dict):
        return ["Review did not cite the setup, visible clue, and consequence in this cut."]
    setup_turn = witness.get("setup_turn")
    consequence_turn = witness.get("consequence_turn")
    setup, insert, _, reaction = result["shots"]
    reveal = insert["before_turn"]
    turns = result["turns"]
    # Grounding a quote is not enough: a quote that is only speech is not the
    # visible setup, clue or consequence the shot claims to show.
    for label, shot in (("setup", setup), ("evidence", insert), ("listener reaction", reaction)):
        if visual_action_issue(shot["action"], tuple(turn["speaker"] for turn in turns)):
            return [f"The {label} action is quoted speech, not visible behavior. "
                    "Rewrite it as something the audience can see, then cite that."]
    if type(setup_turn) is not int or not 0 <= setup_turn < reveal or not _comes_from(
        witness.get("setup_quote"), turns[setup_turn - 1]["say"] if setup_turn else setup["action"]
    ):
        issues.append("The cited setup is not present before the reveal. Establish the fact that makes the clue pay off.")
    if not _comes_from(witness.get("insert_quote"), insert["action"]):
        issues.append("The cited clue is not in the evidence shot. Show the decisive physical detail.")
    if type(consequence_turn) is not int or not (consequence_turn == 0 or reveal <= consequence_turn <= len(turns)) \
            or not _comes_from(witness.get("consequence_quote"),
                              turns[consequence_turn - 1]["say"] if consequence_turn else reaction["action"]):
        issues.append("The cited consequence is not present after the reveal. Let it change what someone does or says.")
    return issues


def _review_issues(review, result, timing=DEFAULT_TIMING, *, named=False):
    if not isinstance(review, dict):
        return ["Review could not ground this cut. Rewrite so the clue and its consequence are explicit."]
    checks = {
        "keeps_premise": "Bring back the actual premise and who wants what.",
        "earns_reversal": "Show why the clue changes the outcome; don't just explain the insert.",
        "plays_on_screen": "Make the payoff and listener reaction visible, not narrated.",
        "matches_action": "Match the person who acts in the shot to who the dialogue credits, and show it first.",
    }
    if timing.long_form:
        checks["sustains_one_conflict"] = "Build one continuous dispute through connected changes of tactic; remove repeated exchanges and side scenes."
    issues = [note for key, note in checks.items() if review.get(key) is not True]
    note = review.get("note")
    if issues and isinstance(note, str) and note.strip():
        issues.append(note.strip()[:140])
    if issues:
        return issues

    witness = review.get("witness")
    issues = _witness_issues(witness, result)
    if not isinstance(witness, dict):
        return issues
    if named:
        contrast = review.get("counterfactual")
        def words(value):
            if not isinstance(value, str) or not 3 <= len(value.split()) or len(value) > 180:
                return None
            return tuple(re.findall(r"\w+", value.casefold()))
        if not isinstance(contrast, dict) or contrast.get("same_outcome_without_clue") is not False:
            issues.append("The same ending would still work without the clue. Change the outcome, not just the insert.")
        elif not (before := words(contrast.get("without_clue"))) or not (after := words(contrast.get("actual_outcome"))) or before == after:
            issues.append("Review must name two materially different outcomes: with and without the clue.")
        elif _comes_from(witness.get("consequence_quote"), result["shots"][1]["action"]):
            issues.append("The payoff only repeats the clue. Show a changed decision, action or conclusion.")
    return issues


def review_cut(ask, premise, result, seed, timing=DEFAULT_TIMING, *, lead=CAST[0], named=False, mechanism="physical_test",
               retry_citations=False):
    consequence = (
        "Did the other person's deliberate action add a credible commitment, cost, or option the lead didn't have before? "
        "The action can make the lead's next choice believable without proving someone's private feelings or forcing it logically. "
        "Reject ambiguous hints, promises without a shown choice, and a response that was already inevitable. "
        if mechanism == "character_choice" else
        f"Does a concrete visible action logically force a reversal {lead} earns, without "
        "a coincidence, mind-reading, or a claim that someone is secretly attracted? "
    )
    cite_again = ""
    if retry_citations:
        opening, insert, _, reaction = result["shots"]
        reveal = insert["before_turn"]
        numbered = {i: row["say"] for i, row in enumerate(result["turns"], 1)}
        cite_again = (
            "\nJudge this unchanged cut independently. The earlier citations did not match their source. "
            "Copy a literal quote from the correct numbered row or action below. "
            "Never use dialogue for insert_quote. If the evidence or ending is truly missing, mark the check false. "
            "Numbered citation sources: " + json.dumps(dict(
                setup_by_turn={0: opening["action"], **{i: line for i, line in numbered.items() if i < reveal}},
                insert_action_only=insert["action"],
                consequence_by_turn={0: reaction["action"], **{i: line for i, line in numbered.items() if i >= reveal}},
            ), ensure_ascii=False)
        )
    return ask(
        "Judge this as an independent continuity editor. Use only the original premise, original editing directions and "
        "what is actually said or seen in the submitted cut, not what the author may intend.",
        premise + "\nCut: " + json.dumps(dict(turns=result["turns"], shots=result["shots"]))
        + "\nDoes it keep the specific setup and roles, not just some of the nouns? "
        + consequence + "Does the audience see the payoff and a genuine listener reaction instead of exposition? "
        "Trace who actually performs the action and who the dialogue credits. Reject a decisive new "
        "prop or premise fact with no setup, or a button that merely describes the evidence shot. "
        "Cite literal excerpts, not your interpretation: setup_quote from a line before the insert "
        "(setup_turn is 1-based, or 0 for the opening setup action); insert_quote from the evidence "
        "action; consequence_quote from a line at or after the insert (consequence_turn is 1-based, "
        "or 0 for the final silent reaction). Use short exact spans that prove each step, or a whole "
        "short line. If you can't find support, mark the relevant check false. For a failed cut, give "
        "one specific note. Never invent or paraphrase an excerpt."
        + (" For sustains_one_conflict, reject unrelated sketches, repetitive filler or turns that reset the argument. "
           "One choice must create the next pressure; read the actual whole conversation, not just its ending." if timing.long_form else "")
        + (" Counterfactual review: remove the insert and everything the audience learns only from it. "
           + ("Name the choice most plausibly available before this action versus the new choice we actually see. "
            if mechanism == "character_choice" else
            "Name the outcome that would still follow from the opening versus what actually happens. ") +
           "If the same decision, action or finding still follows, or the cut doesn't establish a different "
           "alternative beforehand, set same_outcome_without_clue true and reject. "
           "Don't make up any motivating fact. Cite the consequence separately from the clue." if named else "")
        + cite_again,
        review_schema(timing, named=named), (470 if timing.long_form else 420) if named else
        (420 if timing.long_form else 370), .25, seed,
    )


def rewrite_line(turns, line, speaker, say, folder):
    """Return one replacement for a numbered line of an existing scene.

    The whole scene is context. The other lines, their speakers and any shot
    notes stay with the caller; this function only proposes spoken words.
    """
    turns = [(str(name), str(words)) for name, words in turns]
    if not 1 <= line <= len(turns) or turns[line - 1] != (speaker, say):
        raise ValueError("The chosen line does not match the scene.")
    scene = "\n".join(f"{i}. {name}: {words}"
                       for i, (name, words) in enumerate(turns, 1))
    words = len(say.split())
    system = (
        "You are the local dialogue writer. Rewrite exactly one line of an existing scene. "
        "Keep the speaker, the meaning and the continuity with the surrounding lines. "
        "Return only the replacement spoken words: no speaker name, label, quotation "
        "marks, notes, stage directions or explanation. Do not add another speaker."
    )
    prompt = (
        f"Scene, one line per turn:\n{scene}\n\n"
        f"Rewrite line {line} only, spoken by {speaker}. "
        f"The current words are: {say}\n"
        f"Use about {max(2, words)} words, one or two short sentences, and answer the "
        "lines before and after it. Do not repeat the other turns. "
        'Return JSON with one field, "say", for line ' + str(line) + "."
    )
    schema = _obj(say=dict(type="string", minLength=1, maxLength=200))
    with local(folder) as ask:
        value = ask(system, prompt, schema, 180, .5, 197)
    suggestion = value.get("say") if isinstance(value, dict) else None
    if not isinstance(suggestion, str):
        raise ValueError("The writer returned no usable line.")
    suggestion = suggestion.strip()
    if not suggestion or len(suggestion) > 200 or "\n" in suggestion or "\r" in suggestion \
            or suggestion.casefold().startswith(speaker.casefold() + ":"):
        raise ValueError("The writer returned an unusable replacement line.")
    if suggestion[:1] in {'"', "'", "\u201c", "\u2018"} and suggestion[-1:] in {'"', "'", "\u201d", "\u2019"}:
        suggestion = suggestion[1:-1].strip()
    if not suggestion or any(ord(char) < 32 for char in suggestion)             or any(re.match(re.escape(name) + r"\s*:", suggestion, re.I) for name, _ in turns):
        raise ValueError("The writer returned an unusable replacement line.")
    return suggestion


def write(idea, folder, *, cast=CAST, project_id='', bound_scene=None):
    def save(name, value):
        (folder / (name + ".json")).write_text(json.dumps(value, indent=2, ensure_ascii=False), encoding="utf8")

    # Project identity, not display names, selects the named writing route.
    named = bool(project_id) or cast != CAST
    brief = parse_brief(idea, cast=cast)
    if bound_scene is not None:
        from dataclasses import replace
        if __package__:
            from .scene_brief import verify
        else:
            from scene_brief import verify
        scene = verify(bound_scene)
        if (scene["mode"] == "staged" or scene["direction"] != brief.direction
                or (scene["mode"] == "authored" and scene["premise"] != brief.main)
                or (scene["mode"] == "automatic" and brief.main != "Surprise me.")):
            raise ValueError("The selected scene brief no longer matches the writing request.")
        brief = replace(brief, bound_scene=scene)
    request = dict(premise=brief.request_text, main_brief=brief.main, editing_direction=brief.direction,
                   requested_seconds=brief.target_seconds)
    if bound_scene is not None:
        request["scene_brief"] = scene
    if named:
        request["cast"] = list(cast)
    try:
        timing = choose_timing(55 if named and brief.target_seconds is None else brief.target_seconds)
        if timing.long_form and not _long_context_fits(brief, timing, cast):
            raise ValueError(f"The {timing.target}-second brief and full dialogue would exceed this writer's bounded context. "
                             "Use shorter directions or plan connected scenes in Production; no shorter take was substituted.")
    except ValueError as exc:
        save("request", request)
        result = dict(status="rejected", title="", turns=[], words=0, estimated_seconds=0,
                      requested_seconds=brief.target_seconds, issues=[str(exc)])
        save("script", result)
        return result
    save("request", dict(request, target_seconds=[timing.low, timing.high],
                         timing_profile="connected-long-scene" if timing.long_form else "compact-scene",
                         max_draft_tokens=timing.draft_tokens()))
    conventions = ""
    if brief.final_speaker:
        conventions += f" Give the last spoken line to {brief.final_speaker}."
    if brief.line_prefix:
        speaker, prefix = brief.line_prefix
        conventions += f" Each spoken {speaker} turn starts with the requested {prefix!r} as actual dialogue."
    premise = brief.for_writer()
    system = system_for(cast, named=named)
    direction = direction_for(cast[0], legacy=not named, solo=len(cast) == 1)
    sizing = timing.instruction(solo=len(cast) == 1)
    if named and timing.target is not None and 40 <= timing.target <= LONG_SCENE_THRESHOLD:
        whole_scene = os.environ.get("ODDTAKE_WRITER_MODE") == "whole-scene"
        if __package__:
            from .named_dialogue_write import script as write_segments
            if whole_scene:
                from .named_dialogue_whole import script as write_whole
        else:
            from named_dialogue_write import script as write_segments
            if whole_scene:
                from named_dialogue_whole import script as write_whole
        import sys
        with local(folder) as ask:
            if whole_scene:
                result = write_whole(ask, folder, brief, timing, cast, conventions, gate=sys.modules[__name__])
            else:
                result = write_segments(ask, folder, brief, timing, cast, conventions,
                                        gate=sys.modules[__name__], project_id=project_id)
        result["requested_seconds"] = timing.target
        save("script", result)
        return result
    feedback = ""
    previous_plan = None
    with local(folder) as ask:
        for attempt in range(2):
            try:
                plan = ask(system, premise + "\n" + sizing
                           + ("Plan only; no dialogue yet. Give the character's goal, the fact or assumption that "
                              "makes the opening choice reasonable, the visible observation or test and the different "
                              "action or conclusion it causes. " if len(cast) == 1 else
                              "Plan only; no spoken words yet. Name the concrete conflict, the rule one character "
                              "states, the voluntary action we see, and what the other character can now do differently. ") +
                           "The action must change the situation, not merely hint at someone's feelings. "
                           "A glance, a phone touch, or a pause is not a reversal on its own. "
                           + ("Name the different outcome that would follow without this evidence. " if named else "") +
                           "No new facts after the turn. No dialogue yet."
                           + (" Outline four to six connected beats. In each, a tactic causes a change in the stakes "
                              "that forces the next tactic in the same scene. Do not split the scene into separate stories." if timing.long_form else "") +
                           ("\nDo not reuse this rejected turn: " + str(previous_plan.get("visible_evidence", ""))
                            + "\nPrevious failure: " + feedback if isinstance(previous_plan, dict) and previous_plan else ""),
                           plan_schema(timing), 700 if timing.long_form else 320, .63, 101 + attempt)
            except json.JSONDecodeError:
                plan = {}
            save("plan" if not attempt else "plan2", plan)
            previous_plan = plan
            if timing.long_form and not _connected_outline(plan):
                feedback = "Build four to six connected changes of tactic. Each beat needs a distinct resulting change in the stakes."
                result = dict(status="rejected", title="", turns=[], words=0, estimated_seconds=0, issues=[feedback])
                continue
            prompt = (premise + "\nDevelopment notes (revise where needed): " + json.dumps(plan)
                      + "\n" + sizing + direction + conventions
                      + ( " Each line is at most nine words, most lines four to seven."
                         if not timing.long_form and not named else "")
                      + (" For the longer conversation, follow the connected beats within a single scene. "
                         "Change the issue or tactic as a consequence of its previous beat, not by jumping to a new topic. "
                         "Beats are writing structure, not separate shots. Vary reply lengths naturally, up to 12 words per line."
                         if timing.long_form else "")
                      + ("\nFix these specific problems from the previous draft: " + feedback if feedback else ""))
            try:
                draft = ask(system, prompt, draft_schema(timing, cast), timing.draft_tokens(), .56, 83 + attempt)
            except json.JSONDecodeError:
                draft = {}
            save(f"draft{attempt+1}", draft)
            result = assess(draft, timing, brief=brief, cast=cast)
            if not result["issues"]:
                try:
                    review = review_cut(ask, premise, result, 173 + attempt, timing, lead=cast[0], named=named)
                except json.JSONDecodeError:
                    review = None
                save(f"review{attempt+1}", review)
                result["issues"] = _review_issues(review, result, timing, named=named)
                if result["issues"]:
                    result["status"] = "rejected"
                    result.pop("shots", None)
                    result.pop("estimated_timing", None)
            if result["status"] == "draft":
                break
            feedback = " ".join(result["issues"])

    if timing.target is not None:
        result["requested_seconds"] = timing.target
    save("script", result)
    return result
