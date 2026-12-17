"""Plan one silent beat and test the reaction against a changed sightline."""
import hashlib,json,sys,time
from pathlib import Path
from writer import local,obj,enum
S=dict(type='string',minLength=5)

def plan(premise,objective,conditions,d):
    start=time.monotonic()
    d.mkdir(exist_ok=False)
    def save(name,data):
        (d/(name+'.json')).write_text(json.dumps(data,indent=2))
    sources=json.loads(Path('proof/meter/sources.json').read_text(encoding='utf-8-sig'))
    cast=json.loads(Path('proof/meter/cast.json').read_text(encoding='utf-8-sig'))
    refs={}
    for name,record in cast.items():
        source=next(x for x in sources if Path(x['Path']).name==record['sheet'])
        data=Path(source['Path']).read_bytes()
        assert hashlib.sha256(data).hexdigest().upper()==source['Hash']
        refs[name]=source
    fixed=dict(premise=premise,objective=objective,cast=list(refs))
    save('input',dict(**fixed,situations=conditions,sheets=refs))
    reaction=obj(eyes_track=S,expression_change=S,body_path=S,contact=S,
                 delay_frames=enum('2 4 6 8 10 12 16'),action_frames=enum('10 14 18 22 26 30 36 42'))
    system="""Direct ONE silent physical comedy reaction in a vertical game cutscene at 24 fps.
    Use the given actor objective. Read the geometry carefully. State
    the eyes' first and second target and direction, a visible change of specific facial features,
    a physically possible route with start and end relative to the other person, and hand or foot contact.
    Make the movement actively prevent discovery. Geometry constraint: the stained jacket back must stay pressed against the solid backrest or point AWAY from Mara. His chest must face her when upright. Never spin around to show her his back. He cannot see his own back. One clear movement only. Maximum 14 words per field. No dialogue or vague emotion labels.
    Choose frames of delay before moving and duration of movement based on distance and urgency. Return JSON."""
    with local(d) as ask:
        reactions=[]
        for i,condition in enumerate(conditions):
            r=ask(system,json.dumps(dict(**fixed,situation=condition)),reaction,550,.55,310)
            reactions.append(r)
            save('reaction'+str(i),r)
            print(ascii(r),flush=True)
        shot=obj(camera=S,action=S,frames=enum('36 42 48 54 60 66 72'))
        story=ask("""Create one original visual joke. A man is hiding a wet paint stain. His attempt to hide it causes a second, much more visible stain.
        Invent the last image FIRST. What specific visible part gets covered in paint by contact? Show how it happens.
        Then plan an opening insert showing paint already on his jacket back. Pick a camera for his supplied reaction.
        Vertical silent film. Each field one brief sentence. No text or speech.""",
        json.dumps(dict(**fixed,situation=conditions[0],reaction=reactions[0])),
        obj(payoff=shot,setup=shot,reaction_framing=S,final_hold=enum('12 18 24 30')),600,.65,199)
    save('story',story)
    keys=['eyes_track','expression_change','body_path','contact','delay_frames','action_frames']
    save('check',dict(changed={k:reactions[0][k]!=reactions[1][k] for k in keys},seconds=time.monotonic()-start))
    print(ascii(story))

if __name__=='__main__':
    plan(*sys.argv[1:3],sys.argv[3:5],Path(sys.argv[5]))
