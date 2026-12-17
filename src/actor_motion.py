"""Advisory body-motion QA for a single, already validated dialogue shot.

The caller supplies actual reviewed mouth visibility and trusted FIRST FRAME
actor/background masks. Neither a shot plan, voice nor a bounding box guessed
from the camera angle identifies pixels. Masks do not assert lip sync. For a
reverse shot target the back-facing speaker; for a reaction target the listener.
Keep the legacy solo-speaking check for existing unannotated speaking shots.
"""
from pathlib import Path
import subprocess

WIDTH, HEIGHT = 256, 144
_HIDDEN = {"back", "over_shoulder", "occluded", "reaction", "insert", "offscreen"}


def _result(visibility, status, reason, **details):
    lip = ("required" if visibility == "visible" else
           "not_applicable" if visibility in _HIDDEN else "review")
    return dict(status=status, reason=reason, lip_sync=lip,
                lip_sync_verified=False, **details)


def _precheck(visibility, actor_mask, background_mask):
    if not isinstance(visibility, str) or visibility not in _HIDDEN | {"visible"}:
        return _result("unknown", "unassessed", "speaker_visibility_uncertain")
    if visibility in {"offscreen", "insert"}:
        return _result(visibility, "not_applicable", "no_target_actor_in_picture")
    if actor_mask is None or background_mask is None:
        return _result(visibility, "unassessed", "trusted_actor_and_background_masks_needed")


def _mask(mask, shape, np, cv2):
    mask = np.asarray(mask)
    if mask.shape != shape or mask.dtype.kind not in "bu":
        return None
    # Keep the optical-flow patch away from silhouettes and mask borders.
    interior = cv2.erode((mask != 0).astype("uint8"), np.ones((13, 13), "uint8"),
                         borderType=cv2.BORDER_CONSTANT, borderValue=0)
    return interior


def _corners(frame, mask, np, cv2):
    pts = cv2.goodFeaturesToTrack(frame, 140, .012, 5, mask=mask)
    return np.empty((0, 2), "f") if pts is None else pts.reshape(-1, 2)


def _matches(first, frame, points, camera, np, cv2):
    # Track directly from the annotated frame, not from a chain which can drift.
    # Undo the prior camera estimate before tracking. This keeps feature
    # patches at similar scales even near the end of a long push-in.
    aligned = cv2.warpAffine(frame, camera, first.shape[::-1],
                             flags=cv2.WARP_INVERSE_MAP | cv2.INTER_LINEAR,
                             borderMode=cv2.BORDER_REPLICATE)
    options = dict(winSize=(11, 11), maxLevel=2)
    moved, ok, error = cv2.calcOpticalFlowPyrLK(first, aligned, points, None, **options)
    moved = moved.reshape(-1, 2)
    back, reverse, _ = cv2.calcOpticalFlowPyrLK(aligned, first, moved, None, **options)
    moved = moved @ camera[:, :2].T + camera[:, 2]
    good = ((ok.ravel() > 0) & (reverse.ravel() > 0) &
            (error.ravel() < 24) &
            (np.linalg.norm(back.reshape(-1, 2)-points, axis=1) < .7) &
            (moved.min(axis=1) >= 5) & (moved[:, 0] < frame.shape[1]-5) &
            (moved[:, 1] < frame.shape[0]-5))
    return moved, good


