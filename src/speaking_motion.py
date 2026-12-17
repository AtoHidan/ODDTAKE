"""Conservative camera-only check for the automatic solo-speaking route.

This detects a visibly active *camera* with essentially unchanged picture
content during voiced speech. It is not a face detector or a lip-sync score.
"""
from pathlib import Path
import subprocess
import wave

WIDTH, HEIGHT, FPS = 256, 144, 24
SAMPLES_PER_FRAME = 1000  # 24 kHz mono guide; same timeline as the 24 fps clip.


def _result(status, reason, **details):
    return dict(status=status, reason=reason, lip_sync_verified=False, **details)


def _picture_bounds(frames, indices, np):
    # Exclude only fixed featureless black borders, not moving picture detail.
    # Require each candidate strip to be black in every sampled voiced frame.
    sample = frames[sorted(indices)]
    black_rows = (sample <= 12).mean(axis=2).min(axis=0) >= .995
    black_cols = (sample <= 12).mean(axis=1).min(axis=0) >= .995
    def border(flags):
        return next((i for i, flag in enumerate(flags) if not flag), len(flags))
    top, bottom = border(black_rows), HEIGHT-border(black_rows[::-1])
    left, right = border(black_cols), WIDTH-border(black_cols[::-1])
    if bottom-top < .65*HEIGHT or right-left < .65*WIDTH:
        return None
    return (slice(top,bottom),slice(left,right))


def check(frames, energy, lead, speech, keep, *, picture, _step=3):
    """Use only the kept, voiced interval and only known solo-speaking setups."""
    if picture != 'solo-speaking':
        return _result('unassessed', 'not_a_known_onscreen_solo_speaker')
    import cv2
    import numpy as np

    stop = lead + speech
    if lead < 0 or stop <= lead or stop > keep or keep > min(len(frames), len(energy)):
        return _result('unassessed', 'speech_is_outside_the_available_picture_or_guide')
    voiced = energy[lead:stop]
    cutoff = max(.025, .24 * float(np.percentile(voiced, 90)))
    indices = set(i for i in range(lead, stop, _step) if energy[i] >= cutoff)
    if len(indices) < 8 or max(indices)-min(indices) < 24:
        return _result('unassessed', 'not_enough_audible_speech')

    # Anchor within speech, not the pre-roll: a cut before speech begins
    # provides no evidence of activity during the spoken line.
    first = min(indices)
    if frames[first].shape != (HEIGHT, WIDTH):
        return _result('unassessed', 'unsupported_picture_shape')
    bounds = _picture_bounds(frames,indices,np)
    if bounds is None:
        return _result('unassessed', 'not_enough_unpadded_picture_to_track')
    def picture_frame(i):
        content = frames[i][bounds]
        if content.shape == (HEIGHT,WIDTH):return content
        return cv2.resize(content,(WIDTH,HEIGHT),interpolation=cv2.INTER_LINEAR)
    template = picture_frame(first)
    if template.std() < 12:
        return _result('unassessed', 'not_enough_picture_detail_to_track')
    full = np.ones_like(template, dtype=np.uint8)
    warp = np.eye(2, 3, dtype='f')
    criteria = (cv2.TERM_CRITERIA_EPS | cv2.TERM_CRITERIA_COUNT, 32, .0005)
    points = np.float32([[WIDTH*.25, HEIGHT*.25], [WIDTH*.75, HEIGHT*.75]])
    report = []
    previous = None
    tracked = 0
    for i in range(first, max(indices)+1, _step):
        frame = picture_frame(i)
        try:
            similarity, candidate = cv2.findTransformECC(
                template, frame, warp.copy(), cv2.MOTION_AFFINE, criteria, None, 5
            )
        except cv2.error:
            continue
        if not np.isfinite(candidate).all() or not np.isfinite(similarity):
            continue
        scales = np.linalg.svd(candidate[:, :2], compute_uv=False)
        if scales[-1] < .60 or scales[0] > 1.8 or scales[0]/scales[-1] > 1.12:
            continue
        if similarity < .72 or np.linalg.det(candidate[:, :2]) <= 0:
            continue
        warp = candidate
        if i not in indices:
            continue

        # A zoom-out/pan that reveals new objects can look static after
        # resampling only the overlap. Never retry solely on that evidence.
        seen = cv2.warpAffine(full, warp, (WIDTH, HEIGHT), flags=cv2.INTER_NEAREST)
        if seen.mean() < .95:
            continue
        invert = cv2.WARP_INVERSE_MAP
        aligned = cv2.warpAffine(frame, warp, (WIDTH, HEIGHT), flags=cv2.INTER_LINEAR | invert)
        mask = cv2.warpAffine(full, warp, (WIDTH, HEIGHT), flags=cv2.INTER_NEAREST | invert)
        if mask.mean() < .52:
            continue
        image = cv2.GaussianBlur(aligned.astype('f'), (5, 5), 0)
        displacement = np.linalg.norm(points @ warp[:, :2].T + warp[:, 2]-points, axis=1)
        old = previous
        previous = (i, image, mask, similarity)
        tracked += 1
        if old is None or i-old[0] > 6:
            continue
        # Measure changes *between* voiced frames, not a held pose that
        # happened to differ from the first frame or a change in a long pause.
        mask = mask & old[2]
        delta = image-old[1]
        delta = np.abs(delta-np.median(delta[mask > 0]))
        mask = cv2.erode(mask, np.ones((17, 17), dtype=np.uint8))
        mask[:8, :] = mask[-8:, :] = mask[:, :8] = mask[:, -8:] = 0
        mask = mask > 0
        if mask.mean() < .36:
            continue
        patch = cv2.boxFilter(delta, -1, (12, 12))[mask]
        peak = cv2.boxFilter(delta, -1, (8, 8))[mask].max()
        report.append((min(similarity, old[3]), float(np.percentile(patch, 99)), peak, displacement.max()))

    if len(report) < max(5, .35*len(indices)):
        return _result('unassessed', 'insufficient_stable_overlapping_views',
                       voiced_samples=len(indices), tracked_samples=tracked, voiced_pairs=len(report))
    evidence = np.asarray(report)
    confidence = float(np.percentile(evidence[:, 0], 10))
    local = float(np.percentile(evidence[:, 1], 90))
    peak = float(np.percentile(evidence[:, 2], 95))
    movement = float(np.percentile(evidence[:, 3], 75))
    details = dict(voiced_samples=len(indices), tracked_samples=tracked, voiced_pairs=len(report),
                   registration_p10=round(confidence, 3), local_detail_p90=round(local, 2),
                   peak_detail_p95=round(peak, 2), camera_displacement_p75=round(movement, 2))
    # Independent motion in consistently tracked regions is enough not to retry.
    # Proving camera-only motion requires much more coverage across voiced frames.
    if np.percentile(evidence[:, 1], 75) >= 30 or np.percentile(evidence[:, 2], 75) >= 55:
        return _result('local_motion', 'independent_picture_motion_not_lip_sync', **details)
    if tracked >= .8*len(indices) and len(report) >= .5*len(indices) and confidence >= .96 and local <= 8 and peak <= 18:
        if movement >= 4 or (local <= 4 and peak <= 9):
            # Sampling can alias animation (e.g. a mouth opening every third
            # frame). A negative verdict requires a second, all-voiced-frame
            # pass. Any disagreement keeps the stricter verdict out of retry.
            if _step != 1:
                return check(frames,energy,lead,speech,keep,picture=picture,_step=1)
            if tracked != len(indices):
                return _result('unassessed', 'motion_may_be_hidden_in_untracked_voiced_frames', **details)
            if movement >= 4:
                return _result('camera_only', 'voiced_picture_motion_is_explained_by_the_camera', **details)
            return _result('static_picture', 'picture_remains_static_during_voiced_speech', **details)
    return _result('unassessed', 'camera_only_motion_not_proven', **details)


