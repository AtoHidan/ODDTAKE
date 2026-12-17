import numpy as np, wave
from scipy.signal import resample_poly, butter, sosfilt
from piper_tts import PiperVoice,SynthesisConfig
from pathlib import Path
SR=44100
def sound(spec):
    fps=spec['fps']
    mix=np.zeros((spec['seconds']*SR,2))
    animation=np.zeros((len(mix)*fps//SR,7))
    voices=[PiperVoice.load(f'assets/{v}.onnx') for v in spec['voices']]
    cues=[]
    rng=np.random.default_rng(123)
    def put(at,s,pan=0):
        i=int(at*SR)
        n=min(len(s),len(mix)-i)
        mix[i:i+n]+=s[:n,None]*np.sqrt([1-pan,1+pan])
    def sweep(at,f,g,d,a,pan=0,air=0,rate=5,attack=.006):
        t=np.arange(round(d*SR))/SR
        phase=2*np.pi*(t*f+(g-f)*t*t/(2*d))
        s=np.sin(phase)+.2*np.sin(phase*2.01)+air*sosfilt(butter(2,min(.95,max(f,g)*3/SR),output='sos'),rng.normal(size=len(t)))
        put(at,s*a*np.exp(-rate*t/d)*np.minimum(1,t/attack)*np.minimum(1,(d-t)/.018),pan)
    for i,(at,k,line,speed,pitch) in enumerate(spec['lines']):
        voice=voices[k if k<2 else (k%2)]
        cfg=SynthesisConfig(length_scale=speed,noise_scale=.48,noise_w_scale=.31)
        data=np.concatenate([a.audio_float_array for a in voice.synthesize(line,cfg)])
        active=np.where(abs(data)>.013)[0]
        data=data[max(0,active[0]-520):active[-1]+1300]
        data=resample_poly(data,200,round(pitch*100))
        data=sosfilt(butter(2,95,fs=SR,btype='highpass',output='sos'),data)
        data=np.tanh(data*(.18/(.001+np.mean(data**2)**.5)))
        d=len(data)/SR
        pan=[-.19,.19,.32,.02,.47,-.17,.27][k]
        put(at,data*(.85 if k<2 else .63),pan)
        for j in range(1,4):put(at+.048*j,data*.065/j,-pan)
        print(round(at,2),round(at+d,2),line)
        cues.append((at,at+d,k,line))
        for j in range(round(at*fps),min(len(animation),round((at+d)*fps)+1)):
            m=round((j/fps-at+.026)*SR)
            w=data[max(0,m-1200):m+1200]
            if len(w):animation[j,k]=np.clip((np.mean(w**2)**.5-.012)*4.6,0,1)
    # Pizzicato motif leaves a beat of silence around the confession.
    for at,keys in [(0,[50,57,62,66,69,74]),(2.95,[45,64,61]),(4.49,[50,62,66,69]),(10.43,[57,62,66,69,74]),(11.92,[52,59,64,68,71,76]),(13.37,[53,60,65,69]),(16.68,[50,45,38])]:
        for j,key in enumerate(keys):
            f=440*2**((key-69)/12)
            t=at+j*(.155 if at<10 else .108)
            sweep(t,f*1.006,f,.72,.068 if j==0 else .033,.3*(-1)**j)
            sweep(t,f*3.02,f*3,.18,.009)
    for at in [3.04,4.67,6.29,8.13,10.24,14.27]:
        sweep(at,350,80,.35,.038,air=6,rate=2,attack=.14)
    for at,f in [(8.68,520),(8.75,230),(8.83,118)]:
        sweep(at,f,f*.5,.14,.14,air=3)
    sweep(8.88,98,1600,1.48,.10,air=.68,rate=.42,attack=.65)
    sweep(9.0,52,340,1.37,.12,rate=.22,attack=.58)
    for t in [8.97,9.36,9.65,9.88,10.06,10.2]:sweep(t,700,940,.16,.063)
    sweep(10.34,165,39,1,.21,air=2.8)
    sweep(10.35,1980,405,.90,.056,air=2)
    for j,t in enumerate([10.54,11.84,12.39,12.62,12.89,16.90]):
        sweep(t,230+j*44,1140+j*80,.22,.10,pan=.36*(-1)**j,rate=1.9)
        sweep(t+.095,1110,970,.35,.035)
    for t in np.arange(0,18,3):
        sweep(t,69,68,3,.018,rate=.4,attack=.65)
    mix=np.tanh(mix*1.24)*.97
    mix[-8820:]*=np.linspace(1,0,8820)[:,None]
    with wave.open('temp/mix.wav','wb') as f:
        f.setparams((2,2,SR,0,'NONE',''));f.writeframes((mix*32767).astype('<i2').tobytes())
    return animation,cues