def _register(points, moved, good, shape, np, cv2):
    # Never fit the camera on either actor. Require distributed, consistent
    # background evidence; camera cuts, parallax and ambiguous tracks abstain.
    if good.sum() < max(12, .35*len(points)):
        return None
    a, b = points[good], moved[good]
    warp, matched = cv2.estimateAffine2D(a, b, ransacReprojThreshold=.7)
    if warp is None or not np.isfinite(warp).all():
        return None
    predicted = points @ warp[:, :2].T + warp[:, 2]
    inside = ((predicted >= 5) & (predicted < np.array(shape[::-1])-5)).all(axis=1)
    if inside.sum() < 12 or (inside & good).sum() < .75*inside.sum():
        return None
    active = a[matched.ravel() > 0]
    if np.ptp(active, axis=0).min() < 25 or np.linalg.eigvalsh(np.cov(active.T))[0] < 30:
        return None
    scales = np.linalg.svd(warp[:, :2], compute_uv=False)
    if (np.linalg.det(warp[:, :2]) <= 0 or scales.min() < .75 or
            scales.max() > 1.45 or scales.max()/scales.min() > 1.12):
        return None
    jitter = np.linalg.norm(a @ warp[:, :2].T + warp[:, 2] - b, axis=1)
    if np.percentile(jitter, 85) > .42:
        return None
    return warp


def _residuals(frames, masks, np, cv2):
    first = frames[0]
    bg, actor = (_corners(first, mask, np, cv2) for mask in masks[:2])
    if len(bg) < 12 or len(actor) < 6:
        return None
    points = np.vstack((bg, actor))
    body = slice(len(bg), len(bg)+len(actor))
    residuals, camera = [], []
    warp = np.eye(2, 3)
    for frame in frames:
        moved, good = _matches(first, frame, points, warp, np, cv2)
        warp = _register(bg, moved[:len(bg)], good[:len(bg)], first.shape, np, cv2)
        if warp is None or good[body].sum() < max(6, .70*len(actor)):
            return None
        predicted = points @ warp[:, :2].T + warp[:, 2]
        camera.append(np.median(np.linalg.norm(predicted[body]-actor, axis=1)))
        drift = (moved - predicted) @ np.linalg.inv(warp[:, :2]).T
        drift[~good] = np.nan
        residuals.append(drift[len(bg):])
    return np.array(residuals), np.array(camera), actor


def _profile(positions, displacement, np):
    # An upper-body movement may occupy only part of the silhouette. Score
    # coherent shifts within overlapping half-body bands, not isolated pixels.
    groups = [np.ones(len(positions), dtype=bool)]
    for axis in positions.T:
        mid = np.median(axis)
        groups.extend((axis < mid, axis >= mid))
    peak, sustained, ambiguous = 0., 0., False
    for group in groups:
        if group.sum() < 6:
            continue
        tracks = displacement[:, group]
        valid = np.isfinite(tracks[..., 0])
        if valid.mean(axis=1).min() < .65:
            ambiguous = True
            continue
        centers = np.nanmedian(tracks, axis=1)
        scatter = np.linalg.norm(tracks-centers[:, None], axis=-1)
        # A burst of texture noise, occlusion, or tracking jitter must not count
        # as acting. A sustained displacement can be as small as a pixel.
        # A large head turn naturally spreads tracks more than a breath.
        # Insist on displacement well above scatter for that evidence.
        spread = np.nanmedian(scatter, axis=1)
        amplitude = np.linalg.norm(centers, axis=1)
        if np.any(spread > .45 + .40*amplitude):
            ambiguous = True
            continue
        distance = np.linalg.norm(centers-np.median(centers, axis=0), axis=1)
        peak = max(peak, float(distance.max()))
        windows = np.lib.stride_tricks.sliding_window_view(centers, 3, axis=0)
        smooth = np.median(windows, axis=-1)
        separation = np.linalg.norm(smooth[:, None]-smooth[None, :], axis=-1)
        sustained = max(sustained, float(separation.max()))
    return peak, sustained, ambiguous


