"""Explicit, unpublished playback preview of a complete pinned Production job."""
import argparse
from fractions import Fraction
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import tempfile
import uuid
import wave
import io

from draft_preview_inputs import FPS, MAX_CLIP, assemble_inputs, read_job, project_file
from prepared_generation import HIDDEN, Invalid, qualify
from production_evidence import decoder
from production_readiness import PINS, REVIEW_ERRORS, _detail, _sha, load_bindings

PREFIX = r"^\[Parsed_showinfo_[^\]]+\] +"
CONFIG = re.compile(PREFIX + r"config in time_base:\s*(\d+)/(\d+),\s*frame_rate:\s*(\d+)/(\d+)", re.M)
TIME = re.compile(r"\bn:\s*(\d+)\s+pts:\s*(-?\d+)\s+")
DURATION = re.compile(r"\bduration:\s*(\d+)\b")
RASTER = re.compile(r"\bs:(\d+)x(\d+)\b")
SAR = re.compile(r"\bsar:(\d+)/(\d+)\b")
PICTURE = re.compile(PREFIX + r"n:[^\n]*", re.M)
AUDIO = re.compile(r"^\s*Stream #\d+:\d+[^\n]*:\s*Audio:\s*([^\n]+)", re.M)
MAX_PLAYBACK = 256 * 1024 * 1024


class PreviewFailure(RuntimeError):
    pass


def ffargs():
    return ["-nostdin", "-hide_banner", "-nostats", "-xerror", "-max_alloc", "134217728"]


def movie_input(path):
    return ["-threads", "1", "-f", "mov", "-protocol_whitelist", "file,pipe", "-enable_drefs", "0", "-i", str(path)]


def invoke(tool, options, timeout, work):
    try:
        return subprocess.run([str(tool), *options], cwd=work, capture_output=True, timeout=timeout,
                              creationflags=HIDDEN)
    except (OSError, subprocess.SubprocessError) as error:
        raise PreviewFailure("The bounded local preview decoder or encoder did not complete") from error


def video_check(tool, path, work, start, end, size, mode):
    # For exact candidate/output media detect an extra frame as well. A
    # retained proof selects a measured interval from a longer reviewed file.
    window = ["-vf", f"trim=start_frame={start}:end_frame={end},showinfo=checksum=0"] if mode == "insert" else [
        "-vf", "showinfo=checksum=0",
    ]
    n = end-start
    result = invoke(tool, [*ffargs(), "-v", "info", "-filter_threads", "1", *movie_input(path), "-map", "0:v:0",
                           "-an", "-sn", "-dn", *window, "-frames:v", str(n+1),
                           "-fps_mode", "passthrough", "-f", "null", "-"], 50, work)
    text = result.stderr.decode("utf-8", "replace")
    if result.returncode:
        raise Invalid("Draft video failed bounded local decoding: " + path.name)
    timing = CONFIG.findall(text)
    records = PICTURE.findall(text)
    if len(set(timing)) != 1 or len(records) != n:
        raise Invalid("Draft source frame count or presentation time base changed: " + path.name)
    tick_n, tick_d, rate_n, rate_d = map(int,timing[0])
    if not tick_n or not tick_d or rate_n != FPS*rate_d or not rate_d:
        raise Invalid("Draft does not retime non-24-fps source footage")
    period = Fraction(tick_d, tick_n*FPS)
    slop = int(period.denominator != 1)
    first = previous = None
    square = {(1,1)} if mode == "output" else {(0,1),(1,1)}
    for index,line in enumerate(records):
        pts = TIME.search(line)
        raster = RASTER.search(line)
        sar = SAR.search(line)
        if (not pts or int(pts[1]) != index or not raster or tuple(map(int,raster.groups())) != size
                or not sar or tuple(map(int,sar.groups())) not in square):
            raise Invalid("Draft source is not the exact working raster and square-display framing")
        point = int(pts[2])
        duration = DURATION.search(line)
        if first is None:
            first = point
            if mode != "insert" and first != 0:
                raise Invalid("Draft candidate starts at an unexpected timestamp; no implicit shift")
        if (abs(point-first-index*period)>slop
                or (previous is not None and (point<=previous or abs(point-previous-period)>slop))
                or (duration and int(duration[1]) and abs(int(duration[1])-period)>slop)):
            raise Invalid("Draft source has irregular presentation timestamps; no frame duplication or retiming")
        previous=point
    audios=AUDIO.findall(text.partition("Stream mapping:")[0])
    if mode == "candidate" and audios:
        raise Invalid("Candidate unexpectedly carries audio; draft requires the original sealed soundtrack only")
    if mode == "output" and (len(audios)!=1 or not audios[0].startswith("aac") or "24000 Hz, mono" not in audios[0]):
        raise PreviewFailure("Draft output does not contain one playable AAC soundtrack")


