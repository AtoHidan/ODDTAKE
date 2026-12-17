"""Opt-in whole-scene writer for compact named projects."""

import json
import secrets
from dataclasses import replace

if __package__:
    from .named_dialogue_write import _hold, _obj, _outcome_issues, _review_story, _text
else:
    from named_dialogue_write import _hold, _obj, _outcome_issues, _review_story, _text


def _parse(text, cast):
    """Read a screenplay without letting a second model remake its ending."""
    if not isinstance(text, str):
        return None
    names = {name.casefold(): name for name in cast}
    cut = {"turns": []}
    phases = ("title", "mechanism", "open", "clue", "end")
    phase = 0
    aliases = {"setup_action": "open", "evidence_action": "clue", "listener_action": "end",
               "opening action": "open", "turning action": "clue", "final action": "end"}
    action_fields = {"open": "setup_action", "clue": "evidence_action", "end": "listener_action"}
    last_action = None
    action_labels = set()
    for raw in text.strip().splitlines():
        row = raw.strip()
        if not row or row in ("```", "```text"):
            continue
        # Formatting the labels in Markdown doesn't change the screenplay.
        if row.startswith("**") and row.endswith("**"):
            row = row[2:-2].strip()
        label, sep, body = row.partition(":")
        label, body = label.strip(), body.strip()
        if label.startswith("**") and label.endswith("**"):
            label = label[2:-2].strip()
        elif label.startswith("**") and body.startswith("**"):
            label, body = label[2:].strip(), body[2:].strip()
        label = label.casefold()
        if not sep or not body:
            return None
        # Some engines emit both the action field name and the screenplay tag.
        # Keep distinct bits of the same shot in order, never regenerate them.
        kind = aliases.get(label, label)
        if last_action == kind and label not in action_labels:
            field = action_fields[kind]
            if body.casefold() != cut[field].casefold():
                cut[field] += " " + body
            action_labels.add(label)
            continue
        if phase == len(phases):
            return None
        last_action = None
        if kind == phases[phase]:
            label_from_reply, label = label, kind
            phase += 1
            if label in action_fields:
                last_action, action_labels = label, {label_from_reply}
            if label == "title":
                cut["title"] = body
            elif label == "mechanism":
                cut["mechanism"] = {"test": "physical_test", "choice": "character_choice"}.get(body.casefold())
                if not cut["mechanism"]:
                    return None
            elif label == "open":
                cut["setup_action"] = body
            elif label == "clue":
                cut["evidence_action"] = body
                cut["reveal_before_turn"] = len(cut["turns"]) + 1
            else:
                cut["listener_action"] = body
        elif phase in (3, 4) and label in names:
            cut["turns"].append({"speaker": names[label], "say": body})
        else:
            return None
    if phase == len(phases) and cut["reveal_before_turn"] <= len(cut["turns"]):
        return cut
    return None


def _join_continuations(cut):
    """Join adjacent remarks from one speaker only within the same shot."""
    reveal = cut.get("reveal_before_turn")
    if type(reveal) is not int or not 1 <= reveal <= len(cut["turns"]):
        return cut
    turns = []
    new_reveal = reveal
    for i, row in enumerate(cut["turns"], 1):
        if not isinstance(row, dict) or not isinstance(row.get("say"), str) or not row["say"].strip():
            return cut
        if i == reveal:
            new_reveal = len(turns) + 1
        if (i != reveal and turns and row.get("speaker") == turns[-1].get("speaker")
                and row["say"].strip() != turns[-1]["say"].strip()):
            turns[-1] = dict(turns[-1], say=turns[-1]["say"].rstrip() + " " + row["say"].lstrip())
        else:
            turns.append(row)
    return dict(cut, turns=turns, reveal_before_turn=new_reveal)


