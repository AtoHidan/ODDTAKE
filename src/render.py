import os,sys,time
from pathlib import Path
P=Path
root=P(__file__).resolve().parents[1]
os.chdir(root)
os.environ.update(TEMP=str(root/'temp'),TMP=str(root/'temp'))
sys.path.insert(0,str(root/'deps'))
begin=time.perf_counter()
import json,subprocess,moderngl as gl,imageio_ffmpeg, numpy as np
from blocking import frame
from PIL import Image
spec=json.loads(P('src/scene.json').read_text())
W,H=1280,720
fps=spec['fps']
F=spec['seconds']*fps
review='--review' in sys.argv
samples=1 if review else 2
if not review:
    from sound import sound
    anim,lines=sound(spec)
    P('proof/lines.json').write_text(json.dumps(lines,indent=2))
else:anim=np.zeros((F,7))
speech=time.perf_counter()-begin
ctx=gl.create_standalone_context(require=430)
print(ctx.info['GL_RENDERER'],flush=True)
vert="""#version 430
void main(){
 vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);
 gl_Position=vec4(p*2.-1.,0.,1.);
}"""
prog=ctx.program(vertex_shader=vert,fragment_shader=P('src/stage.glsl').read_text())
stage=ctx.vertex_array(prog,[])
tex=ctx.texture((W*samples,H*samples),4)
tex.filter=(gl.LINEAR,gl.LINEAR)
canvas=ctx.framebuffer([tex])
down=ctx.program(vertex_shader=vert,fragment_shader="""#version 430
uniform sampler2D img;
out vec4 rgb;
void main(){rgb=texture(img,gl_FragCoord.xy/vec2(1280.,720.));}""")
resolve=ctx.vertex_array(down,[])
target=ctx.simple_framebuffer((W,H))
prog['size'].value=tex.size
def at(i):
    t=i/fps
    eye,look,pose,face,mood,hands,press=frame(t,anim[i])
    for name,v in [('eye',eye),('look',look),('pose',pose),('face',face),('mood',mood),('hands',hands),('press',press),('t',t)]:
        prog[name].value=v
    canvas.use()
    stage.render(vertices=3)
    target.use()
    tex.use()
    resolve.render(vertices=3)
    return target.read(components=3,alignment=1)
if review:
    cuts=[.7,3.7,5.1,7.21,8.76,9.7,11.5,12.55,13.6,15.5,17.2,1.95]
    sheet=Image.new('RGB',(1440,1080))
    for n,t in enumerate(cuts):
        image=Image.frombytes('RGB',(W,H),at(round(fps*t)))
        if not n:image.save('proof/start.png')
        sheet.paste(image.resize((480,270)),(n%3*480,n//3*270))
    sheet.save('proof/review.jpg',quality=92)
    print(time.perf_counter()-begin);quit()
cmd=[imageio_ffmpeg.get_ffmpeg_exe(),'-hide_banner','-loglevel','warning','-y','-f','rawvideo','-pixel_format','rgb24','-video_size',f'{W}x{H}','-framerate',str(fps),'-i','pipe:0','-i','temp/mix.wav','-vf','scale=out_color_matrix=bt709,format=yuv420p','-colorspace','bt709','-color_primaries','bt709','-color_trc','bt709','-c:v','h264_amf','-quality','quality','-rc','cqp','-qp_i','15','-qp_p','17','-g','60','-c:a','aac','-b:a','192k','-movflags','+faststart','-metadata','title=Instant Family','temp/current.mp4']
process=subprocess.Popen(cmd,stdin=subprocess.PIPE)
print('PIDs',os.getpid(),process.pid,flush=True)
start=time.perf_counter()
for i in range(F):
    process.stdin.write(at(i))
    if i%60==0:print(i,round(time.perf_counter()-start,2),flush=True)
process.stdin.close()
if process.wait():raise RuntimeError('AMF encode failed')
dest=P('output/Instant Family.mp4')
P('temp/current.mp4').replace(dest)
now=time.perf_counter()
stats=dict(render_pid=os.getpid(),encoder_pid=process.pid,adapter=ctx.info['GL_RENDERER'],gl=ctx.info['GL_VERSION'],total_sec=now-begin,speech_mix_import_sec=speech,render_encode_sec=now-start,frames=F,bytes=dest.stat().st_size,supersample=samples)
print(stats)
P('proof/timing.json').write_text(json.dumps(stats,indent=2))
