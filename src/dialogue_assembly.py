"""Assemble frame-counted real shots and a locked PCM dialogue track, without GPU work.

Slots declare ``id``, ``kind``, ``source``, ``source_start_frame`` and
``frames``. Dialogue slots also declare ``actor``. All paths are relative to
the manifest. An optional ``locked_slot`` pins any one slot to a whole
reviewed source. The WAV and cue JSON must already share final timing.
For optional guide alignment, a dialogue slot's ``source_cues`` lists
``{cue: zero_based_index, start: seconds, end: seconds}`` in the source clip.

This verifies the declaration and actual decoded motion, not visual identity,
mouth shapes, matches of speech sound to phonemes, or acting quality.
"""

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import wave

import numpy as np


STILL_DELTA = .12
KINDS = {'dialogue', 'intro', 'reaction', 'insert'}


def _integer(value, name, minimum, maximum=None):
    if type(value) is not int or value < minimum or (maximum is not None and value > maximum):
        raise ValueError(f'Invalid integer {name}: {value!r}')
    return value


def _seconds(value, name):
    if type(value) not in (int, float) or not math.isfinite(value) or value < 0:
        raise ValueError(f'Invalid time for {name}: {value!r}')
    return value


def _path(base, value, name):
    if not isinstance(value, str) or not value.strip():
        raise ValueError(f'Missing {name} path')
    path = (base / value).resolve()
    if not path.is_file():
        raise ValueError(f'Missing {name}: {path}')
    return path


def _pcm(path):
    try:
        with wave.open(str(path), 'rb') as sound:
            frames, rate = sound.getnframes(), sound.getframerate()
            if frames < 1 or len(sound.readframes(frames)) != frames * sound.getnchannels() * sound.getsampwidth():
                raise ValueError('Empty or truncated PCM')
            return frames, rate
    except (wave.Error, EOFError) as exc:
        raise ValueError(f'Expected a readable PCM WAV: {path}') from exc


def _sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def _decode(path, fps):
    import cv2

    cap = cv2.VideoCapture(str(path))
    measured = cap.get(cv2.CAP_PROP_FPS)
    changes, previous = [], None
    try:
        if not cap.isOpened() or not math.isfinite(measured) or abs(measured-fps) > .02:
            raise ValueError(f'Expected a video at {fps} fps, found {measured:g}: {path}')
        while True:
            ok, frame = cap.read()
            if not ok:
                break
            sample = cv2.resize(frame, (160,90), interpolation=cv2.INTER_AREA).astype(np.int16)
            if previous is not None:
                changes.append(float(np.abs(sample-previous).mean()))
            previous = sample
    finally:
        cap.release()
    if previous is None:
        raise ValueError(f'No decoded video frames: {path}')
    return changes


def _still_run(changes):
    longest = current = 0
    for delta in changes:
        current = current+1 if delta <= STILL_DELTA else 0
        longest = max(longest,current)
    return longest


