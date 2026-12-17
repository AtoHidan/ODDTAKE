"""Mechanical preflight for dialogue previews. Never certifies natural acting."""
import argparse
import json
from pathlib import Path
import sys

import numpy as np


def longest_run(values):
    longest = current = 0
    for value in values:
        current = current + 1 if value else 0
        longest = max(longest, current)
    return longest


def motion_flags(deltas, fps, cues, *, still_delta=.12, maximum_still_seconds=.33,
                 excluded=()):
    """Deltas[i] measures the transition from frame i to frame i+1."""
    flags = []
    for c in cues:
        lo = max(0, round(c['start'] * fps))
        hi = min(len(deltas), round(c['end'] * fps) - 1)
        if hi <= lo:
            flags.append(dict(check='missing_dialogue_frames', speaker=c['speaker'], start=c['start']))
            continue
        still = longest_run(deltas[i] <= still_delta and (not len(excluded) or not excluded[i])
                            for i in range(lo, hi)) / fps
        if still > maximum_still_seconds:
            flags.append(dict(check='static_during_speech', speaker=c['speaker'], start=c['start'],
                              hold_seconds=round(still, 3)))
    return flags


def _edit_masks(deltas, patches, fps, edit):
    # Deltas are indexed by the earlier frame. A cut at frame N is delta N-1.
    count = len(deltas)
    boundaries = {}
    excluded = np.zeros(count, dtype=bool)
    for row in edit:
        start, end = round(float(row['start']) * fps), round(float(row['end']) * fps)
        if start < 0 or end < start:
            raise ValueError('Edit-timing intervals must have ordered, nonnegative bounds')
        if 0 < start <= count:
            boundaries[start] = 'edit_timing'
        if row.get('intentional_hold') is True:
            excluded[max(0,start-1):min(count,end)] = True
    # A fallback for ordinary hard cuts; broad flashes/camera jumps can look
    # identical here, so mark these for review rather than classifying them.
    if count:
        broad = np.flatnonzero((deltas >= 12) & (np.mean(patches >= 8, axis=(1,2)) >= .55))
        for i in broad:
            if not any(abs(int(i+1) - known) <= 1 for known in boundaries):
                boundaries[int(i + 1)] = 'possible_hard_cut_or_broad_change'
    for frame in boundaries:
        excluded[max(0,frame-2):min(count,frame+1)] = True
    return excluded, boundaries


