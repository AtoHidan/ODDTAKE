"""I/O adapter for the native narrow mouth-closure review; no fallback detector."""
import bisect
import hashlib
import json
from pathlib import Path
import subprocess

MAX_FRAMES = 1200
MAX_CLIP_FRAMES = 7200


def _span(start, stop, fps, **details):
    return dict(start_frame=start, end_frame_exclusive=stop,
                start=round(start/fps, 4), end=round(stop/fps, 4), **details)


def _windows(config, cues, width, height):
    rows = config.get('windows')
    if not isinstance(rows, list) or len(rows) > 40:
        raise ValueError('Provide a mouth-review windows array of at most 40 windows')
    stop = 0
    for row in rows:
        if not isinstance(row,dict):
            raise ValueError('Mouth-review window must be an object')
        a, b, cue = (row.get(k) for k in ('start_frame', 'end_frame_exclusive', 'cue'))
        if (any(type(i) is not int for i in (a, b, cue)) or a < stop
                or not a < b <= MAX_CLIP_FRAMES or b-a > MAX_FRAMES or not 0 <= cue < len(cues)):
            raise ValueError('Mouth-review windows must be ordered, disjoint, bounded, and cite a cue index')
        keys = row.get('roi_keyframes')
        if not isinstance(keys, list) or not keys or len(keys) > 120:
            raise ValueError('Provide tight mouth ROI keyframes in each window')
        previous = a-1
        for key in keys:
            if not isinstance(key, list) or len(key) != 5 or any(type(i) is not int for i in key):
                raise ValueError('ROI keyframe must be [frame,x,y,width,height] in source pixels')
            i, x, y, w, h = key
            if (not previous < i < b or x < 0 or y < 0 or w < 12 or h < 12
                    or x+w > width or y+h > height):
                raise ValueError('ROI keyframe order, bounds, or mouth crop size is invalid')
            previous = i
        if keys[0][0] != a or keys[-1][0] != b-1:
            raise ValueError('ROI keyframes must explicitly cover both endpoints of the window')
        anchors = []
        for name in ('closed_frames', 'open_frames'):
            v = row.get(name)
            if (not isinstance(v,list) or not 1 <= len(v) <= 30
                    or any(type(i) is not int or not a <= i < b for i in v)
                    or len(set(v)) != len(v)):
                raise ValueError('Calibration requires distinct closed and open frames within each window')
            anchors.append(v)
        if set(anchors[0]) & set(anchors[1]):
            raise ValueError('One frame cannot calibrate both open and closed')
        yield a, b, cue, keys, anchors
        stop = b


def _track(keys, frame):
    n = bisect.bisect_right(keys, [frame, float('inf')])-1
    base = keys[n]
    if n == len(keys)-1 or frame == base[0]:
        return base[1:]
    following = keys[n+1]
    weight = (frame-base[0])/(following[0]-base[0])
    return [round(a+weight*(b-a)) for a,b in zip(base[1:],following[1:])]