def validate(manifest, base):
    """Return a validated frame timeline and a report; never render on failure."""
    if not isinstance(manifest,dict):
        raise ValueError('Manifest must be a JSON object')
    # The historical compatibility implementation cannot provide decoded
    # native acting/production checks. Never turn its absence into approval.
    if manifest.get('assembly_version',1) != 1 or any(
            key in manifest for key in ('opening_motion','acting_readiness')):
        raise ValueError('This production manifest requires the current native dialogue assembler')
    fps = _integer(manifest.get('fps',24), 'fps', 8, 120)
    width = _integer(manifest.get('width',768), 'width', 2, 3840)
    height = _integer(manifest.get('height',432), 'height', 2, 2160)
    if width % 2 or height % 2:
        raise ValueError('Output dimensions must be even')
    audio = _path(base,manifest.get('audio'),'dialogue WAV')
    cues = json.loads(_path(base,manifest.get('cues'),'cue JSON').read_text(encoding='utf-8-sig'))
    if not isinstance(cues,list) or not cues:
        raise ValueError('Expected nonempty list of spoken cues')
    pcm_frames, rate = _pcm(audio)
    duration_frames = (pcm_frames*fps+rate-1)//rate
    cue_frames = []
    previous = 0.
    for index,cue in enumerate(cues):
        if not isinstance(cue,dict):
            raise ValueError(f'Cue {index} must be a JSON object')
        start = _seconds(cue.get('start'),f'cue {index} start')
        end = _seconds(cue.get('end'),f'cue {index} end')
        speaker = cue.get('speaker')
        if not isinstance(speaker,str) or not speaker.strip() or not (previous <= start < end <= pcm_frames/rate+1e-7):
            raise ValueError(f'Invalid speaker or overlapping/out-of-track cue {index}')
        # A shot must cover every presentation frame touched by speech.
        cue_frames.append((math.floor(start*fps+1e-7),math.ceil(end*fps-1e-7)))
        previous = end

    entries = manifest.get('slots')
    if not isinstance(entries,list) or not (1 <= len(entries) <= 32):
        raise ValueError('Provide 1 to 32 ordered frame-counted slots')
    locked = manifest.get('locked_slot')
    if locked is not None and not isinstance(locked,dict):
        raise ValueError('locked_slot must be a JSON object')
    slots, changes, ids = [], {}, set()
    pos = 0
    for row in entries:
        if not isinstance(row,dict):
            raise ValueError('Every slot must be a JSON object')
        name, kind = row.get('id'),row.get('kind')
        if not isinstance(name,str) or not name.strip() or name in ids or kind not in KINDS:
            raise ValueError(f'Invalid/duplicate slot id or kind: {name!r}, {kind!r}')
        ids.add(name)
        length = _integer(row.get('frames'),f'{name} frames',2)
        offset = _integer(row.get('source_start_frame',0),f'{name} source_start_frame',0)
        source = _path(base,row.get('source'),f'{name} moving source')
        end = pos+length
        hits = [i for i,(l,r) in enumerate(cue_frames) if l<end and r>pos]
        actor = row.get('actor')
        if kind == 'dialogue':
            if not hits or not isinstance(actor,str) or any(cues[i]['speaker'] != actor for i in hits):
                raise ValueError(f'Speaker coverage mismatch in {name}: actor {actor!r}, cues {hits}')
        elif hits:
            raise ValueError(f'Non-dialogue slot {name} overlaps cue(s) {hits}')
        aligned = []
        if 'source_cues' in row:
            markers = row['source_cues']
            if not isinstance(markers,list) or kind != 'dialogue':
                raise ValueError(f'{name} source_cues requires a dialogue slot and a list')
            for marker in markers:
                if not isinstance(marker,dict):
                    raise ValueError(f'{name} source cue marker must be an object')
                i = _integer(marker.get('cue'),f'{name} source cue',0,len(cues)-1)
                if i not in hits or i in aligned:
                    raise ValueError(f'{name} marks an absent or duplicate source cue {i}')
                a = _seconds(marker.get('start'),f'{name} source cue {i} start')
                b = _seconds(marker.get('end'),f'{name} source cue {i} end')
                # Integer source trims can round a real guide anchor by up to
                # a frame. Anything greater means a different alignment.
                shift = (pos-offset)/fps
                if (not offset/fps <= a < b <= (offset+length)/fps
                        or max(abs(a+shift-cues[i]['start']),abs(b+shift-cues[i]['end'])) > 1/fps+1e-7):
                    raise ValueError(f'{name} source cue {i} does not align with the WAV cue')
                aligned.append(i)
        if source not in changes:
            changes[source] = _decode(source,fps)
        source_deltas = changes[source]
        if offset+length > len(source_deltas)+1:
            raise ValueError(f'{name} needs frames {offset}:{offset+length}, source only has {len(source_deltas)+1}')
        selected = source_deltas[offset:offset+length-1]
        if np.mean(np.asarray(selected)>STILL_DELTA) < .20 or _still_run(selected)/fps > .65:
            raise ValueError(f'{name} is static or has a long repeated-frame hold')
        for i in hits:
            a,b = cue_frames[i]
            audible_slice = selected[max(0,a-pos):max(0,min(length-1,b-pos-1))]
            if audible_slice and _still_run(audible_slice)/fps > .33:
                raise ValueError(f'{name} holds on static frames during spoken cue {i}')
        slots.append(dict(id=name,kind=kind,actor=actor,source=source,start_frame=pos,
                          source_start_frame=offset,frames=length,cues=hits,aligned_source_cues=aligned))
        pos = end
    if pos != duration_frames:
        raise ValueError(f'Slots total {pos} frames, locked WAV needs exactly {duration_frames}')
    if locked:
        chosen = next((s for s in slots if s['id']==locked.get('slot_id')),None)
        path = _path(base,locked.get('source'),'locked source')
        frames = _integer(locked.get('frames'), 'locked slot frames',2)
        if (chosen is None or chosen['source'] != path or chosen['source_start_frame'] != 0 or chosen['frames'] != frames
                or len(changes[path])+1 != frames):
            raise ValueError('Use the entire exact locked source in its planned slot')
        digest = _sha(path)
        if locked.get('sha256') and digest != locked['sha256'].lower():
            raise ValueError('Locked source SHA-256 does not match approval')
    else:
        digest = None
    return dict(audio=audio, fps=fps, width=width, height=height, slots=slots,
                frames=duration_frames, locked_source_sha256=digest)


