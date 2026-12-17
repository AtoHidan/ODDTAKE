"""Read local LTX telemetry without executing inference or judging motion quality."""

import argparse
from contextlib import contextmanager
import json
from pathlib import Path
import re
import time


_SECONDS = r"(\d{1,8}(?:\.\d{1,8})?)"
_EVENTS = {
    "tensor_loading": rf"^loading tensors completed, taking {_SECONDS}\s*s\b",
    "text_encode": rf"^encode_prompt completed in {_SECONDS}\s*s\b",
    "sampling": rf"^sample completed in {_SECONDS}\s*s\b",
    "video_vae_encode": rf"^vae_encode completed in {_SECONDS}\s*s\b",
    "video_vae_decode": rf"^vae_decode completed in {_SECONDS}\s*s\b",
    "dgl_runtime": rf"^DGL execution completed in {_SECONDS}\s*s\b",
}
_LOG_PREFIX = re.compile(r"^\s*\[[A-Z]+\]\s*")
_ANSI = re.compile(r"\x1b\[[0-?]*[ -/]*[@-~]")
_PATTERNS = {name: re.compile(pattern) for name, pattern in _EVENTS.items()}


def parse_backend_seconds(log):
    """Report only explicit completed timings. Backend events may overlap."""
    samples = {}
    for line in _ANSI.sub("", log).splitlines():
        content = _LOG_PREFIX.sub("", line).strip()
        for phase, pattern in _PATTERNS.items():
            found = pattern.match(content)
            if found:
                samples.setdefault(phase, []).append(float(found[1]))
                break
    return {
        "events": {
            phase: {"count": len(values), "reported_seconds": round(sum(values), 6)}
            for phase, values in samples.items()
        },
        "completed_backend_runs": len(samples.get("dgl_runtime", [])),
        "event_times_may_overlap": True,
    }


class ShotTimings:
    """Best-effort sidecar for one attempt; never changes media or receipts."""

    def __init__(self, work, clock=time.perf_counter):
        self.work = Path(work)
        self.clock = clock
        self.phases = []
        self.backend = None

    @contextmanager
    def measure(self, name, log=None):
        started = self.clock()
        completed = False
        try:
            yield
            completed = True
        finally:
            elapsed = round(self.clock() - started, 6)
            item = {"phase": name, "wall_seconds": elapsed, "completed": completed}
            if log is not None:
                item["log"] = log
            self.phases.append(item)
            self._checkpoint(log == "generation.log")

    def _checkpoint(self, collect_backend):
        if collect_backend:
            log_path = self.work / "generation.log"
            try:
                self.backend = parse_backend_seconds(log_path.read_text(encoding="utf-8", errors="replace"))
            except OSError:
                pass
        try:
            doc = {
                "schema": "oddtake-ltx-stage-timings",
                "version": 1,
                "process_wall": self.phases,
                "backend": self.backend,
            }
            temporary = self.work / "timings.pending.json"
            temporary.write_text(json.dumps(doc, indent=2, allow_nan=False) + "\n", encoding="utf-8")
            temporary.replace(self.work / "timings.json")
        except OSError:
            # Telemetry loss must not turn a good take into a failed one or hide
            # the real provider error. The process logs remain authoritative.
            pass


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="existing generation.log or motion.log")
    args = parser.parse_args()
    print(json.dumps(parse_backend_seconds(args.log.read_text(encoding="utf-8", errors="replace")), indent=2))


if __name__ == "__main__":
    main()
