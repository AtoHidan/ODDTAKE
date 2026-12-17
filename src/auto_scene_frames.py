"""Optional no-download first-frame bridge. Never launches a model or writes a job.

A camera request is not a generated image. Pixel/hash checks are not a visual
review. A composited known Cast view is not new posing, movement, or lip sync.
"""
from copy import deepcopy
from hashlib import file_digest, sha256
from io import BytesIO
import json
import os
from pathlib import Path
import re
import stat

from PIL import Image, ImageChops

import auto_backgrounds as backgrounds
import auto_cast_views as views
import auto_direction as direction
from production_plate_candidate import WEIGHT, WEIGHT_SHA, WEIGHT_SIZE, local_provider

FRAME = (512, 288)
PLATE = (1024, 576)
MAX_PNG = 8 * 1024**2
SHA = re.compile(r"[a-f0-9]{64}")
CAMERAS = {
    "observer-left": "From one side of the established axis, favor the landmark on the left end.",
    "observer-right": "From the reverse angle on the same side of the axis, favor the opposite landmark.",
    "listener": "At near-eye height of the offscreen conversation partner.",
    "direct-to-camera": "Straight-on eye-level set view, keep the center of the frame readable.",
}
NEGATIVE = ("people, actors, figures, faces, silhouettes, body parts, portraits, crowds, "
            "frame borders, watermark, subtitles, captions, logos, text")
PADDING = {"wide": (0.63, 17), "medium": (0.82, 5), "close": (0.93, 2)}
POSITIONS = {"left": 0.30, "center": 0.50, "right": 0.70}


def _digest(data):
    return sha256(json.dumps(data, sort_keys=True, ensure_ascii=False, allow_nan=False,
                             separators=(",", ":")).encode("utf-8")).hexdigest()


def _pin(data, expected):
    if (type(expected) is not str or SHA.fullmatch(expected) is None
            or _digest(data) != expected):
        raise ValueError("The exact upstream receipt changed or was not pinned.")


def _consumer_plan(doc, expected_sha, script, actors, style_selection, *,
                   brief="", notes=None, scene_types=None, authority=None, authority_pin=None):
    """Call only for the directed route; the existing basic Cast path is unchanged.

    For typed input, authority is a separately trusted extraction/review that
    states which fields were specified. No model reply is trusted as authority.
    """
    kwargs = dict(brief=brief, notes=notes, scene_types=scene_types)
    plan = direction.verify(doc, expected_sha, script, actors, **kwargs)
    empty = backgrounds.prepare(plan, expected_sha, script, actors, style_selection, **kwargs)
    bound=script.get("scene_brief")
    bound_typed=bound and bool(bound["premise"].strip() or bound["direction"].strip())
    if bound_typed and brief and brief!=bound["premise"]:
        raise ValueError("The typed scene text differs from the saved scene. Use the same scene receipt.")
    if brief.strip() or bound_typed:
        effective_brief=bound["premise"] if bound_typed else brief
        _pin(authority, authority_pin)
        fields={"brief_sha256", "setting", "background", "shot_actions"}
        if bound is not None:
            fields.add("bound_scene_sha256")
        if (type(authority) is not dict or set(authority) != fields
                or authority["brief_sha256"] != sha256(effective_brief.encode("utf-8")).hexdigest()
                or bound is not None and authority["bound_scene_sha256"]!=_digest(bound)
                or type(authority["shot_actions"]) is not dict):
            raise ValueError("Review which setting/action fields the exact saved scene specifies.")
        setting = authority["setting"]
        if setting is not None and (not isinstance(setting,str) or not setting.strip() or setting!=plan["scene"]["setting"]):
            raise ValueError("The director changed the stated setting. Keep the requested location.")
        if (setting is not None and authority["background"]!=empty["scene_background"]
                or setting is None and authority["background"] is not None):
            raise ValueError("Review the empty set against the stated location.")
        for raw_index, words in authority["shot_actions"].items():
            if (not isinstance(raw_index,str) or re.fullmatch(r"0|[1-9][0-9]?",raw_index) is None
                    or int(raw_index)>=len(plan["shots"]) or not isinstance(words,str)
                    or not words.strip() or plan["shots"][int(raw_index)]["action"]!=words):
                raise ValueError("The director changed a stated action. Keep the requested action.")
    elif authority is not None or authority_pin is not None:
        raise ValueError("Typed-intent pins only apply to a typed brief.")
    return plan,empty,bound


