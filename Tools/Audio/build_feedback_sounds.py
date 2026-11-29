# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "scipy"]
# ///
"""Rebuild feedback from credited recordings, preserving contacts and decay.

uv run Tools/Audio/build_feedback_sounds.py
uv run Tools/Audio/build_feedback_sounds.py --check
Source credits: ThirdParty/MapwarPulseAudio.txt. No synthesized notes are used.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import numpy as np
from scipy import signal
from scipy.io import wavfile
from feedback_recipe import RATE, render, pcm
from feedback_gameplay import GAMEPLAY
from feedback_interface import INTERFACE

ROOT=Path(__file__).resolve().parents[2]
ORDER=("ui_select ui_confirm ui_back ui_reject connected disconnected ready health_pickup ammo_pickup "
       "reload_start reload_ready empty_trigger spin_up overheat weapon_ready kill_confirm death respawn "
       "battery_take battery_stolen battery_drop battery_return battery_score enemy_score match_start "
       "victory defeat draw search_found task_complete jump air_jump jump_pad").split()
RECIPES={**GAMEPLAY,**INTERFACE}
CUES={name:RECIPES[name] for name in ORDER}

def assets():
    for name,cue in CUES.items():
        yield "feedback_"+name,cue,"body" if name=="kill_confirm" else "all"
    yield "feedback_kill_resonance",CUES["kill_confirm"],"resonance"

def check(output):
    header=(ROOT/"Source/Mapwar/GameAudio.h").read_text(encoding="utf-8")
    section=header.split("feedbackNames[] = {",1)[1].split("};",1)[0]
    registered=re.findall(r'"(feedback_\w+)"',section)
    expected=[name for name,_,_ in assets()]
    if registered!=expected: raise ValueError("The feedback asset order differs from the game's bank")
    if set(expected)!={p.stem for p in output.glob("feedback_*.wav")}:
        raise ValueError("The generated WAV bank contains missing or extra sounds")
    if len(CUES)!=33 or set(GAMEPLAY)&set(INTERFACE): raise ValueError("Duplicate or missing public sound recipes")
    kill=CUES["kill_confirm"]
    if not any(x.streak for x in kill.layers) or not any(not x.streak for x in kill.layers):
        raise ValueError("Kill feedback needs a fixed impact and independently pitched recorded resonance")
    for name,cue,part in assets():
        rate,audio=wavfile.read(output/(name+".wav"))
        if rate!=RATE or audio.dtype!=np.int16 or audio.ndim!=1 or not np.any(audio):
            raise ValueError(f"Invalid mono PCM recording: {name}")
        if not np.array_equal(audio,pcm(cue,part)): raise ValueError(f"Non-reproducible sound: {name}")
        if np.max(np.abs(audio.astype(np.int32)))>=32767: raise ValueError(f"Clipped sound: {name}")

def metrics(output):
    result={}
    for name,cue,part in assets():
        rate,pcm_data=wavfile.read(output/(name+".wav"));audio=pcm_data.astype(float)/32768
        peak=float(np.max(np.abs(audio)))
        result[name]={"seconds":len(audio)/rate,"peak_dbfs":float(20*np.log10(max(1e-12,peak))),
            "true_peak_dbtp":float(20*np.log10(max(1e-12,np.max(np.abs(signal.resample_poly(audio,4,1)))))),
            "rms_dbfs":float(10*np.log10(max(1e-12,np.mean(audio*audio)))),
            "sha256":hashlib.sha256((output/(name+".wav")).read_bytes()).hexdigest(),
            "part":part,"recorded_layers":[vars(layer) for layer in cue.layers if part=="all" or layer.streak==(part=="resonance")]}
    return result

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output",type=Path,default=ROOT/"Content/District")
    parser.add_argument("--check",action="store_true")
    parser.add_argument("--report",type=Path)
    args=parser.parse_args()
    args.output.mkdir(parents=True,exist_ok=True)
    if not args.check:
        for name,cue,part in assets(): wavfile.write(args.output/(name+".wav"),RATE,pcm(cue,part))
    check(args.output)
    if args.report: args.report.write_text(json.dumps(metrics(args.output),indent=2),encoding="utf-8")
    print(f"Verified {len(CUES)} physical feedback actions and one separately pitched recorded kill resonance")
