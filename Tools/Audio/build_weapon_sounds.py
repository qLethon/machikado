# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "scipy"]
# ///
"""Build the toy armory from recorded reports, mechanisms and resonant objects."""

from pathlib import Path

import numpy as np
from scipy import signal

from recorded_foley import Mix, RATE

HERE = Path(__file__).resolve().parent
FOLEY = HERE / "Foley"
FIELD = FOLEY / "Recordings"
OUT = HERE.parents[1] / "Content" / "District"
WEAPONS = ("spade", "machinegun", "shotgun", "rifle", "gatling", "bazooka", "grenade")


def field(name):
    return FIELD / (name + ".wav")


def prop(name):
    return FOLEY / (name + ".wav")


def attack(weapon, take):
    # Keep the original air movement through the mic, mechanism and outdoor
    # decay. The automatic banks have short tails that overlap on the next shot.
    lengths = dict(spade=.34, machinegun=.24, shotgun=.61, rifle=.76,
                   gatling=.225, bazooka=.57, grenade=.39)
    mix = Mix(lengths[weapon])
    speed = (1., 1.037, .975, 1.016)[take-1]
    thud = prop(f"body_{take}")
    cavity = field(f"cavity_{take}")
    distant = field(f"range_{take}")
    if weapon == "spade":
        # Use the recorded swing's volume envelope to time a soft rush of air.
        mix.add(field("bamboo"), 1., speed=1.08*speed, highpass=90)
        window = np.hanning(round(.024 * RATE))
        envelope = np.sqrt(np.convolve(mix.samples**2, window / window.sum(), mode="same"))
        air = np.random.default_rng(take).standard_normal(len(envelope))
        band = signal.butter(2, (110, 760), btype="bandpass", fs=RATE, output="sos")
        air = signal.sosfilt(band, air)
        mix.samples = envelope * air / np.sqrt(np.mean(air**2))
        mix.add(thud, .18, .144, speed=.87, lowpass=2700)
        # Shelve the bass in both the air rush and the later thud.
        low = signal.butter(1, 365, btype="lowpass", fs=RATE, output="sos")
        mix.samples -= .54 * signal.sosfilt(low, mix.samples)
    elif weapon == "machinegun":
        mix.add(field(f"sidearm_{take}"), .91, speed=1.19, highpass=70, length=.18, fade=.060)
        mix.add(distant, .33, .009, speed=1.09, length=.20, lowpass=3600, fade=.095)
        mix.add(field("bolt_pull"), .22, .027, speed=1.34*speed, highpass=750, length=.081)
    elif weapon == "shotgun":
        mix.add(distant, .83, speed=.94, length=.40, fade=.12)
        mix.add(field("pellet_report"), .77, .005, speed=1.16*speed, length=.33, lowpass=5000, fade=.12)
        mix.add(field("fore_end"), .56, .235, speed=1.07*speed)
    elif weapon == "rifle":
        mix.add(field(f"long_report_{take}"), .97, speed=1.02, highpass=52, fade=.15)
        mix.add(distant, .38, .002, speed=1.29, length=.25, highpass=1000, fade=.10)
        mix.add(field("bolt_return"), .26, .32, start=.12, speed=1.27*speed)
    elif weapon == "gatling":
        mix.add(field(f"carbine_{take}"), .88, speed=1.22, highpass=88, length=.16, fade=.065)
        mix.add(distant, .27, .007, start=.011, speed=.98, length=.19, lowpass=2100, fade=.10)
        mix.add(field("bolt_return"), .47, .021, start=.08, speed=1.58*speed, length=.117, highpass=500)
        mix.add(prop("toy_spring"), .26, .045, speed=.97*speed, length=.095)
    elif weapon == "bazooka":
        mix.add(field("lift"), .95, speed=1.17*speed, highpass=55, length=.48, fade=.105)
        mix.add(distant, .54, speed=.82, length=.23, lowpass=1900, fade=.082)
        mix.add(field("bamboo"), .33, .038, speed=.84*speed)
        mix.add(field("latch_seat"), .25, .143, speed=.85)
    else:
        mix.add(cavity, .93, speed=.92*speed, highpass=65)
        mix.add(prop("balloon_pop"), .57, .002, speed=.83, length=.13, lowpass=3000)
        mix.add(field("lift"), .38, .013, start=.02, speed=1.49, length=.21, fade=.09)
        mix.add(field("fore_end"), .36, .104, start=.166, speed=1.22, length=.12)
    return mix


