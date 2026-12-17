"""One real LTX motion candidate for an exact fresh silent reaction slot."""
import argparse
from fractions import Fraction
import hashlib
from io import BytesIO
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import uuid
import wave

import character_reference as refs
import device_preflight as device
import draft_preview as media
import opening_source
import prepared_generation as generation
import production_readiness as readiness
from production_evidence import MAX_CLIP, decoder

SAMPLES_PER_FRAME = 1000
FPS = 24
SIGMAS = "1.0,0.99375,0.9875,0.98125,0.975,0.909375,0.725,0.421875,0.0"
FLAGS = dict(approved=False, take_approved=False, ready_to_assemble=False, final_published=False)
CANDIDATE = re.compile(r"fresh-reference-candidates/([a-f0-9]{32})/candidate\.json")
PROVIDER_FILES = ("deps/vulkan/sd-cli.exe", "assets/ltx-test/transformer.gguf", "assets/ltx-test/encoder.gguf",
                  "assets/ltx-test/video-vae.safetensors", "assets/ltx-test/audio-vae.safetensors", "src/opening_source.dgl")


def fingerprint(data):
    return refs.sha(refs.canonical_json(data) + b"\n")


def document(project, path, sha, schema):
    result = readiness._doc(readiness._path(project, path), sha, 1024 * 1024)
    if not isinstance(result, dict):
        raise generation.Invalid("Expected a pinned local JSON object")
    readiness._schema(result, schema)
    return result


def silent_window(project, audio, frames, total):
    path = readiness._path(project, audio["project_path"])
    raw = generation.pinned_bytes(path, readiness._sha(audio["sha256"]), 9 * 1024 * 1024)
    cue = [n * SAMPLES_PER_FRAME for n in frames]
    with wave.open(BytesIO(raw), "rb") as wav:
        if ((wav.getnchannels(), wav.getsampwidth(), wav.getframerate(), wav.getnframes())
                != (1, 2, 24000, total * SAMPLES_PER_FRAME)
                or audio["sample_count"] != wav.getnframes() or audio["sample_rate_hz"] != 24000):
            raise generation.Invalid("Original locked 24kHz mono PCM does not match the scene frame grid")
        wav.setpos(cue[0])
        samples = wav.readframes(cue[1] - cue[0])
        if len(samples) != 2 * (cue[1] - cue[0]) or any(samples):
            raise generation.Invalid("The authored reaction slot is not digital silence in the actual sealed WAV")
    return cue


