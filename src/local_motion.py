"""Offline LTX image-to-video lane. Produces a take, not a finished film."""

import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
import time

from imageio_ffmpeg import get_ffmpeg_exe

DISTILLED_SIGMAS = "1.0,0.99375,0.9875,0.98125,0.975,0.909375,0.725,0.421875,0.0"
REFINE_SIGMAS = "0.909375,0.725,0.421875,0.0"
UPSCALER = "ltx-2.5-latent-spatial-upscaler-x2-bf16-1.0"
FLOOR = 50_000_000_000
HIDDEN = getattr(subprocess, "CREATE_NO_WINDOW", 0)


def build_args(root, reference, prompt_file, output, frames, width, height, refine=False,
               seed=42, vram=8):
    div = 64 if refine else 32
    if frames < 17 or frames > 121 or (frames - 1) % 8:
        raise ValueError("Use 17–121 frames on the 1 + 8n grid.")
    if width < 256 or height < 256 or width > 1280 or height > 1280 or width % div or height % div:
        raise ValueError(f"Width and height must be 256–1280 and divisible by {div}.")
    if not 6 <= vram <= 14:
        raise ValueError("The Vulkan budget must be between 6 and 14 GiB.")
    assets = root / "assets" / "ltx-test"
    args = [
        str(root / "deps" / "vulkan" / "sd-cli.exe"), "-M", "vid_gen", "--backend", "vulkan0,te=cpu",
        "--max-vram", str(vram), "--attn-type", "off,diffusion=flash",
        "--diffusion-model", str(assets / "transformer.gguf"), "--llm", str(assets / "encoder.gguf"),
        "--vae", str(assets / "video-vae.safetensors"), "--audio-vae", str(assets / "audio-vae.safetensors"),
        "-i", str(reference), "--prompt-file", str(prompt_file), "--sampling-method", "euler_a",
        "--steps", "8", "--sigmas", DISTILLED_SIGMAS, "--cfg-scale", "1", "--rng", "cpu",
        "-s", str(seed), "-W", str(width // 2 if refine else width),
        "-H", str(height // 2 if refine else height), "--fps", "24", "--video-frames", str(frames),
        "-o", str(output), "-v",
    ]
    if refine:
        args += ["--hires", "--hires-steps", "3", "--hires-sigmas", REFINE_SIGMAS,
                 "--hires-upscalers-dir", str(assets / "upscale"), "--hires-upscaler", UPSCALER,
                 "--vae-tiling", "--vae-tile-size", "448x448"]
    return args


def _decoded_frames(common, clip):
    report = subprocess.run(common + ["-xerror", "-i", str(clip), "-map", "0:v:0",
                            "-progress", "pipe:1", "-f", "null", "-"], text=True,
                            capture_output=True, check=True, timeout=90, creationflags=HIDDEN)
    frames = [int(x) for x in re.findall(r"^frame=(\d+)$", report.stdout, re.M)]
    return frames[-1] if frames else 0


def run(root, opts):
    reference, out = opts.reference.resolve(), opts.output.resolve()
    if not reference.is_file():
        raise FileNotFoundError(reference)
    if bool(opts.prompt) == bool(opts.opening_plan):
        raise ValueError("Supply exactly one --prompt or --opening-plan")
    if opts.opening_dry_run and not opts.opening_plan:
        raise ValueError("--opening-dry-run needs --opening-plan")
    if out.suffix.lower() != ".mp4" or out.exists():
        raise ValueError("Specify a new .mp4 output.")
    opening = None
    if opts.opening_plan:
        if opts.frames is not None or opts.keep_audio or opts.refine:
            raise ValueError("A planned silent opening owns its frame count and audio; do not override or refine it")
        if __package__:
            from . import opening_source
        else:
            import opening_source
        opening = opening_source.read_plan(opts.opening_plan, reference)
        frames = opening["generation_frames"]
        prompt_text = opening["prompt"]
    else:
        frames = opts.frames if opts.frames is not None else 57
        prompt_text = opts.prompt
    if not prompt_text.strip() or len(prompt_text) > 4000:
        raise ValueError("Supply one shot direction up to 4,000 characters.")
    # Reuse the production provider's input limits before dry-run or launch.
    build_args(root, reference, out, out, frames, opts.width, opts.height,
               opts.refine, opts.seed, opts.vram)
    if opening and opts.opening_dry_run:
        reference_size = opening_source.reference_image(reference,opening,opts.width,opts.height)
        staged=out.with_name(out.stem+"-opening-reference.png")
        print(json.dumps({"status":"opening_source_dry_run", "render_started":False,
                          "recipe":opening, "reference_size":reference_size,
                          "delivery_filter":opening_source.delivery_filter(opening),
                          "dgl":opening_source.graph(root,staged,out.with_suffix(".avi"),opening,
                                                     opts.width,opts.height,opts.seed,DISTILLED_SIGMAS)},
                         ensure_ascii=True))
        return
    assets = root / "assets" / "ltx-test"
    models = [assets / name for name in
              ("transformer.gguf", "encoder.gguf", "video-vae.safetensors", "audio-vae.safetensors")]
    if opts.refine:
        models.append(assets / "upscale" / (UPSCALER + ".safetensors"))
    missing = [str(file) for file in models if not file.is_file()]
    if missing:
        raise FileNotFoundError("Required local weights are missing: " + ", ".join(missing))
    for location in (root, next(p for p in out.parents if p.exists())):
        if shutil.disk_usage(location).free < FLOOR + 2_000_000_000:
            raise RuntimeError("Not enough disk space to keep 50 GB free.")
    run_dir = root / "runs" / ("motion-" + time.strftime("%Y%m%d-%H%M%S") + f"-{time.time_ns()%1_000_000_000:09d}")
    run_dir.mkdir()
    prompt = run_dir / "prompt.txt"
    prompt.write_text(prompt_text, encoding="utf-8")
    raw = run_dir / "take.avi"
    if opening:
        staged=run_dir/"opening-reference.png"
        reference_size=opening_source.reference_image(reference,opening,opts.width,opts.height,staged)
        dgl = run_dir / "opening.dgl"
        dgl.write_text(opening_source.graph(root,staged,raw,opening,opts.width,opts.height,
                                            opts.seed,DISTILLED_SIGMAS), encoding="utf-8")
        args = [str(root/"deps/vulkan/sd-cli.exe"),"-M","dgl","--script",str(dgl),
                "--max-vram",str(opts.vram),"--attn-type","off,diffusion=flash","--autodl","off","-v"]
        subprocess.run(args + ["--check"], cwd=root, check=True, timeout=30, creationflags=HIDDEN)
    else:
        args = build_args(root, reference, prompt, raw, frames, opts.width, opts.height,
                          opts.refine, opts.seed, opts.vram)
    started = time.monotonic()
    print(f"Rendering one offline take. Run logs: {run_dir.name}", flush=True)
    with (run_dir / "runtime.log").open("wb") as log:
        subprocess.run(args, cwd=root, stdout=log, stderr=subprocess.STDOUT, check=True,
                       timeout=opts.timeout, creationflags=HIDDEN)
    elapsed = time.monotonic() - started
    out.parent.mkdir(parents=True, exist_ok=True)
    pending = out.with_name(out.stem + f".{run_dir.name}.tmp.mp4")
    ffmpeg = get_ffmpeg_exe()
    common = [ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin"]
    audio = ["-map", "0:a:0?", "-c:a", "aac", "-b:a", "128k"] if opts.keep_audio else ["-an"]
    video_filter = ["-vf", opening_source.delivery_filter(opening) + ",setsar=1"] if opening else []
    delivery_frames = opening["delivery_frames"][1] - opening["delivery_frames"][0] if opening else frames
    try:
        if opening and _decoded_frames(common, raw) != frames:
            raise RuntimeError(f"Opening source did not decode all {frames} required generated frames.")
        subprocess.run(common + ["-n", "-i", str(raw), "-map", "0:v:0", *video_filter, *audio, "-c:v",
                       "libx264", "-preset", "fast", "-crf", "16", "-pix_fmt", "yuv420p",
                       "-movflags", "+faststart", str(pending)], check=True, timeout=90,
                       creationflags=HIDDEN)
        delivered = _decoded_frames(common, pending)
        if delivered != delivery_frames:
            raise RuntimeError(f"Expected {delivery_frames} finished frames; decoded {delivered}.")
        if out.exists():
            raise FileExistsError(out)
        pending.rename(out)
    finally:
        if pending.exists():
            pending.unlink()
    (run_dir / "result.json").write_text(json.dumps({
        "output": str(out), "frames": delivery_frames,
        **({"opening_source":opening,"opening_reference_size":reference_size} if opening else {}), "render_seconds": round(elapsed, 2),
        "visual_approval": "not reviewed",
        "mode": "silent-whole-frame-opening" if opening else "two-stage" if opts.refine else "draft",
    }, indent=2), encoding="utf-8")
    print(f"Decoded {delivery_frames} frames. Rendered in {elapsed:.1f}s: {out}")


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("reference", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--prompt")
    p.add_argument("--opening-plan", type=Path, help="Native --plan-opening JSON for this approved reference")
    p.add_argument("--opening-dry-run", action="store_true", help="Compile source job only; no model, files or GPU")
    p.add_argument("--frames", type=int)
    p.add_argument("--width", type=int, default=512)
    p.add_argument("--height", type=int, default=384)
    p.add_argument("--seed", type=int, default=42)
    p.add_argument("--vram", type=int, default=8, help="Vulkan budget in GiB (default: 8).")
    p.add_argument("--timeout", type=int, choices=range(60, 721), default=360, metavar="60-720")
    p.add_argument("--refine", action="store_true")
    p.add_argument("--keep-audio", action="store_true")
    p.add_argument("--reference-plan", type=Path, help="Bind a hash-locked approved in-scene plate.")
    p.add_argument("--reference-plan-sha256", help="Expected SHA-256 from the input review for an actual bound take.")
    p.add_argument("--shot-id", help="Exact shot ID in the reference plan.")
    p.add_argument("--check-input", action="store_true", help="Validate and derive bound input; do not generate or write media.")
    opts = p.parse_args(argv)
    root = Path(__file__).resolve().parents[1]
    if opts.reference_plan is not None or opts.reference_plan_sha256 or opts.shot_id or opts.check_input:
        if opts.reference_plan is None or not opts.shot_id:
            p.error("Use --reference-plan together with --shot-id; --check-input needs both.")
        if getattr(opts, "opening_plan", None) is not None or getattr(opts, "opening_dry_run", False):
            p.error("Character reference and separately authored opening plans cannot be combined.")
        if not opts.prompt:
            p.error("A bound reference still needs its authored shot prompt.")
        if not opts.check_input and not opts.reference_plan_sha256:
            p.error("Review with --check-input, then pin its plan_sha256 for an actual bound take.")
        from character_reference import bind, read_plan, write_bound
        try:
            plan = read_plan(opts.reference_plan, expected_plan_sha256=opts.reference_plan_sha256)
            if opts.reference.resolve(strict=True) != plan.plate_path:
                raise ValueError("The reference argument must explicitly match the locked scene plate.")
            bound = bind(plan, opts.shot_id, opts.width, opts.height, opts.prompt,
                         base_divisor=2 if opts.refine else 1)
            build_args(root, Path("reference.png"), Path("prompt.txt"), Path("take.avi"),
                       opts.frames if opts.frames is not None else 57,
                       opts.width, opts.height, opts.refine, opts.seed, opts.vram)
        except (OSError, ValueError) as error:
            p.error(str(error))
        if opts.check_input:
            print(json.dumps(bound.receipt, ensure_ascii=False))
            return
        from tempfile import mkdtemp
        if shutil.disk_usage(root).free < FLOOR + 2_000_000_000:
            raise RuntimeError("Not enough disk space to keep 50 GB free.")
        # Keep exact bytes and their receipt for subsequent source review.
        inputs = Path(mkdtemp(dir=root / "runs", prefix="character-reference-"))
        opts.reference = write_bound(bound, inputs)
        opts.prompt = bound.prompt
    run(root, opts)


if __name__ == "__main__":
    main()
