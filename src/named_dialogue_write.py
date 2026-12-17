"""Segmented named short-film writer.

Plan the physical test and both outcomes before dialogue. Each beat ends
at a different state. Generate only the next block, then assemble and
apply the same speech, timing, cast and counterfactual review gates.
"""
import hashlib
import json
import os
import re
import secrets
from collections import Counter
from difflib import SequenceMatcher


_ACTIONS = ("setup_action", "evidence_action", "listener_action")
_CAUSAL_FIELDS = ("initial_decision", "test_mechanism", "observation", "what_it_proves",
                  "actual_decision", "evidence_action", "payoff")
_PLAN_FIELDS = ("title", "initial_decision", "test_mechanism", "observation",
                "what_it_proves", "actual_decision", "setup_action", "evidence_action",
                "first_pressure", "second_pressure", "payoff")


def _text(maximum):
    return dict(type="string", minLength=1, maxLength=maximum)


def _obj(**fields):
    return dict(type="object", required=list(fields), properties=fields, additionalProperties=False)


_MECHANISMS = ("physical_test", "character_choice")
PLAN = _obj(mechanism=dict(type="string", enum=list(_MECHANISMS)),
            **{field: _text(70 if field == "title" else 275) for field in _PLAN_FIELDS})
_PLAN_COMMON = (
    "One continuous scene. Give all selected characters a playable part. State what the lead was about to do if nothing "
    "had changed, the specific turning action, what is actually visible, and the decision that changes. "
    "Establish the stake and plausible alternative before the turn. Keep props ordinary and already present. "
    "Choose the best mechanism for the brief: physical_test for a material diagnosis or demonstration; character_choice "
    "for interpersonal tension, comedy or an argument driven by a person's decision. For both, a viewer should "
    "understand the change without leaving the room or reading someone's mind. "
    "For physical_test, compare an expected reading with the actual one under the same conditions. "
    "Never infer timing from optics, causation from coincidence, or a mechanism from unexplained behavior. "
    "For character_choice, make a person choose to take a risk, own up to something specific, give up leverage, "
    "change a boundary or offer a concrete trade. The other person can respond differently without this proving what "
    "anyone secretly feels. Don't build on an ambiguous text, glance or accidental discovery. "
    "In the legacy-labelled test_mechanism field, put the actual test or the intentional choice, not a theory about "
    "what somebody meant. In what_it_proves put the new demonstrated fact or the changed option the choice creates. "
    "If the brief is vague, invent a concrete everyday situation fitting the cast. Keep requested genre and tone. "
    "Plan opening tactic, complication caused by that tactic, and what they physically do differently afterward. "
    "Keep who initiates any offer or decision specified by the brief. The turning action creates the new option; "
    "accepting it is the payoff, not the turning action. The evidence shot plays before the last dialogue block: "
    "show only the action that creates the new option and what it reveals, not the final decision being carried out. "
    "Do not replace the turning action with a glance, a bystander, or a reference to an unseen event. "
    "Finish the promised event inside the scene: the payoff shows the decision carried out, not a deadline, "
    "a promise to try later, or a request for another chance. "
    "Keep every field one short complete sentence except title and mechanism. For the visual actions describe "
    "visible decisions or observations rather than inner monologue."
)
_PLAN_AUDIT = {
    "physical_test": (
        "Look for a common alternative explanation or a contradiction between the control and the observation. "
        "Pushing a button and then getting what someone wanted is not proof of cause. "
        "Distinguish when an event actually occurred from whether it looked clear, bright, or centered. "
        "Don't grant a missing baseline, equipment feature or observation. If shown controls are not enough, set uncertain true. "
        "Physically possible means that the demonstrated diagnosis actually follows. Name the flaw or the exact comparison "
        "that rules out the strongest alternative."
    ),
    "character_choice": (
        "Judge a credible human decision, not a physics experiment. What did someone voluntarily do beyond a claim, hint, "
        "look or ambiguous message? Was there something real they risked or gave up? "
        "What new option, information or concrete commitment does that action give the other character? "
        "Do not require it to prove anyone's feelings. Require an observable decision that reasonably tips the next action, "
        "with an established alternative and a different end. Reject behavior that would already happen either way. "
        "Physically possible means the choice and response can actually occur as shown, not that it is logically inevitable."
    ),
}
PLAN_REVIEW = _obj(
    follows_brief=dict(type="boolean"), physically_possible=dict(type="boolean"),
    changes_decision=dict(type="boolean"), uncertain=dict(type="boolean"),
    cast_owns_resolution=dict(type="boolean"), note=_text(260),
)
ACTION = _obj(listener_action=_text(240))
_CHECKS = ("follows_brief", "physically_possible", "changes_decision")
_END = re.compile(r"""[.!?]["'”’]?$""")
_ACCIDENT = re.compile(
    r"\b(?:accidental(?:ly)?|by (?:accident|chance)|unintentionally|inadvertently|"
    r"without meaning to|happens? upon)\b", re.I
)
_WORD = re.compile(r"[^\W_]+(?:['’][^\W_]+)?", re.UNICODE)


