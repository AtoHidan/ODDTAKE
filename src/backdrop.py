import json,sys,subprocess
from pathlib import Path
def get():
    from fetch import fetch,curl
    f=Path('proof/matte.json')
    if not f.exists():
        m='Lykon/DreamShaper'
        info=json.loads(curl('https://huggingface.co/api/models/'+m+'?blobs=true'))
        item=next(x for x in info['siblings'] if x['rfilename']=='DreamShaper_8_pruned.safetensors')
        assert item['size']<2150000000
        f.write_text(json.dumps([f"https://huggingface.co/{m}/resolve/{info['sha']}/{item['rfilename']}",'assets/dream.safetensors',item['size'],item['lfs']['sha256']]))
    fetch(*json.loads(f.read_text()))
def paint(art,folder):
    out=folder/'scenery.png'
    prompt='wide cinematic environment painting, empty location, '+art['landscape'][:270]+', miniature diorama, lush, volumetric light, atmospheric depth, handcrafted animated movie, saturated colors, soft bokeh'
    command=['deps/vulkan/sd-cli.exe','-m','assets/dream.safetensors','--backend','vulkan0','--steps','20','--sampling-method','euler_a','--cfg-scale','6.5','-W','896','-H','512','-p',prompt,'-n','people, figure, human, face, robot, creature, text, letters, logos, signature, border, watermark, cartoon character','-s',str(art['seed']),'-o',str(out)]
    with (folder/'paint.log').open('wb') as f:subprocess.run(command,check=True,stdout=f,stderr=f,timeout=145)
    if not out.is_file():raise RuntimeError('No scenic plate')
if __name__=='__main__':get()
