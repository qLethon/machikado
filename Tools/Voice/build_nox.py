"""Generate Nox's polite voice bank from the user-selected original Drama take.

uv run --with numpy --with scipy --with soundfile --with pyloudnorm Tools/Voice/build_nox.py
The model and speech.cpp live in the user cache; neither is shipped with the game.
"""
from __future__ import annotations

import argparse
import base64
import concurrent.futures
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import threading
import time
import unicodedata

import numpy as np
import pyloudnorm as pyln
from scipy.signal import firwin, resample_poly
import soundfile as sf

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "Tools/Voice/Nox"
OUTPUT = ROOT / "Content/District/Voice"
SAVED = ROOT / "Saved/Audio/NoxVoice"
MANIFEST = json.loads((SOURCE / "lines.json").read_text("utf-8"))
if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8")


def sha(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


class Worker:
    def __init__(self, executable: Path, model: str, log: Path, *options: str):
        log.parent.mkdir(parents=True, exist_ok=True)
        self.log = log.open("wb")
        env = os.environ.copy()
        # Keep the model's original timing; no forced silence/pause shortening.
        env.pop("SPEECH_DRAMA3_MAX_PAUSE_FRAMES", None)
        self.process = subprocess.Popen(
            [str(executable), "worker", model, "--no-warmup", *options],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.log,
            env=env, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        self.lock = threading.Lock()
        self.ready = self.read()
        if self.ready.get("type") != "ready" or self.ready.get("protocol") != 4:
            raise RuntimeError(self.ready)
        self.rate = int(self.ready["model"]["sample_rate"])

    def read(self):
        raw = self.process.stdout.readline()
        if not raw:
            raise RuntimeError(f"speech worker exited with {self.process.poll()}")
        return json.loads(raw)

    def write(self, message):
        self.process.stdin.write((json.dumps(message, ensure_ascii=False) + "\n").encode("utf-8"))
        self.process.stdin.flush()

    def synthesize(self, text, seed, max_seconds):
        with self.lock:
            self.write({"type": "synthesize", "id": "line", "text": text, "voice": "nox",
                        "seed": seed, "temperature": .85, "top_p": .9, "top_k": 30,
                        "max_seconds": max_seconds})
            chunks = []
            while True:
                message = self.read()
                if message["type"] == "chunk":
                    chunks.append(base64.b64decode(message["pcm"]))
                elif message["type"] == "end":
                    return np.frombuffer(b"".join(chunks), dtype="<i2").astype(np.float64) / 32768., message
                elif message["type"] in ("error", "fatal", "cancelled"):
                    raise RuntimeError(message)

    def transcribe(self, audio, rate):
        with self.lock:
            pcm = np.rint(np.clip(audio, -1, 1) * 32767).astype("<i2").tobytes()
            self.write({"type": "chunk", "id": "asr", "seq": 0, "pcm": base64.b64encode(pcm).decode("ascii")})
            self.write({"type": "transcribe", "id": "asr", "sample_rate": rate, "language": "ja"})
            while True:
                message = self.read()
                if message["type"] == "end":
                    return message
                if message["type"] in ("error", "fatal", "cancelled"):
                    raise RuntimeError(message)

    def close(self):
        if self.process.poll() is None:
            self.process.stdin.close()
            try:
                self.process.wait(timeout=20)
            except subprocess.TimeoutExpired:
                self.process.terminate()
                self.process.wait(timeout=10)
        self.log.close()


def normalize_text(text):
    text = unicodedata.normalize("NFKC", text).lower()
    text = "".join(chr(ord(c) - 0x60) if "ァ" <= c <= "ヶ" else c for c in text)
    return "".join(c for c in text if unicodedata.category(c)[0] in "LNM")


def trim_silence(audio, rate):
    # Keep the onset breath and release. No time stretch, pitch shift or word edits.
    window = max(1, int(rate * .005))
    padded = np.pad(audio, (0, (-len(audio)) % window))
    power = np.sqrt(np.mean(padded.reshape(-1, window) ** 2, axis=1))
    threshold = max(.0002, float(power.max()) * .004)
    active = np.flatnonzero(power > threshold)
    if not len(active):
        raise ValueError("silent take")
    start = max(0, int(active[0] * window - rate * .055))
    stop = min(len(audio), int((active[-1] + 1) * window + rate * .12))
    selected = audio[start:stop].copy()
    fade = min(len(selected) // 4, int(rate * .003))
    if fade:
        selected[:fade] *= np.linspace(0, 1, fade)
        selected[-fade:] *= np.linspace(1, 0, fade)
    return selected, start / rate, stop / rate


def master(raw, rate, line, destination):
    audio, start, stop = trim_silence(raw, rate)
    target_rate = 48000
    divisor = math.gcd(rate, target_rate)
    up, down = target_rate // divisor, rate // divisor
    if up != down:
        factor = max(up, down)
        taps = firwin(64 * factor + 1, 1 / factor, window=("kaiser", 12))
        audio = resample_poly(audio, up, down, window=taps)
    padded = np.pad(audio, (0, max(0, int(target_rate * .41) - len(audio))))
    meter = pyln.Meter(target_rate)
    measured = float(meter.integrated_loudness(padded))
    if not math.isfinite(measured):
        raise ValueError("inaudible take")
    target = -24 if line["cue"] == "Quiet" else -23 if line.get("nonverbal") else -21
    # Reserve headroom for the existing weapon/body/feedback mix.
    true_peak = float(np.max(np.abs(resample_poly(audio, 4, 1))))
    gain = min(target - measured, -4 - 20 * math.log10(max(true_peak, 1.e-12)))
    audio *= 10 ** (gain / 20)
    destination.parent.mkdir(parents=True, exist_ok=True)
    sf.write(destination, audio, target_rate, subtype="PCM_16")
    return {"trim_start_seconds": start, "trim_end_seconds": stop, "gain_db": gain,
            "sample_rate": target_rate, "seconds": len(audio) / target_rate,
            "loudness_lufs": float(meter.integrated_loudness(np.pad(audio, (0, max(0, int(target_rate * .41) - len(audio))))))}


def catalog():
    records = []
    for line in MANIFEST["lines"]:
        meta = SOURCE / "Source" / (line["id"] + ".json")
        if not meta.exists():
            raise RuntimeError(f"missing generated voice: {line['id']}")
        result = json.loads(meta.read_text("utf-8"))
        path = OUTPUT / ("nox_" + line["id"] + ".wav")
        if result["master_sha256"] != sha(path):
            raise RuntimeError(f"modified voice: {line['id']}")
        records.append(result)
    cues = list(dict.fromkeys(line["cue"] for line in MANIFEST["lines"]))
    lines = ["// Generated from Tools/Voice/Nox/lines.json by Tools/Voice/build_nox.py.",
             "#pragma once", "#include <array>", "namespace noxvoice {",
             "enum class Cue { " + ",".join(cues) + ",Count };",
             "struct Record { const char* id; const char* text; Cue cue; float seconds; };",
             f"inline constexpr std::array<Record,{len(records)}> bank{{{{"]
    for line, record in zip(MANIFEST["lines"], records):
        lines.append("    {" + json.dumps(line["id"]) + "," + json.dumps(line["text"], ensure_ascii=False) +
                     f",Cue::{line['cue']},{record['seconds']:.6f}f" + "},")
    lines += ["}};", "}", ""]
    (ROOT / "Source/Mapwar/NoxVoiceData.h").write_text("\n".join(lines), encoding="utf-8")
    (SOURCE / "generation.json").write_text(json.dumps({"reference_sha256": MANIFEST["reference_sha256"],
        "model_sha256": MANIFEST["model_sha256"], "runtime": "speech.cpp v0.11.2 + checked-in publisher patch, CPU; protocol 4",
        "model_license": "LICENSE-Drama.txt", "voice_is_ai_generated": True, "lines": records}, ensure_ascii=False, indent=2), encoding="utf-8")
    (OUTPUT / "nox-bank.json").write_text(json.dumps({"character":"nox", "ai_generated":True,
        "attribution":"Built with Fish Audio", "lines":[{"id":line['id'],"text":line['text'],"sha256":record['master_sha256']}
        for line,record in zip(MANIFEST['lines'],records)]},ensure_ascii=False,indent=2),encoding="utf-8")
    print(f"Catalog: {len(records)} verified generated voices", flush=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--workers", type=int, default=2)
    parser.add_argument("--only", nargs="*")
    parser.add_argument("--catalog-only", action="store_true")
    parser.add_argument("--attempts", type=int, default=6)
    parser.add_argument("--adopt", action="append", default=[], help="Recheck an existing take: ID=Saved/.../seed-N.wav")
    args = parser.parse_args()
    adopted = dict(value.split("=", 1) for value in args.adopt)
    if args.catalog_only:
        catalog()
        return
    assert sha(SOURCE / "reference.wav") == MANIFEST["reference_sha256"]
    home = Path.home()
    cache = home / ".cache/mapwar-voice-comparison"
    exe = cache / "speech-source/build-cpu/Release/speech.exe"
    asr_exe = cache / "speech-vulkan/speech.exe"
    candidates = list((home / ".cache/huggingface/hub/models--StudioYebisu-ship-it--Drama-3-Japanese-speech-cpp-gguf/snapshots").glob("*/" + MANIFEST["filename"]))
    model = next((p for p in candidates if MANIFEST["revision"] in str(p)), candidates[0])
    if sha(model) != MANIFEST["model_sha256"]:
        raise RuntimeError("model checksum mismatch")
    if not (SOURCE / "reference.voice.gguf").exists():
        subprocess.run([str(exe), "voice", str(model), str(SOURCE / "reference.wav"), "--transcript",
                        MANIFEST["reference_transcript"], str(SOURCE / "reference.voice.gguf")], check=True)
    SAVED.mkdir(parents=True, exist_ok=True)
    (SOURCE / "Source").mkdir(parents=True, exist_ok=True)
    local = threading.local()
    workers, workers_lock = [], threading.Lock()
    recognizer = Worker(asr_exe, "qwen3-asr-0.6b", SAVED / "asr-worker.log", "--device", "Vulkan0", "--language", "ja")
    def process(pair):
        index, line = pair
        source_file = SOURCE / "Source" / (line["id"] + ".wav")
        metadata = source_file.with_suffix(".json")
        output = OUTPUT / ("nox_" + line["id"] + ".wav")
        fingerprint = hashlib.sha256(json.dumps({"line": line, "reference": MANIFEST["reference_sha256"],
            "model": MANIFEST["model_sha256"], "processing": 1}, sort_keys=True, ensure_ascii=False).encode()).hexdigest()
        if metadata.exists() and source_file.exists() and output.exists():
            previous = json.loads(metadata.read_text("utf-8"))
            if previous.get("fingerprint") == fingerprint and previous["master_sha256"] == sha(output) and previous["raw_sha256"] == sha(source_file):
                print(f"Cached {line['id']}", flush=True)
                return True
        if not hasattr(local, "worker") and not line.get("reuse_reference") and line["id"] not in adopted:
            with workers_lock:
                serial = len(workers)
                worker = Worker(exe, str(model), SAVED / f"generation-worker-{serial}.log", "--device", "CPU", "--threads", "6",
                                "--add-voice", "nox=" + str(SOURCE / "reference.voice.gguf"))
                workers.append(worker)
                local.worker = worker
        attempts = []
        for attempt in range(1 if line.get("reuse_reference") or line["id"] in adopted else args.attempts):
            seed = 2411 + index * 17 + attempt
            start = time.perf_counter()
            text = line.get("spoken", line["text"])
            caption = "同じ話者の声質を保つ。自然な会話の声量で、素直に丁寧に話す。" + line["direction"]
            prompt = f"[{caption}] [{line['tag']}]{text}"
            if line["id"] in adopted:
                adopted_file = Path(adopted[line["id"]])
                raw, rate = sf.read(adopted_file, dtype="float64")
                existing = json.loads(adopted_file.with_suffix(".json").read_text("utf-8"))
                if existing["model_sha256"] != MANIFEST["model_sha256"] or existing["reference_sha256"] != MANIFEST["reference_sha256"] or existing["prompt"] != prompt:
                    raise ValueError("adopted take has different generation inputs")
                ending = {"stop": existing["stop"], "seed": existing["seed"]}
            elif line.get("reuse_reference"):
                raw, rate = sf.read(SOURCE / "reference.wav", dtype="float64")
                ending = {"stop": "complete", "seed": 43}
            else:
                raw, ending = local.worker.synthesize(prompt, seed, 8)
                rate = local.worker.rate
            attempt_folder = SAVED / "Attempts" / line["id"]
            attempt_folder.mkdir(parents=True, exist_ok=True)
            seed = ending.get("seed", seed)
            take = attempt_folder / f"seed-{seed}.wav"
            sf.write(take, raw, rate, subtype="PCM_16")
            record = {"id": line["id"], "cue": line["cue"], "text": line["text"], "spoken": text, "prompt": prompt,
                      "seed": ending.get("seed", seed), "fingerprint": fingerprint, "reference_sha256": MANIFEST["reference_sha256"],
                      "model_sha256": MANIFEST["model_sha256"], "stop": ending.get("stop"), "raw_seconds": len(raw)/rate,
                      "elapsed_seconds": time.perf_counter() - start}
            try:
                if ending.get("stop") != "complete" or not len(raw) or not np.isfinite(raw).all():
                    raise ValueError("generation did not complete")
                trimmed, _, _ = trim_silence(raw, rate)
                duration = len(trimmed) / rate
                maximum = 2.3 if line.get("nonverbal") else min(7.5, 1.2 + len(text) * .25)
                if not .08 <= duration <= maximum:
                    raise ValueError(f"unexpected vocal duration: {duration:.3f}")
                transcript = recognizer.transcribe(trimmed, rate)
                record["asr"] = transcript.get("text", "")
                normalized = normalize_text(record["asr"])
                if line.get("require") and not all(any(normalize_text(word) in normalized for word in group) for group in line["require"]):
                    raise ValueError("required words absent from automatic transcript")
                if line.get("nonverbal") and len(normalized) > 12:
                    raise ValueError("unexpected speech in a non-verbal take")
                record.update(master(raw, rate, line, output))
                # Preserve the selected raw take in addition to every attempt in Saved.
                source_file.write_bytes(take.read_bytes())
                record.update({"raw_sha256": sha(source_file), "master_sha256": sha(output), "attempts": attempts,
                               "reference_reused": bool(line.get("reuse_reference")), "status": "accepted"})
                metadata.write_text(json.dumps(record, ensure_ascii=False, indent=2), encoding="utf-8")
                take.with_suffix(".json").write_text(json.dumps(record, ensure_ascii=False, indent=2), encoding="utf-8")
                print(json.dumps({"accepted": line["id"], "seed": record["seed"], "seconds": round(record["seconds"], 3), "asr": record["asr"]}, ensure_ascii=False), flush=True)
                return True
            except ValueError as exc:
                record["rejected"] = str(exc)
                attempts.append(record)
                take.with_suffix(".json").write_text(json.dumps(record, ensure_ascii=False, indent=2), encoding="utf-8")
                print(json.dumps({"retry": line["id"], "seed": seed, "reason": str(exc), "asr": record.get("asr")}, ensure_ascii=False), flush=True)
        print(json.dumps({"failed": line["id"], "attempts": len(attempts)}, ensure_ascii=False), flush=True)
        return False
    chosen = [(i, line) for i, line in enumerate(MANIFEST["lines"]) if not args.only or line["id"] in args.only]
    try:
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.workers) as pool:
            results = list(pool.map(process, chosen))
    finally:
        for worker in workers:
            worker.close()
        recognizer.close()
    if not all(results):
        raise SystemExit("Some lines need another take; see Saved/Audio/NoxVoice/Attempts.")
    if not args.only:
        catalog()


if __name__ == "__main__":
    main()