def _tokens(text):
    return tuple(word.casefold() for word in _WORD.findall(text))


def echoes(a, b):
    """Detect repeated phrasing even if punctuation or a few words differ.
    Restrict comparison to full sentences, not deliberate short callbacks.
    """
    lhs, rhs = _tokens(a), _tokens(b)
    if min(len(lhs), len(rhs)) < 5:
        return lhs == rhs
    if lhs == rhs:
        return True
    unique = Counter(lhs) & Counter(rhs)
    return sum(unique.values()) >= 5 and SequenceMatcher(None, lhs, rhs, autojunk=False).ratio() >= .80


# Only explicit blank-canvas asks are scoped to novelty history. For a
# specific premise, repeating its setting and conflict is intentional.
_OPEN = re.compile(
    r"(?:(?:please )?(?:generate|create|make|write) (?:me )?)?"
    r"(?:something (?:good|interesting|surprising|cool)|surprise me|anything)[.!?]*",
    re.I,
)


def novelty_key(brief, project_id):
    if not project_id or brief.direction or not _OPEN.fullmatch(" ".join(brief.main.split())):
        return None
    return hashlib.sha256((project_id.casefold() + "\x00" + brief.main.casefold()).encode()).hexdigest()


def premise_signature(plan):
    return {key: plan[key].strip() for key in ("title", "setup_action", "initial_decision",
                                               "what_it_proves", "actual_decision")}


def concept_overlap(a, b):
    # Refuse repeat premise or mechanism even when the title/cast names differ.
    keys = ("setup_action", "initial_decision", "what_it_proves", "actual_decision")
    return sum(echoes(a[key], b[key]) for key in keys) >= 2


def recent_concepts(folder, key):
    if not key:
        return []
    recent = []
    try:
        # Keep this cheap and local to the same explicitly scoped prompt,
        # without collecting plan text from other projects.
        runs = sorted((p for p in folder.parent.glob("dialogue-script-*") if not p.is_symlink() and p.is_dir()),
                      key=lambda p: p.stat().st_mtime_ns, reverse=True)[:18]
    except OSError:
        return recent
    for run in runs:
        record = run / "novelty.json"
        if run == folder or record.is_symlink():
            continue
        try:
            if record.stat().st_size > 8192:
                continue
            doc = json.loads(record.read_text(encoding="utf-8"))
            if not isinstance(doc, dict) or doc.get("key") != key:
                continue
            signature = doc.get("signature")
            if isinstance(signature, dict) and set(signature) == {"title", "setup_action", "initial_decision",
                                                                 "what_it_proves", "actual_decision"} and all(
                isinstance(value, str) and len(value) <= 275 for value in signature.values()
            ):
                recent.append(signature)
                if len(recent) == 3:
                    break
        except (OSError, ValueError):
            continue
    return recent


def valid_plan(plan):
    return (isinstance(plan, dict)
            and plan.get("mechanism") in _MECHANISMS
            and all(isinstance(plan.get(field), str) and plan[field].strip() for field in _PLAN_FIELDS)
            and _tokens(plan["initial_decision"]) != _tokens(plan["actual_decision"]))


def _causal_plan_changed(before, after):
    """Formatting and title changes do not repair a rejected story."""
    return any(_tokens(before[field]) != _tokens(after[field]) for field in _CAUSAL_FIELDS)


def _beat_word_range(count, remaining, beats_left):
    """Keep the suggested range coherent even if prior beats ran long or short."""
    lower, upper = count * 4, count * 12
    goal = max(lower, min(upper, round(remaining / beats_left)))
    return max(lower, goal - 4), min(upper, goal + 4)


def _normalize_plan_punctuation(plan):
    # These are internal text fields, not lines of dialogue. The story review
    # still checks what the plan shows and whether the decision actually changes.
    normalized = dict(plan)
    for field in ("test_mechanism", "observation", *_ACTIONS[:2]):
        value = plan[field].strip()
        normalized[field] = value if _END.search(value) else value + "."
    return normalized


def _accidental_choice(plan):
    return plan["mechanism"] == "character_choice" and any(
        _ACCIDENT.search(plan[key]) for key in ("test_mechanism", "evidence_action")
    )