def _encode(plan, output):
    from imageio_ffmpeg import get_ffmpeg_exe

    if output.suffix.lower() != '.mp4' or output.exists():
        raise ValueError('Choose a new .mp4 output path')
    fps,w,h = plan['fps'],plan['width'],plan['height']
    slots = plan['slots']
    base = [get_ffmpeg_exe(),'-nostdin','-hide_banner','-v','error']
    cmd = base.copy()
    filters = []
    for i,slot in enumerate(slots):
        cmd += ['-i',str(slot['source'])]
        a = slot['source_start_frame']
        b = a+slot['frames']
        filters.append(f'[{i}:v:0]trim=start_frame={a}:end_frame={b},settb=1/{fps},setpts=N,'
                       f'scale={w}:{h}:force_original_aspect_ratio=decrease:force_divisible_by=2,'
                       f'pad={w}:{h}:(ow-iw)/2:(oh-ih)/2,setsar=1,format=yuv420p[v{i}]')
    filters.append(''.join(f'[v{i}]' for i in range(len(slots)))+
                   f'concat=n={len(slots)}:v=1:a=0[j];[j]settb=1/{fps},setpts=N[out]')
    cmd += ['-i',str(plan['audio']),'-filter_complex_threads','1','-filter_complex',';'.join(filters),
            '-map','[out]','-map',f'{len(slots)}:a:0','-fps_mode','passthrough',
            '-c:v','libx264','-preset','fast','-crf','16','-c:a','aac','-b:a','160k','-movflags','+faststart']
    with TemporaryDirectory(prefix='.assembly-',dir=output.parent) as temp:
        candidate = Path(temp)/'candidate.mp4'
        subprocess.run(cmd+[str(candidate)],check=True,timeout=300)
        if len(_decode(candidate,fps))+1 != plan['frames']:
            raise ValueError('Output frame count differs from the locked timeline')
        subprocess.run(base+['-xerror','-i',str(candidate),'-map','0:v:0','-map','0:a:0','-f','null','-'],
                       check=True,timeout=90)
        os.link(candidate,output)  # Atomic, same directory/volume, never replaces an existing deliverable.


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('manifest',type=Path)
    parser.add_argument('output',type=Path,nargs='?')
    parser.add_argument('--check',action='store_true',help='Validate and report; do not write an MP4.')
    args = parser.parse_args(argv)
    if args.check == bool(args.output):
        parser.error('Choose either --check or a new output MP4.')
    try:
        # The old command line remains valid, but the compiled production lane
        # owns validation and publication when installed. Keep the Python
        # implementation as the unbuilt compatibility and parity reference.
        configured = os.environ.get('ODDTAKE_DIALOGUE_NATIVE')
        native = Path(configured) if configured else (
            Path(__file__).resolve().parents[1] / 'temp/native-dialogue-assembly/Release/dialogue-assembly.exe'
        )
        if configured or (os.name == 'nt' and native.is_file()):
            env = os.environ.copy()
            if not (env.get('ODDTAKE_FFMPEG') or env.get('IMAGEIO_FFMPEG_EXE')):
                try:
                    from imageio_ffmpeg import get_ffmpeg_exe
                    bundled = Path(get_ffmpeg_exe())
                    if bundled.is_file():
                        env['ODDTAKE_FFMPEG'] = str(bundled.resolve())
                except (ImportError, RuntimeError):
                    pass  # The native executable also checks its own directory and PATH.
            return subprocess.run([str(native.resolve()), str(args.manifest),
                                   str(args.output) if args.output else '--check'], env=env).returncode
        plan = validate(json.loads(args.manifest.read_text(encoding='utf-8-sig')),args.manifest.resolve().parent)
        if args.output:
            _encode(plan,args.output.resolve())
        print(json.dumps(dict(plan,status='assembled' if args.output else 'validated',
                              visual_and_listening_review_required=True),default=str,indent=2))
        return 0
    except (ValueError,TypeError,KeyError,OSError,subprocess.SubprocessError) as exc:
        print(f'Assembly rejected: {exc}',file=sys.stderr)
        return 2


if __name__ == '__main__':
    sys.exit(main())
