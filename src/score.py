import numpy as np, wave, subprocess, imageio_ffmpeg
from scipy.signal import resample_poly,butter,sosfilt
SR=44100
fps=30
def tempo(samples,rate):
    if abs(rate-1)<.008:return samples
    args=[imageio_ffmpeg.get_ffmpeg_exe(),'-loglevel','error','-f','f32le','-ar',str(SR),'-ac','1','-i','pipe:0','-af',f'atempo={rate}','-f','f32le','pipe:1']
    return np.frombuffer(subprocess.check_output(args,input=samples.astype('f').tobytes()),dtype='f')
def compose(spec,folder):
    # Piper is only needed by this legacy score path, not named-cast dialogue.
    from piper_tts import PiperVoice,SynthesisConfig
    lines=spec['lines']
    voices=[PiperVoice.load('assets/'+v+'.onnx') for v in ('lessac','ryan')]
    clips=[];gaps=[]
    for i,l in enumerate(lines):
        who=int(l['who']=='B');voice=voices[who]
        mood=l['mood'];words=l['say']
        speed={'whisper':1.22,'sad':1.22,'excited':.96,'furious':.96,'deadpan':1.15,'scared':.98}.get(mood,1.075)
        pitch={'scared':1.09,'excited':1.067,'puzzled':1.036,'sad':.97,'deadpan':.947,'whisper':.985}.get(mood,1)
        pitch*=dict(hare=1.08,chick=1.105,bear=.915,fox=1,cat=1.042,panda=.962)[spec['cast'][who]['species']]
        cfg=SynthesisConfig(length_scale=speed*pitch,noise_scale=.50,noise_w_scale=.32)
        data=np.concatenate([c.audio_float_array for c in voice.synthesize(words,cfg)])
        idx=np.flatnonzero(abs(data)>.009)
        if not len(idx):raise ValueError('Empty voice line')
        data=resample_poly(data[max(idx[0]-670,0):idx[-1]+1250],200,round(pitch*100))
        data=sosfilt(butter(2,90,fs=SR,btype='highpass',output='sos'),data)
        data=np.tanh(data*(.17/(.001+np.mean(data**2)**.5)))
        clips.append(data)
        pause=.33+(.12 if words.endswith('?') else 0)+(.22 if l['effect']!='still' else 0)
        if i==len(lines)-2:pause+=.38
        if i==len(lines)-1:pause=1.32
        gaps.append(pause)
    raw=sum(map(len,clips))/SR
    start=.83
    full=raw+sum(gaps)+start
    rate=np.clip(raw/(np.clip(full,46.25,57.8)-sum(gaps)-start),.82,1.25)
    if abs(rate-1)>.008:clips=[tempo(x,rate) for x in clips]
    raw=sum(map(len,clips))/SR
    if raw+start+sum(gaps)<45.6:gaps=np.array(gaps)*(45.8-raw-start)/sum(gaps)
    if raw+start+sum(gaps)>59.6:gaps=np.array(gaps)*max(.6,(59.4-raw-start)/sum(gaps))
    stamp=start
    for i,(x,l) in enumerate(zip(clips,lines)):
        l['at']=round(stamp,4);l['end']=round(stamp+len(x)/SR,4)
        stamp=l['end']+gaps[i]
    frames=int(np.ceil(stamp*fps))
    spec.update(frames=frames,duration=frames/fps,tempo=float(rate))
    print('Speech and pauses',spec['duration'],'s, tempo',rate,flush=True)
    mix=np.zeros((frames*(SR//fps),2))
    mouth=np.zeros((frames,2))
    rng=np.random.default_rng(spec['seed'])
    def put(at,s,pan=0):
        m=int(at*SR);n=min(len(s),len(mix)-m)
        if n>0:mix[m:m+n]+=s[:n,None]*np.sqrt([1-pan,1+pan])
    def tone(at,f,g,d,a,pan=0,air=0,rate=5,attack=.006):
        t=np.arange(round(d*SR))/SR
        phase=2*np.pi*(t*f+(g-f)*t*t/(2*d))
        w=np.sin(phase)+.2*np.sin(phase*2.002)+air*sosfilt(butter(2,min(.96,3*max(f,g)/SR),output='sos'),rng.normal(size=len(t)))
        put(at,w*a*np.exp(-rate*t/d)*np.minimum(1,t/attack)*np.minimum(1,(d-t)/.022),pan)
    chord=[0,4,7,11,14,16,19]
    root=[47,50,43,48][spec['seed']%4]
    def note(at,k,amp=.027,span=.69):
        f=440*2**((root+k-69)/12);tone(at,f*1.012,f,span,amp,.19*(-1)**k);tone(at,f*3.03,f*3,.17,amp*.26)
    for j,k in enumerate(rng.choice(chord[1:],5)):note(.03+j*.114,int(k),.043)
    for i,(l,x) in enumerate(zip(lines,clips)):
        p=int(l['who']=='B');at=l['at'];pan=.19 if p else -.19
        amp=.66 if l['mood']=='whisper' else .9
        put(at,x*amp,pan)
        for j in range(1,4):put(at+.035*j,x*.05/j,-pan)
        for j in range(round(at*fps),round(l['end']*fps)+1):
            center=round((j/fps-at+.024)*SR)
            samples=x[max(0,center-1260):center+1260]
            if len(samples):mouth[j,p]=np.clip((np.mean(samples**2)**.5-.013)*4.65,0,1)
        e=l['effect'];u=at+.22*(l['end']-at)
        if e in ('spin','shake','leap'):
            tone(u,160,910,.41,.056,pan,2,1.6,.055)
            tone(u+.42,250,70,.21,.08,pan,2)
        if e in ('multiply','appear','glow','vanish','shrink','grow'):
            f=980 if e in ('vanish','shrink') else 305
            tone(u,f,1390-f,.6,.053,pan,.21,2,.06)
            for j,k in enumerate([12,19,24]):note(u+.18+j*.072,k,.033)
        if l['move'] in ('recoil','hide','shake','celebrate'):tone(at-.135,280,85,.23,.025,pan,8,2,.068)
        if i<len(lines)-2:
            k=[0,-3,5,-5][(i//2)%4]
            note(at-.18,k,.035,.81)
            if i%2==1:
                for j,n in enumerate(rng.choice(chord,3)):note(l['end']-.12+j*.141,k+int(n),.018)
    for j,k in enumerate([19,16,12,7,0]):note(lines[-1]['end']+.055+j*.12,k,.06,1.)
    mix=np.tanh(mix*1.17)*.945
    mix[-16538:]*=np.linspace(1,0,16538)[:,None]
    with wave.open(str(folder/'mix.wav'),'wb') as w:
        w.setparams((2,2,SR,0,'NONE',''));w.writeframes((mix*32767).astype('<i2').tobytes())
    return mouth

def cast_speech(cast,lines):
    """Resolve the actor independently of the direction. Never drop a cue."""
    from delivery import parse, require_support, situational_mix_target
    engines={}
    for raw in lines:
        line=parse(raw)
        actor=cast[line['speaker']]
        backend=actor.get('backend','kokoro')
        performance=actor.get('performance','legacy')
        if 'intensity' in line and performance == 'legacy':
            performance='situational'
        if backend=='qwen':
            from qwen_voice import DIRECTION
            require_support(line,cues=DIRECTION,scene_context=True,intensity=performance=='situational')
            if backend not in engines:
                from qwen_voice import Voice
                engines[backend]=Voice()
            notes={'context':line['context']} if line.get('context') else {}
            if performance != 'legacy':
                notes.update(performance=performance,intensity=line.get('intensity','natural'))
            x,hz=engines[backend].create(line['say'],actor['voice'],line['delivery'],**notes)
        elif backend=='kokoro':
            if performance != 'legacy' and 'intensity' not in line:
                raise ValueError('Kokoro: unsupported voice performance profile')
            try:
                require_support(line,cues={'neutral'},scene_context=False)
            except ValueError as err:
                raise ValueError(f'Kokoro: {err}') from err
            if backend not in engines:
                from kokoro_onnx import Kokoro
                engines[backend]=Kokoro('assets/kokoro-v1.0.onnx','assets/voices-v1.0.bin')
            x,hz=engines[backend].create(line['say'],voice=actor['voice'],lang=actor['lang'],speed=actor['speed'])
        else:raise ValueError(backend)
        if performance=='situational':
            # Keep the entire utterance, including breaths, unvoiced starts
            # and quiet terminal consonants. Amplitude cannot find word ends.
            if hz!=24000 or x.ndim!=1 or not x.size or not np.isfinite(x).all():
                raise ValueError('Invalid full voice take for '+line['speaker'])
            rms=np.mean(np.square(x,dtype=np.float64))**.5
            peak=np.max(np.abs(x))
            if rms<.001 or peak<.003:
                raise ValueError('Silent or inaudible voice take for '+line['speaker'])
            target=situational_mix_target(line['delivery'],line.get('intensity','natural'))
            gain=min(target/rms,.92/peak)
            yield dict(line,voice=actor['voice'],backend=backend,performance=performance), x*gain
        else:
            active=np.flatnonzero(abs(x)>.008)
            if not len(active) or hz!=24000:raise ValueError(line)
            x=x[max(0,active[0]-480):active[-1]+1050]
            yield dict(line,voice=actor['voice'],backend=backend),x*(.115/np.mean(x*x)**.5)