def _review_story(ask, save, label, premise, candidate, seed, timing, cast, plan, gate, extra=None):
    if extra is None:
        audit_premise = premise
    else:
        audit_premise = (
            premise + "\nThe final cut contains this additional exchange: "
            + json.dumps(extra, ensure_ascii=False)
            + "\nConfirm those specific additions create a practical new obstacle, concrete commitment "
              "or next action. Reject them as filler if they just repeat a point or can be removed with no "
              "lost change in action, commitment or conditions. Keep the original turning action and ending."
        )
    try:
        review = gate.review_cut(ask, audit_premise, candidate, seed, timing, lead=cast[0],
                                 named=True, mechanism=plan["mechanism"])
    except json.JSONDecodeError:
        review = None
    save(label, review)
    issues = gate._review_issues(review, candidate, timing, named=True)
    witness = review.get("witness") if isinstance(review, dict) else None
    if issues and isinstance(witness, dict) and issues == gate._witness_issues(witness, candidate):
        try:
            rereview = gate.review_cut(ask, audit_premise, candidate, seed + 1009, timing, lead=cast[0],
                                       named=True, mechanism=plan["mechanism"], retry_citations=True)
        except json.JSONDecodeError:
            rereview = None
        save(label + "-citation-retry", rereview)
        if rereview is not None:
            return gate._review_issues(rereview, candidate, timing, named=True)
    return issues


OUTCOME_AUDIT = _obj(outcome_completed=dict(type="boolean"), timeline_consistent=dict(type="boolean"),
                     consequence_turn=dict(type="integer"),
                     consequence_quote=dict(type="string", maxLength=100), note=_text(180))
_MISSING_OUTCOME = "The requested outcome is not shown in the ending."


_REPEATED_VISUAL = _obj(duplicate_resolution=dict(type="boolean"), earlier_quote=_text(180),
                        later_quote=_text(180))
_TRIVIAL_PHRASE_EDGE = frozenset("a an and as at but by for from he her his in is it of on or she that the their them then this to was with".split())


def _shared_visual_phrase(left, right):
    def phrases(text):
        words = re.findall(r"\b\w+\b", text.casefold())
        return {tuple(words[i:i + 3]) for i in range(len(words) - 2)
                if words[i] not in _TRIVIAL_PHRASE_EDGE and words[i + 2] not in _TRIVIAL_PHRASE_EDGE}
    return phrases(left) & phrases(right)


def _duplicated_resolution(ask, save, label, evidence, reaction, seed, gate):
    shared = _shared_visual_phrase(evidence, reaction)
    if not shared:
        return False
    try:
        decision = ask(
            "Compare these two short visual shots literally. Detect the same completed action shown as a new event twice.",
            f"Earlier shot: {evidence}\nFinal shot: {reaction}\n"
            "Do BOTH shots visibly perform the same one-time outcome, rather than one only preparing for or "
            "acknowledging it? If yes, set duplicate_resolution true and copy the exact action words from each shot. "
            "If the shots depict different events, set false and leave the quotations blank.",
            _REPEATED_VISUAL, 230, .15, seed,
        )
    except json.JSONDecodeError:
        decision = None
    save(label, decision)
    if not isinstance(decision, dict) or decision.get("duplicate_resolution") is not True:
        return False
    earlier, later = decision.get("earlier_quote"), decision.get("later_quote")
    # Use up to the whole action from each shot; an unsupported claim, or a
    # pair of unrelated quotes, cannot veto a scene.
    def literal(span, source):
        return isinstance(span, str) and (span.strip() == source.strip() or gate._comes_from(span, source))
    return (literal(earlier, evidence) and literal(later, reaction)
            and bool(shared & _shared_visual_phrase(earlier, later)))


