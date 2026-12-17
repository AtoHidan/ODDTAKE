"""Compile a constrained physical joke to a checked event track. No media fallback."""
from pathlib import Path
from writer import local,obj,enum
import json,re
from copy import deepcopy

def ground(idea):
    """Restrict the physical vocabulary before asking for a comic choice."""
    words=idea.lower()
    residue=re.search(r'\b(paint(?:ed|ing)?|ink|grease|mud|chocolate|jam|soot|glitter|icing|chalk|dye|flour)\b',words)
    noise=re.search(r'\bsqueak(?:y|ing|s)?\b',words)
    if bool(residue)==bool(noise):
        raise ValueError('Need one unambiguous supported material or squeaky object')
    if noise:
        item=re.search(r'\bsqueaky\s+((?:rubber |plush |plastic )?[\w-]+)',words)
        if not item:raise ValueError('Missing compressible object')
        return dict(hazard='squeak',source=item[1],prior_mark='none',material='none')
    color=re.search(r'\b(red|blue|green|yellow|purple|black|pink|orange|brown|white)\b',words)
    material='paint' if residue[0].startswith('paint') else residue[0]
    if color:material=color[0]+' '+material
    surface=re.search(r'\b(armrest|handle|rail|counter|lid|rim|tray|stamp|pad|brush|jar|seat|towel|canvas|table|bench)s?\b(?= (?:is|are|was|were|remains?) (?:also |still )?(?:wet|sticky|covered|smeared|coated))',words)
    prior=re.search(r'\b(back|sleeve|cuff|shoulder|forehead|lapel|collar|mouth|cheek|apron|elbow|chin|knee|shirtfront)\b',words)
    facts=dict(hazard='transfer',material=material)
    if surface:facts['source']=surface[1]
    if prior:facts['prior_mark']=prior[1]
    return facts

def objective(p):
    if p['hazard']=='squeak':
        evidence=p['source']
    elif p['prior_mark']=='none':
        evidence=p['material']+' on '+p['source']
    else:
        evidence=p['material']+' on '+p['prior_mark']
    return 'Keep '+p['observer']+' from noticing '+evidence+'.'

def validate_facts(idea,p):
    facts=ground(idea)
    if any(p.get(k)!=v for k,v in facts.items()) or p['objective']!=objective(p):
        raise ValueError('Contradiction with premise')
    if re.search(r'\b(paint|transfer|smear|stain|squeak|collar|lapel|handprint|compress)\b',p['motive'],re.I):
        raise ValueError('Motive introduces unverified physical state')
    if p['choice'] not in choices[p['hazard']]:raise ValueError('Incompatible action')
    if p['source'].lower() not in idea.lower():raise ValueError('Unanchored source')
    if p['hazard']=='transfer' and p['prior_mark']!='none' and p['prior_mark'].lower() not in idea.lower():
        raise ValueError('Invented stain')

def propose(idea,folder):
    cast=json.loads(Path('proof/meter/cast.json').read_text(encoding='utf-8-sig'))
    facts=ground(idea)
    text=dict(type='string',minLength=3)
    options=choices[facts['hazard']]
    allowed=[k for k,v in options.items() if facts.get('prior_mark','none') not in v]
    fields={k:text for k in ('source','prior_mark') if k not in facts}
    spec=obj(lead=enum(' '.join(cast)),location=text,objective=text,**fields,
        motive=text,hand=enum('left right'),choice=enum(' '.join(allowed)),
        observer_response=enum('double_take slow_stare pointed_look'))
    prompt="""Write a silent physical comedy about an attempted cover-up. Preserve every supplied fact.
    Motive is the social impression the lead wants to give the observer. Write a short infinitive starting with "to".
    Avoid any physical objects, materials, movements or body parts in motive. Choose a plausible gesture to maintain this facade. Objective is what the lead wants to hide.
    If asked for source copy the exact reachable object noun from the premise. If asked for prior_mark copy the
    already stained body part or use none. No new props. No dialogue. Use concise phrases."""
    with local(folder) as ask:
        p=ask(prompt,json.dumps(dict(premise=idea,facts=facts)),spec,420,.56,501)
    p.update(facts)
    p['observer']=next(k for k in cast if k!=p['lead'])
    (folder/'draft.json').write_text(json.dumps(p,indent=2))
    p['objective']=objective(p)
    validate_facts(idea,p)
    return p


choices={'transfer':{'smooth_lapel':'front lapel','wipe_brow':'forehead','adjust_collar':'shirt collar','cover_mouth':'mouth'},
         'squeak':{'tuck_under_arm':'armpit','squeeze_in_pocket':'pocket'}}