def encode(tool, working, sources, output, wav, target):
    line = ffargs() + ["-v", "error", "-n", "-filter_complex_threads", "1"]
    segments = []
    for i,src in enumerate(sources):
        line.extend(movie_input(src.snapshot))
        a,b = src.frames
        # The verified frames are only rebased on their original exact
        # 24 fps grid for concatenation. No fps filter/resize/filler.
        segments.append(f"[{i}:v:0]trim=start_frame={a}:end_frame={b},settb=1/24,setpts=N,setsar=1,format=yuv420p[v{i}]")
    line.extend(["-f", "wav", "-protocol_whitelist", "file,pipe", "-i", str(wav)])
    labels = "".join(f"[v{i}]" for i in range(len(sources)))
    segments.append(f"{labels}concat=n={len(sources)}:v=1:a=0[j];[j]settb=1/24,setpts=N[out]")
    line.extend(["-filter_complex", ";".join(segments), "-map", "[out]", "-map", f"{len(sources)}:a:0",
                 "-fps_mode", "passthrough", "-c:v", "libx264", "-threads", "3", "-preset", "veryfast", "-crf", "18",
                 "-c:a", "aac", "-b:a", "160k", "-movflags", "+faststart", "-map_metadata", "-1",
                 "-metadata", "title=ODDTAKE Draft preview - not approved",
                 "-metadata", "comment=Unreviewed candidate assembly; not the final video.", str(target)])
    result = invoke(tool, line, 180, working)
    if result.returncode or not target.is_file() or not 0 < target.stat().st_size <= MAX_PLAYBACK:
        raise PreviewFailure("Local draft encoding did not produce a bounded playback file")
    canvas = (output["width"], output["height"])
    try:
        video_check(tool, target, working, 0, output["locked_frames"], canvas, "output")
    except Invalid as error:
        raise PreviewFailure("Encoded draft did not decode at its exact working cadence/raster") from error
    # AAC can have bounded last-packet coding padding; input WAV was mapped
    # whole, without -shortest or cue/clip trimming.
    audio = invoke(tool, [*ffargs(), "-v", "error", *movie_input(target), "-map", "0:a:0", "-vn",
                          "-c:a", "pcm_s16le", "-f", "s16le", "pipe:1"], 45, working)
    with wave.open(io.BytesIO(wav.read_bytes()), "rb") as sound:
        sample_count = sound.getnframes()
    samples = len(audio.stdout)//2
    if audio.returncode or len(audio.stdout)%2 or not sample_count <= samples <= sample_count+1023:
        raise PreviewFailure("The complete draft soundtrack did not decode at its sealed duration")
    return samples


def review_sources(options, sources):
    for item in sources:
        source = project_file(options.project, item.original)
        digest = hashlib.sha256()
        count = 0
        with source.open("rb") as file:
            while chunk := file.read(1024 * 1024):
                count += len(chunk)
                if count > MAX_CLIP:
                    raise Invalid("A draft source changed before playback verification")
                digest.update(chunk)
        if not count or digest.hexdigest() != item.media_sha256:
            raise Invalid(f"{item.id} source changed before playback verification")


