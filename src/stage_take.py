"""Stage an independently rendered actor without redrawing or warping them."""

import argparse
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

import numpy as np
from imageio_ffmpeg import get_ffmpeg_exe
from scipy import ndimage


def build_graph(width, height, key, similarity, blend, x, y, rail_y=None,
                trim_edge=False, prekeyed=False, fps=24):
    if width <= 0 or height <= 0 or width % 2 or height % 2:
        raise ValueError("Output dimensions must be positive even numbers.")
    if not re.fullmatch(r"[0-9a-fA-F]{6}", key):
        raise ValueError("Key color must be a six-digit RGB value.")
    if not 0.01 <= similarity <= 1 or not 0 <= blend <= 1:
        raise ValueError("Invalid key tolerance.")
    if rail_y is not None and not 0 < rail_y < height:
        raise ValueError("Foreground rail must be within the frame.")
    scale = f"fps={fps},scale={width}:{height}:flags=lanczos,setsar=1,settb=expr=1/{fps},setpts=N"
    key_filter = "" if prekeyed else f",colorkey=0x{key}:{similarity}:{blend}"
    parts = [f"[0:v]{scale},format=rgba{key_filter}[keyed]"]
    if trim_edge:
        parts += [
            "[keyed]split=2[rgb][mask]",
            "[mask]alphaextract,erosion,gblur=sigma=0.35[matte]",
            "[rgb][matte]alphamerge[actor]",
        ]
    else:
        parts.append("[keyed]null[actor]")
    if rail_y is None:
        parts += [
            f"[1:v]{scale}[back]",
            f"[back][actor]overlay={x}:{y}:shortest=1:format=auto,format=yuv420p[out]",
        ]
    else:
        parts += [
            f"[1:v]{scale},split=2[back][trim]",
            f"[trim]crop={width}:{height-rail_y}:0:{rail_y}[foreground]",
            f"[back][actor]overlay={x}:{y}:shortest=1:format=auto[scene]",
            f"[scene][foreground]overlay=0:{rail_y}:shortest=1:format=auto,format=yuv420p[out]",
        ]
    return ";".join(parts)


def connected_matte(rgb, background, similarity, blend):
    """Key the backdrop, not a similarly colored feature inside the actor."""
    pixels = rgb.astype(np.float32)
    distance = np.linalg.norm(pixels - background, axis=2)
    unit = np.sqrt(3) * 255
    inner, ramp = similarity * unit, max(blend * unit, 1)
    possible_background = distance < inner + ramp
    border = np.zeros(distance.shape, dtype=bool)
    border[[0, -1], :] = True
    border[:, [0, -1]] = True
    outside = ndimage.binary_propagation(border & possible_background, mask=possible_background)
    # Keep real gaps between torso and arm, without punching pinholes in clothing.
    inner_labels, _ = ndimage.label(possible_background & ~outside)
    sizes = np.bincount(inner_labels.ravel())
    gap_ids = np.flatnonzero(sizes >= max(30, round(distance.size * 0.00025)))
    gap_ids = gap_ids[gap_ids != 0]
    if gap_ids.size:
        median = ndimage.median(distance, inner_labels, gap_ids)
        outside |= np.isin(inner_labels, gap_ids[median < inner * 0.86])
    alpha = np.where(outside, np.clip((distance - inner) / ramp, 0, 1), 1)
    # Remove neutral backing from transition pixels without changing opaque actor pixels.
    a = alpha[:, :, None].astype(np.float32)
    corrected = (pixels - background * (1 - a)) / np.maximum(a, 0.1)
    rgba = np.empty((*distance.shape, 4), dtype=np.uint8)
    rgba[:, :, :3] = np.where((a > 0) & (a < 1), corrected, pixels).clip(0, 255)
    rgba[:, :, 3] = np.rint(alpha * 255).astype(np.uint8)
    return rgba


def build_alpha_video(common, actor, output, args):
    """Transmit frames through FFmpeg without rebuilding or stretching any body part."""
    dims = f"{args.width}x{args.height}"
    size = args.width * args.height * 3
    bg = np.array([int(args.key[i:i+2],16) for i in (0, 2, 4)], dtype=np.float32)
    scale = f"fps={args.fps},scale={args.width}:{args.height}:flags=lanczos,setsar=1"
    read = subprocess.Popen(common + ["-i", str(actor), "-vf", scale, "-an", "-f",
                                      "rawvideo", "-pix_fmt", "rgb24", "-"],
                            stdout=subprocess.PIPE)
    write = subprocess.Popen(common + ["-f", "rawvideo", "-pix_fmt", "rgba",
                                       "-s", dims, "-r", str(args.fps), "-i", "-",
                                       "-an", "-c:v", "ffv1", "-pix_fmt", "bgra", str(output)],
                             stdin=subprocess.PIPE)
    count = 0
    try:
        while frame := read.stdout.read(size):
            if len(frame) != size:
                raise RuntimeError("Character frame was truncated.")
            rgb = np.frombuffer(frame, np.uint8).reshape(args.height, args.width, 3)
            write.stdin.write(connected_matte(rgb, bg, args.similarity, args.blend).tobytes())
            count += 1
        read.stdout.close()
        write.stdin.close()
        if read.wait(timeout=15) or write.wait(timeout=45) or not count:
            raise RuntimeError("Could not encode the connected character matte.")
    finally:
        for proc in (read, write):
            if proc.poll() is None:
                proc.kill()
                proc.wait()
    return count