def compile_beat(p,distance,side):
    if not .25<=distance<=20 or side not in ('front','right','left'):raise ValueError('Invalid approach')
    lead,watch=p['lead'],p['observer']
    if lead==watch:raise ValueError('Missing observer')
    source=p['source'].strip()
    hand=p['hand']+' palm'
    wet=p['hazard']=='transfer'
    target=choices[p['hazard']][p['choice']]
    if not source or not p['objective'].strip() or not p['motive'].strip():raise ValueError('Incomplete premise')
    marks=[v for v in (source,p['prior_mark']) if v!='none'] if wet else []
    if wet and (p['material'].lower()=='none' or target in marks or hand in marks):
        raise ValueError('Missing residue or already marked target')
    state=dict(marks=marks,object_at=source,compressed=False,noticed=False,contact=None)
    # Paths use seconds of approach at walking speed and angle to the observer.
    angle={'front':0,'left':-75,'right':75}[side]
    budget=round(distance/1.4*24)
    wait=max(2,min(16,round(.17*budget)))
    reach=max(10,min(32,round(.29*budget)))+round(abs(angle)/15)

    track=[]
    def emit(op,frames,focus,action,**changes):
        before=deepcopy(state)
        state.update(changes)
        first=track[-1]['end'] if track else 0
        track.append(dict(op=op,start=first,end=first+frames,focus=focus,action=action,before=before,after=deepcopy(state)))
    evidence=(p['material']+' on '+' and '.join(reversed(marks))) if wet else source
    emit('insert',40,evidence,lead+' at '+p['location']+'. Show '+evidence+' before '+watch+' arrives.')
    emit('look',wait,watch,lead+' spots '+watch+' from '+side+'. '+p['objective'])
    emit('reach',reach,source,lead+(' presses '+hand+' to '+source if wet else ' cups '+source+' in '+hand),contact=source,
         marks=marks+[hand] if wet else [],object_at=source if wet else hand)
    emit('release' if wet else 'lift',4,hand,'Lift '+hand if wet else 'Lift '+source+' in '+hand,contact=None if wet else source)
    emit('transfer' if wet else 'compress',reach+4,target,lead+' tries to '+p['choice'].replace('_',' ')+' '+p['motive'],
         contact=target,marks=state['marks']+[target] if wet else [],object_at=source if wet else target,compressed=not wet)
    result=(p['material']+' handprint on '+target) if wet else source+' visibly flattens and squeaks at '+target
    emit('reveal',20,target,result,contact=None if wet else target)
    emit('notice',26,watch,watch+' gives a '+p['observer_response'].replace('_',' ')+' toward '+target,noticed=True)
    shots=[]
    for a,b,camera in [(0,1,'insert'),(1,4,'medium pair'),(4,6,'contact detail'),(6,7,'reverse')]:
        shots.append(dict(camera=camera,start=track[a]['start'],end=track[b-1]['end'],focus=track[b-1]['focus']))
    return dict(fps=24,script=p,approach_m=distance,side=side,shots=shots,events=track,
        performance=dict(actor=lead,eye_target=watch,head_yaw_deg=angle,delay_frames=wait,reach_frames=reach,
                         brow_raise=round(min(.9,1/(distance+.5)),3),torso_yaw_deg=angle*.45,hand=hand))


def verify(plan):
    expected=compile_beat(plan['script'],plan['approach_m'],plan['side'])
    if plan!=expected:raise ValueError('Track violates script, timing or state continuity')
    events=plan['events']
    for a,b in zip(events,events[1:]):
        if a['after']!=b['before'] or a['end']!=b['start']:raise ValueError('Cut discontinuity')
    hit=events[4]
    if hit['op']=='transfer':
        if plan['performance']['hand'] not in hit['before']['marks'] or hit['focus'] in hit['before']['marks']:
            raise ValueError('Invalid transfer')
    elif hit['before']['object_at']!=plan['performance']['hand'] or not hit['after']['compressed']:
        raise ValueError('No compression')
    if not events[-1]['after']['noticed']:raise ValueError('No payoff')

def handoff(plan):
    """Frame-addressed constraints for a future rig, not baked joint transforms."""
    p=plan['script']
    e=plan['events']
    perf=plan['performance']
    a,b=p['lead'],p['observer']
    hand=perf['hand']
    wet=p['hazard']=='transfer'
    target=e[4]['focus']
    release=e[3]['start'] if wet else e[-1]['end']
    return dict(fps=24,frame_end_exclusive=e[-1]['end'],
        gaze=[(a,e[1]['start'],b),(a,e[2]['start'],p['source']),
              (a,e[3]['start'],b),(b,e[5]['start'],target),
              (a,e[6]['start']+perf['delay_frames'],target)],
        head=[(a,e[1]['end'],perf['head_yaw_deg'])],
        contacts=[dict(actor=a,effector=hand,anchor=p['source'],start=e[2]['end']-3,end=release),
                  dict(actor=a,effector=hand if wet else p['source'],anchor=target,start=e[4]['end']-4,
                       end=e[5]['start'] if wet else e[-1]['end'])],
        required=['named human rigs','tracked gaze','hand contact',e[4]['op']])

def validate_report(idea,plan):
    validate_facts(idea,plan['script'])
    verify(plan)
    track=handoff(plan)
    ends={}
    for lock in track['contacts']:
        if not ends.get(lock['effector'],0)<=lock['start']<lock['end']<=track['frame_end_exclusive']:
            raise ValueError('Overlapping or invalid contact windows')
        ends[lock['effector']]=lock['end']
    return track


def run(idea):
    if not idea.strip():raise ValueError('Supply premise')
    import tempfile
    folder=Path(tempfile.mkdtemp(prefix='beat-',dir='runs'))
    print(folder,flush=True)
    try:
        p=propose(idea,folder)
    except ValueError as error:
        (folder/'report.json').write_text(json.dumps(dict(status='rejected',input=idea,error=str(error))))
        print('REJECTED',error)
        return 3
    plans=[compile_beat(p,d,s) for d,s in [(6,'front'),(.7,'right')]]
    tracks=[validate_report(idea,plan) for plan in plans]
    missing=tracks[0]['required']
    report=dict(input=idea,status='blocked',missing=missing,plans=plans,rig_constraints=tracks)
    (folder/'report.json').write_text(json.dumps(report,indent=2))
    print(ascii(p))
    print('RENDER BLOCKED',missing)
    return 2
