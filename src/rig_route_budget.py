"""Offline, serial route comparison using exact accepted shot timings."""
from dataclasses import dataclass
from math import isfinite

from rig_eligibility import Capability, assess


@dataclass(frozen=True)
class AcceptedTiming:
    lane: str
    setup: Capability
    seconds: float


def compare(shots, *, model_renderer, rig_renderer, raster, fps, budget_seconds,
            timings=(), rig_evidence=(), overhead_seconds=None):
    """Compare pure model against hybrid, retaining unknown times as unknown.

    Caller must supply wall times from independent, visually accepted runs,
    including per-shot setup and based on the same host and route configuration.
    Renderer digests must identify the frozen recipes, not just executables.
    Shared work (including voice and final delivery) is separate. This function
    never infers timing from another resolution, shot, or mere asset eligibility.
    """
    if not _positive(budget_seconds):
        raise ValueError("Invalid budget")
    if overhead_seconds is not None and not _nonnegative(overhead_seconds):
        raise ValueError("Invalid overhead")
    contract = assess(shots, renderer_sha256=rig_renderer, raster=raster, fps=fps,
                      validated_evidence=rig_evidence)
    observations = {}
    for item in timings:
        if (type(item) is not AcceptedTiming or item.lane not in ("model", "rig")
                or type(item.setup) is not Capability or not _positive(item.seconds)):
            raise ValueError("Invalid accepted timing")
        key = (item.lane, item.setup)
        if key in observations:
            raise ValueError("Ambiguous duplicate accepted timing")
        observations[key] = item.seconds

    def summarize(hybrid):
        missing, covered = [], []
        for shot, eligibility, _ in contract["shots"]:
            use_rig = hybrid and eligibility == "rig-eligible"
            lane = "rig" if use_rig else "model"
            renderer = rig_renderer if use_rig else model_renderer
            seconds = observations.get((lane, Capability(renderer, raster, fps, shot)))
            if seconds is None:
                missing.append((shot.shot_id, lane))
            else:
                covered.append(seconds)
        subtotal = sum(covered)
        complete = bool(contract["shots"]) and not missing and overhead_seconds is not None
        total = subtotal + overhead_seconds if complete else None
        return {"known_shot_seconds": subtotal, "missing_shots": tuple(missing),
                "total_seconds": total,
                "within_budget": total <= budget_seconds if total is not None else None}

    return {"rig_eligible_frames": contract["frames"]["rig-eligible"],
            "model_only": summarize(False), "hybrid": summarize(True)}


def _nonnegative(value):
    return type(value) in (int, float) and isfinite(value) and value >= 0


def _positive(value):
    return _nonnegative(value) and value > 0