def stage(args):
    actor, plate, output = (p.resolve() for p in (args.actor, args.plate, args.output))
    for source in (actor, plate):
        if not source.is_file():
            raise FileNotFoundError(source)
    if output.suffix.lower() != ".mp4" or output.exists():
        raise ValueError("Specify a new .mp4 output.")
    if not 1 <= args.fps <= 60:
        raise ValueError("FPS must be between 1 and 60.")
    graph = build_graph(args.width, args.height, args.key, args.similarity,
                        args.blend, args.x, args.y, args.rail_y, args.trim_edge,
                        args.border_key, args.fps)
    ffmpeg = get_ffmpeg_exe()
    existing_parent = next(p for p in output.parents if p.exists())
    probe = subprocess.run([ffmpeg, "-hide_banner", "-nostdin", "-i", str(actor)],
                           capture_output=True, text=True, timeout=15)
    duration = re.search(r"Duration: (\d+):(\d+):(\d+(?:\.\d+)?)", probe.stderr)
    if not duration:
        raise ValueError("Character source needs a known clip duration.")
    hours, minutes, seconds = map(float, duration.groups())
    length = hours * 3600 + minutes * 60 + seconds
    workspace = max(1_000_000_000, int(length * args.fps * args.width * args.height * 5))
    if shutil.disk_usage(existing_parent).free - workspace < 50_000_000_000:
        raise RuntimeError("Not enough disk space to stage the shot while keeping 50 GB free.")
    output.parent.mkdir(parents=True, exist_ok=True)
    common = [ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin"]
    with tempfile.TemporaryDirectory(prefix="stage-take-", dir=output.parent) as temp:
        candidate = Path(temp) / "preview.mp4"
        foreground = actor
        expected = None
        if args.border_key:
            foreground = Path(temp) / "actor.mkv"
            expected = build_alpha_video(common, actor, foreground, args)
        audio_idx = 2 if args.border_key else 0
        audio = ["-map", f"{audio_idx}:a:0?", "-c:a", "aac", "-b:a", "128k"] if args.keep_audio else ["-an"]
        audio_input = ["-i", str(actor)] if args.keep_audio and args.border_key else []
        subprocess.run(
            common + ["-i", str(foreground), "-loop", "1", "-framerate", str(args.fps), "-i",
                      str(plate), *audio_input, "-filter_complex", graph, "-map", "[out]", *audio,
                      "-c:v", "libx264", "-preset", "fast", "-crf", "16", "-movflags",
                      "+faststart", str(candidate)],
            check=True, timeout=90,
        )
        report = subprocess.run(common + ["-xerror", "-i", str(candidate), "-map", "0:v:0",
                                "-progress", "pipe:1", "-f", "null", "-"],
                                check=True, capture_output=True, text=True, timeout=45)
        frames = [int(x) for x in re.findall(r"^frame=(\d+)$", report.stdout, re.M)]
        if not frames or frames[-1] < 2:
            raise RuntimeError("Rendered shot did not decode as a video.")
        if expected is not None and frames[-1] != expected:
            raise RuntimeError(f"Staging changed the frame count: {expected} -> {frames[-1]}.")
        if output.exists():
            raise FileExistsError(output)
        candidate.rename(output)
    return frames[-1]


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("actor", type=Path)
    p.add_argument("plate", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--width", type=int, default=768)
    p.add_argument("--height", type=int, default=576)
    p.add_argument("--fps", type=int, default=24)
    p.add_argument("--key", default="555757")
    p.add_argument("--similarity", type=float, default=0.045)
    p.add_argument("--blend", type=float, default=0.025)
    p.add_argument("--x", type=int, default=0)
    p.add_argument("--y", type=int, default=0)
    p.add_argument("--rail-y", type=int)
    p.add_argument("--trim-edge", action="store_true")
    p.add_argument("--border-key", action="store_true")
    p.add_argument("--keep-audio", action="store_true")
    args = p.parse_args(argv)
    print(f"Verified {stage(args)} decoded frames: {args.output}")


if __name__ == "__main__":
    main()
