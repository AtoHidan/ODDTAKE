"""Local, writing-only two-hander for the private cast."""
import json
import re
from planner import local

def assess(raw):
    turns = []
    issues = []
    for line in raw.splitlines():
        line = line.strip().replace('**', '')
        if not line:
            continue
        match = re.fullmatch(r'(Phoenix(?: Wright)?|Mara):\s*(.+)', line, re.I)
        if not match or re.search(r'[\[\]()*]|(?:Mara|Phoenix(?: Wright)?):',match[2],re.I):
            issues.append('Use one labelled spoken line per turn, without stage directions')
            continue
        speaker = 'Mara' if match[1].lower()=='mara' else 'Phoenix Wright'
        turns.append(dict(speaker=speaker, say=match[2].strip('"“” ')))
    count = sum(len(t['say'].split()) for t in turns)
    seconds = round(count/2.75 + .22*max(0,len(turns)-1) + 1.7, 2)
    if not 7 <= len(turns) <= 14 or not 24 <= seconds <= 36:
        issues.append(f'{count} words in {len(turns)} turns. Aim for 70 words in ten turns')
    if any(a['speaker']==b['speaker'] for a,b in zip(turns,turns[1:])):
        issues.append('Combine adjacent lines by one speaker')
    if len({t['say'].lower() for t in turns}) != len(turns):
        issues.append('Avoid repeating lines')
    if any(re.search(r"^(?:Mara|Phoenix) (?:asks|says|wants|runs|adds|protests|requests)|\s[.?!]$", t['say']) for t in turns):
        issues.append('Check for narration or truncated lines')
    if turns and turns[-1]['speaker'] != 'Mara':
        issues.append('End with Mara conceding')
    return dict(turns=turns,estimated_seconds=seconds,words=count,
                issues=list(dict.fromkeys(issues)),status='rejected' if issues else 'draft')

def write(idea, folder):
    def save(name, data):
        (folder/(name+'.json')).write_text(json.dumps(data,indent=2,ensure_ascii=False),encoding='utf8')

    save('request',dict(premise=idea))
    with local(folder) as ask:
        system = "You write sharp, grounded comedy dialogue for adults."
        from writer import obj
        subscription = (re.search(r'\b(membership|subscription|contract|plan)\b',idea,re.I)
                        and re.search(r'\b(cancel\w*|quit\w*|end|terminate|leave)\b',idea,re.I))
        def exchange(task,context,fields,seed,roomy=False):
            limit = 86 if roomy else 49
            line = dict(type='string',pattern="^[A-Za-z][A-Za-z0-9 ,'-]{1,%d}[.?!]$" % limit)
            reply = ask(system+" Write only dialogue, no speaker labels or stage directions. About seven words per line.",
                        context+"\n"+task,obj(**dict.fromkeys(fields.split(),line)),350,.56,seed)
            save('exchange'+str(seed),reply)
            return '\n'.join(k.split('_')[0]+': '+reply[k] for k in fields.split())

        if subscription:
            opening = exchange("Phoenix makes his request. Mara refuses citing the length of the contract. He suggests a compromise. She insists his contract still applies. Use plain English.",
                               idea,"Phoenix_request Mara_reason Phoenix_appeal Mara_refusal",101)
            discovery = exchange("Phoenix asks if there is a limit on a specific kind of personal assistance staff provide. Mara promises to do it herself as often as he needs.",
                                 idea,"Phoenix_question Mara_guarantee",321,roomy=True)
            ending = exchange("Continue this conversation with three NEW lines. He politely requests an outrageous amount of that free service. She objects. He wants it every day for the full contract term. Keep each line under eight words.",
                              discovery,"Phoenix_order Mara_protest Phoenix_callback",45,roomy=True)
            closing = exchange("Respond to the customer in five words confirming the requested change has been made.",
                               "Customer says: "+opening.splitlines()[0],"Mara_confirmation",719)
            scene = assess(opening+'\n'+discovery+'\n'+ending+'\n'+closing)
        else:
            opening = exchange("Phoenix asks for what he wants. Mara refuses with a specific reason. He challenges her. She defends her position with a general principle.",
                               idea,"Phoenix_request Mara_reason Phoenix_appeal Mara_refusal",101)
            ending = exchange("Continue with six new lines. Let Phoenix find an unexpected consequence of that principle for Mara. Let her fight back before he wins. End with a terse concession.",
                              idea+'\n'+opening,"Phoenix_probe Mara_defense Phoenix_turn Mara_objection Phoenix_callback Mara_concession",83,roomy=True)
            scene = assess(opening+'\n'+ending)
    save('script',scene)
    return scene
