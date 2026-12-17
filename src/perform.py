"""Convert director choices and measured speech into camera cuts, articulated poses and object trajectories."""
from math import sin,cos,pi,exp
import bisect
from writer import items,species,costume,worlds
palette={'ginger':(1,.245,.045),'lagoon':(.025,.49,.58),'rose':(.94,.094,.25),'butter':(1,.63,.086),'lilac':(.56,.24,.88),'cobalt':(.054,.2,.67),'cocoa':(.39,.135,.059),'ivory':(.92,.795,.58),'mint':(.13,.78,.48)}
def smooth(x):
    x=min(1,max(0,x));return x*x*(3-2*x)
def setup(spec):
    cast=spec['cast'];lines=spec['lines']
    const={'display':['plinth','stump','counter','levitation'].index(spec.get('setpiece','plinth')),'kind':items.split().index(spec['prop']),'world':worlds.split().index(spec['world']),'duration':spec['duration'],
    'style':[(species.split().index(k['species']),costume.split().index(k['accessory'])) for k in cast],
    'fur':[palette[k['fur']] for k in cast],'coat':[palette[k['clothing']] if k['clothing']!=k['fur'] else palette['cobalt' if k['fur']!='cobalt' else 'rose'] for k in cast]}
    state=(1,1,0)
    cuts=[];prior='';count=0
    for i,l in enumerate(lines):
        at=l['at'];end=l['end'];who=int(l['who']=='B')
        e=l['effect'];c=l['camera']
        if i and e==lines[i-1]['effect'] and e in ('appear','vanish','shrink','grow','multiply'):e='still'
        l['effect']=e
        before=state;scale,show,copies=state
        if e=='grow':scale=min(1.45,scale*1.55)
        if e=='shrink':scale=max(.45,scale*.58)
        if e=='appear':show=1
        if e=='vanish':show=0
        if e=='multiply':copies=1
        state=scale,show,copies
        if i==0:c='wide'
        if c=='prop' and e=='still':c='speaker'
        if c==prior:count+=1
        else:count=0
        if count>=2:c='over' if c=='speaker' else 'speaker';count=0
        if c=='prop' and (not show and not before[1] or end-at>3.2):c='pair'
        if e in ('leap','multiply','vanish','grow','appear') and c not in ('pair','wide','prop'):c='pair'
        if c=='listener' and end-at>2.6:c='over'
        if i==len(lines)-1 and e=='still':c='speaker'
        prior=c
        cuts.append([0 if not i else max(lines[i-1]['end']+.02,at-.18),c,who,before,state])
    return const,cuts
