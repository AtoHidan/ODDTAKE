import subprocess,json,time
from pathlib import Path
import numpy as np,moderngl as gl,imageio_ffmpeg
from PIL import Image
from perform import setup,frame
W,H=1280,720
v="""#version 430
void main(){
vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);
gl_Position=vec4(p*2.-1.,0.,1.);
}"""
def film(spec,folder,mouth,review=False):
    const,cuts=setup(spec)
    (folder/'timeline.json').write_text(json.dumps(dict(cuts=cuts,film=spec),indent=2),encoding='utf8')
    ctx=gl.create_standalone_context(require=430)
    print('Renderer',ctx.info['GL_RENDERER'],flush=True)
    samples=1 if review else 2
    original=Path('src/stage.glsl').read_text()
    common=original[original.index('float sat('):original.index('vec3 local(')]+original[original.index('void put('):original.index('vec3 map(')]
    source=Path('src/film.glsl').read_text().replace('// COMMON',common)
    prog=ctx.program(vertex_shader=v,fragment_shader=source)
    stage=ctx.vertex_array(prog,[])
    image=Image.open(folder/'scenery.png').convert('RGB')
    back=ctx.texture(image.size,3,image.tobytes());back.build_mipmaps()
    back.repeat_x=back.repeat_y=False
    back.use(1);prog['painting'].value=1
    tex=ctx.texture((W*samples,H*samples),4)
    tex.filter=(gl.LINEAR,gl.LINEAR)
    canvas=ctx.framebuffer([tex])
    down=ctx.program(vertex_shader=v,fragment_shader="""#version 430
uniform sampler2D img;
out vec4 rgb;
void main(){rgb=texture(img,gl_FragCoord.xy/vec2(1280.,720.));}""")
    resolve=ctx.vertex_array(down,[])
    target=ctx.simple_framebuffer((W,H))
    prog['size'].value=tex.size
    for name,val in const.items():prog[name].value=val
    def at(i):
        for name,val in frame(i/30,spec,cuts,mouth[i]).items():prog[name].value=val
        canvas.use();stage.render(vertices=3)
        target.use();tex.use();resolve.render(vertices=3)
        return target.read(components=3,alignment=1)
    if review:
        sheet=Image.new('RGB',(1440,1080))
        for n in range(12):
            data=at(int((n+.34)/12*len(mouth)))
            sheet.paste(Image.frombytes('RGB',(W,H),data).resize((480,270)),(n%3*480,n//3*270))
        sheet.save(folder/'layout.jpg',quality=92)
        return
    args=[imageio_ffmpeg.get_ffmpeg_exe(),'-hide_banner','-loglevel','warning','-y','-f','rawvideo','-pixel_format','rgb24','-video_size','1280x720','-framerate','30','-i','pipe:0','-i',str(folder/'mix.wav'),'-vf','scale=out_color_matrix=bt709,format=yuv420p','-colorspace','bt709','-color_primaries','bt709','-color_trc','bt709','-c:v','h264_amf','-quality','quality','-rc','cqp','-qp_i','15','-qp_p','17','-g','60','-c:a','aac','-b:a','192k','-movflags','+faststart','-metadata','title='+spec['title'],str(folder/'new.mp4')]
    with (folder/'encoder.log').open('wb') as log:
        with subprocess.Popen(args,stdin=subprocess.PIPE,stderr=log) as process:
            for i in range(len(mouth)):
                if i%300==0:print(i,'of',len(mouth),flush=True)
                process.stdin.write(at(i))
            process.stdin.close()
            if process.wait():raise RuntimeError('Encoder failed')
    ctx.release()
if __name__=='__main__':
    p=Path('temp')
    film(json.loads((p/'edit.json').read_text()),p,np.load(p/'lips.npy'),True)