def run(root, options, identity):
    job_dir, job, settings = read_job(options)
    with tempfile.TemporaryDirectory(prefix=".oddtake-preview-", dir=job_dir) as folder:
        private = Path(folder)
        options.settings = private/"settings.json"
        options.settings.write_bytes(settings)
        native, sources = assemble_inputs(root, options, job_dir, job, private)
        identity.update({key:native[key] for key in PINS}, job_id=job["job_id"], settings_sha256=job["settings_sha256"])
        tool = decoder(root)
        output = job["output"]
        shape = (output["width"], output["height"])
        for src in sources:
            try:
                if src.kind == "insert":
                    video_check(tool, src.snapshot, private, *src.frames, shape, "insert")
                else:
                    video_check(tool, src.snapshot, private, 0, src.decoded_count, shape, "candidate")
            except Invalid as error:
                raise Invalid(f"{src.id}: {error}") from error
        payload = private / "verified-preview"
        payload.mkdir()
        target = payload / "Draft preview.mp4"
        samples = encode(tool, private, sources, output, private/"sealed-review.wav", target)
        if qualify(root, options)!=native or read_job(options)[1]!=job or not load_bindings(options,native):
            raise Invalid("Prepared package, job or ledger changed before the draft was verified")
        review_sources(options, sources)
        with target.open("rb") as stream:
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
        archive = job_dir / "draft-previews"
        archive.mkdir(exist_ok=True)
        attrs = archive.lstat()
        if (archive.resolve()!=archive or not stat.S_ISDIR(attrs.st_mode)
                or getattr(attrs,"st_file_attributes",0)&0x400):
            raise Invalid("Draft preview destination must be a non-redirected project job folder")
        uid = uuid.uuid4().hex
        dest = archive / uid
        rel = dest.relative_to(options.project).as_posix()
        state = {"schema":"oddtake-draft-preview", "version":1, "status":"ready", **identity,
                 "preview_id":uid, "preview_path":rel+"/Draft preview.mp4", "preview_sha256":digest,
                 "preview_receipt":rel+"/preview.json",
                 "unapproved":True, "lip_sync_reviewed":False, "final_published":False,
                 "width":shape[0], "height":shape[1], "frames":output["locked_frames"], "fps":FPS,
                 "audio_review_sha256":native["review_audio"]["sha256"],
                 "sealed_audio_samples":native["review_audio"]["sample_count"], "decoded_aac_samples":samples,
                 "shots":[{"id":s.id,"kind":s.kind,"speaker":s.speaker,"editorial_frames":s.editorial,
                           "source_frames":s.frames,"source_sha256":s.media_sha256} for s in sources]}
        with (payload/"preview.json").open("x", encoding="utf-8") as file:
            json.dump(state,file,ensure_ascii=False,indent=2)
        # Both endpoints were verified in the same project-local job.
        # Windows rename will not replace another preview or a prior result.
        if os.path.lexists(dest) or not payload.resolve().is_relative_to(job_dir) or not dest.parent.resolve().is_relative_to(job_dir):
            raise Invalid("Draft preview cannot reuse or escape a project result folder")
        os.rename(payload, dest)
    return state


def cli(root, argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--generate", action="store_true", required=True, help="deliberately build one unpublished preview")
    parser.add_argument("project",type=Path)
    parser.add_argument("package")
    for flag in ("job","bindings"):
        parser.add_argument("--"+flag,type=Path,required=True)
        parser.add_argument("--"+flag+"-sha256",required=True)
    parser.add_argument("--receipt-sha256",required=True)
    options = parser.parse_args(argv)
    identity = {"package_id":options.package, "provenance_sha256":options.receipt_sha256,
                "job_sha256":options.job_sha256, "bindings_sha256":options.bindings_sha256}
    try:
        for value in (options.receipt_sha256,options.job_sha256,options.bindings_sha256):
            _sha(value)
        result, code = run(root,options,identity),0
    except (*REVIEW_ERRORS,PreviewFailure) as error:
        code = 4 if isinstance(error,PreviewFailure) else 2
        message = _detail(error,options.project,root)
        if "overlap" in message.lower():
            message += " The draft route does not shorten lines or infer overlapping dialogue."
        result = {"schema":"oddtake-draft-preview","version":1,**identity,
                  "status":"failed" if code==4 else "invalid","message":message,
                  "unapproved":True,"lip_sync_reviewed":False,"final_published":False}
    print(json.dumps(result,ensure_ascii=True))
    return code


if __name__=="__main__":
    sys.exit(cli(Path(__file__).resolve().parents[1],sys.argv[1:]))
