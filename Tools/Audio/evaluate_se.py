# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy>=1.26,<3", "scipy>=1.12,<2", "pyloudnorm==0.1.1"]
# ///
"""Compare Mapwar SE exports at matched loudness using repeatable dry firing sequences.

uv run Tools/Audio/evaluate_se.py --candidate-dir path/to/edited/wavs --output report.json
Candidate folders can contain just the changed assets. --trial-eq runs a reproducible
3.6 kHz bell cut on the machine gun and gatling takes. The optional --capture
measures a real UE master recording separately from the isolated firing sequences.
"""

import argparse
import json
import math
import random
import re
import warnings
from pathlib import Path

import numpy as np
import pyloudnorm as pyln
from scipy import signal
from scipy.io import wavfile


ROOT = Path(__file__).resolve().parents[2]
RATE = 48000


def shot_names(slot):
    return tuple(f"weapon_{slot.lower()}_{n}" for n in range(1, 5))


def read_audio(path):
    with warnings.catch_warnings():
        # REAPER exports include project metadata chunks that scipy skips.
        warnings.filterwarnings("ignore", message="Chunk \\(non-data\\) not understood.*",
                                category=wavfile.WavFileWarning)
        rate, source = wavfile.read(path)
    x = source.astype(np.float64)
    if source.dtype.kind == "i":
        x /= -float(np.iinfo(source.dtype).min)
    elif source.dtype == np.uint8:
        x = (x - 128) / 128
    elif source.dtype.kind != "f":
        raise ValueError(f"Unsupported WAV encoding in {path}")
    if rate < 16000 or not x.size or not np.isfinite(x).all() or not np.any(x):
        raise ValueError(f"Missing, silent or invalid audio in {path}")
    if rate != RATE:
        common = math.gcd(rate, RATE)
        x = signal.resample_poly(x, RATE // common, rate // common, axis=0)
    return x


def db(power):
    return 10 * math.log10(max(float(power), 1e-15))


def levels(x, meter):
    # Pad short one-shots to the BS.1770 meter's minimum block size.
    padded = np.pad(x, [(0, max(0, RATE // 2 - len(x)))] + [(0, 0)] * (x.ndim - 1))
    loudness = meter.integrated_loudness(padded)
    if not np.isfinite(loudness):
        raise ValueError("Signal below loudness gate; cannot compare at matched loudness")
    upper_mid = signal.sosfilt(UPPER_MID, x, axis=0)
    peak = np.max(np.abs(signal.resample_poly(x, 4, 1, axis=0)))
    return {"lufs": float(loudness), "peak4x_dbfs": db(peak**2),
            "upper_mid_rms_dbfs": db(np.mean(upper_mid**2))}


UPPER_MID = signal.butter(4, (2500, 6000), btype="bandpass", fs=RATE, output="sos")


def trial_eq(x):
    # Peaking biquad, -3 dB at 3.6 kHz, Q=1. Fixed coefficients for all four takes.
    omega = 2 * np.pi * 3600 / RATE
    alpha = np.sin(omega) / 2
    gain = 10 ** (-3 / 40)
    middle = -2 * np.cos(omega)
    return signal.lfilter([1 + alpha * gain, middle, 1 - alpha * gain],
                          [1 + alpha / gain, middle, 1 - alpha / gain], x)


def catalog():
    header = (ROOT / "Source/Mapwar/ToyWeapons.h").read_text(encoding="utf-8")
    slots = re.search(r"enum class Weapon\s*\{([^}]+)\}", header)[1].split(",")
    rows = re.findall(r'\{\s*"([^"]+)"\s*,\s*"[^"]+"\s*,\s*\d+\s*,\s*([\d.]+)f\s*,', header)
    return [(slot.strip(), name, float(interval)) for slot, (name, interval)
            in zip(slots, rows, strict=True)]


def burst(bank, slot, interval):
    # Four seconds from the first attack in open space. No chimes, impacts or wall returns.
    starts = np.rint(np.arange(0, 4, interval) * RATE).astype(int)
    rng = random.Random(712)
    previous = None
    takes = []
    shots = shot_names(slot)
    for _ in starts:
        previous = rng.choice([key for key in shots if key != previous])
        takes.append(bank[previous])
    x = np.zeros(max(s + len(t) for s, t in zip(starts, takes)))
    for start, take in zip(starts, takes):
        x[start:start + len(take)] += take
    return x, starts


def burst_metrics(bank, slot, interval, meter):
    x, starts = burst(bank, slot, interval)
    result = levels(x, meter)
    # Compare the first 25 ms of each attack with the preceding 25 ms of the active burst.
    # Sparse weapons can have silence between shots, so only report this for rapid fire.
    if interval <= .15:
        window = round(.025 * RATE)
        after = np.mean([np.mean(x[s:s + window] ** 2) for s in starts[1:]])
        before = np.mean([np.mean(x[s - window:s] ** 2) for s in starts[1:]])
        result["attack_contrast_db"] = db(after) - db(before)
    return result


def compare(base, edited):
    match = base["lufs"] - edited["lufs"]
    return {"candidate_gain_to_match_db": match,
            "upper_mid_delta_matched_db": edited["upper_mid_rms_dbfs"] + match - base["upper_mid_rms_dbfs"],
            "peak_delta_matched_db": edited["peak4x_dbfs"] + match - base["peak4x_dbfs"],
            **({"attack_contrast_delta_db": edited["attack_contrast_db"] - base["attack_contrast_db"]}
               if "attack_contrast_db" in base else {})}


def assess_rapid_fire(bursts):
    """A working mix target for reducing upper-mid bite while retaining distinct attacks."""
    results = {}
    for slot in ("MachineGun", "Gatling"):
        row = bursts[slot]
        change = row["comparison"]
        matched_peak = row["candidate"]["peak4x_dbfs"] + change["candidate_gain_to_match_db"]
        results[slot] = {
            "moderate_upper_mid_cut": -4 <= change["upper_mid_delta_matched_db"] <= -1,
            "attack_retained": change["attack_contrast_delta_db"] >= -1,
            "peak_controlled": (max(row["candidate"]["peak4x_dbfs"], matched_peak) < 0
                                and change["peak_delta_matched_db"] <= .5),
        }
    return {"target": "At matched loudness: 1–4 dB less 2.5–6 kHz, at most 1 dB less attack "
                      "contrast, at most 0.5 dB more peak; raw and matched peaks below 0 dBFS.",
            "checks": results, "meets_mix_target": all(all(v.values()) for v in results.values())}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, default=ROOT / "Content/District")
    choice = parser.add_mutually_exclusive_group()
    choice.add_argument("--candidate-dir", type=Path)
    choice.add_argument("--trial-eq", action="store_true")
    parser.add_argument("--capture", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    meter = pyln.Meter(RATE)
    cues = (ROOT / "Source/Mapwar/GameAudio.h").read_text(encoding="utf-8")
    bank_names = re.findall(r'"([^"]+)"', re.search(r'\bnames\[\]\s*=\s*\{([^}]+)\}', cues)[1])
    slots = catalog()
    legacy = not any(args.assets.glob("weapon_*.wav")) and (args.assets / "pulse_shot.wav").is_file()
    base = {}
    for key in bank_names:
        source = "pulse_impact" if legacy and key.endswith("_blast") else key
        if key.startswith("weapon_hit_confirm") and not (args.assets / f"{key}.wav").is_file():
            source = "weapon_hit_confirm" if (args.assets / "weapon_hit_confirm.wav").is_file() else "chime"
        if key == "weapon_surface_strike" and not (args.assets / f"{key}.wav").is_file():
            source = "pulse_impact"
        base[key] = read_audio(args.assets / f"{source}.wav")
    for slot, _, _ in slots:
        for i, key in enumerate(shot_names(slot), start=1):
            if legacy and slot == "Spade":
                base[key] = base["weapon_surface_strike"] * .44
            else:
                source = ("pulse_shot" if i == 1 else f"pulse_shot_{i}") if legacy else key
                base[key] = read_audio(args.assets / f"{source}.wav")
    candidate = None
    if args.candidate_dir:
        changed = {key: read_audio(args.candidate_dir / f"{key}.wav") for key in base
                   if (args.candidate_dir / f"{key}.wav").is_file()}
        if not changed:
            parser.error("candidate directory contains no recognized SE WAVs")
        candidate = {**base, **changed}
    elif args.trial_eq:
        candidate = {**base, **{key: trial_eq(base[key]) for slot in ("MachineGun", "Gatling") for key in shot_names(slot)}}
    if any(x.ndim != 1 for bank in (base, candidate or base) for x in bank.values()):
        parser.error("in-game spatial SE assets must be mono; --capture also accepts stereo")
    if candidate is not None:
        # Match the measurement windows. Appending silence must not win an RMS comparison.
        for key in base:
            length = max(len(base[key]), len(candidate[key]))
            base[key] = np.pad(base[key], (0, length - len(base[key])))
            candidate[key] = np.pad(candidate[key], (0, length - len(candidate[key])))

    def entry(measure):
        baseline = measure(base)
        row = {"baseline": baseline}
        if candidate is not None:
            edited = measure(candidate)
            row.update(candidate=edited, comparison=compare(baseline, edited))
        return row

    report = {
        "conditions": {"dry_seconds_from_first_attack": 4, "seed": 712, "sample_rate": RATE,
                       "upper_mid_band_hz": [2500, 6000], "assets": str(args.assets),
                       "candidate": "bell -3 dB, 3600 Hz, Q=1 on rapid fire takes" if args.trial_eq
                       else str(args.candidate_dir) if args.candidate_dir else None},
        "single": {key: entry(lambda bank: levels(bank[key], meter)) for key in base},
        "burst": {slot: {"name": name, "interval_s": interval,
                         **entry(lambda bank: burst_metrics(bank, slot, interval, meter))}
                  for slot, name, interval in slots},
    }
    if args.capture:
        report["ue_master"] = {"file": str(args.capture), **levels(read_audio(args.capture), meter)}
    if candidate is not None:
        report["rapid_fire_assessment"] = assess_rapid_fire(report["burst"])
    output = json.dumps(report, ensure_ascii=False, indent=2, allow_nan=False)
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(output + "\n", encoding="utf-8")
    else:
        print(output)


if __name__ == "__main__":
    main()
