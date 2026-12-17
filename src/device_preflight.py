"""Capability gate for the configured Production video route, not a render test."""
from dataclasses import dataclass
import json
from pathlib import Path
import re
import stat
import subprocess


SIDECAR = Path("temp/device-capability-build/Release/device-capability.exe")
SCHEMA = "oddtake-local-video-capability"
BACKEND = "vulkan0"
ENGINE = "ltx-local-take"
_ID = re.compile(r"(?:cpu|vulkan(?:0|[1-9][0-9]{0,2}))")
_STATUSES = frozenset(("provider_missing", "provider_query_failed", "unknown",
                       "configured_backend_not_detected", "configured_backend_detected"))
_PROBLEMS = {
    "checker_missing": ("video_device_checker_missing",
                        "Install the local video device checker before generating a candidate."),
    "provider_missing": ("video_provider_missing",
                         "Install the local Vulkan video provider, then run Check again."),
    "provider_query_failed": ("video_device_query_failed",
                              "The local provider could not list its devices. Check the provider and Vulkan driver."),
    "unknown": ("video_device_unknown",
                "The local video device could not be verified. Check the installation and Vulkan driver."),
    "configured_backend_not_detected": ("video_configured_adapter_missing",
                                        "The provider did not list Vulkan0, which this video route needs."),
    "multiple_vulkan_devices": ("video_adapter_selection_required",
                                "The provider lists multiple Vulkan adapters. This route cannot choose one; no adapter was selected."),
    "adapter_changed": ("video_adapter_changed",
                        "The configured adapter changed after preflight. Run Check again before generating."),
}


@dataclass(frozen=True)
class DeviceCheck:
    status: str
    devices: tuple[tuple[str, str], ...] = ()

    def blocker(self):
        if self.status == "configured_backend_detected":
            return None
        code, message = _PROBLEMS[self.status]
        return {"code": code, "message": message}

    def report(self):
        return {
            "schema": SCHEMA, "version": 1, "engine": ENGINE, "provider": "stable-diffusion.cpp",
            "configured_backend": BACKEND, "status": self.status,
            "devices": [{"id": backend, "name": label} for backend, label in self.devices],
            "memory_status": "not_measured", "generation_verified": False,
        }

    @property
    def target(self):
        if self.blocker() is None:
            return next(device for device in self.devices if device[0] == BACKEND)
        return None


def _unique(items):
    result = {}
    for key, value in items:
        if key in result:
            raise ValueError("Duplicate field")
        result[key] = value
    return result


def _read_report(data):
    if not 0 < len(data) <= 64 * 1024:
        return DeviceCheck("unknown")
    try:
        report = json.loads(data.decode("utf-8"), object_pairs_hook=_unique)
        if (not isinstance(report, dict) or type(report.get("version")) is not int or report["version"] != 1
                or report.get("schema") != SCHEMA or report.get("engine") != ENGINE
                or report.get("provider") != "stable-diffusion.cpp" or report.get("configured_backend") != BACKEND
                or report.get("memory_status") != "not_measured" or report.get("generation_verified") is not False
                or report.get("status") not in _STATUSES):
            raise ValueError("Unsupported capability report")
        status, entries = report["status"], report.get("devices")
        if not isinstance(entries, list) or len(entries) > 32:
            raise ValueError("Invalid device list")
        rows = []
        for device in entries:
            if not isinstance(device, dict) or set(device) != {"id", "name"}:
                raise ValueError("Invalid device entry")
            backend, label = device["id"], device["name"]
            if (not isinstance(backend, str) or not _ID.fullmatch(backend)
                    or not isinstance(label, str) or not 1 <= len(label) <= 200
                    or any(not 0x20 <= ord(ch) < 0x7f for ch in label)):
                raise ValueError("Invalid device identity")
            rows.append((backend, label))
        ids = {backend for backend, _ in rows}
        if (len(ids) != len(rows) or (status == "configured_backend_detected" and BACKEND not in ids)
                or (status == "configured_backend_not_detected" and (not rows or BACKEND in ids))
                or (status not in ("configured_backend_detected", "configured_backend_not_detected") and rows)):
            raise ValueError("Provider device list and status disagree")
        # Vulkan indexes are provider-local. Being first says nothing about
        # suitability, so don't auto-select the iGPU or the alternate adapter.
        if status == "configured_backend_detected" and sum(key.startswith("vulkan") for key in ids) != 1:
            status = "multiple_vulkan_devices"
        return DeviceCheck(status, tuple(rows))
    except (UnicodeError, ValueError, TypeError, RecursionError):
        return DeviceCheck("unknown")


def inspect(root):
    """Call only the deployment's own bounded metadata sidecar; no argv overrides."""
    root = Path(root)
    if not root.is_absolute() or str(root).startswith("\\\\"):
        return DeviceCheck("unknown")
    helper = root / SIDECAR
    try:
        directory = root
        for part in ("", *SIDECAR.parts[:-1]):
            directory /= part
            file = directory.lstat()
            if not stat.S_ISDIR(file.st_mode) or getattr(file, "st_file_attributes", 0) & 0x400:
                return DeviceCheck("provider_query_failed")
        file = helper.lstat()
        if not stat.S_ISREG(file.st_mode) or getattr(file, "st_file_attributes", 0) & 0x400:
            return DeviceCheck("provider_query_failed")
        result = subprocess.run([str(helper), "probe", str(root)], cwd=root, stdin=subprocess.DEVNULL,
                                capture_output=True, timeout=9, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    except FileNotFoundError:
        return DeviceCheck("checker_missing")
    except (OSError, subprocess.SubprocessError):
        return DeviceCheck("provider_query_failed")
    return _read_report(result.stdout) if result.returncode == 0 else DeviceCheck("provider_query_failed")


def recheck(root, previous):
    """Prevent a job from proceeding with a disappeared or changed visible adapter."""
    current = inspect(root)
    if current.blocker() is None and (previous is None or current.target != previous.target):
        return DeviceCheck("adapter_changed", current.devices)
    return current
