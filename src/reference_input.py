"""Local conditioning preflight. Never construct a character mesh or generate frames."""
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np
from PIL import Image
from reversal import LEAD, REF

SHEET = Path('assets/wan/approved.png')
VAE = Path('assets/wan/wan_2.1_vae.safetensors')


def checked(path, expected):
    with path.open('rb') as src:
        if hashlib.file_digest(src, 'sha256').hexdigest() != expected:
            raise ValueError(f'Unexpected reference or weights: {path}')


def prepare(folder, index):
    from closeup import bind
    fps, count, delay, side, start = bind(folder, index)
    if side != 1:
        raise ValueError('No approved mirrored view')
    checked(SHEET, '1592ded275edf344612610bdeb2a28579fba5d8beabf0991302e19fe60e86a16')
    checked(VAE, '2fc39d31359a4b0a64f55876d8ff7fa8d780956ae2cb13463b0223e15148976b')
    run = Path(tempfile.mkdtemp(dir='runs', prefix='reference-'))
    output = run/'prefix.npy'
    with tempfile.TemporaryDirectory(dir='temp') as scratch:
        crop = Path(scratch)/'input.npy'
        subprocess.run(['deps/vulkan/sd-cli.exe','-M','dgl','--script','src/reference.dgl',
                        '--autodl','off','--dgl-input','sheet=@'+str(SHEET),
                        '--tensor','reference',str(output),'--tensor','crop',str(crop)],check=True)
        view = np.load(crop).squeeze()
        expected = np.asarray(Image.open(SHEET).convert('RGB'))[46:958,:512]
        if not np.array_equal(view,expected):
            raise ValueError(f'Crop mismatch: {view.shape} {view.dtype}')
    z = np.load(output)
    print('Prefix',z.shape,z.dtype)
    if z.shape != (1,32,1,114,64) or not np.isfinite(z).all() or z[:,16:].any() or z[:,:16].std()<1e-4:
        raise ValueError('Invalid reference conditioning')
    info = dict(actor=LEAD, reference=REF, source=str(folder), shot=index, fps=fps,
                start=start, delay=delay, frames=count, crop=[0,46,512,958],
                input_verified=True, prefix_shape=z.shape, prefix_std=float(z[:,:16].std()),
                status='reference encoded only', motion_verified=False)
    (run/'reference.json').write_text(json.dumps(info,indent=2))
    print(run,info)