def motion_review(deltas, patches, skipped, fps, *, edit=(), still_delta=.12):
    """Return advisory time ranges, never a quality verdict.

    patches[i] is the local change from frame i to i+1. skipped[i] is the
    local change from frame i to i+2, detecting a one-frame excursion/return.
    """
    deltas = np.asarray(deltas)
    patches = np.asarray(patches)
    skipped = np.asarray(skipped)
    count = len(deltas)
    excluded, boundaries = _edit_masks(deltas, patches, fps, edit)
    hints = []

    def hint(check, a, b, **details):
        hints.append(dict(check=check, start=round(a/fps,3), end=round(b/fps,3), **details))

    # Several runs of nearly unchanged frames punctuated by strong updates
    # are evidence of stepped motion. An isolated pause is not evidence.
    cycles = []

    def close_cycles():
        gaps = [b[1]-a[1] for a,b in zip(cycles,cycles[1:])]
        if len(cycles) >= 3 and max(gaps)-min(gaps) <= 2:
            start, end = cycles[0][0], cycles[-1][1]+1
            hint('stepped_motion_cadence', start, end, repeated_hold_burst_cycles=len(cycles))
        cycles.clear()

    held = 0
    for i, d in enumerate(deltas):
        if excluded[i]:
            close_cycles()
            held = 0
        elif d <= still_delta:
            held += 1
        else:
            # At 24 fps a few repeated frames can be deliberate; require a
            # repeated pattern over a short span, then leave it as advisory.
            if 2 <= held <= max(2,round(fps*.25)) and d >= .45 and patches[i].max() >= 4:
                if cycles and (i-cycles[-1][1])/fps > .38:
                    close_cycles()
                cycles.append((i-held,i))
            else:
                close_cycles()
            held = 0
    close_cycles()

    # A decoder can return 24 unique frames/s even if the primary motion
    # only advances on every second frame. Look for an alternating pattern
    # even with noise or background movement on the weaker transitions.
    if count >= 11:
        peaks = patches.max(axis=(1,2))
        min_cycles = max(5,round(.36*fps/2))
        for phase in (0,1):
            run = []

            def close_alternation():
                if len(run) >= min_cycles:
                    low = [deltas[i-1]+deltas[i+1] for i in run]
                    ratio = 2*sum(float(deltas[i]) for i in run)/max(float(sum(low)),1e-6)
                    hint('alternating_motion_cadence', run[0]-1, run[-1]+2,
                         strong_update_hz=round(fps/2,2), cycles=len(run),
                         mean_strong_to_weak_change_ratio=round(ratio,2))
                run.clear()

            for i in range(2+phase,count-1,2):
                weak = max(deltas[i-1],deltas[i+1],.12)
                weak_peak = max(peaks[i-1],peaks[i+1],.6)
                if (not excluded[i-1:i+2].any() and deltas[i] >= .75
                        and deltas[i] >= 2.4*weak and peaks[i] >= 5
                        and peaks[i] >= 2.4*weak_peak):
                    run.append(i)
                else:
                    close_alternation()
            close_alternation()

    # Separate localized excursions from changes in framing. An isolated
    # frame that moves away then immediately returns is one strong signature;
    # other sharp outliers are weaker signals, so both remain review hints.
    half = max(3,round(fps*.17))
    last_event = -half
    for i in range(half,count-half):
        if i-last_event < half or excluded[i-half:i+half+1].any():
            continue
        pair = np.minimum(patches[i-1],patches[i])
        before = np.median(patches[i-half:i-1],axis=0)
        after = np.median(patches[i+1:i+half+1],axis=0)
        background = np.maximum(np.maximum(before,after),2.5)
        isolated = (pair >= 12) & (pair >= 2.3*background) & (skipped[i-1] <= .4*pair)
        if np.any(isolated):
            check, score = 'one_frame_motion_reversal', np.where(isolated,pair,0)
        else:
            # A substantial local displacement, well over its neighbors,
            # with motion on both sides (not a pause or the start of action).
            sharp = ((patches[i] >= 17) & (patches[i] >= 3.2*background)
                     & (before >= 1.1) & (after >= 1.1)
                     & (np.maximum(patches[i-1],patches[i+1]) <= .68*patches[i]))
            if not np.any(sharp):
                continue
            check, score = 'abrupt_local_motion', np.where(sharp,patches[i],0)
        row, col = (int(j) for j in np.unravel_index(score.argmax(),score.shape))
        height,width = score.shape
        at_frame = i if check == 'one_frame_motion_reversal' else i+1
        hint(check,i-half,i+half+1, at=round(at_frame/fps,3),
             region=dict(x=round(col/width,3),y=round(row/height,3),
                         width=round(1/width,3),height=round(1/height,3)))
        last_event = i
    return excluded, dict(ranges=sorted(hints,key=lambda x:x['start']),
                          boundaries=[dict(at=round(f/fps,3),source=boundaries[f])
                                      for f in sorted(boundaries)])


def check_video(path, cues, *, edit=()):
    import cv2

    cap = cv2.VideoCapture(str(path))
    fps = cap.get(cv2.CAP_PROP_FPS)
    if not cap.isOpened() or not np.isfinite(fps) or fps <= 0:
        cap.release()
        raise ValueError(f'Could not decode {path}')
    earlier = prev = None
    deltas, patches, skipped = [], [], []

    def patch_change(a,b):
        return np.abs(a-b).mean(axis=2).reshape(6,15,8,20).mean(axis=(1,3))
    try:
        while True:
            ok, frame = cap.read()
            if not ok:
                break
            sample = cv2.resize(frame, (160,90), interpolation=cv2.INTER_AREA).astype(np.int16)
            if prev is not None:
                local = patch_change(sample,prev)
                deltas.append(float(local.mean()))
                patches.append(local)
            if earlier is not None:
                skipped.append(patch_change(sample,earlier))
            earlier, prev = prev, sample
    finally:
        cap.release()
    if prev is None:
        raise ValueError('No video frames decoded')
    excluded, review = motion_review(deltas,patches,skipped,fps,edit=edit)
    return dict(frames=len(deltas)+1, fps=fps, flags=motion_flags(deltas,fps,cues,excluded=excluded),
                motion_review=review,
                still_fraction=round(float(np.mean(np.asarray(deltas) <= .12)), 3) if deltas else 1)