def _trim(cut, estimate, high, exchange, narrator):
    """Shorten the lead-in only; preserve the clue, ending and playback order."""
    turns = cut["turns"]
    reveal = cut["reveal_before_turn"]
    if estimate <= high or type(reveal) is not int or not 3 <= reveal <= len(turns):
        return cut
    # Keep the last setup line as the immediate bridge to the visual insert.
    count = reveal - 2
    editable = turns[:count]
    available = sum(len(row["say"].split()) for row in editable)
    trim_goal = max(count * 3, available - round((estimate - high) * 2.5))
    schema = _obj(lines=dict(type="array", minItems=count, maxItems=count,
                             items=_text(240)))
    reply = exchange(
        "whole-scene-trim", narrator,
        "Shorten these opening replies so the whole scene can play faster. "
        "Return the same number of lines, with the same speakers in the same order. "
        "Return spoken words only. Aim for about " + str(trim_goal) + " words across these lines. "
        "Preserve every fact, decision and reason to act. Cut redundant phrasing first. "
        "Keep short lines unchanged. Keep transitions into the uneditable lines natural. "
        "Do not touch the on-screen turning action or the ending."
        + "\nEditable opening: " + json.dumps(editable, ensure_ascii=False)
        + "\nUneditable continuation: " + json.dumps(turns[count:], ensure_ascii=False),
        schema, 750, .25, 30)
    lines = reply.get("lines") if isinstance(reply, dict) else None
    if not isinstance(lines, list) or len(lines) != count:
        return cut
    if any(not isinstance(line, str) or not line.strip()
           or len(line.split()) > len(old["say"].split())
           for old, line in zip(editable, lines)):
        return cut
    if sum(len(line.split()) for line in lines) >= sum(len(old["say"].split()) for old in editable):
        return cut
    return dict(cut, turns=[dict(old, say=line.strip()) for old, line in zip(editable, lines)]
                + turns[count:])


def _rough_shots(cut, turn_count):
    shots = []
    for field, framing, position, number in (
        ("setup_action", "opening", "before_turn", 1),
        ("evidence_action", "evidence_insert", "before_turn", cut.get("reveal_before_turn")),
        ("listener_action", "final_action", "after_turn", turn_count),
    ):
        action = cut.get(field)
        if not isinstance(action, str) or not action.strip() or len(action) > 4000:
            continue
        shot = {"framing": framing, "action": action.strip()}
        if type(number) is int and 1 <= number <= turn_count:
            shot[position] = number
        shots.append(shot)
    return shots


