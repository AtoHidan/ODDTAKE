"""Resolve a native worker in the package or the fixed developer build tree."""
import os
from pathlib import Path
import stat


def scene_preparation_worker(root):
    root = Path(root)
    if not root.is_absolute() or (os.name == "nt" and len(root.drive) != 2):
        raise ValueError("The native scene preparation tool requires a local installation.")
    packaged = root / "gui/bin/scene-preparation.exe"
    developer = root / "temp/scene-preparation-build/Release/scene-preparation.exe"

    def ordinary(path):
        # Check parents first so a package entry behind a redirected parent
        # cannot appear absent and silently select the developer executable.
        for parent in reversed(path.parents):
            attrs = parent.lstat()
            if not stat.S_ISDIR(attrs.st_mode) or getattr(attrs, "st_file_attributes", 0) & 0x400:
                raise ValueError("The native scene preparation tool requires ordinary local folders.")
        attrs = path.lstat()
        if not stat.S_ISREG(attrs.st_mode) or getattr(attrs, "st_file_attributes", 0) & 0x400:
            raise ValueError("The native scene preparation tool must be an ordinary local file.")

    try:
        ordinary(packaged)
    except FileNotFoundError:
        ordinary(developer)
        return developer
    return packaged
