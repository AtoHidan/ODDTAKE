"""Derive vocal subtext from a locked script, never revise its words or cast."""
import json
from writer import local, obj, S, enum
from delivery import CUES, parse

def direct(script,folder):
    text=[dict(speaker=l['speaker'],say=l['say']) for l in script['lines']]
    note=obj(private_motive=S,delivery=enum(' '.join(sorted(CUES))),vocal_action=S)
    schema=obj(relationship=S,beats=dict(type='array',items=note,minItems=len(text),maxItems=len(text)))
    system="""You are directing a naturalistic English radio scene. Listen to the exchange as a whole.
    For each turn in order, infer what this person is trying to get across or hide from the listener.
    Write private_motive as a short second-person sentence about this specific moment.
    Then select the cue that best expresses this motive. Neutral is appropriate for a genuinely plain exchange.
    In vocal_action give one short playable vocal instruction in English about how the thought sounds in response.
    Stay close to easy conversation between adults. Preserve a consistent American voice, no exaggerated pitch,
    aggression, noises, laughter or fillers. No physical stage directions. Never quote lines or add words.
    Return JSON."""
    with local(folder) as ask:
        result=ask(system,json.dumps(dict(premise=script['premise'],lines=text)),schema,650,.52,821)
    (folder/'direction.json').write_text(json.dumps(result,indent=2))
    lines=[]
    for line,beat in zip(text,result['beats'],strict=True):
        intent=beat['private_motive'].strip()
        action=beat['vocal_action'].strip()
        if not intent or not action:raise ValueError('Missing direction')
        lines.append(parse(dict(line,delivery=beat['delivery'],context=intent+' '+action)))
    return lines