def _outcome_issues(ask, save, label, premise, candidate, seed, gate):
    """Independently verify the brief's ending against the unchanged cut."""
    setup, evidence, _, reaction = candidate["shots"]
    numbered = {i: row for i, row in enumerate(candidate["turns"], 1)}
    reveal = evidence["before_turn"]
    if _duplicated_resolution(ask, save, label + "-visual-pair", evidence["action"], reaction["action"], seed, gate):
        return ["The evidence shot and the ending both perform the same final action. "
                "Show the cause first and the resolution once, after it."]
    timeline = [{"when": "before dialogue turn 1", "visual": setup["action"]}]
    for n, line in numbered.items():
        if n == reveal:
            timeline.append({"when": f"before dialogue turn {n}", "visual": evidence["action"]})
        timeline.append({"turn": n, "dialogue": line})
    timeline.append({"when": f"after dialogue turn {len(numbered)}", "visual": reaction["action"]})
    try:
        decision = ask(
            "Audit the last event as a literal continuity checker. The brief says what is wanted, not what happened.",
            premise + "\nFinished cut in exact playback order: " + json.dumps(timeline, ensure_ascii=False)
            + "\nFirst verify cause and consequence in actual playback order. Each visual plays at its listed position. "
              "Set timeline_consistent false if a shot depicts the completed resolution before a later necessary "
              "handoff, discovery, authorization or other prerequisite, or if a one-time event is depicted as "
              "new twice. A later acknowledgment, confirmation or recap of a completed event is fine. "
              "Check the actual actions and who has each object, rather than only the stated intention. "
              "If out of order, identify the later prerequisite and the earlier action in note. "
              "Then identify what the brief expects to have happened by the end. If no ending is explicit, "
              "identify the decision or consequence that would resolve the actual conflict. "
              "Then check whether we see or hear it actually take effect in this cut, after the turning action. "
              "A spoken decision that settles the conflict can count; another attempt, intended action, "
              "pending deadline, motion toward acting, or reacting to the clue does not establish that it happened. "
              "Do not give credit for an ending that isn't in the supplied cut. If missing, set outcome_completed false, "
              "consequence_turn to 0, consequence_quote to an empty string, and name the missing outcome in note. "
              "If present, cite the exact words from a numbered line at or after the turning action or from the final action "
              "(consequence_turn=0). Quote the consequence itself, not the setup, clue or general reaction.",
            OUTCOME_AUDIT, 360, .28, seed,
        )
    except json.JSONDecodeError:
        decision = None
    save(label, decision)
    if not isinstance(decision, dict) or type(decision.get("outcome_completed")) is not bool:
        return ["Could not verify that the requested ending happened in this cut."]
    if decision["outcome_completed"] is False:
        note = decision.get("note")
        return [_MISSING_OUTCOME
                + (" " + note.strip()[:180] if isinstance(note, str) and note.strip() else "")]
    if decision.get("timeline_consistent") is not True:
        note = decision.get("note")
        return ["The ending audit could not confirm the order of the cause and consequence."
                + (" " + note.strip()[:180] if isinstance(note, str) and note.strip() else "")]
    turn = decision.get("consequence_turn")
    if type(turn) is not int or (turn != 0 and not reveal <= turn <= len(numbered)):
        return ["The ending audit did not cite literal evidence from after the turning action."]
    quote = decision.get("consequence_quote")
    source = numbered[turn]["say"] if turn else reaction["action"]
    if not gate._comes_from(quote, source) or gate._comes_from(quote, evidence["action"]):
        return ["The ending audit did not cite literal evidence of the outcome distinct from the clue."]
    return []


def _hold(candidate, issues):
    return {key: value for key, value in dict(candidate, status="rejected", issues=issues).items()
            if key not in ("shots", "estimated_timing")}


def _check_block(rows, count, speakers, previous, phase, solo, gate):
    if not isinstance(rows,list) or len(rows)!=count:
        return f"Return exactly {count} turns.",None
    if any(not isinstance(row,dict) or not isinstance(row.get("speaker"),str)
           or row["speaker"] not in speakers or not isinstance(row.get("say"),str)
           or not row["say"].strip() for row in rows):
        return "Use selected speakers and complete spoken words only.",None
    projected=[*previous,*rows]
    offset=len(previous)
    for j,row in enumerate(rows):
        say=row["say"].strip()
        if not _END.search(say):
            return "Finish this spoken line with punctuation.",j
        if issue:=gate.spoken_turn_issue(say):
            return issue,j
        if any(echoes(say,prior["say"]) for prior in projected[:offset+j]):
            return "This line echoes an earlier line. Move to a new decision or reaction.",j
        if not solo and offset+j>0 and not (phase in (1, 2) and j==0) and projected[offset+j-1]["speaker"]==row["speaker"]:
            # An impossible speaker order cannot be repaired by rewriting their words.
            return "Switch speakers instead of repeating a speaker inside this beat.",None
    return "",None


