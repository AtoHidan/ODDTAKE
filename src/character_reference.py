"""Bind true same-scene reference pixels and cast identity before any model job."""
from dataclasses import dataclass
import hashlib
from io import BytesIO
import json
from pathlib import Path, PurePosixPath
import re
import stat
from types import MappingProxyType

from PIL import Image

SCHEMA = 'oddtake-character-reference-plan'
RECEIPT = 'oddtake-character-conditioning'
MAX_PLAN = 262144
MAX_PLATE = 32 * 1024 * 1024
MAX_PIXELS = 20_000_000
KEY = re.compile(r'[a-z0-9][a-z0-9_-]{0,63}\Z')
HASH = re.compile(r'[0-9a-f]{64}\Z')
CUSTOM = re.compile(r'custom-[a-f0-9]{8}(?:-[a-f0-9]{4}){3}-[a-f0-9]{12}\Z')
if __package__:
    from .style_atlas import preset_ids
else:
    from style_atlas import preset_ids

BUILTIN_STYLES = frozenset(("reference-match", *preset_ids()))
REFERENCE_METHOD = 'same-plate-aspect-preserving'
FACE_MIN_PX = 44
IDENTITY_MARGIN_PX = 6


def sha(data):
    return hashlib.sha256(data).hexdigest()


def canonical_json(data):
    return json.dumps(data, ensure_ascii=False, allow_nan=False, sort_keys=True,
                      separators=(',', ':')).encode('utf-8')


def _pairs(items):
    result = {}
    for key, value in items:
        if key in result:
            raise ValueError(f'Duplicate reference plan key: {key}')
        result[key] = value
    return result


def _keys(data, required, optional=()):
    if not isinstance(data, dict) or not set(required) <= data.keys() <= set(required) | set(optional):
        raise ValueError('Invalid reference object fields: expected ' + ', '.join(required))


def _identifier(value, label):
    if not isinstance(value, str) or not KEY.fullmatch(value):
        raise ValueError(f'Invalid {label}; use a stable lowercase ID')
    return value


def _text(value, label, limit):
    if (not isinstance(value, str) or not value.strip() or len(value.encode('utf-8')) > limit or
            any(ord(c) < 32 or ord(c) == 127 for c in value)):
        raise ValueError(f'Invalid {label}; use bounded plain single-line text')
    return value.strip()


def _ordinary(path, directory=False):
    mode = path.lstat()
    if (stat.S_ISLNK(mode.st_mode) or
            getattr(mode, 'st_file_attributes', 0) & getattr(stat, 'FILE_ATTRIBUTE_REPARSE_POINT', 0x400) or
            not (stat.S_ISDIR(mode.st_mode) if directory else stat.S_ISREG(mode.st_mode))):
        raise ValueError(f'Reference must use ordinary project-local files and directories: {path.name}')


def _path_in(root, relative):
    if not isinstance(relative, str) or len(relative) > 400 or any(ord(c) < 32 for c in relative):
        raise ValueError('Use a relative project-local plate path')
    path = PurePosixPath(relative)
    # No ADS, alternate separators, path rewriting or access outside the selected project.
    if (path.is_absolute() or path.as_posix() != relative or not path.parts or
            any(part == '..' or part.endswith((' ', '.')) or set(part) & set(':\\<>|?*"')
                for part in path.parts)):
        raise ValueError('Use a relative project-local plate path without redirects')
    result = root
    for i, leaf in enumerate(path.parts):
        result = result / leaf
        _ordinary(result, i < len(path.parts) - 1)
    return result


def _read_bounded(path, cap):
    with path.open('rb') as file:
        data = file.read(cap + 1)
    if not 0 < len(data) <= cap:
        raise ValueError(f'Empty or oversized reference input: {path.name}')
    return data