def inspect_take(directory: Path, row, ff, *, picture):
    """Read a saved take and dry guide; no model, downloads or media writes."""
    import numpy as np
    if picture != 'solo-speaking':
        return _result('unassessed', 'not_a_known_onscreen_solo_speaker')
    try:
        # Keep this optional QC constrained to Auto Produce's actual shot contract.
        if not 1 <= row['keep'] <= row['frames'] <= 144:
            return _result('unassessed', 'unsupported_shot_length')
        with wave.open(str(directory/'guide.wav')) as w:
            if (w.getframerate(), w.getsampwidth(), w.getnchannels()) != (24000, 2, 1):
                return _result('unassessed', 'unsupported_dry_guide_format')
            pcm = np.frombuffer(w.readframes(row['keep']*SAMPLES_PER_FRAME), dtype='<i2').astype('f')/32768
        n = len(pcm)//SAMPLES_PER_FRAME
        energy = np.sqrt(np.mean(pcm[:n*SAMPLES_PER_FRAME].reshape(n, SAMPLES_PER_FRAME)**2, axis=1))
        raw = subprocess.check_output(
            [str(ff), '-nostdin', '-v', 'error', '-xerror', '-threads', '1',
             '-i', str(directory/'raw.avi'), '-an', '-vf', f'scale={WIDTH}:{HEIGHT},format=gray',
             '-fps_mode', 'passthrough', '-frames:v', str(row['keep']), '-threads:v', '1',
             '-f', 'rawvideo', 'pipe:1'], timeout=20
        )
        frames = np.frombuffer(raw, np.uint8).reshape(-1, HEIGHT, WIDTH)
        return check(frames, energy, row['lead'], row['speech'], row['keep'], picture=picture)
    except (OSError, EOFError, wave.Error, ValueError, ImportError, subprocess.SubprocessError) as err:
        return _result('unassessed', 'automatic_speech_motion_review_unavailable',
                       detail=type(err).__name__)
