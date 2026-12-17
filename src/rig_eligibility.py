"""Offline-only experiment: estimate dedicated-rig eligibility, never route work.

A producer of independently validated evidence is outside this experiment.
Never populate the evidence argument directly from project metadata.
"""
from collections import Counter
from dataclasses import dataclass
import re


@dataclass(frozen=True)
class Actor:
    cast_id: str
    rig_sha256: str | None
    placement: str
    action: str


@dataclass(frozen=True)
class Prop:
    asset_sha256: str
    placement: str
    action: str


@dataclass(frozen=True)
class Shot:
    shot_id: str
    start: int
    end: int
    speaker: str | None
    actors: tuple[Actor, ...]
    set_sha256: str
    camera: str
    props: tuple[Prop, ...] = ()


@dataclass(frozen=True)
class Capability:
    """One exact staged setup observed by an independent validator.

    Match every field, including performer assignments and frame interval;
    a proof for a static hold does not cover a speaking or contact beat.
    """
    renderer_sha256: str
    raster: tuple[int, int]
    fps: int
    shot: Shot


def _digest(value):
    return isinstance(value, str) and re.fullmatch(r"[a-f0-9]{64}", value) is not None


def _label(value):
    return isinstance(value, str) and bool(value.strip()) and value == value.strip()


def assess(shots, *, renderer_sha256, raster, fps, validated_evidence=()):
    """Return original shots, reason per shot, and exact lane frame counts.

    Missing proof never selects a renderer. 'unqualified' does not mean LTX
    is available, approved, or runnable. Reasons do not estimate render speed.
    """
    if (type(fps) is not int or fps <= 0 or not isinstance(raster, tuple)
            or len(raster) != 2 or any(type(n) is not int or n <= 0 for n in raster)):
        raise ValueError("Invalid raster or frame rate")
    evidence = tuple(validated_evidence)
    results, frames, seen, end = [], Counter(), set(), 0
    for shot in shots:
        if (not _label(shot.shot_id) or shot.shot_id in seen
                or type(shot.start) is not int or type(shot.end) is not int
                or shot.start != end or shot.end <= shot.start):
            raise ValueError("Shots must have unique IDs and cover a contiguous frame range")
        seen.add(shot.shot_id)
        end = shot.end
        cast = tuple(a.cast_id for a in shot.actors)
        if (not all(map(_label, cast)) or len(cast) != len(set(cast))
                or (shot.speaker is not None and shot.speaker not in cast)):
            reason = "invalid-cast-or-speaker"
        elif any(not _digest(a.rig_sha256) for a in shot.actors):
            reason = "actor-has-no-verified-rig-binding"
        elif not _digest(renderer_sha256):
            reason = "no-verified-renderer-binding"
        elif not _digest(shot.set_sha256) or not _label(shot.camera):
            reason = "missing-set-or-camera"
        elif any(not _label(a.action) or not _label(a.placement) for a in shot.actors):
            reason = "missing-actor-action-or-placement"
        elif any(not _digest(p.asset_sha256) or not _label(p.action)
                 or not _label(p.placement) for p in shot.props):
            reason = "missing-prop-asset-action-or-placement"
        else:
            wanted = Capability(renderer_sha256, raster, fps, shot)
            reason = (None if any(type(proof) is Capability and proof == wanted for proof in evidence)
                      else "exact-set-camera-actor-prop-action-not-validated")
        lane = "rig-eligible" if reason is None else "unqualified"
        frames[lane] += shot.end - shot.start
        results.append((shot, lane, reason))
    return {"fps": fps, "shots": tuple(results),
            "frames": {lane: frames[lane] for lane in ("rig-eligible", "unqualified")}}
