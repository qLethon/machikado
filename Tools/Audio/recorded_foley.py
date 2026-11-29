"""Offline mixing of mono Foley recordings for the Unreal sound bank."""

from functools import lru_cache
from math import gcd

import numpy as np
from scipy import signal
from scipy.io import wavfile

RATE = 48000


@lru_cache(maxsize=None)
def recording(path):
    rate, pcm = wavfile.read(path)
    x = pcm.astype(float) / 32768
    if x.ndim == 2:
        x = x.mean(axis=1)
    if rate != RATE:
        divisor = gcd(rate, RATE)
        x = signal.resample_poly(x, RATE // divisor, rate // divisor)
    return x / max(.01, np.max(np.abs(x)))


class Mix:
    def __init__(self, seconds):
        self.samples = np.zeros(round(seconds * RATE))

    def add(self, path, gain, at=0, *, start=0, speed=1, length=None, highpass=0, lowpass=0, fade=.022):
        source = recording(path)
        offset = round(at * RATE)
        count = min(len(self.samples) - offset, int((len(source) - start*RATE) / speed))
        if length is not None:
            count = min(count, round(length * RATE))
        if count <= 0:
            return
        x = np.interp(start*RATE + np.arange(count)*speed, np.arange(len(source)), source)
        for kind, hz in (("highpass", highpass), ("lowpass", lowpass)):
            if hz:
                x = signal.sosfilt(signal.butter(2, hz, kind, fs=RATE, output="sos"), x)
        attack = min(24, count)
        x[:attack] *= np.linspace(0, 1, attack)
        release = min(max(1, round(fade*RATE)), count)
        x[-release:] *= np.linspace(1, 0, release)
        self.samples[offset:offset+count] += gain*x

    def save(self, path, peak):
        # Use gain only, preserving the crest and recorded decay of each event.
        scale = 32767 * peak / np.max(np.abs(self.samples))
        wavfile.write(path, RATE, np.rint(self.samples * scale).astype("<i2"))
