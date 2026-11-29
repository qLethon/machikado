"""Build an in-game district and report progress to the requesting picker."""

from argparse import Namespace
from contextlib import nullcontext
from pathlib import Path
import math
import os
import sys
import tempfile
import time
import traceback

from build_district import build_pin


class GenerationEstimate:
    def __init__(self):
        self.stages = {}
        self.phase = None
        self.phase_started = 0.0

    def plan(self, buildings, furniture, vegetation):
        # Reference costs from 500 m pins in Kannai, Kawasaki and Tokyo. Survey
        # parsing varies with input size, especially for street furniture meshes.
        def mib(files, typical_file_mib):
            size = 0.0
            for source in files:
                try:
                    size += source.cache_path.stat().st_size / (1024 * 1024)
                except OSError:
                    size += typical_file_mib
            return size

        durations = {
            "terrain": 0.3,
            "buildings": 0.2 + 0.07 * mib(buildings, 50),
            "objects": 0.2 + 0.15 * mib(furniture, 350) + 0.05 * mib(vegetation, 40),
            "surfaces": 2.0, "navigation": 0.12, "save": 0.4,
        }
        later = 0.0
        for phase, duration in reversed(durations.items()):
            self.stages[phase] = (duration, later)
            later += duration

    def remaining(self, phase, done, total, now):
        if phase not in self.stages:
            return None
        if self.phase != phase:
            self.phase = phase
            self.phase_started = now
        fraction = min(1.0, done / total) if total else 0.0
        duration, later = self.stages[phase]
        if fraction > 0:
            # Give the initial estimate some weight until enough faces/files finish.
            duration = (0.25 * duration + now - self.phase_started) / (0.25 + fraction)
        return max(1, math.ceil(duration * (1 - fraction) + later))


def main():
    if sys.argv[1:] == ["--revision"]:
        from district_cache import revision
        print(revision())
        return 0
    if sys.argv[1:2] == ["--coverage"]:
        lat, lon, image = sys.argv[2:]
        image = Path(image)
        os.environ.setdefault("MAPWAR_SOURCE_CACHE", str(image.parent / "sources"))
        from pin_coverage import write_coverage
        write_coverage(float(lat), float(lon), image)
        return 0
    session = sys.argv[1:2] == ["--session"]
    streaming = session or sys.argv[1:2] == ["--progress"]
    if streaming:
        lat, lon, cache = sys.argv[2:]
    else:
        lat, lon, cache, reply = sys.argv[1:]
        reply = Path(reply)
    output = os.fdopen(sys.stdout.fileno(), "wb", buffering=0, closefd=False) if streaming else None

    def send(line):
        nonlocal output
        if output is not None:
            try:
                output.write((line + "\n").encode("utf-8"))
            except OSError:
                output = None

    estimate = GenerationEstimate()

    def progress(phase, done=0, total=0):
        send(f"P {phase} {1000 * done // total if total else 0}")
        remaining = estimate.remaining(phase, done, total, time.monotonic())
        if remaining is not None:
            send(f"E {remaining}")

    try:
        root = Path(cache)
        root.mkdir(parents=True, exist_ok=True)
        with (tempfile.TemporaryDirectory(prefix=".sources-", dir=root) if session else nullcontext()) as sources:
            if sources:
                # The picker can hand its downloaded survey files to this private request.
                # The temporary directory also disposes of them after a successful build.
                inherited = root / ".survey-sources"
                if inherited.is_dir():
                    reused = Path(sources) / "data"
                    try:
                        inherited.rename(reused)
                    except OSError:
                        pass  # An unavailable preview cache can be fetched again.
                    else:
                        sources = str(reused)
                os.environ["MAPWAR_SOURCE_CACHE"] = sources
            folder = build_pin(Namespace(lat=float(lat), lon=float(lon), output_root=root,
                                         detail="auto", prepare=False), progress=progress if streaming else None,
                               workload=estimate.plan if streaming else None)
        from prepare_district import prepare, build_helper
        helper = Path(sys.executable).with_name("MapwarPrepare.exe") if getattr(sys, "frozen", False) else build_helper()
        prepare(folder, helper)
        message = str(folder.resolve())
        code = 0
    except Exception as error:
        traceback.print_exc()
        message, code = str(error), 1
    if streaming:
        if code == 0:
            send("OK\t" + message)
        else:
            send("ERR\t" + ("land" if "No walkable ground" in message else "failed"))
        return code
    # File-based callers receive only the final path or error.
    try:
        with reply.open("r+", encoding="utf-8") as output:
            output.write(message)
            output.truncate()
    except FileNotFoundError:
        pass
    return code


if __name__ == "__main__":
    sys.exit(main())
