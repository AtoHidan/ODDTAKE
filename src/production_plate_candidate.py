"""Plan or stage an unreviewed same-scene plate; never launch a provider."""
import argparse
import hashlib
from io import BytesIO
import json
import os
from pathlib import Path
import shutil
import stat
import sys
import tempfile
from types import SimpleNamespace
import uuid

from PIL import Image
from character_reference import MAX_PLATE, _base_root, _text, canonical_json
from prepared_generation import FLOOR, Invalid, make_plan, pinned_bytes, qualify
import production_readiness as review
from production_picture_inputs import PACKAGE
from style_atlas import binding, still_direction

REQUEST = "oddtake-prepared-plate-request"
CANDIDATE = "oddtake-prepared-plate-candidate"
STATE = "oddtake-prepared-plate-status"
ENGINE = "deps/vulkan/sd-cli.exe"
WEIGHT = "assets/dream.safetensors"
WEIGHT_SIZE = 2132625894
WEIGHT_SHA = "879db523c30d3b9017143d56705015e15a2cb5628762c11d086fed9538abd7fd"
FILES = (ENGINE, "deps/vulkan/stable-diffusion.dll", "deps/vulkan/ggml.dll", "deps/vulkan/ggml-base.dll",
         "deps/vulkan/ggml-vulkan.dll", WEIGHT)
# This Vulkan img_gen build floors each axis to a multiple of 64.
# Choose the exact authored aspect at a supported size, not post-generation resize.
RASTERS = {(512, 288): (1024, 576), (864, 480): (1152, 640), (1024, 576): (1024, 576),
           (1280, 704): (1280, 704)}
FLAGS = dict(provider_launched=False, picture_generated=False, reference_approved=False, candidate_approved=False,
             ready_to_generate=False, ready_to_assemble=False, final_published=False)
NEGATIVE = ("collage, character sheet, duplicate person, extra people, two cameras, distorted face, "
            "cropped head, typography, captions, logos, noisy text, transparent background")


def wire(data):
    return canonical_json(data) + b"\n"


def ident(data):
    return hashlib.sha256(wire(data)).hexdigest()


def read_work(root, options):
    project = _base_root(options.project)
    if not PACKAGE.fullmatch(options.package):
        raise Invalid("Choose the exact prepared scene package")
    settings = pinned_bytes(options.settings, review._sha(options.settings_sha256), review.MAX_DOC)
    with tempfile.TemporaryDirectory(prefix="oddtake-plate-settings-") as directory:
        copy = Path(directory) / "settings.json"
        copy.write_bytes(settings)
        native = qualify(root, SimpleNamespace(project=project, package=options.package, settings=copy,
                                               receipt_sha256=options.receipt_sha256))
    if native.get("package_id") != options.package:
        raise Invalid("Choose the exact native prepared scene package")
    relative = f"prepared-scenes/{options.package}/scene-plan.json"
    plan = review._doc(review._path(project, relative), native["scene_plan_sha256"], 1024 * 1024)
    if plan.get("project_id") != native["project_id"]:
        raise Invalid("The prepared screenplay and actor IDs do not belong to this exact package")
    return project, native, plan