def script(ask, folder, brief, timing, cast, conventions, *, gate):
    def save(name, value):
        (folder / (name + ".json")).write_text(json.dumps(value, indent=2, ensure_ascii=False),
                                              encoding="utf-8")

    def exchange(label, system, prompt, schema, budget, temperature, offset):
        try:
            value = ask(system, prompt, schema, budget, temperature, seed + offset)
        except json.JSONDecodeError:
            value = None
        save(label, value)
        return value

    def assess(cut):
        return gate.assess(cut, draft_timing, brief=brief, cast=cast, pace_by_scene=True,
                           allow_final_speaker_action=True)


    def keep_rough(result, cut):
        if result["status"] != "rejected" or not result["turns"]:
            return result
        # No approved timing or shot assignments travel with a rough draft.
        return dict(result, shots=_rough_shots(cut, len(result["turns"])))

    def verify(result, mechanism, label, offset):
        issues = _review_story(ask, save, label + "-review", premise, result, seed + offset,
                               timing, cast, {"mechanism": mechanism}, gate)
        if not issues:
            issues = _outcome_issues(ask, save, label + "-outcome", premise, result,
                                     seed + offset + 1, gate)
        return _hold(result, issues) if issues else result

    # This route is already scoped; cast labels must never select legacy defaults.
    narrator = gate.system_for(cast, named=True)
    premise = brief.for_writer()
    seed = secrets.randbelow(2_000_000_000)
    save("writer-mode", {"mode": "whole-scene", "seed": seed})
    # Fewer turns with complete thoughts, not padded 3-second slots.
    draft_timing = replace(timing, min_turns=max(6, len(cast) + 2),
                           max_turns=min(timing.max_turns, round(timing.target / 4) + 4))
    props = dict(gate.draft_schema(draft_timing, cast)["properties"])
    props["mechanism"] = dict(type="string", enum=["physical_test", "character_choice"])
    schema = _obj(**props)
    words = round((timing.target - 3) * 2.45)
    prompt = (
        premise + "\nWrite the entire scene in one go, not an outline. Aim for about "
        + str(words) + " spoken words total, but a complete ending matters more than exact length. "
        "Write natural back-and-forth with distinct voices and only the selected characters. "
        "Do not fill the limit with spare lines. Make each line new, spoken, and complete; combine "
        "consecutive replies by one speaker. End each line with complete speech, not a trailing dash. "
        "Never put stage directions, names or labels in dialogue. "
        "Set up their disagreement; put the on-screen turning action exactly at reveal_before_turn, "
        "after the setup and before the character answers it. Choose physical_test if the clue is "
        "a concrete test; choose character_choice if it is a deliberate new action or commitment. "
        "At the end, show the requested action happening and its concrete result. A promise, "
        "reaction or second attempt with no outcome isn't an ending. Keep the requested actor "
        "responsible for their action. Use setup_action for the opening shot, evidence_action for "
        "the turning shot (the clue or test, not the ending), and listener_action for the last silent shot. "
        "Start that last shot with the selected character actually doing the final action, not someone "
        "watching it. They may also speak the last line. Keep each action a complete, short, "
        "filmable sentence under 110 characters. "
        "Keep physical actions out of the spoken dialogue." + conventions
    )
    text = exchange(
        "whole-scene-screenplay", narrator, prompt
        + "\nWrite these literal labels and replace the descriptions. All three shots are required. "
          "Put OPEN before the first line of speech. Put no dialogue after END. "
          "Use the actual character names as dialogue labels, around ten spoken turns total. "
          "No Markdown or extra text.\nTITLE: short title\nMECHANISM: TEST or CHOICE"
          "\nOPEN: opening action before the clue\nCharacter name: dialogue setting up the conflict"
          "\nCLUE: visible turning action\nCharacter name: dialogue responding to the turn"
          "\nEND: final action showing the result",
        None, 1000, .54, 10)
    cut = _parse(text, cast)
    if cut is None:
        cut = exchange("whole-scene-format-retry", narrator, prompt, schema, 1800, .40, 11)
    save("whole-scene-draft", cut)
    if not isinstance(cut, dict) or not isinstance(cut.get("turns"), list):
        return dict(status="rejected", title="", turns=[], words=0, estimated_seconds=0,
                    issues=["The whole-scene writer did not return usable dialogue."])
    cut = _join_continuations(cut)
    result = assess(cut)
    if result["issues"]:
        if result["turns"]:
            feedback = exchange(
                "whole-scene-self-check", "You are the writer reviewing your own draft. Do not rewrite it.",
                premise + "\nYour draft: " + json.dumps(cut, ensure_ascii=False)
                + "\nWould this play as a satisfying scene? Check character voice, the real outcome, "
                  "and whether there is enough dialogue without filler. Give one specific note for the "
                  "person editing it. Don't penalize it for metadata or exact runtime.",
                _obj(strong_enough=dict(type="boolean"), note=_text(180)), 220, .20, 42,
            )
            if isinstance(feedback, dict) and isinstance(feedback.get("note"), str) and feedback["note"].strip():
                result["issues"].append("Writer self-check: " + feedback["note"].strip()[:180])
        return keep_rough(result, cut)
    mechanism = cut.get("mechanism")
    if mechanism not in ("physical_test", "character_choice"):
        return keep_rough(_hold(result, ["The whole-scene writer did not identify what turns the story."]), cut)

    trimmed = _trim(cut, result["estimated_seconds"], timing.high, exchange, narrator)
    if trimmed is not cut:
        trimmed_result = assess(trimmed)
        if not trimmed_result["issues"] and trimmed_result["estimated_seconds"] < result["estimated_seconds"]:
            checked = verify(trimmed_result, mechanism, "whole-scene-trimmed", 41)
            if checked["status"] == "draft":
                return checked
    return keep_rough(verify(result, mechanism, "whole-scene-original", 51), cut)