def frame(t,spec,cuts,lip):
    lines=spec['lines'];i=bisect.bisect_right([c[0] for c in cuts],t)-1
    cut,cam,who,before,state=cuts[i]
    line=lines[i];at=line['at'];end=line['end'];u=t-at;length=end-at
    def S(x,d=.32):return smooth(x/d)
    def bump(x,w=.26):return exp(-(x/w)**2)
    def spring(x,k=13):return sin(k*max(0,x))*exp(-4.6*max(0,x))
    dt=u-.22*length
    p=S(dt,.56)
    scale,vis,copies=[x+(y-x)*p for x,y in zip(before,state)]
    e=line['effect']
    base=at+.22*length
    energy=(bump(dt-.29,.33) if e!='still' else 0)
    size=scale*vis*(1+.2*spring(dt) if e in ('grow','appear','multiply') else 1)
    dy=sin(pi*S(dt,.72))*.84 if e=='leap' else 0
    dx=.105*sin(35*dt)*energy if e=='shake' else 0
    spin=2*pi*S(dt,1.08) if e=='spin' else 0
    prop=(dx,(.95 if spec.get('setpiece')!='levitation' else 1.12+.127*sin(2.5*t))+size*.35+dy+.015*sin(3*t),.54,size)
    fx=(spin+.23*sin(1.7*t),copies,energy*(1. if e=='glow' else .5),dt if e in ('appear','multiply','glow','grow','vanish') else -1)
    bodies=[];heads=[];express=[];arms=[];gaze=[]
    for k in range(2):
        sign=1-2*k
        move=line['move'];mood=line['mood']
        speaker=k==who
        if not speaker:
            mood='puzzled' if line['mood'] in ('proud','smug','excited','laugh') else 'deadpan' if line['mood']=='furious' else 'scared' if e in ('grow','multiply','leap') else 'curious'
            move='recoil' if e in ('grow','multiply','leap') else 'lean' if e!='still' or line['mood']=='whisper' else 'nod' if i%3==0 else 'hover'
        delay=0 if speaker else min(.9,length*.46)
        v=u-delay
        weight=S(v+.18,.39)*(1-S(t-end+.08,.33))
        attack=bump(v-.24,.24)*weight;springy=spring(v+.06)*weight
        speak=lip[k]
        lean=weight*float(move in ('inspect','lean','plead','hide') or mood=='whisper')
        back=weight*float(move=='recoil')
        thrust=weight*float(move in ('point','present'))
        pride=weight*float(mood in ('smug','proud'))
        low=weight*float(mood in ('sad','whisper') or move=='hide')
        cheer=weight*float(move=='celebrate' or mood in ('laugh','excited'))
        shake=weight*float(move=='shake' or mood=='furious')
        nod=weight*float(move=='nod')
        jump=.25*cheer*max(0,sin((v+.02)*8))+.23*back*max(0,sin(S(v,.45)*pi))
        height=1 if spec['cast'][k]['species'] in ('fox','bear','panda') else .93
        x=-sign*(1.23+.145*copies-.16*lean+.23*back-.16*thrust+.033*cos(2.2*t+3*k))
        y=1.64*height+jump+.031*sin(t*3+2*k)+.035*speak+.095*springy+.065*pride-.14*low-.06*lean+.054*sin(t*12)*cheer
        z=.06+.21*lean-.15*back+.08*sin(1.6*t+k)
        bodies.append((x,y,z,height))
        yaw=sign*(.42+.08*sin(1.7*t+k)-.12*pride-.22*back+.14*lean+.19*weight*(move in ("point","lean","plead"))+.24*shake*sin(v*17))
        roll=sign*(.045*sin(t*3+k)-.14*lean+.16*back+.07*springy-.22*weight*(mood=='puzzled')+.14*pride+.07*shake*sin(v*11))
        pitch=.05*sin(t*4.6+k)+.20*lean-.13*pride+.16*low+.15*nod*sin(v*11)+.12*attack-.13*back+.14*energy
        heads.append((yaw,roll,pitch,speak))
        blink=1.-max(bump((t+k*.82)%3.84-2.18,.066),bump(v-.15,.053)*weight)
        smile=weight*({'excited':1,'proud':.64,'smug':.86,'sad':-1,'scared':-.72,'furious':-.79,'laugh':1,'puzzled':-.34}.get(mood,.03))
        brow=weight*({'scared':-.54,'sad':-.44,'puzzled':-.29,'furious':.68,'smug':.39,'deadpan':.11}.get(mood,0))
        lid=blink*(1-weight*({'deadpan':.45,'smug':.38,'laugh':.81,'furious':.24}.get(mood,0)))
        express.append((smile,brow,lid,weight*(mood in ('scared','excited','puzzled'))))
        gaze.append((sign*(.059+.017*sin(2.7*t+k)-.046*pride),-.044*max(lean,thrust,energy)+.014*sin(t*2.7)))
        both=weight*float(move in ('shrug','plead','hide','celebrate','recoil'))
        for arm in (-1,1):
            inner=arm==sign
            reach=thrust if inner else 0
            lift=.57*both+.47*reach+.12*attack+.48*cheer
            wave=weight*.064*sin(t*7+arm)*(1 if speaker else .2)
            side=.57+.21*reach+.105*both+.045*sin(3*t+k)+wave
            if move in ('plead','hide'):side-=.41*both
            if move=='hide':lift+=.21*both
            if inner and move=='point':
                side+=.13*weight
                lift-=.033*weight
            if inner and move=='present':
                side+=.06*weight
                lift-=.15*weight
            arms.append((arm*side,-.91+lift+wave+.065*springy-.15*cheer,.16+.41*reach+.31*both+.23*low))
    target=who if cam!='listener' else 1-who
    sign=1-2*target
    f=S(t-cut,(cuts[i+1][0] if i+1<len(cuts) else spec['duration'])-cut)
    focus=bodies[target];x,y,z,h=focus
    if cam=='wide':eye=(1.28*sin(.55*t),2.55-.54*f,7.95-.94*f);look=(0,1.42,0)
    elif cam=='pair':eye=(1.02*sin(t*.43),1.85+.30*sin(t*.45),6.84-.57*f);look=(0,1.51,0)
    elif cam=='prop':eye=(sign*(.89-.6*f),2.10,3.64+.49*size-.28*f);look=(0,prop[1]*.73+.39,.5)
    elif cam=='over':eye=(sign*(1.71+.51*f),2.29-.31*f,4.59);look=(x*.72,1.58,.14)
    else:eye=(sign*.42,1.96+h*.16,4.26-.44*f);look=(x*.88,y*.31+1.15+(.15 if spec["cast"][target]["species"]=="hare" else 0),.05)
    if 'palm_track' in spec:
        track=spec['palm_track']
        arms=palm_locks(arms,bodies,track,int(t*track['fps']+1e-8),spec['palm_bindings'])
    return dict(eye=eye,look=look,body=bodies,head=heads,expression=express,hands=arms,gaze=gaze,prop=prop,fx=fx,t=t)

def palm_locks(hands,bodies,track,index,bindings):
    """Pin bound palm spheres to world-space surface samples during contact."""
    from math import dist
    out=list(hands)
    for c in track['contacts']:
        if not c['start']<=index<c['end']:continue
        slot,point,normal=bindings[c['actor'],c['effector'],c['anchor']]
        if c['effector'] not in ('left palm','right palm') or slot not in (0,1):
            raise ValueError('Unsupported palm binding')
        if abs(dist(normal,(0,0,0))-1)>1e-5:raise ValueError('Expected unit normal')
        body=bodies[slot]
        j=int(c['effector']=='right palm')
        center=tuple((point[k]-body[k])/body[3]+.153*normal[k] for k in range(3))
        if dist(center,(.29*(2*j-1),-.69,0))>.88:raise ValueError('Unreachable palm contact')
        out[2*slot+j]=center
    return out