def _base_root(path):
    resolved = path.absolute()
    if str(resolved).startswith(("\\\\", "//")):
        raise ValueError('Use a local project, not a network share')
    # Check before resolving; a redirected compartment is not a trusted project.
    if '..' in resolved.parts:
        raise ValueError('Use an unambiguous canonical project folder')
    for folder in (*reversed(resolved.parents), resolved):
        _ordinary(folder, directory=True)
    return resolved.resolve(strict=True)


def _box(value, size, label):
    if (not isinstance(value, list) or len(value) != 4 or
            any(type(n) is not int for n in value) or
            not 0 <= value[0] < value[2] <= size[0] or
            not 0 <= value[1] < value[3] <= size[1]):
        raise ValueError(f'{label} must be a half-open rectangle within the original plate')
    return tuple(value)


def _contains(outer, inner):
    return outer[0] <= inner[0] < inner[2] <= outer[2] and outer[1] <= inner[1] < inner[3] <= outer[3]


def _intersects(a, b):
    return a[0] < b[2] and a[2] > b[0] and a[1] < b[3] and a[3] > b[1]


def _style_key(key):
    return isinstance(key, str) and (key in BUILTIN_STYLES or CUSTOM.fullmatch(key) is not None)


def _style_snapshot(snapshot):
    _keys(snapshot, ('scene',), ('shots', 'custom'))
    scene = snapshot['scene']
    shots = snapshot.get('shots', {})
    custom = snapshot.get('custom', [])
    if not _style_key(scene) or not isinstance(shots, dict) or len(shots) > 64:
        raise ValueError('Use a valid saved visual style snapshot')
    for shot, value in shots.items():
        _identifier(shot, 'style shot')
        if not _style_key(value):
            raise ValueError('Use an explicit known or saved custom visual style')
    if not isinstance(custom, list) or len(custom) > 12:
        raise ValueError('Invalid custom style snapshot list')
    seen = set()
    for row in custom:
        _keys(row, ('id', 'name', 'direction'))
        val = row['id']
        if not isinstance(val, str) or CUSTOM.fullmatch(val) is None or val in seen:
            raise ValueError('Missing or duplicated custom visual style ID')
        seen.add(val)
        _text(row['name'], 'custom style name', 96)
        _text(row['direction'], 'custom style direction', 1000)
    if seen != {key for key in (scene, *shots.values()) if key.startswith('custom-')}:
        raise ValueError('Retain only the exact selected custom style snapshots')
    # Preserve values but canonicalize unordered selected definitions.
    result = {'scene': scene}
    if shots:
        result['shots'] = shots
    if custom:
        result['custom'] = sorted(custom, key=lambda row: row['id'])
    return result


@dataclass(frozen=True, slots=True)
class CastAnchor:
    name: str
    appearance: str
    wardrobe: str
    face_box: tuple
    identity_box: tuple


@dataclass(frozen=True, slots=True)
class ShotAnchor:
    crop: tuple
    visible_cast: tuple
    speaker: str | None


@dataclass(frozen=True, slots=True)
class ReferencePlan:
    path: Path
    root: Path
    plate_path: Path
    plan_sha256: str
    plate_sha256: str
    plate_rgb: bytes
    size: tuple
    style_id: str
    style_sha256: str
    cast: MappingProxyType
    shots: MappingProxyType


@dataclass(frozen=True, slots=True)
class BoundReference:
    conditioning_png: bytes
    prompt: str
    receipt: dict


