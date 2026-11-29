"""Recorded-material recipes. Timing and speed describe physical excerpts, not oscillators."""
from dataclasses import dataclass
from pathlib import Path
import numpy as np
from scipy import signal
from recorded_foley import recording, RATE

HERE=Path(__file__).resolve().parent

@dataclass(frozen=True)
class Layer:
    source: str
    at: float=0.
    gain: float=.7
    start: float=0.
    seconds: float | None=None
    speed: float=1.
    highpass: float=0.
    lowpass: float=0.
    fade: float=.022
    end_speed: float | None=None
    streak: bool=False

@dataclass(frozen=True)
class Cue:
    peak: float
    layers: tuple[Layer,...]
    tail: float=.006

def excerpt(layer):
    if layer.speed<=0 or (layer.end_speed is not None and layer.end_speed<=0):
        raise ValueError("Recorded playback speed must be positive")
    source=recording(HERE/layer.source)
    start=round(layer.start*RATE)
    if start<0 or start>=len(source): raise ValueError(f"Invalid excerpt start: {layer}")
    count=len(source)-start if layer.seconds is None else min(len(source)-start,round(layer.seconds*RATE))
    if count<=0: raise ValueError(f"Empty recorded excerpt: {layer}")
    end=layer.speed if layer.end_speed is None else layer.end_speed
    output=max(1,round(count/((layer.speed+end)*.5)))
    t=np.arange(output,dtype=float)
    address=start+layer.speed*t+.5*(end-layer.speed)*t*t/max(1,output-1)
    audio=np.interp(address,np.arange(len(source)),source)
    for kind,hz in (("highpass",layer.highpass),("lowpass",layer.lowpass)):
        if hz: audio=signal.sosfilt(signal.butter(2,hz,kind,fs=RATE,output="sos"),audio)
    attack=min(24,output)
    audio[:attack]*=np.linspace(0,1,attack)
    release=min(max(1,round(layer.fade*RATE)),output)
    audio[-release:]*=np.linspace(1,0,release)
    return audio*layer.gain

def render(cue,part="all"):
    frames=[(layer,excerpt(layer)) for layer in cue.layers]
    size=max(round(layer.at*RATE)+len(samples) for layer,samples in frames)+round(cue.tail*RATE)
    full=np.zeros(size)
    chosen=np.zeros(size)
    for layer,samples in frames:
        at=round(layer.at*RATE)
        if at<0: raise ValueError("A recorded action cannot start before its event")
        full[at:at+len(samples)]+=samples
        if part=="all" or (part=="body" and not layer.streak) or (part=="resonance" and layer.streak):
            chosen[at:at+len(samples)]+=samples
    peak=np.max(np.abs(full))
    if peak<=0 or not 0<cue.peak<1: raise ValueError("Silent recording or invalid peak")
    # Both kill parts use exactly the same gain, preserving the authored balance.
    return chosen*(cue.peak/peak)

def pcm(cue,part="all"):
    return np.rint(render(cue,part)*32767).astype("<i2")
