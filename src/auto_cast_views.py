"""Read the *selected* Cast sheet; expose isolated identity pixels, not a scene.

Caller supplies the trusted, project-bound output of auto_cast.resolve_cast,
or a frozen job snapshot checked against that actor's original ID and SHA-256.
Never resolve user-provided asset paths, take directions, or style artwork here.
The standard sheet convention is bust, front, three-quarter right, rear.
Geometry can reject unsupported layouts; it cannot certify semantic identity.
"""
from dataclasses import dataclass, field
import hashlib
from io import BytesIO
from pathlib import Path
import re
from types import MappingProxyType

import cv2
import numpy as np
from PIL import Image, ImageOps

from project_dialogue_cast import _ordinary, _uuid

_MAX_BYTES = 32 * 1024**2
_MAX_PIXELS = 6_000_000  # bound mask, component and decoded-image working memory
_PANELS = ("bust", "body_1", "body_2", "body_3")
_ANGLES = ("front", "three_quarter_left", "three_quarter_right")


class UnsupportedSheet(ValueError):
    """Needs explicit panel mapping or another verified reference path."""


@dataclass(frozen=True)
class View:
    box: tuple                  # half-open coordinates, EXIF-oriented source
    alpha: bytes = field(repr=False)


@dataclass(frozen=True)
class Sheet:
    actor_id: str
    sha256: str
    size: tuple
    views: MappingProxyType
    matte: str
    rgb: bytes = field(repr=False)
    face_view: str | None = None  # None means layout semantics were not confirmed.

    def cutout(self, view):
        """Isolated source view. Bounding boxes may overlap; mattes must not."""
        item = self.views[view]
        picture = Image.frombytes("RGB", self.size, self.rgb).crop(item.box)
        picture.putalpha(Image.frombytes("L", picture.size, item.alpha))
        # Do not let invisible pixels from adjacent panels enter a resampler.
        picture.paste((0, 0, 0, 0), mask=picture.getchannel("A").point(lambda a: 0 if a else 255))
        return picture


def _read(actor):
    uid = _uuid(actor["id"])
    digest = actor["reference_sha256"]
    if not isinstance(digest, str) or not re.fullmatch(r"[a-f0-9]{64}", digest):
        raise ValueError("Missing selected Cast sheet digest.")
    path = Path(actor["reference"])
    live = (path.name in ("sheet.png", "sheet.jpg") and path.parent.name.lower() == uid
            and path.parent.parent.name.lower() == "cast-library")
    frozen = re.fullmatch(r"actor-[01]\.(png|jpg)", path.name)
    if (not path.is_absolute() or ".." in path.parts or str(path).startswith(("\\\\", "//"))
            or not (live or frozen)):
        raise ValueError("Use the selected Cast sheet or its verified local snapshot.")
    for folder in reversed(path.parents):
        _ordinary(folder, directory=True)
    before = _ordinary(path)
    if not 0 < before.st_size <= _MAX_BYTES:
        raise ValueError("Cast sheet is empty or oversized.")
    with path.open("rb") as stream:
        raw = stream.read(_MAX_BYTES + 1)
    after = _ordinary(path)
    if ((before.st_dev, before.st_ino, before.st_mtime_ns, before.st_size) !=
            (after.st_dev, after.st_ino, after.st_mtime_ns, after.st_size)
            or len(raw) != before.st_size or hashlib.sha256(raw).hexdigest() != digest):
        raise ValueError("Cast sheet changed after selection.")
    return uid, digest, path.suffix, raw