# Each sequence preserves a real mechanism's contact, travel and stop. The
# final engagement lands inside its weapon's in-game draw animation.
DRAWS = {
    "spade": (("bamboo", .34, 0, .058, 1.42), ("bolt_pull", .50, .038, 0, 1.22),
              ("shell_tap", .35, .114, 0, .92)),
    "machinegun": (("latch_pull", .64, 0, 0, 1.13), ("bolt_return", .82, .070, .123, 1.18)),
    "shotgun": (("latch_pull", .44, 0, 0, .92), ("fore_end", .91, .042, 0, 1.11)),
    "rifle": (("bolt_pull", .63, 0, 0, .91), ("bolt_return", .83, .135, 0, 1.05)),
    "gatling": (("fore_end", .53, 0, .027, .82), ("bolt_pull", .46, .11, 0, 1.22),
                ("latch_seat", .84, .275, 0, .83)),
    "bazooka": (("latch_pull", .73, 0, 0, .77), ("bolt_return", .68, .144, .123, .78),
                ("cavity_2", .29, .297, 0, .8)),
    "grenade": (("bolt_pull", .51, 0, 0, 1.27), ("latch_seat", .80, .103, 0, 1.10),
                ("shell_tap", .33, .220, 0, .79))
}


def received_hit():
    # A muffled body impact at the listener, followed by the shorter crack of the toy shell.
    mix = Mix(.26)
    mix.add(prop("body_2"), 1., speed=.70, lowpass=1550)
    mix.add(field("cavity_3"), .66, .009, speed=.78, highpass=130, lowpass=3000, length=.16)
    mix.add(prop("scrap"), .22, .027, start=.035, speed=.80, highpass=600, lowpass=2500, length=.15)
    mix.save(OUT / "weapon_damage_received.wav", .86)


def light_swings():
    for take, speed in enumerate((1.42, 1.50, 1.38, 1.46), start=1):
        mix = Mix(.17)
        mix.add(field("bamboo"), 1., start=.029, speed=speed, highpass=630, lowpass=5400, fade=.062)
        mix.save(OUT / f"weapon_spade_light_{take}.wav", .31)


def build():
    received_hit()
    light_swings()
    peaks = (.40, .70, .84, .84, .65, .77, .64)
    for weapon, peak in zip(WEAPONS, peaks, strict=True):
        for take in range(1, 5):
            attack(weapon,take).save(OUT / f"weapon_{weapon}_{take}.wav", peak)
        draw = Mix(.51 if weapon != "spade" else .22)
        for name, gain, time, start, speed in DRAWS[weapon]:
            draw.add(field(name), gain, time, start=start, speed=speed, highpass=110)
        draw.save(OUT / f"weapon_{weapon}_draw.wav", .38 if weapon == "spade" else .47)

    # The reflected sound is the weapon's own recorded report. Trim the near
    # hardware and soften the reflection; the game computes its wall delay.
    returns = {
        "machinegun": ("sidearm_2", .049, 1.12), "shotgun": ("pellet_report", .096, 1.04),
        "rifle": ("long_report_2", .063, .93), "gatling": ("carbine_2", .048, 1.18),
        "bazooka": ("lift", .093, .92), "grenade": ("cavity_3", .030, .85)
    }
    for weapon, (source, start, speed) in returns.items():
        echo = Mix(.34)
        echo.add(field(source), 1, start=start, speed=speed, highpass=160, lowpass=3900, fade=.095)
        echo.save(OUT / f"weapon_{weapon}_return.wav", .46)

    for name, take, speed, length in [("rocket", 3, .66, 1.04), ("grenade", 1, .91, .74)]:
        blast = Mix(length)
        blast.add(field(f"range_{take}"), .91, speed=speed, highpass=50, fade=.17)
        blast.add(field(f"long_report_{take}"), .59, .017, speed=speed*.83, lowpass=3150, fade=.16)
        blast.add(field("lift"), .43, .056, start=.065, speed=speed*.89, lowpass=4700, fade=.16)
        blast.add(prop("scrap"), .24, .104, speed=speed*1.27, length=.26, highpass=720)
        blast.save(OUT / f"weapon_{name}_blast.wav", .83 if name == "rocket" else .78)

    for take in range(1, 5):
        hit = Mix(.17)
        hit.add(prop(f"body_{take}"), .74, speed=1.20, highpass=120)
        hit.add(field(f"cavity_{take}"), .79, .002, speed=1.46, highpass=320, length=.118)
        hit.add(field("shell_tap"), .38, .008 + take*.001, speed=.91 + take*.054, length=.076)
        suffix = "" if take == 1 else f"_{take}"
        hit.save(OUT / f"weapon_hit_confirm{suffix}.wav", .56)

    wall = Mix(.23)
    wall.add(prop("scrap"), .62, start=.034, speed=1.71, highpass=760, length=.19)
    wall.add(field("shell_tap"), .72, speed=1.41)
    wall.add(field("bolt_pull"), .32, .028, start=.018, speed=1.55, highpass=1250)
    wall.save(OUT / "weapon_surface_strike.wav", .52)


if __name__ == "__main__":
    build()