def plan_request(root, options):
    project, native, plan = read_work(root, options)
    settings, _ = make_plan(native)
    look = settings["style"]
    # Preserve the exact prepared snapshot. This provider can try one
    # dominant look, not guess how a plate should change in other shots.
    selected = {"scene": look["scene"]}
    custom = [row for row in look.get("custom", []) if row["id"] == look["scene"]]
    if custom:
        selected["custom"] = custom
    art = still_direction(binding(selected), immutable_subject=False)
    raster = (settings["output"]["width"], settings["output"]["height"])
    if raster not in RASTERS:
        raise Invalid("Choose a supported working raster for a same-aspect scene plate: 512×288, 864×480, 1024×576 or 1280×704")
    if type(options.seed) is not int or not 0 <= options.seed <= 2147483647:
        raise Invalid("Use one explicit nonnegative 32-bit scene seed")
    speaking = list(dict.fromkeys(row["speaker_id"] for row in native["timeline"]["cues"]))
    cast = {}
    definitions = {row["id"]: row for row in plan["cast"]}
    for key in speaking:
        row = definitions[key]
        cast[key] = {"id": key, "name": _text(row["display_name"], "prepared cast display name", 120)}
    if not 1 <= len(cast) <= 2:
        raise Invalid("The current single-plate still route is limited to one or two faces. Use individually reviewed shots for a larger cast.")
    notes = dict(options.appearance)
    if len(notes) != len(options.appearance) or not notes.keys() <= cast.keys():
        raise Invalid("Provide at most one appearance direction for each exact speaking cast ID")
    for (key, row), side in zip(cast.items(), ("left", "right") if len(cast) == 2 else ("center",)):
        row["screen_side"] = side
        row["appearance"] = _text(notes[key], "authored appearance", 240) if key in notes else None

    location = _text(plan["scene"]["setting"], "prepared scene setting", 2400)
    direction = (art + f" One camera in {location} Exactly {len(cast)} distinct character silhouette(s). "
                 "Chest-up composition, consistent eye level and light, enough room around the shoulders. "
                 "Leave a clean gap between faces and show the background set.")
    for row in cast.values():
        direction += f" On screen {row['screen_side']}: {row['name']}."
        if row["appearance"]:
            direction += " Appearance: " + row["appearance"]
    authored = {slot["id"]: slot for slot in native["timeline"]["slots"]}
    shots = []
    for shot in settings["shots"]:
        slot = authored[shot["id"]]
        item = {**{k:shot[k] for k in ("id", "kind", "editorial_frames", "speaker_id", "style", "camera")},
                "source_approved": False}
        if shot["kind"] == "insert":
            item.update(next_code="review_moving_proof_separately",
                        required_legible_lines=slot["required_legible_lines"],
                        next_action="A generated still is not moving evidence. Review the exact readable footage and frame range.")
        elif shot["kind"] not in ("intro", "dialogue"):
            item.update(next_code="review_motion_source_separately",
                        next_action="This still provider does not supply a motion take for this shot.")
        elif shot["style"] != look["scene"]:
            item.update(next_code="different_shot_look_needs_own_plate",
                        next_action="Review an independent scene plate in this shot's exact selected style.")
        elif shot["kind"] == "intro":
            item.update(next_code="whole_frame_reference_review",
                        next_action="Review the same-scene whole frame, cast identity, framing and landmark anchors.")
        else:
            item.update(next_code="speaker_reference_review",
                        next_action="Review a speaker-only no-upscale crop; a shared plate is only one possible camera axis.")
        shots.append(item)
    return project, dict(schema=REQUEST, version=1, **FLAGS, **{k:native[k] for k in review.PINS},
                         scene_plan_sha256=native["scene_plan_sha256"], settings_sha256=options.settings_sha256,
                         working_size=list(raster), expected_plate_size=list(RASTERS[raster]), style=look,
                         title=plan["title"], location=location, cast=list(cast.values()), shots=shots,
                         provider_id="dreamshaper-8-local-text-only", seed=options.seed,
                         positive=direction, negative=NEGATIVE,
                         identity_conditioning_supported=False, generated_camera_match_verified=False)


def inventory(provider_root, verify):
    cells = []
    for path in FILES:
        try:
            file = review._path(provider_root, path)
            attrs = file.stat()
            found = attrs.st_size
            valid = 0 < found <= 3 * 1024**3 if path == WEIGHT else 0 < found <= 100 * 1024**2
            if path == WEIGHT:
                valid = valid and found == WEIGHT_SIZE
            cell = dict(path=path, bytes=found, status="present" if valid else "wrong_size")
            if valid and (verify or path == ENGINE):
                with file.open("rb") as stream:
                    digest = hashlib.file_digest(stream, "sha256").hexdigest()
                after = file.stat()
                if (attrs.st_size, attrs.st_mtime_ns, attrs.st_ino) != (after.st_size, after.st_mtime_ns, after.st_ino):
                    raise Invalid("The local provider file changed during preflight")
                cell["sha256"] = digest
                if path == WEIGHT and digest != WEIGHT_SHA:
                    cell["status"] = "wrong_checkpoint"
            cells.append(cell)
        except (OSError, Invalid):
            cells.append(dict(path=path, status="missing_or_redirected"))
    return cells


def local_provider(provider_root, request, verify):
    files = inventory(provider_root, verify)
    present = all(x["status"] == "present" for x in files)
    return dict(installed_files_present=present, fixed_checkpoint_verified=present and verify,
                local_device_checked=False, download_needed=False if present else None,
                requires_user_gpu_start=True, files=files, expected_checkpoint_sha256=WEIGHT_SHA,
                engine_path=str(provider_root / ENGINE), checkpoint_path=str(provider_root / WEIGHT),
                # img_gen loads only an explicit local checkpoint; --autodl is DGL-only.
                fixed_provider_args=["-M", "img_gen", "--backend", "vulkan0",
                                     "-b", "1", "--steps", "24", "--sampling-method", "euler_a", "--cfg-scale", "6",
                                     "-s", str(request["seed"]), "-W", str(request["expected_plate_size"][0]),
                                     "-H", str(request["expected_plate_size"][1])])