def _measure(frames, visibility, actor_mask, background_mask, other_mask, np, cv2):
    def abstain(reason):
        return _result(visibility, "unassessed", reason)
    frames = np.asarray(frames)
    if (frames.ndim != 3 or frames.dtype != np.uint8 or not 12 <= len(frames) <= 144
            or min(frames.shape[1:]) < 64 or max(frames.shape[1:]) > 1024):
        return abstain("unsupported_picture_or_cue_span")
    inputs = [background_mask, actor_mask]
    if other_mask is not None:
        inputs.append(other_mask)
    masks = [_mask(mask, frames.shape[1:], np, cv2) for mask in inputs]
    if any(mask is None or not mask.any() for mask in masks):
        return abstain("missing_or_invalid_actor_regions")
    if np.any(np.count_nonzero(np.asarray(inputs), axis=0) > 1):
        return abstain("overlapping_actor_regions")
    result = _residuals(frames, masks, np, cv2)
    if result is None:
        return abstain("insufficient_stable_actor_or_background_tracks")
    residuals, camera, actor = result
    peak, span, ambiguous = _profile(actor, residuals, np)
    details = dict(tracked_frames=len(frames), actor_points=len(actor),
                   actor_shift_px=round(span, 3), camera_shift_px=round(float(camera.max()), 3))
    if span >= .65:
        return _result(visibility, "local_motion", "independent_target_region_motion", **details)
    if ambiguous or peak > .36 or span > .42:
        return _result(visibility, "unassessed", "inconclusive_target_motion", **details)
    if np.ptp(camera) > .55:
        return _result(visibility, "camera_only", "target_moves_only_with_camera", **details)
    return _result(visibility, "static_picture", "no_independent_target_motion", **details)


def assess(frames, *, visibility, actor_mask=None, background_mask=None, other_mask=None):
    """Assess one 24 fps grayscale uint8 cue interval; no retries or failures.

    'visible' requires separate mouth timing review. 'back', 'over_shoulder'
    (behind the speaking actor only) or 'occluded' checks the speaker's body
    without judging a hidden mouth. For 'reaction' use the visible
    listener's body mask. 'insert' and 'offscreen' have no visible target.
    Unknown or mixed visibility must not silently waive sync review. Masks
    are disjoint HxW boolean/binary arrays anchored to this interval's frame 0.
    """
    skipped = _precheck(visibility, actor_mask, background_mask)
    if skipped:
        return skipped
    try:
        import cv2
        import numpy as np
    except ImportError:
        return _result(visibility, "unassessed", "motion_review_unavailable")
    try:
        return _measure(frames, visibility, actor_mask, background_mask, other_mask, np, cv2)
    except (TypeError, ValueError, cv2.error, np.linalg.LinAlgError):
        return _result(visibility, "unassessed", "actor_tracking_inconclusive")


def inspect_take(directory: Path, row, ff, *, visibility, actor_mask=None,
                 background_mask=None, other_mask=None):
    """Optional QA after technical validation; never writes to the take.

    At 256x144, masks are anchored at row['lead'], the first cue frame. The
    trimmed lead-in and tail cannot manufacture evidence of acting.
    """
    skipped = _precheck(visibility, actor_mask, background_mask)
    if skipped:
        return skipped
    try:
        import numpy as np
        lead, speech, keep, count = (row[k] for k in ("lead", "speech", "keep", "frames"))
        if (not all(type(n) is int for n in (lead, speech, keep, count))
                or not 0 <= lead < lead+speech <= keep <= count <= 144):
            return _result(visibility, "unassessed", "invalid_cue_interval")
        raw = subprocess.check_output(
            [str(ff), "-nostdin", "-v", "error", "-xerror", "-threads", "1",
             "-i", str(Path(directory)/"raw.avi"), "-an", "-vf", f"scale={WIDTH}:{HEIGHT},format=gray",
             "-fps_mode", "passthrough", "-frames:v", str(keep), "-threads:v", "1",
             "-f", "rawvideo", "pipe:1"], timeout=20)
        frames = np.frombuffer(raw, np.uint8).reshape((keep, HEIGHT, WIDTH))
    except (ImportError, OSError, subprocess.SubprocessError, KeyError, TypeError, ValueError):
        return _result(visibility, "unassessed", "actor_cue_frames_unavailable")
    return assess(frames[lead:lead+speech], visibility=visibility, actor_mask=actor_mask,
                  background_mask=background_mask, other_mask=other_mask)
