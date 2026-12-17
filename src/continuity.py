"""Review one draft. Supply explicit continuity constraints separately from original planning."""
from writer import local,obj
from pathlib import Path
import json
d=Path('proof/stage')
review=d/'review'
review.mkdir(exist_ok=False)
def read(k):return json.loads((d/(k+'.json')).read_text())
s=dict(type='string',minLength=5)
note=obj(look=s,face=s,movement=s,delay=dict(type='integer',minimum=2,maximum=18),duration=dict(type='integer',minimum=10,maximum=44))
inputs=read('input')
inputs.pop('sheets')
with local(review) as ask:
    data=ask("""Continuity editor. Repair this silent comedy. Tomas sits facing forward with green paint already on his jacket back.
    In the slow approach he has time to check the wet left armrest. His left palm MUST touch wet paint.
    In the sudden side approach there is no middle armrest. Give him less time to react and a physically different way to hide the stain.
    Specify eye targets, visible face change and precise movement. Delay and duration are integer frame counts at 24fps.
    Only for the slow approach: finish the gag by making his wet left palm touch a clean surface directly visible to Mara.
    Choose WHAT he touches and why. The payoff must name the new green handprint on that surface and Mara's reaction.
    Keep every text field under twenty words.""",json.dumps(dict(inputs,slow=read('reaction0'),sudden=read('reaction1'))),
    obj(slow=note,sudden=note,reason_for_touch=s,final_image=s),600,.55,993)
print(ascii(data))
(review/'edit.json').write_text(json.dumps(data,indent=2))