def _camera(shot):
    if shot["pov"]=="observer":
        if shot["screen_position"] not in ("left","right"):
            raise ValueError("Observer angle requires the established screen side.")
        return "observer-"+shot["screen_position"]
    return shot["pov"].replace("_","-")


def prepare(doc, expected_sha, script, actors, style_selection, **kwargs):
    """Build one empty-set request per necessary camera sector, not per line."""
    plan, empty, bound = _consumer_plan(doc, expected_sha, script, actors, style_selection, **kwargs)
    shots, requests = [], {}
    for shot in plan["shots"]:
        key = _camera(shot)
        if key not in requests:
            spec = dict(schema="oddtake-empty-camera-plate", version=1, purpose="empty-set-candidate",
                        parent_sha256=empty["request_sha256"], plan_sha256=expected_sha, camera=key,
                        set_description=empty["scene_background"], style=empty["style"],
                        width=PLATE[0], height=PLATE[1], provider="dreamshaper-8-local-text-only",
                        positive=f'{empty["positive"]} Camera direction: {CAMERAS[key]}',
                        negative=NEGATIVE, seed=int(_digest([plan["seed"],key])[:8],16) & 0x7fffffff)
            requests[key] = dict(spec, request_sha256=_digest(spec))
        entry=dict(shot, camera=key, plate_request_sha256=requests[key]["request_sha256"])
        if shot["index"]==0 and bound and bound.get("action"):
            entry["bound_opening_action"]=bound["action"]
        shots.append(entry)
    sealed=dict(schema="oddtake-first-frame-plan", version=1, plan_sha256=expected_sha,
                authority_pin=kwargs.get("authority_pin"), bound_scene_sha256=_digest(bound) if bound is not None else None,
                plates=requests, shots=shots,
                cast={row["id"]:row["reference_sha256"] for row in plan["cast"]})
    return dict(sealed,frame_plan_sha256=_digest(sealed))


def _bundled_provider(root, seed, verify):
    # The existing checker bans nlink > 1 for project assets. This one exception
    # accepts only the stock provider's immutable, named shared checkpoint, not a
    # general media hardlink. GPU launch still requires the exact digest first.
    env=local_provider(root,dict(seed=seed,expected_plate_size=list(PLATE)),verify)
    if env["installed_files_present"]:
        return env
    trouble=[row for row in env["files"] if row["status"]!="present"]
    if trouble!=[{"path":WEIGHT,"status":"missing_or_redirected"}]:
        return env
    checkpoint=root/WEIGHT
    try:
        for folder in reversed(checkpoint.parents):
            views._ordinary(folder,directory=True)
        before=checkpoint.lstat()
        if (not stat.S_ISREG(before.st_mode) or before.st_size!=WEIGHT_SIZE or before.st_nlink<2
                or getattr(before,"st_file_attributes",0)&0x400):
            return env
        if verify:
            def fingerprint(s):
                return (s.st_dev,s.st_ino,s.st_size,s.st_mtime_ns,s.st_nlink)
            with checkpoint.open("rb") as stream:
                if fingerprint(os.fstat(stream.fileno()))!=fingerprint(before):
                    raise ValueError("The fixed bundled checkpoint changed during preflight.")
                digest=file_digest(stream,"sha256").hexdigest()
                if fingerprint(os.fstat(stream.fileno()))!=fingerprint(before):
                    raise ValueError("The fixed bundled checkpoint changed during preflight.")
            if digest!=WEIGHT_SHA or fingerprint(checkpoint.lstat())!=fingerprint(before):
                raise ValueError("The shared bundled checkpoint did not match its exact SHA-256.")
            trouble[0]["sha256"]=digest
        trouble[0].update(status="present",bytes=before.st_size,shared_hardlink=True)
        env.update(installed_files_present=True,fixed_checkpoint_verified=verify,download_needed=False)
    except OSError:
        return env
    return env


