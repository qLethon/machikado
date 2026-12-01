"""Measure the packaged game's time to play and bytes retained for two pins."""

import argparse
from datetime import datetime
import json
import math
from pathlib import Path
import re
import subprocess
import tempfile
import time
import uuid


ROOT = Path(__file__).resolve().parents[2]


def file_bytes(folder):
    total = 0
    for path in folder.rglob("*"):
        try:
            if path.is_file():
                total += path.stat().st_size
        except FileNotFoundError:
            pass  # The game can finish or discard a request while sampling.
    return total


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pin", type=float, nargs=2, metavar=("LAT", "LON"), default=(35.5305069,139.698755))
    parser.add_argument("--second", type=float, nargs=2, metavar=("LAT", "LON"), default=(35.6812,139.7671))
    parser.add_argument("--windows", type=Path, default=ROOT / "Build/Dev/Windows")
    args = parser.parse_args()
    for lat, lon in (args.pin, args.second):
        if not (math.isfinite(lat) and -85 <= lat <= 85 and -180 <= lon <= 180):
            parser.error("Invalid pin coordinates")
    binary = args.windows.resolve() / "Mapwar/Binaries"
    game = binary / "Win64/Mapwar.exe"
    worker = binary / "DistrictBuilder/DistrictBuilder.exe"
    if not (game.is_file() and worker.is_file()):
        parser.error("Build the Windows game with Play-UE.cmd -Check first")
    revision = subprocess.check_output([worker, "--revision"], text=True).strip()
    run = ROOT / "Saved/Tests" / ("PinBench-" + datetime.now().strftime("%Y%m%d-%H%M%S-") + uuid.uuid4().hex[:8])
    run.mkdir(parents=True)
    log = run / "game.log"
    print(f"Measuring pins {args.pin} and {args.second}. Log: {log}", flush=True)
    with tempfile.TemporaryDirectory(prefix="mapwar-bench-") as temp:
        store = Path(temp) / "districts"
        command = [game, "-RenderOffscreen", "-unattended", "-muteaudio", "-nosplash", "-windowed", "-ResX=1280", "-ResY=720",
                   "-ExecCmds=t.MaxFPS 45,Automation RunTests Mapwar.Live.DistrictBenchmark",
                   "-TestExit=Automation Test Queue Empty", f"-ABSLOG={log}", f"-ReportExportPath={run / 'report'}",
                   f"-UserDir={temp}", f"-MapwarPinStore={store}", f"-BenchLat={args.pin[0]:.7f}",
                   f"-BenchLon={args.pin[1]:.7f}", f"-BenchSecondLat={args.second[0]:.7f}",
                   f"-BenchSecondLon={args.second[1]:.7f}"]
        # UE reads the raw Windows command line and expects quotes around option values.
        options = []
        for option in command[1:]:
            key, sep, value = option.partition("=")
            options.append(f'{key}="{value}"' if sep else key)
        cmd = subprocess.list2cmdline([str(game)]) + " " + " ".join(options)
        sampled_peak = 0
        with subprocess.Popen(cmd) as process:
            deadline = time.monotonic() + 3300
            try:
                while process.poll() is None:
                    sampled_peak = max(sampled_peak, file_bytes(store))
                    if time.monotonic() >= deadline:
                        raise TimeoutError(f"Benchmark timed out. See {log}")
                    try:
                        process.wait(timeout=2)
                    except subprocess.TimeoutExpired:
                        pass
                if process.returncode:
                    raise SystemExit(f"Game exited with code {process.returncode}. See {log}")
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()
        tests = json.loads((run / "report/index.json").read_text(encoding="utf-8-sig"))["tests"]
        if not any(t["fullTestPath"] == "Mapwar.Live.DistrictBenchmark" and t["state"] == "Success" for t in tests):
            raise SystemExit(f"Benchmark failed. See {log}")
        rows = [{"case": case, "seconds": float(seconds), "generation_seconds": float(generator),
                 "map_bytes": int(size), "retained_bytes": int(retained)}
                for case, seconds, generator, size, retained in re.findall(
                    r"MAPWAR_BENCH (\w+) ([\d.]+) ([\d.]+) (\d+) (\d+)", log.read_text(encoding="utf-8-sig", errors="replace"))]
        if [r["case"] for r in rows] != ["fresh","replay","save","switch","reopen"]:
            raise SystemExit(f"Missing measurements. See {log}")
        after_exit = file_bytes(store)
        if after_exit != rows[0]["map_bytes"]:
            raise SystemExit(f"Unexpected storage after exit: {after_exit} bytes")
    result = {"revision": revision, "pin": args.pin, "second": args.second,
              "sampled_peak_bytes": sampled_peak, "sample_interval_seconds": 2,
              "after_exit_bytes": after_exit, "measurements": rows}
    (run / "benchmark.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print("case       total (s)  generator (s)    map (MB)  retained (MB)")
    for row in rows:
        print(f"{row['case']:<8}  {row['seconds']:9.3f}  {row['generation_seconds']:13.3f}"
              f"  {row['map_bytes']/1e6:10.2f}  {row['retained_bytes']/1e6:13.2f}")
    print(f"Sampled peak including source files: {sampled_peak/1e6:.2f} MB")
    print(run / "benchmark.json")


if __name__ == "__main__":
    main()
