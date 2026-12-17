"""Private, text-only evidence comedy. No call to the legacy animal renderer."""
from pathlib import Path
from writer import obj,enum,local
import json,re,tempfile
LEAD='Phoenix Wright'
REF='libfile_fde3_f-06964947203c81919486cd00033d1061_b678b4a22d2081918872bf456aaccabc'
def save(folder,name,value):
    (folder/name).write_text(json.dumps(value,indent=2,ensure_ascii=False),encoding='utf8')

def plan(idea):
    d=Path(tempfile.mkdtemp(prefix='case-',dir='runs'))
    print(d,flush=True)
    cast=json.loads(Path('proof/meter/cast.json').read_text(encoding='utf-8-sig'))
    save(d,'input.json',dict(premise=idea,cast={LEAD:dict(reference=REF,voice=cast['Tomas']['voice'],backend='qwen'),'Mara':cast['Mara']}))
    text=dict(type='string',minLength=2)
    evidence=obj(item=enum("peanuts pistachios popcorn chocolate almonds cashews"),event_hour=dict(type='integer',minimum=1,maximum=6),access_hour=dict(type='integer',minimum=7,maximum=11))
    acting=obj(interrupted_action=enum("reading pointing calculating"),eye_shift=text,face_change=text,concession=enum("cross_out_charge void_bill remove_charge"))
    with local(d) as ask:
        facts=ask("Choose a specific funny, tiny, overpriced snack sold in a hotel. Choose two distinct hours on the same morning. Item must be a concrete food, one or two words.",idea,evidence,110,.8,203)
        early,late=facts['event_hour'],facts['access_hour']
        facts.update(exhibit='room bill with both timestamps',recorded_event=f"{facts['item']} removed at {early} AM",first_possible_access=f"First guest entry at {late} AM")
        save(d,'facts.json',facts)
        premise=idea+'\n'+json.dumps(facts)
        def speak(task,info,seed):
            return ask("Write ONE short spoken English sentence, at most ten words. No explanation. "+task,info,obj(words=text),100,.6,seed)['words']
        claim=speak("As a hotel clerk cite this minibar sensor evidence to justify a charge. Include the time in digits.",facts['recorded_event'],32)
        for seed in (105,106,107):
            question=speak("Write the guest's question in the first person singular. Use I or my and a question mark.", "Ask for the exact time of my first entry into my hotel room.", seed)
            if '?' in question and re.search(r'\b(i|my|me)\b',question,re.I) and 'you' not in question.lower():break
        confirmation=speak("Read this hotel record aloud as briefly as possible. Use digits.",facts['first_possible_access'],901)
        staff=dict(claim=claim,confirmation=confirmation)
        for n in range(3):
            reply=speak("You are the accused guest. Make one wry first-person joke about how I apparently ate the snack BEFORE I arrived. Make the impossible timing the punchline. Modern casual English. Eight words. No accusations.",json.dumps(facts),433+n)
            guest=dict(question=question,comeback=reply)
            lines=dict(**staff,**guest)
            save(d,f'writing{n}.json',lines)
            errors=check(lines,facts)
            if not errors:break
        else:raise ValueError(errors)
        notes=ask("""Direct one restrained silent reaction by Mara as she realizes the comeback is right. Use the existing exhibit. What small physical business stops mid-action? Name two specific gaze targets in sequence. Specify a subtle change around the eyes or mouth and a concrete visible concession. One short clause per field. No dialogue, no new evidence.""",premise+'\n'+json.dumps(lines),acting,360,.57,145)
    save(d,'acting.json',notes)
    return d,facts,lines,notes

def check(lines,facts):
    errors=[]
    for field,key in [('claim','event_hour'),('confirmation','access_hour')]:
        if not re.search(r'(?<!\d)'+str(facts[key])+r'(?!\d)',lines[field]):errors.append(field+' must include '+str(facts[key])+' AM')
    if '?' not in lines['question']:errors.append('ask a direct question')
    if any(len(s.split())>15 or '[' in s for s in lines.values()):errors.append('shorter dialogue only')
    if not set(re.findall('[a-z]+',facts['item'].lower()))&set(re.findall('[a-z]+',lines['claim'].lower())):errors.append('name the exact item in the charge')
    if not re.search(r'\b(i|my|me)\b',lines['question'],re.I) or 'you' in lines['question'].lower():errors.append('Phoenix asks about his OWN access in first person')
    if re.search(r'\b(you|your|sleep|asleep|still there)\b',lines['comeback'],re.I):errors.append('Phoenix talks only about himself')
    if len(lines['comeback'].split())>11 or 'nibbled' in lines['comeback']:errors.append('Tighten payoff')
    if not re.search(r'before|earlier|time[ -]travel|time machine|past|future|back in time|yesterday|hours|yet',lines['comeback'],re.I):errors.append('comeback must highlight that the removal was BEFORE arrival')
    return errors


def run(idea):
    if not re.search(r'minibar',idea,re.I):
        print('Private prototype currently supports minibar timeline disputes only.')
        return 3
    try:d,f,l,n=plan(idea)
    except ValueError as exc:
        print('Script rejected',exc)
        return 3
    track=[]
    def shot(camera,frames,subject,action,say=None):
        first=track[-1]['end'] if track else 0
        track.append(dict(start=first,end=first+frames,camera=camera,subject=subject,action=action,say=say))
    def length(key):
        return 7+round(len(l[key].split())*8.6)
    shot('medium two-shot',length('claim'),'Mara','Set down '+f['exhibit']+' between them.',l['claim'])
    shot('tight reverse',length('question'),LEAD,'Read '+f['recorded_event']+', then meet Mara’s eyes.',l['question'])
    shot('insert',length('confirmation'),'Mara',f['first_possible_access']+' beside '+f['recorded_event'],l['confirmation'])
    shot('close-up',length('comeback')+6,LEAD,'Pause six frames on the later time, then look up at Mara.',l['comeback'])
    start=track[-1]['end']
    shot('reaction',60,'Mara',dict(stop=n['interrupted_action'],eyes=n['eye_shift'],face=n['face_change'],resolve=n['concession'].replace('_',' ')))
    result=dict(fps=24,shots=track,screen_left=LEAD,screen_right='Mara',reaction_keys=[start+i for i in (0,8,19,36)],status='script only',motion='no verified human rig')
    save(d,'shots.json',result)
    print(ascii(result))
    return 2