def plan(root, o, work):
    project = o.project
    settings = generation.pinned_bytes(readiness._path(project,o.settings), o.settings_sha256, readiness.MAX_DOC)
    fixed = work / "settings.json"
    if not fixed.exists():
        fixed.write_bytes(settings)
    if fixed.read_bytes() != settings:
        raise generation.Invalid("Prepared output settings changed")
    native = generation.qualify(root, SimpleNamespace(project=project, package=o.package,
                                                        receipt_sha256=o.receipt_sha256, settings=fixed))
    technical, timeline = native["generation_settings"], native["timeline"]
    output = technical["output"]
    slots, cues = timeline["slots"], timeline["cues"]
    row = slots[-1]
    beat = row["frame_range"]
    if (technical["engine"] != "ltx-local-take" or timeline["frame_rate"] != FPS or output["fps"] != FPS
            or timeline["frame_count"] != output["locked_frames"] or row["id"] != "reaction"
            or row["kind"] != "reaction" or row["cue_indices"] or row.get("actor_id") is not None
            or beat[1] != timeline["frame_count"] or not 12 <= beat[1]-beat[0] <= 48
            or not cues or any(cue["samples"][1] > beat[0]*SAMPLES_PER_FRAME for cue in cues)):
        raise generation.Invalid("Choose the exact final authored silent reaction, not an intro, proof or dialogue chunk")
    creative = document(project,o.creative,o.creative_sha256,"oddtake-one-prompt-plan")
    authored = creative["plan"]["reaction"]
    if (creative["project_id"] != native["project_id"] or authored["camera"] != row["authored_camera"]
            or authored["action"] != row["authored_action"] or authored["frames"] != beat[1]-beat[0]):
        raise generation.Invalid("Prepared reaction does not match this exact fresh creative plan and authored action")
    cast = {a["id"]:a for a in creative["plan"]["cast"]}
    if (set(cast) != {"a","b"} or {cue["speaker_id"] for cue in cues} != set(cast)
            or any(cue["speaker"] != cast[cue["speaker_id"]]["name"] for cue in cues)):
        raise generation.Invalid("The fresh creative identities do not match the recorded dialogue and scene")
    samples = silent_window(project, native["review_audio"], beat, timeline["frame_count"])
    match = CANDIDATE.fullmatch(o.fresh_candidate)
    if not match:
        raise generation.Invalid("Choose the exact same-scene fresh reference receipt")
    fresh = document(project,o.fresh_candidate,o.fresh_candidate_sha256,"oddtake-fresh-reference-candidate")
    reference_request=fresh["request"]
    if (not isinstance(reference_request,dict) or reference_request.get("schema")!="oddtake-fresh-reference-request"
            or reference_request.get("project_id")!=native["project_id"]
            or reference_request.get("creative_sha256")!=o.creative_sha256
            or reference_request.get("prompt_sha256")!=creative["prompt_sha256"]
            or reference_request.get("style")!=technical["style"]
            or reference_request.get("plate_size")!=fresh["plate"]["size"]
            or fingerprint(reference_request)!=fresh.get("request_sha256")):
        raise generation.Invalid("Fresh reference receipt does not bind this exact creative scene request and plate")
    if (fresh["project_id"] != native["project_id"] or fresh["creative_sha256"] != o.creative_sha256
            or fresh["reference_approved"] is not False or fresh["reference_attempted"] is not True
            or fresh["status"] != "needs_reference_review"
            or fresh["plate"]["path"] != f"fresh-reference-candidates/{match[1]}/plate.png"):
        raise generation.Invalid("No old or unrelated plate may substitute for this fresh scene")
    reference_path = readiness._path(project,o.references)
    reference = refs.read_plan(reference_path, project_root=project, expected_style=technical["style"],
                               expected_shots={shot["id"]:shot.get("actor_id") for shot in slots},
                               expected_plan_sha256=o.references_sha256)
    if (reference.plate_sha256 != fresh["plate"]["sha256"]
            or reference.plate_path != readiness._path(project,fresh["plate"]["path"])
            or list(reference.size) != fresh["plate"]["size"] or set(reference.cast) != set(cast)
            or any(reference.cast[key].name != actor["name"] for key,actor in cast.items())):
        raise generation.Invalid("Reaction reference must use these exact same-scene bytes and the original cast")
    reaction_look = next(x for x in technical["shots"] if x["id"] == "reaction")
    take = reaction_look["local_take_request"]
    if take["mode"] != "draft" or take["native_fps"] != FPS or reference.style_id != reaction_look["style"]:
        raise generation.Invalid("The exact reaction needs the bound draft look and native 24fps")
    shot = reference.shots.get("reaction")
    if (shot is None or shot.speaker is not None or not shot.visible_cast or not o.confirm_post_line_frame):
        raise generation.Invalid("Select an explicitly annotated reaction crop depicting the intended post-line state and camera")
    width, height = output["width"], output["height"]
    bound = refs.bind(reference,"reaction",width,height,
        f"{row['authored_camera']}. Already in progress at the end of the dialogue. "
        f"{row['authored_action']} Perform only this visible silent beat, then settle naturally. "
        "No mouth speech, camera move, shot change, new performer, or invented prop.")
    args = take["argv_options"]
    flags = dict(zip(args[::2],args[1::2]))
    if (len(args) != 10 or set(flags) != {"--frames","--width","--height","--seed","--vram"}
            or [int(flags["--width"]),int(flags["--height"])] != [width,height]):
        raise generation.Invalid("Native draft controls do not match the exact reaction raster")
    stop = 8+beat[1]-beat[0]
    source_count = 1+8*((stop+14)//8)
    graph_path = readiness._path(root,"src/opening_source.dgl")
    graph_sha = refs.sha(refs._read_bounded(graph_path,64*1024))
    recipe = {"schema":"oddtake-silent-reaction-plan","version":1,**FLAGS,
              **{key:native[key] for key in readiness.PINS},"scene_plan_sha256":native["scene_plan_sha256"],
              "creative_sha256":o.creative_sha256,"settings_sha256":o.settings_sha256,
              "fresh_reference_candidate_sha256":o.fresh_candidate_sha256,"shot_id":"reaction",
              "editorial_frames":beat,"scene_samples":samples,"original_audio_sha256":native["review_audio"]["sha256"],
              "original_audio_samples":native["review_audio"]["sample_count"],"pcm_window_is_silent":True,
              "output":{"width":width,"height":height,"fps":FPS},
              "reference":bound.receipt,"prompt":bound.prompt,"generation_frames":source_count,
              "delivery_frames":[8,stop],"provider":"ltx-dgl-zero-audio-reaction-draft",
              "seed":int(flags["--seed"]),"vram_gib":int(flags["--vram"]),"graph_template_sha256":graph_sha,
              "motion_verified":False,"configured_adapter_check_required_before_start":True}
    return recipe,bound


def provider_args(root, graph, recipe):
    return [str(root/"deps/vulkan/sd-cli.exe"),"-M","dgl","--script",str(graph),
            "--max-vram",str(recipe["vram_gib"]),"--attn-type","off,diffusion=flash","--autodl","off"]


def stage_graph(root, recipe, bound, work):
    source, raw, graph = work/"source.png", work/"raw.avi", work/"reaction.dgl"
    with source.open("xb") as file:
        file.write(bound.conditioning_png)
    output=recipe["output"]
    program=opening_source.graph(root,source,raw,recipe,output["width"],output["height"],recipe["seed"],SIGMAS)
    with graph.open("x",encoding="utf-8",newline="\n") as file:
        file.write(program)
    return raw,graph


def provider_invoke(root, args, folder, name, timeout):
    with (folder/name).open("xb") as log:
        env={**os.environ,"HF_HUB_OFFLINE":"1","TRANSFORMERS_OFFLINE":"1","TEMP":str(folder),"TMP":str(folder)}
        subprocess.run(args,cwd=root,stdin=subprocess.DEVNULL,stdout=log,stderr=subprocess.STDOUT,
                       env=env,check=True,timeout=timeout,creationflags=generation.HIDDEN)


def raw_check(tool, path, work, recipe):
    output=recipe["output"]
    result=media.invoke(tool,[*media.ffargs(),"-v","info","-f","avi","-protocol_whitelist","file,pipe",
                              "-i",str(path),"-map","0:v:0","-an","-sn","-dn","-vf","showinfo=checksum=0",
                              "-frames:v",str(recipe["generation_frames"]+1),"-fps_mode","passthrough","-f","null","-"],90,work)
    details=result.stderr.decode("utf-8","replace")
    records=media.PICTURE.findall(details)
    clocks=set(media.CONFIG.findall(details))
    inputs=details.partition("Stream mapping:")[0]
    video=re.findall(r"^\s*Stream #\d+:\d+[^:\r\n]*:\s*Video:",inputs,re.M)
    if (result.returncode or len(records)!=recipe["generation_frames"] or len(clocks)!=1
            or len(video)!=1 or media.AUDIO.findall(inputs)):
        raise generation.Invalid("Raw local reaction did not decode as the exact silent source frame budget")
    n,d,rate_n,rate_d=map(int,next(iter(clocks)))
    if not n or not d or not rate_d or rate_n!=FPS*rate_d:
        raise generation.Invalid("Raw reaction source is not native 24fps")
    period=Fraction(d,n*FPS)
    slop=int(period.denominator!=1)
    previous=-1
    for i, line in enumerate(records):
        pts,raster,duration=media.TIME.search(line),media.RASTER.search(line),media.DURATION.search(line)
        if (not pts or int(pts[1])!=i or not raster or tuple(map(int,raster.groups()))!=(output["width"],output["height"])
                or (i==0 and int(pts[2])!=0) or int(pts[2])<=previous
                or abs(int(pts[2])-i*period)>slop
                or (i>0 and abs(int(pts[2])-previous-period)>slop)
                or (duration and int(duration[1]) and abs(int(duration[1])-period)>slop)):
            raise generation.Invalid("Raw reaction source has a timing gap, extra frame or wrong geometry")
        previous=int(pts[2])


def actor_activity(tool,path,work,recipe):
    samples={}
    need=recipe["editorial_frames"][1]-recipe["editorial_frames"][0]
    for key,boxes in recipe["reference"]["identity_boxes_model"].items():
        x,y,a,b=map(round,boxes["identity"])
        size=64*36
        src=media.invoke(tool,[*media.ffargs(),"-v","error",*media.movie_input(path),"-map","0:v:0",
                 "-an","-sn","-dn","-filter_threads","1","-vf",
                 f"crop={a-x}:{b-y}:{x}:{y}:exact=1,scale=64:36:flags=area,format=gray",
                 "-frames:v",str(need),"-fps_mode","passthrough","-threads","1","-pix_fmt","gray","-f","rawvideo","pipe:1"],40,work)
        if src.returncode or len(src.stdout)!=need*size:
            raise generation.Invalid("Reaction actor motion check did not decode exact frame regions")
        steps=[]
        for i in range(1,need):
            before=src.stdout[(i-1)*size:i*size]
            after=src.stdout[i*size:(i+1)*size]
            difference=[b-a for a,b in zip(before,after)]
            offset=sum(difference)/size
            steps.append(sum(abs(dx-offset) for dx in difference)/size)
        moving=sum(delta>.35 for delta in steps)
        samples[key]={"moving_frame_pairs":moving,"total_frame_pairs":len(steps),
                      "region":[x,y,a,b],"frequency_floor_met":moving>=max(2,math.ceil(.18*len(steps)))}
    if not any(row["frequency_floor_met"] for row in samples.values()):
        raise generation.Invalid("No moving detail found in either protected actor region; refuse a still/background-only take")
    return samples


def verify_candidate(root, raw, work, recipe):
    ff=decoder(root)
    raw_check(ff,raw,work,recipe)
    result=work/"candidate.mp4"
    a,b=recipe["delivery_frames"]
    encoded=media.invoke(ff,[*media.ffargs(),"-v","error","-n","-f","avi","-protocol_whitelist","file,pipe",
                 "-i",str(raw),"-map","0:v:0","-an","-sn","-dn","-filter_threads","1",
                 "-vf",f"trim=start_frame={a}:end_frame={b},setpts=PTS-STARTPTS,setsar=1",
                 "-fps_mode","passthrough","-c:v","libx264","-threads","2","-preset","fast","-crf","16",
                 "-pix_fmt","yuv420p","-movflags","+faststart",str(result)],90,work)
    if encoded.returncode or not result.is_file() or not 0<result.stat().st_size<=MAX_CLIP:
        raise generation.Invalid("Reaction did not produce bounded silent MP4")
    size=(recipe["output"]["width"],recipe["output"]["height"])
    media.video_check(ff,result,work,0,b-a,size,"candidate")
    motion=actor_activity(ff,result,work,recipe)
    return result,motion


def available(root):
    missing=[]
    for item in PROVIDER_FILES:
        try:
            if readiness._path(root,item).stat().st_size<=0:
                missing.append(item)
        except (OSError,generation.Invalid):
            missing.append(item)
    return missing


def provider_files(root):
    result=[]
    for item in PROVIDER_FILES:
        stat=readiness._path(root,item).stat()
        result.append({"path":item,"bytes":stat.st_size,"observed_mtime_ns":stat.st_mtime_ns})
    return result


def execute(root,o,recipe,bound):
    if fingerprint(recipe)!=o.plan_sha256:
        raise generation.Invalid("The reaction plan changed before explicit start")
    if missing:=available(root):
        raise generation.Invalid("Local reaction-provider files are missing: "+", ".join(missing))
    capability=device.inspect(root)
    if error:=capability.blocker():
        raise generation.Invalid(error["message"])
    with generation.execution_lock(root):
        generation.provider_idle()
        refreshed=device.recheck(root,capability)
        if error:=refreshed.blocker():
            raise generation.Invalid(error["message"])
        if min(shutil.disk_usage(p).free for p in (root,o.project))<generation.FLOOR+generation.RESERVE:
            raise generation.Invalid("Required free disk headroom is not available")
        base=o.project/"silent-reaction-candidates"
        base.mkdir(exist_ok=True)
        refs._ordinary(base,directory=True)
        with tempfile.TemporaryDirectory(prefix=".reaction-",dir=base) as entry:
            work=Path(entry)
            current,rebound=plan(root,o,work)
            if current!=recipe or rebound.conditioning_png!=bound.conditioning_png:
                raise generation.Invalid("Reaction package, cast, reference or audio changed under the provider lock")
            raw,graph=stage_graph(root,current,rebound,work)
            args=provider_args(root,graph,current)
            program_sha=refs.sha(graph.read_bytes())
            files=provider_files(root)
            with readiness._path(root,PROVIDER_FILES[0]).open("rb") as exe:
                exe_sha=hashlib.file_digest(exe,"sha256").hexdigest()
            provider_invoke(root,[*args,"--check"],work,"graph-check.log",30)
            provider_invoke(root,args,work,"provider.log",480)
            candidate,activity=verify_candidate(root,raw,work,current)
            final,_=plan(root,o,work)
            if final!=recipe or provider_files(root)!=files:
                raise generation.Invalid("The locked source package, reference or observed local provider files changed")
            uid=uuid.uuid4().hex
            pointer=f"silent-reaction-candidates/{uid}"
            data={"schema":"oddtake-unapproved-reaction-candidate","version":1,**FLAGS,"status":"candidate_needs_review",
                  **{k:recipe[k] for k in readiness.PINS},"render_started":True,"shot_id":"reaction",
                  "editorial_frames":recipe["editorial_frames"],"scene_samples":recipe["scene_samples"],
                  "original_audio_sha256":recipe["original_audio_sha256"],
                  "candidate_path":pointer+"/candidate.mp4","candidate_sha256":refs.sha(candidate.read_bytes()),
                  "plan_sha256":o.plan_sha256,"conditioned_reference_sha256":recipe["reference"]["conditioning_png_sha256"],
                  "provider_exe_sha256":exe_sha,"submitted_graph_sha256":program_sha,"device":refreshed.report(),
                  "observed_provider_files":files,
                  "delivered_frames":recipe["editorial_frames"][1]-recipe["editorial_frames"][0],"fps":FPS,
                  "output":recipe["output"],"decoded_silent":True,"actor_region_activity":activity,
                  "acting_identity_and_post_line_state_reviewed":False}
            payload=work/"result"
            payload.mkdir()
            candidate.rename(payload/"candidate.mp4")
            graph.rename(payload/"submitted.dgl")
            (work/"source.png").rename(payload/"conditioning.png")
            for name in ("provider.log","graph-check.log"):
                path=work/name
                if path.is_file():
                    path.rename(payload/name)
            (payload/"plan.json").write_bytes(refs.canonical_json(recipe)+b"\n")
            (payload/"candidate.json").write_bytes(refs.canonical_json(data)+b"\n")
            dest=base/uid
            if os.path.lexists(dest) or dest.parent.resolve()!=base:
                raise generation.Invalid("Reaction destination must be a new local project folder")
            payload.rename(dest)
        return {**data,"candidate_receipt":pointer+"/candidate.json","candidate_receipt_sha256":fingerprint(data)}


def cli(root,argv):
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action",choices=("plan","graph-check","start"))
    parser.add_argument("project",type=Path)
    parser.add_argument("package")
    for option in ("receipt-sha256","settings","settings-sha256","creative","creative-sha256","references",
                   "references-sha256","fresh-candidate","fresh-candidate-sha256"):
        parser.add_argument("--"+option,required=True)
    parser.add_argument("--confirm-post-line-frame",action="store_true")
    parser.add_argument("--plan-sha256")
    o=parser.parse_args(argv)
    try:
        o.project=refs._base_root(o.project)
        for pin in (o.receipt_sha256,o.settings_sha256,o.creative_sha256,o.references_sha256,o.fresh_candidate_sha256):
            readiness._sha(pin)
        with tempfile.TemporaryDirectory(prefix="oddtake-reaction-plan-") as entry:
            folder=Path(entry)
            recipe,bound=plan(root,o,folder)
            if o.action=="start":
                readiness._sha(o.plan_sha256)
                result=execute(root,o,recipe,bound)
            else:
                result={**recipe,"plan_sha256":fingerprint(recipe),"render_started":False,
                        "missing_local_provider_files":available(root),"status":"planned_not_started"}
                if o.action=="graph-check":
                    _,graph=stage_graph(root,recipe,bound,folder)
                    provider_invoke(root,[*provider_args(root,graph,recipe),"--check"],folder,"graph-check.log",30)
                    result["graph_parser_passed"]=True
        code=0
    except (*readiness.REVIEW_ERRORS,generation.ProviderError,media.PreviewFailure,wave.Error) as error:
        result={"schema":"oddtake-silent-reaction-status","version":1,**FLAGS,"status":"blocked",
                "message":readiness._detail(error,o.project,root)}
        code=3
    print(json.dumps(result,ensure_ascii=True))
    return code


if __name__=="__main__":
    sys.exit(cli(Path(__file__).resolve().parents[1],sys.argv[1:]))