def read_plan(path, *, project_root=None, expected_style=None, expected_shots=None, expected_plan_sha256=None):
    """Read an explicit plan from a named project and pin its real plate bytes.

    expected_style is the verified prepared scene's embedded style dictionary.
    expected_shots maps known shot IDs to speaker IDs or None for a silent cut;
    every included crop must be in that trusted map. expected_plan_sha256
    ensures a previously reviewed plan was not edited between preflight and
    submission. This is not a source-take approval.
    """
    path = Path(path).absolute()
    root = _base_root(Path(project_root) if project_root is not None else path.parent)
    if not path.is_relative_to(root):
        raise ValueError('Reference plan must be inside the selected project')
    path = _path_in(root, path.relative_to(root).as_posix())
    raw_plan = _read_bounded(path, MAX_PLAN)
    plan_hash = sha(raw_plan)
    if expected_plan_sha256 is not None and expected_plan_sha256 != plan_hash:
        raise ValueError('The selected character reference plan changed after review')
    plan = json.loads(raw_plan.decode('utf-8-sig'), object_pairs_hook=_pairs)
    _keys(plan, ('schema', 'version', 'plate', 'style', 'cast', 'shots'))
    if plan['schema'] != SCHEMA or type(plan['version']) is not int or plan['version'] != 1:
        raise ValueError(f'Select a {SCHEMA} v1 document')
    style = _style_snapshot(plan['style'])
    if expected_style is not None and canonical_json(style) != canonical_json(_style_snapshot(expected_style)):
        raise ValueError('The reference plan style does not match the prepared scene snapshot')
    style_hash = sha(canonical_json(style))

    plate = plan['plate']
    _keys(plate, ('path', 'sha256', 'style_id'))
    style_id = plate['style_id']
    if not _style_key(style_id):
        raise ValueError('The approved plate needs its explicit visual style ID')
    if not isinstance(plate['sha256'], str) or not HASH.fullmatch(plate['sha256']):
        raise ValueError('A locked scene plate needs its exact SHA-256')
    plate_path = _path_in(root, plate['path'])
    source = _read_bounded(plate_path, MAX_PLATE)
    if sha(source) != plate['sha256']:
        raise ValueError('Approved scene plate bytes changed; no alternate source will be used')
    with Image.open(BytesIO(source)) as image:
        if (image.format not in ('PNG', 'JPEG') or getattr(image, 'n_frames', 1) != 1 or
                image.width * image.height > MAX_PIXELS or image.getexif().get(274, 1) != 1):
            raise ValueError('Use a single ordinary upright PNG/JPEG approved scene plate')
        if 'A' in image.getbands() or 'transparency' in image.info:
            if image.convert('RGBA').getchannel('A').getextrema() != (255, 255):
                raise ValueError('Transparent plate could reframe or redraw the cast; use an opaque in-scene view')
        rgb = image.convert('RGB')
        size, pixels = rgb.size, rgb.tobytes()

    if not isinstance(plan['cast'], dict) or not 1 <= len(plan['cast']) <= 12:
        raise ValueError('Use one to twelve fixed cast anchors')
    cast = {}
    for actor, row in plan['cast'].items():
        _identifier(actor, 'cast ID')
        _keys(row, ('name', 'appearance', 'wardrobe', 'face_box', 'identity_box'))
        face = _box(row['face_box'], size, 'Face box')
        identity = _box(row['identity_box'], size, 'Identity/wardrobe box')
        if not _contains(identity, face):
            raise ValueError('Identity/wardrobe box must contain the same actor face')
        if any(_intersects(face, other.face_box) for other in cast.values()):
            raise ValueError('Different cast anchors may not overlap the same face')
        cast[actor] = CastAnchor(_text(row['name'], 'cast name', 80),
                                 _text(row['appearance'], 'cast appearance', 240),
                                 _text(row['wardrobe'], 'cast wardrobe', 240), face, identity)

    if not isinstance(plan['shots'], dict) or not 1 <= len(plan['shots']) <= 64:
        raise ValueError('Use one to 64 explicitly bound shot crops')
    shots = {}
    for name, row in plan['shots'].items():
        _identifier(name, 'shot ID')
        _keys(row, ('crop', 'visible_cast'), ('speaker',))
        crop = _box(row['crop'], size, 'Shot crop')
        visible = row['visible_cast']
        if (not isinstance(visible, list) or any(not isinstance(x, str) or x not in cast for x in visible) or
                len(visible) != len(set(visible))):
            raise ValueError('Visible cast must refer to distinct approved anchors')
        speaker = row.get('speaker')
        if speaker is not None and (not isinstance(speaker, str) or speaker not in visible):
            raise ValueError(f'Shot {name} would miss the intended speaker')
        if style.get('shots', {}).get(name, style['scene']) != style_id:
            raise ValueError(f'Shot {name} requires a separately approved plate in its own look')
        for actor, anchor in cast.items():
            if actor in visible and not _contains(crop, anchor.identity_box):
                raise ValueError(f'Shot {name} cuts off the protected hair/face/wardrobe of {actor}')
            if actor not in visible and _intersects(crop, anchor.face_box):
                raise ValueError(f'Shot {name} accidentally includes another cast face: {actor}')
        ordered = tuple(sorted(visible, key=lambda actor: sum(cast[actor].face_box[::2])))
        shots[name] = ShotAnchor(crop, ordered, speaker)
    if expected_shots is not None:
        if any(name not in expected_shots or expected_shots[name] != shot.speaker for name, shot in shots.items()):
            raise ValueError('Reference plan shot IDs or speakers do not match the prepared scene')
    return ReferencePlan(path, root, plate_path, plan_hash, plate['sha256'], pixels, size, style_id, style_hash,
                         MappingProxyType(cast), MappingProxyType(shots))


