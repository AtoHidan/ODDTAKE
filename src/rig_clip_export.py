"""Portable, translation-only pose tracks from a sealed rig acting schedule."""
import hashlib
import json
from math import isfinite

from prepared_generation import Invalid
from rig_acting_schedule import compile_schedule
from rig_eligibility import _label


def export_tracks(native, manifest, clips):
    """Compile and pack exact frame-space sampler inputs without loading a renderer.

    Catalog maps rig digest -> channel -> node name -> [frame, [x, y, z]] keys.
    Clip frames are relative to the start of each acting span. No looping,
    stretching, endpoint holds, generated visemes or implicit pose defaults.
    """
    schedule = compile_schedule(native, manifest)
    shots = []
    for shot in schedule["shots"]:
        start, _ = shot["frames"]
        exported = []
        expected_nodes = {}
        for span in shot["spans"]:
            a, b = span["frames"]
            tracks = []
            for actor in span["performers"]:
                cast, rig, channel = (actor[name] for name in ("cast_id", "rig_sha256", "channel"))
                nodes = clips.get(rig, {}).get(channel)
                if (not isinstance(nodes, dict) or not nodes or not all(map(_label, nodes))
                        or len(nodes) > 256):
                    raise Invalid(f"Missing or invalid translation clip for {cast}: {channel}")
                if set(nodes) != expected_nodes.setdefault(cast, set(nodes)):
                    raise Invalid("Acting channels must animate the same complete node set")
                for node, keys in sorted(nodes.items()):
                    times, values = _keys(keys)
                    length = b - a - 1
                    if times[-1] < length:
                        raise Invalid(f"Clip {channel} does not cover its full acting span")
                    cropped = _crop(times, values, length)
                    tracks.append(dict(cast_id=cast, rig_sha256=rig, node=node,
                                       path="translation", interpolation="LINEAR",
                                       keys=[[a-start+f, xyz] for f, xyz in cropped]))
            exported.append(dict(frames=[a-start, b-start], tracks=tracks, cue=span["cue"]))
        shots.append(dict(id=shot["id"], timeline_frames=shot["frames"],
                          source=shot["source"], spans=exported))
    payload = dict(schedule, schema="oddtake-rig-translation-tracks", shots=shots,
                   clip_catalog_sha256=hashlib.sha256(json.dumps(
                       clips, sort_keys=True, separators=(",", ":"), allow_nan=False
                   ).encode("utf-8")).hexdigest())
    # Adjacent spans are separate actions. Report discontinuities without
    # smoothing, inventing poses or claiming that a discontinuity is intended.
    for shot in shots:
        previous, jumps = {}, []
        for span in shot["spans"]:
            for track in span["tracks"]:
                key = track["cast_id"], track["node"]
                if key in previous and previous[key] != track["keys"][0][1]:
                    jumps.append(dict(frame=span["frames"][0], cast_id=key[0], node=key[1]))
                previous[key] = track["keys"][-1][1]
        shot["pose_discontinuities"] = jumps
    return payload


def _keys(keys):
    if not isinstance(keys, list) or not 1 <= len(keys) <= 8192:
        raise Invalid("Clip keys must be a non-empty bounded list")
    times, values = [], []
    for key in keys:
        if not isinstance(key, list) or len(key) != 2:
            raise Invalid("Invalid translation key")
        t, xyz = key
        if (type(t) is not int or t < 0 or t > 2**31 - 1
                or (times and t <= times[-1]) or (not times and t != 0)
                or not isinstance(xyz, list) or len(xyz) != 3
                or any(type(v) not in (int, float) or not -1e20 <= v <= 1e20
                       or not isfinite(v) for v in xyz)):
            raise Invalid("Invalid translation key")
        times.append(t)
        values.append(xyz)
    return times, values


def _crop(times, values, last):
    for i, t in enumerate(times):
        if t <= last:
            yield t, values[i]
            if t == last:
                return
        else:
            amount = (last - times[i-1]) / (t - times[i-1])
            yield last, [a + (b-a)*amount for a, b in zip(values[i-1], values[i])]
            return
