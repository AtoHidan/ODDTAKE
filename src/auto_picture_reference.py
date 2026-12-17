"""Checked imported picture for the first visible speaking shot, only.

This is not a setting-image compositor and the installed renderer does not
accept motion clips. The native UI reviews angle/actor and explicitly chooses
contain fit; this module validates residency, dimensions and exact bytes.
"""
from hashlib import sha256
from io import BytesIO
import json
from pathlib import Path

from PIL import Image, UnidentifiedImageError

from auto_staged_draft import SHA, _ordinary, _pairs, _uuid
from auto_voice_cues import VISIBLE_ANGLES
from prepared_generation import pinned_bytes

FRAME = (512,288)
MAX_CATALOG = 4*1024**2
MAX_BLOB = 32*1024**2
MAX_PIXELS = 16*1024**2
FORMATS = {'.png':'PNG','.jpg':'JPEG','.jpeg':'JPEG'}


def validate_request(value):
    keys={'version','picture_sha256','picture_orientation','picture_fit','clip_sha256'}
    if (type(value) is not dict or not set(value)<=keys or type(value.get('version')) is not int
            or value['version']!=1):
        raise ValueError('Choose a reviewed Production starting frame or clear the reference.')
    if 'clip_sha256' in value:
        if type(value['clip_sha256']) is not str or not SHA.fullmatch(value['clip_sha256']):
            raise ValueError('The selected video reference checksum is invalid.')
        raise ValueError('This renderer cannot use a video to drive motion. Keep the clip for review or remove it from this render.')
    base={'version','picture_sha256','picture_orientation'}
    if (set(value) not in (base,base|{'picture_fit'})
            or type(value['picture_sha256']) is not str or not SHA.fullmatch(value['picture_sha256'])
            or type(value['picture_orientation']) is not str or value['picture_orientation'] not in VISIBLE_ANGLES
            or ('picture_fit' in value and value['picture_fit']!='contain')):
        raise ValueError('Confirm a front or three-quarter starting frame for the first speaker.')


def load_picture(project, script, value):
    """Snapshot selected source from the current project's normal asset catalog."""
    validate_request(value)
    first=script['speakers'][0]
    turns=script.get('voice_cues',{}).get('turns',[])
    if turns and turns[0].get('coverage','visible')!='visible':
        raise ValueError('This starting picture needs a visible first speaker. Use Choose shot frames for other views.')
    root=Path(project)/'assets'
    path=root/'catalog.json'
    _ordinary(root,directory=True)
    _ordinary(path)
    with path.open('rb') as f:
        data=f.read(MAX_CATALOG+1)
    if not data or len(data)>MAX_CATALOG:
        raise ValueError('The selected project asset list is unavailable.')
    catalog=json.loads(data.decode('utf-8-sig'),object_pairs_hook=_pairs)
    if (type(catalog) is not dict or type(catalog.get('version')) is not int or catalog['version']!=1
            or _uuid(catalog['project_id'])!=_uuid(project.name)
            or type(catalog.get('assets')) is not list or len(catalog['assets'])>10000):
        raise ValueError('Use this project’s imported picture reference.')
    digest=value['picture_sha256']
    matches=[r for r in catalog['assets'] if type(r) is dict and r.get('sha256')==digest]
    if len(matches)!=1:
        raise ValueError('The exact imported picture is unavailable. Choose it again.')
    row=matches[0]
    extension=Path(row.get('path','')).suffix
    size=row.get('bytes')
    if (extension not in FORMATS or row.get('kind')!='Picture reference'
            or row['path'] not in (f'assets/{digest}{extension}',f'assets\\{digest}{extension}')
            or type(size) is not str or not size.isascii() or not size.isdecimal() or len(size)>9
            or not 0<int(size)<=MAX_BLOB):
        raise ValueError('Choose an ordinary imported PNG or JPEG under 32 MiB.')
    source=root/f'{digest}{extension}'
    _ordinary(source)
    raw=pinned_bytes(source,digest,MAX_BLOB)
    if len(raw)!=int(size):
        raise ValueError('The imported picture length changed. Choose it again.')
    png, original, fit_box=normalize(raw,FORMATS[extension],contain=value.get('picture_fit')=='contain')
    return png,dict(source_sha256=digest,first_frame_sha256=sha256(png).hexdigest(),
                    fit=value.get('picture_fit','exact'),input_dimensions=list(original),
                    fit_box=list(fit_box),staged_draft=script['staged_draft'],turn_index=1,
                    speaker_id=first['id'],orientation=value['picture_orientation'])


def normalize(raw, expected_format, *, contain):
    try:
        with Image.open(BytesIO(raw)) as im:
            original=im.size
            w,h=original
            if (im.format!=expected_format or max(w,h)>8192 or w*h>MAX_PIXELS
                    or getattr(im,'n_frames',1)!=1 or im.getexif().get(274,1)!=1):
                raise ValueError('Use one upright PNG or JPEG with at most 16 megapixels.')
            if not contain and (original!=FRAME or im.format!='PNG'):
                raise ValueError('Select Fit to frame in References or choose a 512 × 288 PNG.')
            im.load()
            rgba=im.convert('RGBA')
    except (OSError,UnidentifiedImageError,Image.DecompressionBombError) as error:
        raise ValueError('The imported reference is not a readable PNG or JPEG.') from error
    image=rgba.convert('RGB')
    if rgba.getchannel('A').getextrema()!=(255,255) or all(a==b for a,b in image.getextrema()):
        raise ValueError('Use an opaque, nonblank first frame showing the chosen speaker.')
    if original==FRAME and expected_format=='PNG':
        return raw,original,(0,0,*FRAME)
    width,height=FRAME
    if w*height>=h*width:
        fw,fh=width,max(1,(h*width+w//2)//w)
    else:
        fw,fh=max(1,(w*height+h//2)//h),height
    x,y=(width-fw)//2,(height-fh)//2
    canvas=Image.new('RGB',FRAME,(0,0,0))
    canvas.paste(image.resize((fw,fh),Image.Resampling.LANCZOS),(x,y))
    output=BytesIO()
    canvas.save(output,format='PNG')
    return output.getvalue(),original,(x,y,fw,fh)


def apply_picture(job, frozen_cast, selected):
    png, receipt=selected
    matches=[a for a in frozen_cast if _uuid(a['id'])==receipt['speaker_id']]
    if len(matches)!=1 or '0' not in matches[0]['portraits']:
        raise ValueError('The approved first-frame speaker no longer matches the staged Cast.')
    frame=job/'imported-first-frame.png'
    with frame.open('xb') as f:
        f.write(png)
    matches[0]['portraits']['0']=dict(file=frame.name,who='the exact selected first speaker',
                                    sha256=receipt['first_frame_sha256'],
                                    coverage='visible',picture_actor_id=receipt['speaker_id'],
                                    orientation=receipt['orientation'],action='')
    return dict(receipt,frame_file=frame.name,schema='oddtake-imported-first-frame',version=1,
                purpose='visible_start_frame',source_role='picture_reference',
                motion_reference_used=False,setting_reference_used=False)