def check_mouth(video, dialogue, cues, config, native):
    import cv2
    import numpy as np
    from scipy.io import wavfile

    if not isinstance(config,dict) or config.get('version') != 1:
        raise ValueError('Mouth review configuration requires version 1')
    expected = config.get('video_sha256')
    if expected is not None:
        if (not isinstance(expected,str) or len(expected)!=64
                or any(c not in '0123456789abcdefABCDEF' for c in expected)):
            raise ValueError('video_sha256 must be a SHA-256 digest')
        with video.open('rb') as f:
            if hashlib.file_digest(f,'sha256').hexdigest() != expected.lower():
                raise ValueError('Mouth-review annotation belongs to a different file')
    rate, pcm = wavfile.read(dialogue)
    if pcm.ndim != 1 or pcm.dtype.kind not in 'if' or not len(pcm):
        raise ValueError('Use a video-aligned dry mono PCM dialogue WAV')
    audio = pcm.astype(np.float64)
    if pcm.dtype.kind == 'i':
        audio /= np.iinfo(pcm.dtype).max+1
    if not np.isfinite(audio).all() or np.max(np.abs(audio)) > 1:
        raise ValueError('Dialogue PCM must contain finite normalized samples')
    if not 8000 <= rate <= 192000:
        raise ValueError('Dialogue WAV sample rate is out of bounds')
    spans = []
    for c in cues:
        a,b = (float(c[k]) for k in ('start','end'))
        if (not 0 <= a < b <= (len(audio)+1)/rate
                or (spans and a < spans[-1][1]) or not c.get('speaker')):
            raise ValueError('Use ordered nonoverlapping dialogue cues within dry audio')
        spans.append((a,b))

    cap = cv2.VideoCapture(str(video))
    reports = []
    all_ranges = []
    covered = {i:set() for i in range(len(cues))}
    try:
        if not cap.isOpened():
            raise ValueError('Cannot decode video for mouth review')
        fps = cap.get(cv2.CAP_PROP_FPS)
        w,h = (int(cap.get(k)) for k in (cv2.CAP_PROP_FRAME_WIDTH,cv2.CAP_PROP_FRAME_HEIGHT))
        if (not 12 <= fps <= 60 or abs(float(config.get('fps',0))-fps) > .001
                or config.get('source_size') != [w,h]):
            raise ValueError('Mouth-review annotations require the exact constant frame rate and source size')
        frame = 0
        for a,b,cue,keys,anchors in _windows(config,cues,w,h):
            start,end = spans[cue]
            # Do not evaluate listener holds or different speakers against this mouth.
            if not any(start <= (i+.5)/fps < end for i in range(a,b)):
                raise ValueError('Mouth-review window does not intersect its dialogue cue')
            for j,(lo,hi) in enumerate(spans):
                if j != cue and max(a/fps,lo) < min(b/fps,hi):
                    raise ValueError('Split mouth ROI windows at other dialogue cues')
            header = [str(fps),str(b-a),str(len(anchors[0])),str(len(anchors[1]))]
            header.extend(str(i-a) for v in anchors for i in v)
            payload = [' '.join(header)]
            while frame < b:
                ok, image = cap.read()
                if not ok:
                    raise ValueError('Mouth-review window extends past decoded frames')
                if abs(cap.get(cv2.CAP_PROP_POS_MSEC)/1000 - frame/fps) > .5/fps:
                    raise ValueError('Mouth review needs zero-origin constant-rate video timestamps')
                if frame >= a:
                    x,y,cw,ch = _track(keys,frame)
                    gray = cv2.cvtColor(image[y:y+ch,x:x+cw],cv2.COLOR_BGR2GRAY)
                    patch = cv2.resize(gray,(21,24),interpolation=cv2.INTER_AREA)
                    rms = -1.
                    if start <= (frame+.5)/fps < end:
                        covered[cue].add(frame)
                        lo = max(round(start*rate),round(frame*rate/fps))
                        hi = min(round(end*rate),round((frame+1)*rate/fps))
                        if hi > lo:
                            rms = float(np.sqrt(np.mean(audio[lo:hi]**2)))
                    payload.append(f'{rms:.7g} {patch.tobytes().hex()}')
                frame += 1
            if native is None or not native.is_file():
                raise ValueError('Build native/mouth-review or set --mouth-native to the executable')
            proc = subprocess.run([str(native.resolve())],input='\n'.join(payload)+'\n',
                                  capture_output=True,text=True,timeout=10)
            if proc.returncode:
                raise ValueError(proc.stderr.strip() or 'Native mouth review failed')
            result = json.loads(proc.stdout)
            ranges = [_span(a+x,a+y,fps,cue=cue,speaker=cues[cue]['speaker'],
                            check='strong_dialogue_while_mouth_held_closed')
                      for x,y in result.pop('ranges')]
            all_ranges.extend(ranges)
            reports.append(_span(a,b,fps,cue=cue,speaker=cues[cue]['speaker'],**result))
    finally:
        cap.release()

    uncovered = []
    for i,(a,b) in enumerate(spans):
        lo,hi = max(0,int(np.ceil(a*fps-.5))),max(0,int(np.ceil(b*fps-.5)))
        if any(f not in covered[i] for f in range(lo,hi)):
            uncovered.append(dict(cue=i,speaker=cues[i]['speaker'],
                                  frames_without_roi=hi-lo-len(covered[i])))
    if all_ranges:
        status = 'review_required'
    elif not reports:
        status = 'unassessed_no_roi'
    elif uncovered or any(w['status']!='no_sustained_closed_mouth_detected' for w in reports):
        status = 'partial_or_unassessed'
    else:
        status = 'no_sustained_closed_mouth_detected'
    return dict(status=status, windows=reports, ranges=all_ranges, missing_roi=uncovered,
                visual_and_listening_review_required=True)