def local_command(request, expected_request_sha256, provider_root, output, *, verify_checkpoint=False):
    """Assemble args only. Caller owns exclusive GPU/disk preflight and launch."""
    spec = {k:v for k,v in request.items() if k != "request_sha256"}
    _pin(spec, expected_request_sha256)
    if (request["request_sha256"] != expected_request_sha256 or
            request["schema"]!="oddtake-empty-camera-plate" or (request["width"],request["height"])!=PLATE):
        raise ValueError("Invalid empty camera plate request.")
    root, output = Path(provider_root),Path(output)
    if (not root.is_absolute() or not output.is_absolute() or output.suffix!=".png"
            or output.exists() or ".." in (*root.parts,*output.parts)
            or any(str(path).startswith(("\\\\","//")) for path in (root,output))):
        raise ValueError("Use a new local PNG in the private job folder.")
    directory=output.parent
    for folder in reversed((directory,*directory.parents)):
        views._ordinary(folder, directory=True)
    env = _bundled_provider(root,request["seed"],verify_checkpoint)
    if not env["installed_files_present"]:
        raise ValueError("The expected local DreamShaper files are missing. No download will start.")
    if verify_checkpoint and not env["fixed_checkpoint_verified"]:
        raise ValueError("The local still checkpoint did not pass its fixed pin.")
    argv = [env["engine_path"], *env["fixed_provider_args"], "-m",env["checkpoint_path"],
            "-p",request["positive"],"-n",request["negative"],"-o",str(output)]
    return dict(argv=argv, cwd=str(root), provider=env, picture_generated=False, provider_launched=False,
                checkpoint_verification_required=not env["fixed_checkpoint_verified"])


def _read_png(data, size):
    if (not isinstance(data,bytes) or not len(data)<=MAX_PNG or len(data)<33 or
            data[:8]!=b"\x89PNG\r\n\x1a\n" or data[12:16]!=b"IHDR" or
            (int.from_bytes(data[16:20],"big"),int.from_bytes(data[20:24],"big"))!=size):
        raise ValueError("Use a bounded ordinary PNG at the exact requested dimensions.")
    with Image.open(BytesIO(data)) as img:
        img.load()
        if (img.format!="PNG" or img.size!=size or getattr(img,"n_frames",1)!=1 or
                img.getexif().get(274,1)!=1):
            raise ValueError("Use a still, upright PNG.")
        rgba=img.convert("RGBA")
    rgb=rgba.convert("RGB")
    if rgba.getchannel("A").getextrema()!=(255,255) or all(a==b for a,b in rgb.getextrema()):
        raise ValueError("Transparent or flat PNG is not a usable plate.")
    return rgb


def _plate_digest(plate):
    return sha256(plate.tobytes()).hexdigest()


def plate_pin(request, plate_bytes):
    """Record the exact bytes picked as a candidate, not a visual approval."""
    spec = {k:v for k,v in request.items() if k != "request_sha256"}
    _pin(spec, request["request_sha256"])
    pixels = _read_png(plate_bytes,PLATE)
    return dict(request_sha256=request["request_sha256"], png_sha256=sha256(plate_bytes).hexdigest(),
                pixel_sha256=_plate_digest(pixels), size=list(PLATE), visual_match_verified=False)


