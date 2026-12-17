"""Read-only integrity and technical motion checks for a manually reviewed proof insert."""
from fractions import Fraction
import hashlib
from pathlib import Path
import re
import subprocess
import tempfile

from prepared_generation import HIDDEN, Invalid, pinned_bytes

MAX_CLIP = 48 * 1024 * 1024
RASTER = 64 * 36
SHOWINFO = re.compile(r"\bn:\s*(\d+)\s+pts:\s*(-?\d+)\s+pts_time:\s*([0-9.e+-]+).*?\bs:(\d+)x(\d+)")
RATE = re.compile(r"config in time_base:\s*\d+/\d+,\s*frame_rate:\s*(\d+)/(\d+)")


class DecoderMissing(Invalid):
    pass


def decoder(root):
    """Use only the checkout's fixed path or the installed Python wheel's binary."""
    bundled = root / "deps/ffmpeg/bin/ffmpeg.exe"
    if bundled.is_file():
        return bundled
    try:
        import imageio_ffmpeg
    except ImportError as error:
        raise DecoderMissing("The local video decoder is not installed") from error
    candidates = sorted(Path(imageio_ffmpeg.__file__).resolve().parent.glob("binaries/ffmpeg-win-*.exe"))
    if len(candidates) != 1 or not candidates[0].is_file():
        raise DecoderMissing("The fixed local video decoder is not installed")
    return candidates[0]


def check_motion(root, source, expected, span, output):
    """Do not OCR or approve pixels. Object identity comes from the explicit human review."""
    if source.suffix.lower() != ".mp4":
        raise Invalid("The reviewed evidence must be a project-local moving MP4, not a still image")
    begin, end = span
    payload = pinned_bytes(source, expected, MAX_CLIP)
    if len(payload) < 16 or payload[4:8] != b"ftyp":
        raise Invalid("The reviewed file is not a bounded standalone MP4")
    ffmpeg = decoder(root)
    with tempfile.TemporaryDirectory(prefix="oddtake-evidence-check-") as entry:
        snapshot = Path(entry) / "checked.mp4"
        snapshot.write_bytes(payload)
        # Exact selected decoded frames, no cadence synthesis, no FFmpeg input
        # protocol or data references beyond the private byte snapshot.
        data = subprocess.run(
            [str(ffmpeg), "-nostdin", "-hide_banner", "-loglevel", "info", "-xerror", "-filter_threads", "1",
             "-max_alloc", "134217728", "-threads", "1", "-f", "mov", "-protocol_whitelist", "file,pipe",
             "-enable_drefs", "0", "-i", str(snapshot), "-map", "0:v:0", "-an", "-sn", "-dn",
             "-vf", f"trim=start_frame={begin}:end_frame={end},showinfo=checksum=0,scale=64:36:flags=area,format=gray",
             "-frames:v", str(end - begin), "-fps_mode", "passthrough", "-threads", "1",
             "-pix_fmt", "gray", "-f", "rawvideo", "pipe:1"],
            cwd=entry, capture_output=True, timeout=30, creationflags=HIDDEN,
        )
    if data.returncode != 0:
        raise Invalid("The reviewed MP4 failed bounded local decoding")
    diagnostics = data.stderr.decode("utf-8", "replace")
    rate = RATE.search(diagnostics)
    details = SHOWINFO.findall(diagnostics)
    length = end - begin
    if (not rate or int(rate[2]) == 0 or Fraction(int(rate[1]), int(rate[2])) != output["fps"]
            or len(details) != length or len(data.stdout) != length * RASTER
            or any(int(i) != ordinal or int(w) != output["width"] or int(h) != output["height"]
                   for ordinal, (i, _pts, _time, w, h) in enumerate(details))):
        raise Invalid("Reviewed MP4 lacks the exact selected frames, cadence or output raster; no upscale or retiming")
    times = [float(item[2]) for item in details]
    if any(abs(after - before - 1 / output["fps"]) > .0002 for before, after in zip(times, times[1:])):
        raise Invalid("Reviewed evidence has a frame-timestamp gap or irregular cadence")
    pixels = memoryview(data.stdout)
    steps = []
    for i in range(1, length):
        a, b = pixels[(i-1)*RASTER:i*RASTER], pixels[i*RASTER:(i+1)*RASTER]
        steps.append(sum(abs(x-y) for x,y in zip(a,b)) / RASTER)
    moving = sum(delta > .24 for delta in steps)
    run = longest = 0
    for delta in steps:
        run = run + 1 if delta <= .24 else 0
        longest = max(longest, run)
    if moving < max(1, .2 * len(steps)) or longest / output["fps"] > .65:
        raise Invalid("Reviewed evidence looks held or repeated; provide a moving insert, not a photo hold")
    return {"source_sha256": hashlib.sha256(payload).hexdigest(),
            "selected_frames": length, "fps": output["fps"], "moving_steps": moving,
            "longest_near_static_steps": longest, "visual_readability_checked_by": "explicit-human-review-only"}
