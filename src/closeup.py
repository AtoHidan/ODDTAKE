"""Opt-in silent renderer for a bound human close-up, using existing shot data."""
import hashlib, json, re, subprocess, time
from pathlib import Path
import imageio_ffmpeg
import moderngl as gl
import numpy as np
from PIL import Image
from bust import build
from perform import smooth
from reversal import LEAD, REF

VERT = """#version 430
in vec3 xyz,color,normal;
out vec3 norm;
in vec2 coords;
in float material,weight;
out vec3 pos,local,base;
out vec2 uv;
flat out int mat;
uniform mat3 skull,chest;
uniform vec3 offset;
uniform float scale;
void main(){
    mat=int(material);
    norm=chest*mix(normal,skull*normal,weight);
    local=xyz; base=color; uv=coords;
    vec3 joint=vec3(0,-21,-5);
    vec3 root=vec3(0,-105,0);
    pos=chest*(mix(xyz,skull*(xyz-joint)+joint,weight)-root)+root+offset;
    float z=1.-pos.z/620.;
    gl_Position=vec4((pos.xy+vec2(-3.,49.))*scale/vec2(.5625,1.),-pos.z*.002,z);
    if(mat==9)gl_Position=vec4(xyz.xy,.99,1.);
}"""

def rotation(yaw,pitch,roll):
    s,p,r=np.sin(np.radians([yaw,pitch,roll]))
    c,q,t=np.cos(np.radians([yaw,pitch,roll]))
    return np.array([[c,0,s],[0,1,0],[-s,0,c]]) @ np.array([[1,0,0],[0,q,-p],[0,p,q]]) @ np.array([[t,-r,0],[r,t,0],[0,0,1]])

def bind(folder,index):
    spec=json.loads((folder/'shots.json').read_text())
    cast=json.loads((folder/'input.json').read_text())['cast']
    shot=spec['shots'][index]
    if cast.get(LEAD,{}).get('reference')!=REF or shot['subject']!=LEAD or shot['camera']!='close-up':
        raise ValueError('No matching cast mesh or close-up camera')
    cue=re.fullmatch(r'Pause (\w+) frames on the later time, then look up at (\w+)\.',shot['action'])
    if not cue or cue[2] not in (spec['screen_right'],spec['screen_left']) or cue[2]==LEAD:
        raise ValueError('No supported read-to-partner gaze binding')
    delay=int(cue[1]) if cue[1].isdigit() else ['zero','one','two','three','four','five','six','seven','eight','nine','ten'].index(cue[1])
    fps=spec['fps']
    side=1 if spec['screen_right']==cue[2] else -1
    count=min(shot['end']-shot['start'],round(2.25*fps))
    if delay<0 or delay+1.35*fps>count:raise ValueError('Insufficient reaction time')
    return fps,count,delay,side,shot['start']

def pose(i,fps,delay,side):
    # Saccade precedes skull. Hold target as head catches up, then let the shoulders follow.
    t=(i-delay)/fps
    def ease(a,b):return smooth((t-a)/(b-a))
    eyes=ease(0,.092)
    lift=ease(.078,.49)+.09*(ease(.25,.47)-ease(.47,.71))
    torso=ease(.22,.82)
    set_=ease(.86,1.34)
    settle=ease(1.24,1.92)
    blink=ease(.081,.15)-ease(.15,.245)
    brow=ease(.16,.40)-ease(.57,.94)
    return dict(skull=rotation(side*(16+8*lift-2*set_),14-18*lift+5*set_+.65*settle,side*(2-4*lift+4*set_)),
                chest=rotation(side*(17+3*torso),-2,-3*side*torso),
                offset=(side*(1.0*torso+.55*set_),-1+1.5*torso-.9*set_-.52*settle,4*set_),
                scale=(1+.036*ease(.05,1.52))/124,
                eyes=(side*(-1.6+5.35*eyes-2.04*lift-.58*torso-.32*ease(1.47,1.55)),-1.96+3.80*eyes-2.2*lift+.69*set_,
                      (.61+.39*eyes-.16*set_)*(1-blink),-.36+1.95*brow-.21*settle),
                mouth=(ease(.76,1.32),2.15*set_))