def read_plate(project, options, request):
    p = review._path(project, options.plate[0])
    data = pinned_bytes(p, review._sha(options.plate[1]), MAX_PLATE)
    if (len(data) < 33 or data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR"
            or [int.from_bytes(data[i:i+4], "big") for i in (16,20)] != request["expected_plate_size"]):
        raise Invalid("Choose one supplied upright PNG at the exact requested scene-plate raster")
    with Image.open(BytesIO(data)) as image:
        if (image.format != "PNG" or list(image.size) != request["expected_plate_size"]
                or getattr(image, "n_frames", 1) != 1 or image.getexif().get(274,1) != 1):
            raise Invalid("Choose one supplied upright PNG at the exact requested scene-plate raster")
        rgba = image.convert("RGBA")
        if rgba.getchannel("A").getextrema() != (255, 255) or all(x == y for x,y in rgba.convert("RGB").getextrema()):
            raise Invalid("The supplied plate is transparent or uniform. It is not a real view to review.")
    return data


def publish(project, options, request):
    if review._sha(options.request_sha256) != ident(request):
        raise Invalid("The prepared plate request changed. Recheck the latest scene before attaching a candidate.")
    data = read_plate(project, options, request)
    if shutil.disk_usage(project).free < FLOOR + 2 * len(data):
        raise Invalid("Keep at least 50 GiB free before saving a candidate copy")
    base = project / "prepared-plate-candidates"
    base.mkdir(exist_ok=True)
    attrs = base.lstat()
    if not stat.S_ISDIR(attrs.st_mode) or getattr(attrs, "st_file_attributes", 0) & 0x400 or base.resolve() != base:
        raise Invalid("The project plate candidate archive must not redirect")
    key = uuid.uuid4().hex
    target = base / key
    relative = target.relative_to(project).as_posix()
    digest = hashlib.sha256(data).hexdigest()
    result = dict(schema=CANDIDATE, version=1, **FLAGS, **{k: request[k] for k in review.PINS},
                  status="plate_staged_needs_review", input_origin="supplied_png_provenance_unverified",
                  receipt_path=relative+"/candidate.json", plate_path=relative+"/plate.png",
                  plate_sha256=digest, request_sha256=ident(request), request=request, size=request["expected_plate_size"],
                  next_action="Review the exact supplied plate, identities, camera and crop/anchor geometry. "
                              "A staged plate is not reviewed input; missing motion and proof remain blocked.")
    with tempfile.TemporaryDirectory(prefix=".staging-", dir=base) as scratch:
        payload = Path(scratch) / "verified-copy"
        payload.mkdir()
        (payload / "plate.png").write_bytes(data)
        receipt = wire(result)
        (payload / "candidate.json").write_bytes(receipt)
        if os.path.lexists(target) or not payload.resolve().is_relative_to(base):
            raise Invalid("A new project-local plate candidate folder is required")
        payload.rename(target)
    return result | dict(candidate_sha256=hashlib.sha256(receipt).hexdigest())


def cli(root, argv):
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--check", action="store_true")
    mode.add_argument("--stage-candidate", action="store_true")
    parser.add_argument("project", type=Path)
    parser.add_argument("package")
    for flag in ("receipt-sha256", "settings-sha256", "request-sha256"):
        parser.add_argument("--"+flag, required=flag!="request-sha256")
    parser.add_argument("--settings", type=Path, required=True)
    parser.add_argument("--provider-root", type=Path)
    parser.add_argument("--verify-checkpoint", action="store_true", help="hash the local engine, libraries and 2.13 GB checkpoint, no inference")
    parser.add_argument("--seed", type=int, default=42)
    parser.add_argument("--appearance", nargs=2, action="append", default=[], metavar=("CAST_ID","DIRECTION"))
    parser.add_argument("--plate", nargs=2, metavar=("PROJECT_RELATIVE_PNG","SHA256"))
    options = parser.parse_args(argv)
    options.project = Path(os.path.abspath(options.project))
    try:
        review._sha(options.receipt_sha256)
        project, request = plan_request(root, options)
        if options.stage_candidate:
            if not (options.plate and options.request_sha256):
                raise Invalid("Attach the exact plate PNG, its digest and the previously checked scene request digest")
            result = publish(project, options, request)
        else:
            if options.plate or options.request_sha256:
                raise Invalid("Use Stage candidate rather than Check to attach a supplied plate")
            provider_root = _base_root(options.provider_root or root)
            local = local_provider(provider_root, request, options.verify_checkpoint)
            result = dict(**request, request_sha256=ident(request), provider=local,
                          status="candidate_request_only" if local["installed_files_present"] else "local_still_provider_unavailable",
                          next_action="Generate one same-scene plate in a separately authorized local provider run, "
                                      "then review real identities and framing. No proof footage is produced."
                                      if local["installed_files_present"] else
                                      "Select the existing matching local still provider; no download or fallback starts.")
        code = 0 if result["status"] != "local_still_provider_unavailable" else 3
    except review.REVIEW_ERRORS as error:
        result, code = dict(schema=STATE, version=1, **FLAGS, status="blocked",
                            next_action=review._detail(error, options.project, root)), 3
    print(json.dumps(result, ensure_ascii=True))
    return code


if __name__ == "__main__":
    sys.exit(cli(Path(__file__).resolve().parents[1], sys.argv[1:]))