def _mask(rgb, alpha):
    # The outer rows of a standard sheet should be background. Only support
    # transparent or nearly uniform surrounds, never a generic scene image.
    if max(int(alpha[:2].max()), int(alpha[-2:].max())) < 8:
        return (alpha >= 16).astype(np.uint8), "source_alpha"
    if int(alpha.min()) != 255:
        raise UnsupportedSheet("Sheet transparency does not outline the views.")
    edge = np.concatenate((rgb[:2], rgb[-2:])).reshape(-1, 3)
    key = np.median(edge, axis=0).astype(np.int16)
    if np.percentile(np.abs(edge.astype(np.int16) - key), 98) > 9:
        raise UnsupportedSheet("Use separate views on a plain or transparent background.")
    # inRange keeps all arithmetic saturating/bounded without a full int16 raster.
    low = tuple(map(int, np.maximum(key - 15, 0)))
    high = tuple(map(int, np.minimum(key + 15, 255)))
    return (cv2.inRange(rgb, low, high) == 0).astype(np.uint8), "plain_background_estimate"


def _extract(rgb, alpha):
    height, width = alpha.shape
    if not (1.42 <= width / height <= 1.58 and height >= 320):
        raise UnsupportedSheet("Not a standard four-view Cast turnaround.")
    mask, matte = _mask(rgb, alpha)
    # Reject noisy images before creating a high-cardinality component table.
    if cv2.countNonZero(cv2.absdiff(mask[:, 1:], mask[:, :-1])) > height * 40:
        raise UnsupportedSheet("Too much detail outside the Cast panels.")
    count, labels, stats, _ = cv2.connectedComponentsWithStats(mask, connectivity=8)
    ids = sorted((i for i in range(1, count) if stats[i, 4] > width * height * 0.006),
                 key=lambda i: stats[i, 0])
    if len(ids) != 4:
        raise UnsupportedSheet("Expected a separate bust and three full-body views.")
    views = {}
    # Use connected silhouettes rather than four equal rectangles: the bust
    # and front view on some supplied sheets overlap horizontally by 20px.
    for slot, i, center in zip(_PANELS, ids, (.17, .44, .67, .89)):
        x, y, w, h, area = map(int, stats[i])
        span = w / width
        if (abs((x + w / 2) / width - center) > .05
                or not (.26 <= span <= .39 if slot == "bust" else .105 <= span <= .24)
                or y > height * .16 or y + h < height * .85 or h < .75 * height
                or not .22 <= area / (w*h) <= .94
                or (slot != "bust" and (x == 0 or x + w == width))):
            raise UnsupportedSheet("Cannot reliably separate this Cast sheet layout.")
        component = labels[y:y+h, x:x+w] == i
        channel = np.where(component, alpha[y:y+h, x:x+w], 0).astype(np.uint8)
        views[slot] = View((x, y, x+w, y+h), channel.tobytes())
    return MappingProxyType(views), matte


def _layout(views, digest, layout):
    # The caller supplies *trusted* review metadata, not AI output, raw scene
    # notes or a declaration inferred from panel geometry, style or cast order.
    if layout is None:
        return views, None
    if (not isinstance(layout, dict) or set(layout) != {"sheet_sha256", "panels", "face_view"}
            or layout["sheet_sha256"] != digest or layout["face_view"] not in _ANGLES):
        raise ValueError("Choose confirmed layout metadata for this exact Cast sheet.")
    names = layout["panels"]
    if (not isinstance(names, list) or len(names) != 4 or any(type(n) is not str for n in names)
            or names[0] != "face" or names.count("front") != 1 or names.count("back") != 1
            or sum(n in _ANGLES[1:] for n in names) != 1):
        raise ValueError("Expected reviewed face, front, three-quarter, and rear panel labels.")
    return MappingProxyType({n: views[k] for n, k in zip(names, _PANELS)}), layout["face_view"]


def inspect_actor(actor, layout=None):
    """Read once per trusted Cast selection; optional layout is pinned by digest."""
    uid, digest, suffix, raw = _read(actor)
    with Image.open(BytesIO(raw)) as im:
        if (im.format != {".png": "PNG", ".jpg": "JPEG"}[suffix]
                or getattr(im, "n_frames", 1) != 1
                or im.width * im.height > _MAX_PIXELS or max(im.size) > 8192):
            raise UnsupportedSheet("Use one bounded PNG or JPEG Cast sheet.")
        image = ImageOps.exif_transpose(im).convert("RGBA")
    pixels = np.asarray(image)
    views, matte = _extract(pixels[:, :, :3], pixels[:, :, 3])
    panels, face_view = _layout(views, digest, layout)
    return Sheet(uid, digest, image.size, panels, matte, image.convert("RGB").tobytes(), face_view)