def check_audio(path, cues):
    from scipy.io import wavfile

    sr, samples = wavfile.read(path)
    if samples.dtype.kind == 'i':
        samples = samples.astype(float) / (np.iinfo(samples.dtype).max + 1)
    elif samples.dtype.kind == 'u':
        middle = (np.iinfo(samples.dtype).max + 1) / 2
        samples = (samples.astype(float) - middle) / middle
    if not len(samples) or not np.isfinite(samples).all():
        raise ValueError('Empty or invalid audio')
    flags = []
    peak = float(np.max(np.abs(samples)))
    if peak >= .999:
        flags.append(dict(check='full_scale_audio', peak=peak))
    window = max(1, round(sr*.02))
    for c in cues:
        lo, hi = round(c['start']*sr), round(c['end']*sr)
        if lo < 0 or hi > len(samples) or hi <= lo:
            flags.append(dict(check='missing_dialogue_audio', speaker=c['speaker'], start=c['start']))
            continue
        rms = [float(np.sqrt(np.mean(samples[i:i+window]**2))) for i in range(lo,hi-window+1,window)]
        if not rms or max(rms) < .008:
            flags.append(dict(check='silent_dialogue', speaker=c['speaker'], start=c['start']))
            continue
        quiet = longest_run(v <= max(.003, max(rms)*.018) for v in rms)*window/sr
        if quiet > .45:
            flags.append(dict(check='long_silence_within_line', speaker=c['speaker'], start=c['start'],
                              silence_seconds=round(quiet, 3)))
    return dict(seconds=len(samples)/sr, peak=round(peak,5), flags=flags)


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('cues', type=Path)
    p.add_argument('--video', type=Path)
    p.add_argument('--audio', type=Path, help='Decoded PCM WAV')
    p.add_argument('--edit-timing', type=Path,
                   help='Optional cut-plan JSON; mark deliberate holds with intentional_hold: true.')
    p.add_argument('--mouth-review', type=Path, help='Optional v1 tracked-mouth shot annotation JSON')
    p.add_argument('--mouth-dialogue', type=Path, help='Video-aligned dry mono dialogue WAV for mouth review')
    p.add_argument('--mouth-native', type=Path, default=Path(__file__).resolve().parents[1]
                   / 'temp/native-mouth-review/Release/mouth-review.exe')
    args = p.parse_args(argv)
    if args.mouth_review and (not args.video or not args.mouth_dialogue):
        p.error('--mouth-review needs --video and --mouth-dialogue.')
    if args.mouth_dialogue and not args.mouth_review:
        p.error('--mouth-dialogue needs --mouth-review.')
    if args.video is None and args.audio is None:
        p.error('Provide --video, --audio, or both.')
    cues = json.loads(args.cues.read_text(encoding='utf-8-sig'))
    edit = json.loads(args.edit_timing.read_text(encoding='utf-8-sig')) if args.edit_timing else ()
    report = dict(visual_review_required=bool(args.video), listening_required=bool(args.audio))
    if args.video:
        report['video'] = check_video(args.video,cues,edit=edit)
    if args.audio:
        report['audio'] = check_audio(args.audio,cues)
    if args.mouth_review:
        if __package__:
            from .mouth_review import check_mouth
        else:
            from mouth_review import check_mouth
        report['listening_required'] = True
        config = json.loads(args.mouth_review.read_text(encoding='utf-8-sig'))
        report['mouth_review'] = check_mouth(args.video,args.mouth_dialogue,cues,config,args.mouth_native)
    print(json.dumps(report,indent=2))
    flags = any(report.get(k,{}).get('flags') for k in ('video','audio'))
    return 3 if flags or report.get('mouth_review',{}).get('ranges') else 0


if __name__ == '__main__':
    sys.exit(main())
