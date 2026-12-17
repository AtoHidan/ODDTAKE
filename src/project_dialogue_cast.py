"""Read-only Cast identity binding for the named-project dialogue writer.

Only interested in project and cast metadata. Never read a sheet, voice,
prepared scene or imported workflow; those contracts stay separate.
"""
from dataclasses import dataclass
import json
from pathlib import Path
import re
import stat
import unicodedata


_ID = re.compile(r"[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}", re.I | re.ASCII)
_MAX_DOC = 64 * 1024
_LIMIT = 24


def _uuid(value):
    if not isinstance(value, str) or not _ID.fullmatch(value) or not any(c not in "0-" for c in value):
        raise ValueError("Select existing character and project IDs, not names or built-in actors.")
    return value.lower()


def _ordinary(path, *, directory=False):
    info = path.lstat()
    plain = stat.S_ISDIR(info.st_mode) if directory else stat.S_ISREG(info.st_mode) and info.st_nlink == 1
    if not plain or getattr(info, "st_file_attributes", 0) & 0x400:
        raise ValueError("The selected project's metadata must be ordinary local files, without redirects.")
    return info


def _pairs(items):
    result = {}
    for key, value in items:
        if key in result:
            raise ValueError("The selected project contains duplicate metadata fields.")
        result[key] = value
    return result


def _load(path):
    before = _ordinary(path)
    with path.open("rb") as stream:
        raw = stream.read(_MAX_DOC + 1)
    after = _ordinary(path)
    if (len(raw) < 1 or len(raw) > _MAX_DOC or len(raw) != before.st_size
            or (before.st_size, before.st_mtime_ns, before.st_ino) !=
            (after.st_size, after.st_mtime_ns, after.st_ino)):
        raise ValueError("The selected project metadata is oversized or changed while loading.")
    metadata = json.loads(raw.decode("utf-8-sig"), object_pairs_hook=_pairs)
    if (not isinstance(metadata, dict) or type(metadata.get("version")) is not int
            or metadata["version"] != 1):
        raise ValueError("This project or cast manifest is not a supported local v1 document.")
    return metadata


def _name(value):
    if (not isinstance(value, str) or not 1 <= len(value) <= 48 or value.strip() != value
            or len(value.encode("utf-16-le")) > 96
            or any(unicodedata.category(c).startswith("C") or c in "\u2028\u2029" for c in value)):
        raise ValueError("The selected project or actor must have a valid display name.")
    return value


@dataclass(frozen=True)
class ProjectCast:
    root: Path
    project_id: str
    actors: tuple[tuple[str, str], ...]

    @property
    def names(self):
        return tuple(name for _, name in self.actors)

    def metadata(self):
        return {
            "project_id": self.project_id,
            "cast": [{"id": uid, "name": name, "role": role}
                     for (uid, name), role in zip(self.actors, ("lead", "counterpart", "support", "support", "support"))],
        }

    def reconfirm(self):
        try:
            current = open_project_cast(self.root, self.project_id, [uid for uid, _ in self.actors])
        except (OSError, UnicodeError, ValueError, RecursionError):
            raise ScopeChanged("The selected project or cast changed. Choose the active speakers again.") from None
        if current != self:
            raise ScopeChanged("The selected project or cast changed. Choose the active speakers again.")

    def check_draft_scope(self, draft):
        """Check exact saved-cast scope, not drafting quality or approval provenance."""
        self.reconfirm()
        if (not isinstance(draft, dict) or type(draft.get("version")) is not int or draft["version"] != 2
                or draft.get("status") != "draft" or draft.get("approved") is not False):
            raise ValueError("Select an unapproved draft from the named-project writer.")
        if any(draft.get(key) != value for key, value in self.metadata().items()):
            raise ValueError("This draft does not match the selected project and cast.")
        ids = {name: uid for uid, name in self.actors}
        turns, shots = draft.get("turns"), draft.get("shots")
        if not isinstance(turns, list) or not len(self.actors) <= len(turns) <= 128 or not isinstance(shots, list) or len(shots) > 128:
            raise ValueError("The saved project draft has invalid dialogue or shot data.")
        mentioned = set()
        for row in turns:
            if (not isinstance(row, dict) or not isinstance(row.get("speaker"), str) or row["speaker"] not in ids
                    or ids[row["speaker"]] != row.get("speaker_id") or not isinstance(row.get("say"), str)
                    or not row["say"].strip()):
                raise ValueError("A saved turn does not match its project speaker identity.")
            mentioned.add(row["speaker"])
        if mentioned != ids.keys():
            raise ValueError("Every selected project speaker must be in the dialogue.")
        for row in shots:
            if not isinstance(row, dict):
                raise ValueError("The saved draft has invalid shot data.")
            subjects = row.get("subjects", [])
            if (not isinstance(subjects, list) or len(subjects) > len(self.actors)
                    or any(not isinstance(name, str) or name not in ids for name in subjects)
                    or len(set(subjects)) != len(subjects)
                    or ([ids[name] for name in subjects] if subjects else None) != row.get("subject_ids")):
                raise ValueError("A saved shot subject does not match the project Cast.")