def _repair_block_line(exchange,label,premise,narrator,rows,j,detail,previous,seed):
    row=rows[j]
    payload={"premise":premise,"issue":detail,"turn":j+1,"speaker":row["speaker"],"earlier":previous[-3:],"block":rows}
    repaired=exchange(label,narrator,
        "Edit only the cited dialogue line. Keep its speaker, facts, intention and all surrounding lines. "
        "Return the spoken replacement only, roughly the same length and with complete punctuation. No names as labels, "
        "stage notes or explanation. Make it sound like that character in this exact exchange.\n"+
        json.dumps(payload,ensure_ascii=False),_obj(say=_text(240)),120,.36,seed)
    if not isinstance(repaired,dict) or set(repaired)!={"say"} or not isinstance(repaired["say"],str):
        return rows
    replacement = repaired["say"].strip()
    if not replacement or replacement == row["say"].strip():
        return rows
    # Compare against both already accepted exchanges and the whole current one.
    if (any(echoes(replacement, turn["say"]) for turn in previous)
            or any(n != j and echoes(replacement, turn["say"]) for n, turn in enumerate(rows))):
        return rows
    return [dict(turn,say=replacement) if n==j else turn for n,turn in enumerate(rows)]


def script(ask, folder, brief, timing, cast, conventions, *, gate, project_id=""):
    def save(name, value):
        (folder / (name + ".json")).write_text(json.dumps(value, indent=2, ensure_ascii=False), encoding="utf-8")

    explicit_seed = os.environ.get("ODDTAKE_WRITER_SEED")
    if explicit_seed is None:
        run_seed = secrets.randbelow(2_000_000_000)
    elif not re.fullmatch(r"[0-9]{1,10}", explicit_seed) or int(explicit_seed) >= 2_000_000_000:
        raise ValueError("Invalid local writing seed")
    else:
        run_seed = int(explicit_seed)
    save("writer-seed", {"seed": run_seed, "replay": explicit_seed is not None})

    def exchange(label, system, prompt, schema, budget, temperature, offset):
        try:
            value = ask(system, prompt, schema, budget, temperature, run_seed + offset)
        except json.JSONDecodeError:
            value = {}
        save(label, value)
        return value

    def rejected(issues):
        return dict(status="rejected", title="", turns=[], words=0, estimated_seconds=0, issues=issues)

    solo = len(cast) == 1
    # This route is already scoped; cast labels must never select legacy defaults.
    narrator = gate.system_for(cast, named=True)
    premise = brief.for_writer()
    feedback = ""
    result = rejected(["Could not plan a physically sound scene."])
    length = max(timing.min_turns, min(timing.max_turns, round(timing.target / 3)))
    counts = [length // 3 + (i < length % 3) for i in range(3)]
    expected_words = round((timing.target - 2.35 - .20 * (length - 1)) * 2.85)
    history_key = novelty_key(brief, project_id)
    prior_concepts = recent_concepts(folder, history_key)
    prior_failure = None
    prior_readable = None

    def review_plan(plan, label, offset):
        return exchange(
            label, "You are a skeptical story editor. Don't fill gaps with invented facts.",
            premise + "\nSelected characters: " + json.dumps(cast, ensure_ascii=False)
            + "\nExact plan: " + json.dumps(plan, ensure_ascii=False)
            + "\nUse this specific mechanism's standard: " + _PLAN_AUDIT[plan["mechanism"]]
            + " If the plan forces a mechanism that doesn't fit the brief, or drops a selected character, "
              "set follows_brief false and name the mismatch, including if the wrong person makes a specified offer. "
              "Compare the proposed evidence shot to the exact turning action: if the shot only shows a bystander, "
              "a gesture, or someone deciding after an unshown event, it does not demonstrate the turn. "
              "Set changes_decision false if the brief's promised event is left for later, or the payoff just restates "
              "a willingness to try. Identify exactly what causes the shift or what is missing. "
              "Set cast_owns_resolution false only if a person not in the selected characters resolves the central "
              "conflict for them. Identify that person's action in your note. Match identity, not job title: a manager "
              "or supervisor who is a selected character is not an outsider. Mentioning another person is not enough.",
            PLAN_REVIEW, 270, .13, offset,
        )

    def approved(proof):
        return (isinstance(proof, dict) and all(proof.get(key) is True for key in _CHECKS)
                and proof.get("uncertain") is False and proof.get("cast_owns_resolution") is not False)

    def repair_direction(proof):
        if not isinstance(proof, dict) or proof.get("uncertain") is not False:
            return ""
        if proof.get("cast_owns_resolution") is False:
            return ("Remove the unselected person who settles the conflict. Have the selected characters "
                    "earn the outcome through their own actions.")
        if (proof.get("changes_decision") is False and proof.get("follows_brief") is True
                and proof.get("physically_possible") is True):
            return ("Make the lead's original decision and different final action visible. "
                    "Replace the failed turning action, evidence, or payoff as needed; don't repeat the rejected plan. "
                    "Show what the characters actually do by the end, not another chance, deadline, or promise.")
        return ""

    for take in range(2):
        plan = exchange(
            f"scene-plan-{take+1}", narrator,
            premise + "\nPlan why the decision changes, not the dialogue. " + _PLAN_COMMON
            + ("\nPrior attempt failed: " + feedback if feedback else "")
            + ("\nDiscard this mechanism from the rejected plan: " + prior_failure if prior_failure else "")
            + ("\nThese plots were recently used for this blank-canvas prompt. Choose a different setting, "
               "conflict, and payoff, not the same story with a new title: "
               + json.dumps(prior_concepts, ensure_ascii=False) if prior_concepts else ""),
            PLAN, 680, .49, 121 + take,
        )
        if not valid_plan(plan):
            feedback = "Write shorter complete sentences. Include the exact test, observation and different decisions."
            result = rejected([feedback])
            continue

        plan = _normalize_plan_punctuation(plan)
        if _accidental_choice(plan):
            prior_failure = plan["test_mechanism"]
            feedback = "An accidental reveal is not a character choice. Give someone a deliberate, observable action that changes the other person's options."
            result = rejected([feedback])
            continue

        signature = premise_signature(plan)
        if any(concept_overlap(signature, old) for old in prior_concepts):
            feedback = "This repeats a recent premise and mechanism. Choose a genuinely different situation and payoff."
            result = rejected([feedback])
            continue

        proof = review_plan(plan, f"scene-plan-review-{take+1}", 171 + take)
        direction = repair_direction(proof) if not approved(proof) else ""
        if direction:
            issue = proof.get("note", "")
            repaired = exchange(
                f"scene-plan-repair-{take+1}", narrator,
                premise + "\nPlan why the decision changes, not the dialogue. " + _PLAN_COMMON
                + "\nRepair this same plan. Keep the premise, selected cast and mechanism type. "
                + direction + "\nRejected plan: " + json.dumps(plan, ensure_ascii=False)
                + "\nReview note: " + (issue if isinstance(issue, str) else ""),
                PLAN, 680, .49, 201 + take,
            )
            if valid_plan(repaired) and repaired["mechanism"] == plan["mechanism"]:
                repaired = _normalize_plan_punctuation(repaired)
                repaired_signature = premise_signature(repaired)
                if (_causal_plan_changed(plan, repaired)
                        and not _accidental_choice(repaired)
                        and not any(concept_overlap(repaired_signature, old) for old in prior_concepts)):
                    repaired_proof = review_plan(repaired, f"scene-plan-repair-review-{take+1}", 211 + take)
                    if approved(repaired_proof):
                        plan, signature = repaired, repaired_signature
                    proof = repaired_proof
        if not approved(proof):
            issue = proof.get("note", "") if isinstance(proof, dict) else ""
            prior_failure = plan["test_mechanism"]
            feedback = (("The proposed test must actually demonstrate the inference. " if plan["mechanism"] == "physical_test"
                         else "The turn must be an observable choice that gives the other character a credible new option. ")
                        + (issue if isinstance(issue, str) else ""))
            result = rejected([feedback.strip()])
            continue

        turns = []
        allowed_speakers = set(cast)
        event = "physical test and observation" if plan["mechanism"] == "physical_test" else "new character choice"
        phases = (
            f"OPENING: The {event} has not happened. Establish the initial decision, show who opposes it and try {plan['first_pressure']}",
            f"COMPLICATION: The {event} still has not happened. The opening tactic caused this new pressure: {plan['second_pressure']}",
            f"PAYOFF: The turning action just happened on screen: {plan['evidence_action']} Do not narrate it. Show what's different now: {plan['payoff']}",
        )
        for i, count in enumerate(counts):
            remaining = expected_words - sum(len(turn["say"].split()) for turn in turns)
            lo, hi = _beat_word_range(count, remaining, 3 - i)
            needed = [name for name in cast if name not in {turn["speaker"] for turn in turns}]
            schema = _obj(turns=dict(type="array", minItems=count, maxItems=count,
                                    items=_obj(speaker=dict(type="string", enum=list(cast)), say=_text(240))))
            detail = ""
            # A bounded final-beat recovery keeps accepted setup and dialogue.
            for correction in range(3 if i == 2 else 2):
                block = exchange(
                    f"scene-{take+1}-beat-{i+1}-draft-{correction+1}", narrator,
                    premise + "\nFacts available to the actors in this beat: " + json.dumps(
                        {"initial_decision": plan["initial_decision"], "setup_action": plan["setup_action"],
                         **({"action_still_to_come": plan["test_mechanism"]} if i == 1 and plan["mechanism"] == "physical_test" else {}),
                         **({k: plan[k] for k in ("observation", "what_it_proves", "actual_decision")} if i == 2 else {})},
                        ensure_ascii=False)
                    + f"\n{i+1}/3 {phases[i]}"
                    + (" The brief describes the whole scene; its ending is not available in this block. "
                       "Do not grant, accept, announce, or act on the final decision before the turning action."
                       if i < 2 else " Finish with the consequence actually taking place in this scene. "
                       "Don't end on an unanswered question, a renewed deadline, or a promise to do it later.")
                    + f"\nWrite only this block, exactly {count} new spoken lines, about {lo}-{hi} words in total. "
                    "Vary turn length naturally; balance longer replies with shorter ones to fit the block. "
                    "Mostly 6–10 words per line, normal spaces between words and complete punctuation. "
                    "Don't put movement, camera or editing directions in speech. Give each line a purpose, "
                    "and don't start the scene again or paraphrase any earlier line. "
                    + ("Let the same voice move through distinct thoughts. " if solo else
                       "Switch speaker within the block. The first turn may continue the previous speaker. ")
                    + (f"The final block still needs speaking lines for: {', '.join(needed)}. " if i == 2 and needed
                       else f"Give these not-yet-heard actors useful lines: {', '.join(needed)}. " if needed else "")
                    + ("Only the following lines have happened so far; continue directly after them:\n"
                       + json.dumps(turns, ensure_ascii=False) if turns else "")
                    + ("\nUser speech requirements: " + conventions
                       if conventions and i == 2 else "")
                    + ("\nCorrect this exact fault: " + detail if detail else "")
                    + ("\nKeep the earlier blocks unchanged. Write a new payoff exchange, not a recap. "
                       "Use only the selected cast. Give each reply a different purpose and show the "
                       "decision taking effect before the final exchange ends."
                       + ("" if solo else " Use a different speaker on every adjacent pair of lines in this block.")
                       if correction == 2 else ""),
                    schema, 470, .58 - .12 * correction, 220 + 17 * take + 3 * i + correction,
                )
                rows = block.get("turns", []) if isinstance(block, dict) else []
                detail, bad_line = _check_block(rows,count,allowed_speakers,turns,i,solo,gate)
                line_repairs = set()
                while detail and bad_line is not None and bad_line not in line_repairs and len(line_repairs) < 2:
                    # An echo or another invalid answer does not consume the
                    # line's repair slot or replace the accepted dialogue.
                    target = bad_line
                    for attempt in range(3):
                        stem = f"scene-{take+1}-beat-{i+1}-line-{target+1}-repair"
                        if attempt or correction:
                            stem += f"-{correction+1}-{attempt+1}"
                        fault = detail
                        if attempt:
                            fault += " The last replacement was unusable. Rewrite the cited line with different, complete spoken words."
                        alternative = _repair_block_line(
                            exchange, stem, premise, narrator, rows, target, fault, turns,
                            320 + 80*take + 24*i + 8*correction + 3*len(line_repairs) + attempt,
                        )
                        if alternative is rows:
                            continue
                        next_detail, next_line = _check_block(alternative,count,allowed_speakers,turns,i,solo,gate)
                        if next_detail and (next_line is None or next_line <= target):
                            continue
                        rows, detail, bad_line = alternative, next_detail, next_line
                        line_repairs.add(target)
                        break
                    else:
                        break
                if not detail:
                    turns.extend(rows)
                    break
            if detail:
                feedback = f"Beat {i+1}: {detail}"
                result = rejected([feedback])
                break
        if len(turns) != length:
            if turns and (prior_readable is None or len(turns) > len(prior_readable["turns"])):
                seconds, _ = gate.estimate(turns, None)
                prior_readable = dict(result, title=plan["title"], turns=turns,
                                      words=sum(len(t["say"].split()) for t in turns),
                                      estimated_seconds=seconds)
            continue

        final = turns[-1]["speaker"]
        listener = list(cast) if solo else [name for name in cast if name != final]
        reaction_prompt = (
            "Write only the last silent physical action. Start with one of "
            + json.dumps(listener, ensure_ascii=False) + ". It should show the changed decision and a small reaction "
            "without spoken words or new props. One complete sentence of 10-16 words. "
            "Before the test: " + plan["initial_decision"] + "\nAfter the test: " + plan["actual_decision"]
            + "\nLast spoken line: " + json.dumps(turns[-1], ensure_ascii=False)
        )
        reaction = exchange(f"scene-{take+1}-reaction", narrator, reaction_prompt, ACTION, 121, .46, 290 + take)
        cut = dict(title=plan["title"], turns=turns, setup_action=plan["setup_action"],
                   evidence_action=plan["evidence_action"], reveal_before_turn=sum(counts[:2]) + 1,
                   listener_action=reaction.get("listener_action") if isinstance(reaction, dict) else None)
        continuation = counts[0] + 1  # Trusted assembly index, not part of the model reply.
        def assess_cut(draft):
            return gate.assess(draft, timing, brief=brief, cast=cast, continuation_before_turn=continuation, pace_by_scene=True)

        result = assess_cut(cut)
        _, reaction_issues = gate.listener_reaction(cast, final, cut["listener_action"])
        if reaction_issues:
            repaired = exchange(
                f"scene-{take+1}-reaction-repair", narrator,
                reaction_prompt + "\nCorrect only the listener action. Do not rewrite dialogue. "
                + " ".join(reaction_issues),
                ACTION, 121, .25, 295 + take,
            )
            if isinstance(repaired, dict) and isinstance(repaired.get("listener_action"), str):
                action = repaired["listener_action"].strip()
                # A missing full stop is formatting, unlike a clipped dash or ellipsis.
                # The normal assessor and story review still judge the action itself.
                if re.search(r"\w$", action):
                    action += "."
                cut["listener_action"] = action
                result = assess_cut(cut)
        save(f"draft{take+1}", cut)
        if not result["issues"]:
            issues = _review_story(ask, save, f"review{take+1}", premise, result, run_seed + 310 + take,
                                  timing, cast, plan, gate)
            if not issues:
                issues = _outcome_issues(ask, save, f"outcome-review{take+1}", premise, result,
                                         run_seed + 420 + take, gate)
                if issues and issues[0].startswith(_MISSING_OUTCOME):
                    start = cut["reveal_before_turn"] - 1
                    earlier = turns[:start]
                    ending = turns[start:]
                    reply = exchange(
                        f"ending-repair-{take+1}", narrator,
                        premise + "\nThe final exchange left this outcome unfinished: " + issues[0]
                        + "\nThe opening and turning shot are locked. Continue from their actual state: "
                        + json.dumps(dict(turns=earlier, turning_action=cut["evidence_action"]), ensure_ascii=False)
                        + "\nPlanned payoff: " + plan["payoff"]
                        + "\nReplace these spoken lines in the same speaker order: "
                        + json.dumps(ending, ensure_ascii=False)
                        + "\nKeep roughly the same spoken length. Let the characters carry out their decision "
                          "and show the resulting change. End on a specific consequence the audience can hear or see. "
                          "Use only established people and objects. Don't repeat the turning action or insert a future "
                          "promise. Put actions in the silent final shot, outside the spoken lines. Start that shot "
                          "with one of " + json.dumps(listener, ensure_ascii=False) + ". " + conventions,
                        _obj(lines=dict(type="array", minItems=len(ending), maxItems=len(ending), items=_text(240)),
                             listener_action=_text(240)),
                        520, .32, 500 + take,
                    )
                    lines = reply.get("lines") if isinstance(reply, dict) else None
                    if (isinstance(lines, list) and len(lines) == len(ending)
                            and all(isinstance(line, str) for line in lines)):
                        revised_ending = [dict(turn, say=line.strip()) for turn, line in zip(ending, lines)]
                        fault, _ = _check_block(revised_ending, len(ending), allowed_speakers, earlier, 2, solo, gate)
                        if not fault:
                            revised_cut = dict(cut, turns=earlier + revised_ending,
                                               listener_action=reply.get("listener_action"))
                            revised = assess_cut(revised_cut)
                            if not revised["issues"]:
                                repair_issues = _review_story(
                                    ask, save, f"ending-repair-review-{take+1}", premise, revised,
                                    run_seed + 510 + take, timing, cast, plan, gate,
                                )
                                if not repair_issues:
                                    repair_issues = _outcome_issues(
                                        ask, save, f"ending-repair-outcome-{take+1}", premise, revised,
                                        run_seed + 520 + take, gate,
                                    )
                                if not repair_issues:
                                    result, issues = revised, []
            if issues:
                result = _hold(result, issues)
        if result["status"] == "draft":
            if history_key:
                save("novelty", {"key": history_key, "signature": signature})
            break
        if result["turns"]:
            prior_readable = result
        prior_failure = plan["test_mechanism"]
        feedback = " ".join(result["issues"])
    if result["status"] == "rejected" and prior_readable and len(prior_readable["turns"]) > len(result["turns"]):
        return dict(prior_readable, status="rejected", shots=[])
    return result