@dataclass(frozen=True)
class Selection:
    sheet: Sheet
    index: int
    role: str
    source_view: str
    requested_view: str
    framing: str
    screen_position: str
    height: int
    angle_matches: bool

    def crop(self):
        """A single source cutout, NOT an approved plate or an LTX first frame."""
        original = self.sheet.cutout(self.source_view)
        crop = original.crop((0, 0, original.width, self.height))
        return crop.crop(crop.getchannel("A").getbbox())

    def receipt(self):
        crop = self.crop()
        source_box = self.sheet.views[self.source_view].box
        return dict(
            schema="oddtake-cast-view-selection", version=1,
            actor_id=self.sheet.actor_id, sheet_sha256=self.sheet.sha256,
            source_view=self.source_view, source_panel_xyxy=list(source_box),
            panel_height_used=self.height, cutout_size=list(crop.size),
            cutout_rgba_sha256=hashlib.sha256(crop.tobytes()).hexdigest(),
            matte=self.sheet.matte, index=self.index, role=self.role,
            requested_view=self.requested_view, layout_verified=self.sheet.face_view is not None,
            source_view_known=self.sheet.face_view is not None,
            source_orientation_matches_request=self.angle_matches,
            framing=self.framing, screen_position=self.screen_position,
            mirrored=False, pose_synthesized=False, scene_composed=False,
            candidate_approved=False, requires_scene_composition=True,
        )


def select_view(sheet, shot, *, role="speaker"):
    """Match one pinned actor to a requested shot, never by name or cast order.

    Missing angles use front-facing identity evidence for re-staging,
    NOT mirrored clothes or a false claim that the requested pose was achieved.
    A silent listener may supply a rear reference for an over-the-shoulder view.
    """
    if not isinstance(shot, dict) or type(shot.get("index")) is not int or not 0 <= shot["index"] < 24:
        raise ValueError("Expected an indexed dialogue shot.")
    speaker = _uuid(shot.get("speaker_id"))
    view = shot.get("speaker_view")
    framing = shot.get("framing")
    position = shot.get("screen_position")
    if (view not in _ANGLES
            or framing not in ("close", "medium", "wide")
            or position not in ("left", "center", "right")):
        raise ValueError("Use a supported visible speaker view and shot framing.")
    if shot.get("pov") == "direct_to_camera" and view != "front":
        raise ValueError("Direct address requires a front-facing speaker.")
    if role == "speaker":
        if speaker != sheet.actor_id:
            raise ValueError("Wrong Cast sheet for the speaking role.")
        if sheet.face_view is None:
            # Unknown semantics: geometric bust only, never a body guessed to
            # be front-facing or a rear view guessed to be a speaking actor.
            source, matched = "bust", False
        elif framing == "close" and sheet.face_view == view:
            source, matched = "face", True
        elif view in sheet.views:
            source, matched = view, True
        else:
            source, matched = "front", False
    elif role == "listener":
        if speaker == sheet.actor_id or _uuid(shot.get("listener_id")) != sheet.actor_id:
            raise ValueError("A rear view requires a distinct silent listener.")
        if sheet.face_view is None:
            raise UnsupportedSheet("Confirm the silent listener's rear view before using it.")
        source = view = "back"
        matched = True
        position = {"left": "right", "right": "left", "center": "center"}[position]
    else:
        raise ValueError("Unrecognized Cast role.")
    _, top, _, bottom = sheet.views[source].box
    fraction = .87 if source in ("face", "bust") else {"close": .25, "medium": .58, "wide": 1.}[framing]
    return Selection(sheet, shot["index"], role, source, view, framing, position,
                     round((bottom - top) * fraction), matched)