class ScopeChanged(ValueError):
    """The exact approved-to-write roster no longer exists."""


_BUILTIN_CAST = {"leon": "Leon", "mara": "Mara"}
_HASH = re.compile(r"[0-9a-f]{64}", re.ASCII)


def _check_builtin_cast(root, project, person, name):
    key, digest = person.get("builtin_catalog_id"), person.get("reference_sha256")
    if key is None:
        if digest is not None or name.casefold() in _BUILTIN_CAST:
            raise ValueError("The project Cast contains an unlinked reserved character.")
        return
    if (not isinstance(key, str) or _BUILTIN_CAST.get(key) != name or not isinstance(digest, str)
            or not _HASH.fullmatch(digest) or person.get("sheet") not in ("sheet.png", "sheet.jpg")):
        raise ValueError("An activated built-in Cast link is malformed.")
    pending = root / "pending-built-in-cast"
    _ordinary(pending, directory=True)
    folder = pending / key
    _ordinary(folder, directory=True)
    receipt = _load(folder / "reference.json")
    if (receipt.get("schema") != "oddtake-pending-built-in-cast"
            or receipt.get("project_id") != project["id"] or receipt.get("catalog_id") != key
            or receipt.get("proposed_cast_id") != person["id"]
            or receipt.get("source_kind") != "explicitly-chosen-local-reference"
            or receipt.get("reference") != person["sheet"] or receipt.get("reference_sha256") != digest
            or receipt.get("active") is not False or receipt.get("voice_bound") is not False):
        raise ValueError("The activated built-in Cast link is outside this project or no longer verified.")


def open_project_cast(root, project_id, selection):
    root = Path(root)
    if (not root.is_absolute() or not re.fullmatch(r"[a-zA-Z]:", root.drive)
            or ".." in root.parts or root.name == ""):
        raise ValueError("Choose the named project's existing local folder.")
    for directory in (*reversed(root.parents), root):
        _ordinary(directory, directory=True)
    if not isinstance(selection, list) or not 1 <= len(selection) <= 5:
        raise ValueError("Select one to five active characters, starting with the lead.")
    selected = tuple(map(_uuid, selection))
    if len(set(selected)) != len(selected):
        raise ValueError("Select distinct active characters; the same Cast ID appears twice.")
    project = _load(root / "project.json")
    if _uuid(project.get("id")) != _uuid(project_id) or _name(project.get("name")).casefold() == "good company":
        raise ValueError("The selected folder does not match the requested named project.")

    library = root / "cast-library"
    _ordinary(library, directory=True)
    characters = _load(library / "cast.json").get("characters")
    if not isinstance(characters, list) or not 1 <= len(characters) <= _LIMIT:
        raise ValueError("Add at least one active character to this project's Cast before writing.")
    roster, names = {}, set()
    for person in characters:
        if not isinstance(person, dict):
            raise ValueError("The project Cast contains an invalid entry.")
        key = _uuid(person.get("id"))
        name = _name(person.get("name"))
        if key in roster or name.casefold() in names:
            raise ValueError("The project Cast contains a duplicate or reserved character.")
        _check_builtin_cast(root, project, person, name)
        roster[key] = (person["id"], name)
        names.add(name.casefold())
    archive_file = library / "cast-archive.json"
    try:
        archived = _load(archive_file).get("archived")
    except FileNotFoundError:
        archived = []
    if not isinstance(archived, list) or len(archived) > len(roster):
        raise ValueError("The project Cast archive is invalid.")
    archived = [_uuid(uid) for uid in archived]
    if len(set(archived)) != len(archived) or not set(archived) <= roster.keys():
        raise ValueError("The project Cast archive contains unknown or duplicate IDs.")
    if not set(selected) <= roster.keys() - set(archived):
        raise ValueError("All speakers must be active in the selected project's Cast.")
    return ProjectCast(root, project["id"], tuple(roster[key] for key in selected))