class Scene:
    def __init__(self):
        self.ctx=ctx=gl.create_standalone_context(require=430)
        ctx.enable(gl.DEPTH_TEST)
        self.fb=ctx.simple_framebuffer((1440,2560))
        self.fb.use()
        self.p=p=ctx.program(vertex_shader=VERT,fragment_shader=Path('src/bust.glsl').read_text())
        p['size'].value=self.fb.size
        # Isolated material swatches from the approved sheet, no baked facial features.
        with np.load('src/swatch.npz') as textures:
            self.materials=ctx.texture((128,256),3,textures['atlas'].tobytes())
        self.materials.build_mipmaps()
        self.materials.use(0)
        p['swatch'].value=0
        bg=np.zeros((3,13),'f')
        bg[:,:2]=[[-1,-1],[3,-1],[-1,3]]
        bg[:,5]=9
        buf=ctx.buffer(np.vstack([bg,build()]))
        self.mesh=ctx.vertex_array(p,[(buf,'3f 2f 1f 3f 1f 3f','xyz','coords','material','color','weight','normal')])
    def frame(self,params):
        self.fb.clear()
        for key,v in params.items():
            if key in ('skull','chest'):self.p[key].write(v.T.astype('f').tobytes())
            else:self.p[key].value=v
        self.mesh.render()
        return Image.frombytes('RGB',self.fb.size,self.fb.read(alignment=1),'raw','RGB',0,-1).resize((720,1280),Image.Resampling.LANCZOS)

def run(args):
    if args.endswith(' --reference'):
        from reference_input import prepare
        folder,index=args.removesuffix(' --reference').rsplit(maxsplit=1)
        return prepare(Path(folder),int(index))
    inspect=args.endswith(' --inspect')
    still=args.endswith(' --still')
    folder,index=args.removesuffix(' --inspect').removesuffix(' --still').rsplit(maxsplit=1)
    fps,count,delay,side,start=bind(Path(folder),int(index))
    clock=time.perf_counter()
    scene=Scene()
    def frame(i):return scene.frame(pose(i,fps,delay,side))
    if still:
        out=Path('output')/('Look up - '+Path(folder).name+'.png')
        if out.exists():raise FileExistsError(out)
        i=delay+round(.5*fps)
        frame(i).save(out)
        print(out.resolve(),scene.ctx.info['GL_RENDERER'],start+i)
        return
    if inspect:
        for i in (0,10,18,count-1):frame(i).save('temp/pose%d.png'%i)
        return
    out=Path('output')/('Look up - '+Path(folder).name+'.mp4')
    if out.exists():raise FileExistsError(out)
    ff=imageio_ffmpeg.get_ffmpeg_exe()
    cmd=[ff,'-nostdin','-loglevel','error','-n','-f','rawvideo','-pixel_format','rgb24','-video_size','720x1280',
         '-framerate',str(fps),'-i','pipe:0','-vf','scale=out_color_matrix=bt709,format=yuv420p','-colorspace','bt709',
         '-color_primaries','bt709','-color_trc','bt709','-c:v','h264_amf','-quality','quality','-rc','cqp',
         '-qp_i','13','-qp_p','15','-g','48','-movflags','+faststart',str(out)]
    with subprocess.Popen(cmd,stdin=subprocess.PIPE) as proc:
        for i in range(count):proc.stdin.write(frame(i).tobytes())
        proc.stdin.close()
        if proc.wait():raise RuntimeError('AMF encode failed')
    elapsed=time.perf_counter()-clock
    decoded=subprocess.check_output([ff,'-v','error','-xerror','-i',str(out),'-f','framemd5','-']).splitlines()
    lines=[l for l in decoded if not l.startswith(b'#')]
    if len(lines)!=count:raise RuntimeError('Wrong frame count')
    stats=dict(source=folder,shot=int(index),start=start,delay=delay,frames=count,fps=fps,
               seconds=elapsed,adapter=scene.ctx.info['GL_RENDERER'],sha256=hashlib.sha256(out.read_bytes()).hexdigest())
    print(out.resolve(),stats)
    out.with_suffix('.json').write_text(json.dumps(stats,indent=2))