def bind(plan, shot_id, width, height, action, *, base_divisor=1):
    """Compute real model PNG/prompt bytes, keeping silhouette scale isotropic."""
    if shot_id not in plan.shots:
        raise ValueError(f'Reference plan has no approved crop for shot {shot_id!r}')
    if (type(width) is not int or type(height) is not int or type(base_divisor) is not int or base_divisor not in (1, 2) or
            not 128 <= min(width, height) <= max(width, height) <= 2160 or
            width % (2 * base_divisor) or height % (2 * base_divisor)):
        raise ValueError('Requested conditioning raster must be even and use a known model input size')
    if (not isinstance(action, str) or not action.strip() or
            any(ord(c) < 32 and c not in '\r\n\t' for c in action)):
        raise ValueError('Provide the existing authored shot direction')
    anchor = plan.shots[shot_id]
    x0, y0, x1, y1 = anchor.crop
    cw, ch = x1 - x0, y1 - y0
    if width * ch != height * cw:
        raise ValueError('Approved crop aspect ratio does not match the requested model raster. No stretching or padding.')
    if cw < width or ch < height:
        raise ValueError('Approved crop is smaller than the requested reference. Do not upscale input to fake face detail.')
    base_width = width // base_divisor
    base_height = height // base_divisor

    def scaled(box):
        return [round((box[0] - x0) * base_width / cw, 3), round((box[1] - y0) * base_height / ch, 3),
                round((box[2] - x0) * base_width / cw, 3), round((box[3] - y0) * base_height / ch, 3)]

    positions = {}
    for actor in anchor.visible_cast:
        cast = plan.cast[actor]
        face, body = scaled(cast.face_box), scaled(cast.identity_box)
        if min(face[2] - face[0], face[3] - face[1]) < FACE_MIN_PX:
            raise ValueError(f'{actor} face is too small in model input, even if the final output size is larger')
        if min(body[0], body[1], base_width - body[2], base_height - body[3]) < IDENTITY_MARGIN_PX:
            raise ValueError(f'{actor} protected identity is too close to the model frame edge')
        positions[actor] = {'face': face, 'identity': body}
    if anchor.speaker is not None:
        a, b, c, d = positions[anchor.speaker]['face']
        # Leave room for ordinary speaking motion around the face. The wider
        # identity box's static edge clearance alone is not enough on tight
        # crops. Scale with the projected face, not the actor or delivery size.
        face_motion_margin = max(IDENTITY_MARGIN_PX, min(c - a, d - b) / 8)
        if min(a, b, base_width - c, base_height - d) < face_motion_margin:
            raise ValueError('The speaking face needs more headroom around the reference crop')
        center_x, center_y = (a + c) / (2 * base_width), (b + d) / (2 * base_height)
        if not (.18 <= center_x <= .82 and .12 <= center_y <= .77):
            raise ValueError('The selected speaking face is not framed in the usable camera area')

    source = Image.frombytes('RGB', plan.size, plan.plate_rgb)
    crop = source.crop(anchor.crop)
    # One explicit uniform resize; never mirror, pad, repaint or use donor pixels.
    conditioned = crop if crop.size == (width, height) else crop.resize((width, height), Image.Resampling.LANCZOS)
    buffer = BytesIO()
    conditioned.save(buffer, format='PNG')
    png = buffer.getvalue()

    opening = 'Use the exact supplied in-scene opening frame. Keep the same set, costumes, facial geometry, and continuous camera.'
    people = []
    for actor in anchor.visible_cast:
        cast = plan.cast[actor]
        people.append(f'{cast.name}: {cast.appearance} Wardrobe stays {cast.wardrobe}')
    actor_direction = (' Visible cast from camera left to right: ' + ' '.join(people)) if people else ' No faces or additional cast enter this insert.'
    mouth = (' Only ' + plan.cast[anchor.speaker].name +
             ' speaks; preserve the other visible faces and their eye direction.') if anchor.speaker else ' This shot has no dialogue.'
    prompt = opening + actor_direction + mouth + '\nAction: ' + action.strip()
    if anchor.speaker is not None:
        # Keep a speech-specific face policy separate from the authored body
        # action. Apply it last so it also governs conflicting stage directions.
        prompt += ('\nDuring audible speech: keep the speaker near the reference starting head angle. '
                   'Avoid large turns toward or away from camera. Preserve the eye shapes, '
                   'mouth outline and face proportions throughout articulation. Keep hands or props '
                   'out of the speaking face. Allow shoulders, torso and hands to move naturally '
                   'where they do not obscure the face; keep natural blinks and small head motion.')
    if len(prompt.encode('utf-8')) > 4000:
        raise ValueError('Authored action plus identity constraints exceed the 4,000-byte model prompt budget')
    receipt = {'schema': RECEIPT, 'version': 1, 'shot_id': shot_id,
               'method': REFERENCE_METHOD, 'plate_path': plan.plate_path.relative_to(plan.root).as_posix(),
               'plan_sha256': plan.plan_sha256, 'plate_sha256': plan.plate_sha256, 'plate_dimensions': list(plan.size),
               'crop': list(anchor.crop), 'dimensions': [width, height], 'base_dimensions': [base_width, base_height],
               'speaker': anchor.speaker, 'visible_cast': list(anchor.visible_cast), 'identity_boxes_model': positions,
               'style_id': plan.style_id, 'style_snapshot_sha256': plan.style_sha256,
               'crop_rgb_sha256': sha(crop.tobytes()), 'conditioning_png_sha256': sha(png),
               'conditioning_rgb_sha256': sha(conditioned.tobytes()), 'prompt_sha256': sha(prompt.encode('utf-8')),
               'source_approval': 'conditioning-only-not-a-render-or-take-approval'}
    return BoundReference(png, prompt, receipt)


def write_bound(bound, directory):
    """Populate only a new, caller-owned staging directory. Never replace a file."""
    path = _base_root(Path(directory))
    wrote = []
    try:
        for name, content in (
            ('reference.png', bound.conditioning_png), ('conditioning-prompt.txt', bound.prompt.encode('utf-8')),
            ('character-conditioning.json', canonical_json(bound.receipt) + b'\n'),
        ):
            leaf = path / name
            with leaf.open('xb') as file:
                wrote.append(leaf)
                file.write(content)
        return path / 'reference.png'
    except BaseException:
        for leaf in wrote:
            leaf.unlink(missing_ok=True)
        raise
