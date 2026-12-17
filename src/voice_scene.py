"""Write scene-directed dialogue and its exact timing, without rendering video."""
import argparse
import json
from pathlib import Path
import wave

import numpy as np


def build(spec, folder):
    from delivery import parse, require_support, CUES
    from score import cast_speech

    rate = 24000
    cast = {name: dict(actor) for name, actor in spec['cast'].items()}
    lines = [parse(line) for line in spec['lines']]
    if not 1 <= len(lines) <= 24:
        raise ValueError('Provide between one and 24 lines.')
    for line in lines:
        actor = cast[line['speaker']]
        if actor.get('backend') == 'qwen':
            actor['performance'] = 'situational'
            require_support(line, cues=CUES, scene_context=True, intensity=True)
        else:
            require_support(line, cues={'neutral'}, scene_context=False)
    if folder.exists():
        raise FileExistsError(folder)
    silence = np.zeros(round(.3 * rate), dtype=np.int16)
    chunks = [silence]
    timed = []
    pos = len(silence)
    for line, samples in cast_speech(cast, lines):
        if not np.isfinite(samples).all():
            raise ValueError('Non-finite voice samples for '+line['speaker'])
        pcm = np.rint(np.clip(samples, -.98, .98) * 32767).astype('<i2')
        end = pos+len(pcm)
        timed.append(dict(line, start=pos/rate, end=end/rate))
        chunks.extend((pcm,silence))
        pos = end+len(silence)
    # A failed/incomplete take must not leave a results folder resembling a
    # successful scene. Keep existing no-overwrite behavior at publication.
    folder.mkdir(parents=True, exist_ok=False)
    with wave.open(str(folder/'dialogue.wav'), 'wb') as out:
        out.setparams((1,2,rate,0,'NONE','not compressed'))
        out.writeframes(np.concatenate(chunks).tobytes())
    (folder/'cues.json').write_text(json.dumps(timed, indent=2, ensure_ascii=False), encoding='utf8')


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('scene', type=Path)
    p.add_argument('output_folder', type=Path)
    args = p.parse_args(argv)
    build(json.loads(args.scene.read_text(encoding='utf-8-sig')), args.output_folder)
    print(args.output_folder.resolve(),flush=True)
