"""Checked transport for a native-planned silent whole-frame opening job."""
import hashlib
import io
import json
from pathlib import Path
import re


def _digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f,'sha256').hexdigest()


def read_plan(plan_path, reference):
    with plan_path.open(encoding='utf-8-sig') as f:
        source=f.read(65537)
    if len(source)>65536:
        raise ValueError('Opening source plan is oversized')
    opening=json.loads(source)
    if not isinstance(opening,dict) or opening.get('decision')!='whole_frame_silent_performance':
        raise ValueError('No reserved silent opening; use the existing speaker slot without delaying dialogue')
    r=opening.get('source_generation')
    if (not isinstance(r,dict) or r.get('schema')!='oddtake-opening-source' or r.get('version')!=1
            or r.get('status')!='planned' or r.get('provider')!='ltx_silent_whole_frame'
            or r.get('fps')!=24 or not isinstance(r.get('slot_id'),str)
            or not r['slot_id'].strip()):
        raise ValueError('Opening needs a supported native 24 fps silent source plan')
    render,span,prompt=r.get('generation_frames'),r.get('delivery_frames'),r.get('prompt')
    if (type(render) is not int or not 17<=render<=121 or (render-1)%8
            or not isinstance(span,list) or len(span)!=2 or any(type(i) is not int for i in span)
            or span[0]!=8 or not span[0]<span[1]<=render-8
            or opening.get('start_frame')!=0 or opening.get('frames')!=span[1]-span[0]
            or r.get('authored_frames')!=[0,span[1]-span[0]]
            or render!=1+8*((span[1]+14)//8)
            or not isinstance(prompt,str) or not prompt.strip() or len(prompt)>4000):
        raise ValueError('Invalid native opening render or delivery window')
    pinned=r.get('reference_sha256')
    if (not isinstance(pinned,str) or not re.fullmatch('[a-f0-9]{64}',pinned)
            or opening.get('plate_sha256')!=pinned or _digest(reference)!=pinned):
        raise ValueError('Opening reference differs from the native planned source')
    return r


def reference_image(reference, recipe, width, height, output=None):
    """Preserve the approved whole frame; resize only without an aspect change."""
    from PIL import Image

    with reference.open('rb') as f:
        data=f.read(32*1024*1024+1)
    if len(data)>32*1024*1024 or hashlib.sha256(data).hexdigest()!=recipe['reference_sha256']:
        raise ValueError('Opening reference changed or is too large to stage')
    with Image.open(io.BytesIO(data)) as original:
        if original.width*original.height>12_000_000 or getattr(original,'n_frames',1)!=1:
            raise ValueError('Use one bounded approved opening image')
        # An EXIF rotation would invalidate the annotated source boxes.
        if original.getexif().get(274,1)!=1:
            raise ValueError('Use the approved upright PNG with no EXIF rotation')
        a,b=original.size
        if a*height!=b*width:
            raise ValueError('Opening reference and generation size must share the exact aspect; no crop or stretch')
        if output is not None:
            frame=original.convert('RGB')
            if frame.size!=(width,height):
                frame=frame.resize((width,height),Image.Resampling.LANCZOS)
            with output.open('xb') as f:
                frame.save(f,'PNG')
        return [a,b]


def graph(root, reference, output, recipe, width, height, seed, sigmas):
    if not 0<=seed<=2**32-1:
        raise ValueError('Opening seed must be a nonnegative 32-bit integer')
    assets=root/'assets/ltx-test'
    names=dict(REFERENCE=reference,OUTPUT=output,MODEL=assets/'transformer.gguf',
               ENCODER=assets/'encoder.gguf',VAE=assets/'video-vae.safetensors',
               AUDIO_VAE=assets/'audio-vae.safetensors')
    literals={k:json.dumps(v.as_posix(),ensure_ascii=False) for k,v in names.items()}
    literals.update(PROMPT=json.dumps(recipe['prompt'],ensure_ascii=False),
                    WIDTH=str(width),HEIGHT=str(height),FRAMES=str(recipe['generation_frames']),
                    SEED=str(seed),SIGMAS=sigmas)
    template=(Path(__file__).with_name('opening_source.dgl')).read_text(encoding='utf-8')
    return re.sub(r'@([A-Z_]+)@',lambda m:literals[m[1]],template)


def delivery_filter(recipe):
    a,b=recipe['delivery_frames']
    return f'trim=start_frame={a}:end_frame={b},setpts=PTS-STARTPTS'