def check_first_frames(frame_plan, expected_frame_plan_sha256, actors, layouts, plates):
    """Compose single-speaker candidates from independently captured, pinned plates.

    plates maps camera -> (PNG bytes, separately trusted plate pin). No mirrored
    or invented angles. Missing composition/pose remains a specific blocker.
    """
    _pin({k:v for k,v in frame_plan.items() if k!="frame_plan_sha256"},expected_frame_plan_sha256)
    if (frame_plan["schema"]!="oddtake-first-frame-plan" or
            frame_plan["frame_plan_sha256"]!=expected_frame_plan_sha256):
        raise ValueError("Expected the pinned first-frame request.")
    if set(plates)!=set(frame_plan["plates"]):
        raise ValueError("Supply the required, separate camera plate candidates.")
    decoded, pins = {},{}
    for key, (blob,pin) in plates.items():
        check = plate_pin(frame_plan["plates"][key],blob)
        if check!=pin:
            raise ValueError("A camera plate or its request changed.")
        decoded[key],pins[key]=_read_png(blob,PLATE),check
    if len({p["pixel_sha256"] for p in pins.values()})!=len(pins):
        raise ValueError("Different camera requests reused the same picture pixels.")
    sheets={}
    for actor in actors:
        sheet = views.inspect_actor(actor,layouts.get(actor["id"].lower()))
        if sheet.actor_id in sheets:
            raise ValueError("Cast identities must remain distinct.")
        sheets[sheet.actor_id]=sheet
    if {uid:s.sha256 for uid,s in sheets.items()}!=frame_plan["cast"]:
        raise ValueError("The exact selected Cast sheet pins changed.")
    out=[]
    for shot in frame_plan["shots"]:
        try:
            sheet=sheets[shot["speaker_id"]]
        except KeyError:
            raise ValueError("No matching Cast sheet for the planned speaker.") from None
        match=views.select_view(sheet,shot)
        source=match.receipt()
        if not (source["source_orientation_matches_request"] and source["sheet_sha256"]==sheet.sha256):
            raise ValueError(f'Shot {shot["index"]+1}: required Cast angle unavailable. Select or stage a matching view.')
        rgba=match.crop()
        fraction,bottom_pad=PADDING[shot["framing"]]
        h=round(FRAME[1]*fraction)
        if h>rgba.height*3:
            raise ValueError(f'Shot {shot["index"]+1}: source view is too small for this framing.')
        w=round(h*rgba.width/rgba.height)
        x=round(FRAME[0]*POSITIONS[shot["screen_position"]]-w/2)
        y=FRAME[1]-h-bottom_pad
        if w<12 or h<20 or x<0 or y<0 or x+w>FRAME[0]:
            raise ValueError(f'Shot {shot["index"]+1}: source view does not fit the requested composition.')
        sprite=rgba.resize((w,h),Image.Resampling.LANCZOS)
        backdrop=decoded[shot["camera"]].resize(FRAME,Image.Resampling.LANCZOS)
        canvas=backdrop.copy()
        canvas.paste(sprite,(x,y),sprite.getchannel("A"))
        if ImageChops.difference(backdrop,canvas).getbbox() is None:
            raise ValueError("No visible Cast pixels reached the first frame.")
        file=BytesIO();canvas.save(file,format="PNG")
        raw=file.getvalue()
        receipt=dict(schema="oddtake-first-frame-candidate",version=1,
                     status="composited_candidate_needs_visual_review",plan_sha256=frame_plan["plan_sha256"],
                     first_frame_sha256=sha256(raw).hexdigest(),camera_pin=pins[shot["camera"]],
                     speaker=source, slot=deepcopy(shot), size=list(FRAME), visible_bbox=[x,y,x+w,y+h],
                     pose_synthesized=False, action_observed=False, rendered=False)
        out.append((raw,receipt))
    return out


def resolve_conditioning(candidate, first_png, encoded_guide, guide, guide_receipt_sha, approval, approval_sha):
    """Bind the exact reviewed PNG and exact existing audio guide for later LTX.

    No approval is generated by this module. The caller must enforce trusted
    visual acceptance and real-plate provenance outside this bridge.
    """
    _pin(approval,approval_sha)
    _pin(guide,guide_receipt_sha)
    shot=candidate["slot"]
    if (approval != {"candidate_sha256":_digest(candidate),
                     "checks":["empty_set_and_landmarks","cast_and_framing","safe_first_frame"],
                     "source_reviewed":True}
            or candidate.get("schema")!="oddtake-first-frame-candidate"
            or sha256(first_png).hexdigest()!=candidate.get("first_frame_sha256")
            or not isinstance(encoded_guide,bytes) or len(encoded_guide)<32
            or encoded_guide[:6]!=b"\x93NUMPY"
            or guide != dict(index=shot["index"],speaker_id=shot["speaker_id"],
                             text_sha256=sha256(shot["text"].encode("utf-8")).hexdigest(),
                             encoded_guide_sha256=sha256(encoded_guide).hexdigest())):
        raise ValueError("First frame, source review or selected audio guide did not match its pin.")
    _read_png(first_png,FRAME)
    return dict(schema="oddtake-directed-conditioning",version=1,plan_sha256=candidate["plan_sha256"],
                slot=deepcopy(shot),first_frame_sha256=candidate["first_frame_sha256"],
                encoded_guide_sha256=guide["encoded_guide_sha256"],guide_receipt_sha256=guide_receipt_sha,
                approval_sha256=approval_sha,size=list(FRAME),
                render_started=False,lip_sync_verified=False)

