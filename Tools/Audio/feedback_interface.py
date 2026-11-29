"""Recorded switches, latches and hand percussion for menus and match results."""

from feedback_recipe import Cue, Layer


INTERFACE = {
    # One small press: the hollow plastic housing is louder than the switch inside it.
    "ui_select": Cue(.19, (
        Layer("Foley/Recordings/shell_tap.wav", gain=.72, start=.010, seconds=.086, highpass=110),
        Layer("Foley/toy_latch.wav", at=.007, gain=.32, start=.076, seconds=.058,
              speed=.96, lowpass=4800, fade=.015),
    )),
    # A short travel and a distinct, firmer stop at the bottom of the stroke.
    "ui_confirm": Cue(.31, (
        Layer("Foley/Recordings/fore_end.wav", gain=.37, start=.018, seconds=.068, lowpass=3700),
        Layer("Foley/Recordings/latch_seat.wav", at=.057, gain=.76, start=.043, seconds=.166, lowpass=5100),
        Layer("Footsteps/impactWood_light_002.wav", at=.069, gain=.47, seconds=.107),
    )),
    # Lift the detent, then release it into the hand without a hard landing.
    "ui_back": Cue(.25, (
        Layer("Foley/Recordings/latch_pull.wav", gain=.59, start=.009, seconds=.130, speed=.91, lowpass=4400),
        Layer("Foley/Recordings/shell_tap.wav", at=.068, gain=.35, start=.030, seconds=.094,
              speed=.86, lowpass=2100),
    )),
    "ui_reject": Cue(.32, (
        Layer("Footsteps/impactWood_light_000.wav", gain=.70, seconds=.096, speed=.88),
        Layer("Foley/body_2.wav", at=.087, gain=.75, seconds=.177, speed=.92, lowpass=1800),
        Layer("Foley/Recordings/bolt_pull.wav", at=.091, gain=.23, start=.037, seconds=.046,
              lowpass=3200, fade=.012),
    )),

    # Two contacts mating: the locating edge finds its slot before the clip closes.
    "connected": Cue(.37, (
        Layer("Foley/Recordings/shell_tap.wav", gain=.55, start=.010, seconds=.122),
        Layer("Foley/Recordings/latch_seat.wav", at=.098, gain=.76, start=.025, seconds=.205, speed=.94),
        Layer("Foley/clasp.wav", at=.123, gain=.24, start=.133, seconds=.052, lowpass=6600),
    )),
    "disconnected": Cue(.36, (
        Layer("Foley/toy_spring.wav", gain=.41, seconds=.108, speed=.91, lowpass=4300),
        Layer("Foley/Recordings/fore_end.wav", at=.061, gain=.68, start=.115, seconds=.211,
              speed=.94, lowpass=4200),
        Layer("Foley/body_4.wav", at=.224, gain=.35, start=.006, seconds=.128, lowpass=1300),
    )),
    "ready": Cue(.32, (
        Layer("Footsteps/impactWood_light_000.wav", gain=.67, seconds=.116, speed=1.04),
        Layer("Foley/scrap.wav", at=.003, gain=.41, start=.022, seconds=.278, highpass=310, lowpass=5100, fade=.058),
    )),

    # Two rim taps lead into a downbeat on the plastic basin.
    "match_start": Cue(.52, (
        Layer("Footsteps/impactWood_light_002.wav", gain=.55, seconds=.119),
        Layer("Footsteps/impactWood_light_000.wav", at=.107, gain=.67, seconds=.122),
        Layer("Foley/Recordings/cavity_2.wav", at=.286, gain=.90, seconds=.330, highpass=52),
        Layer("Foley/Recordings/shell_tap.wav", at=.290, gain=.39, start=.009, seconds=.139),
    )),
    # Hand slaps build in a loose rhythm; a piece of struck scrap rings across the final accent.
    "victory": Cue(.58, (
        Layer("Foley/body_2.wav", gain=.61, seconds=.195, highpass=68),
        Layer("Foley/body_1.wav", at=.111, gain=.52, seconds=.173, speed=1.04),
        Layer("Foley/Recordings/cavity_4.wav", at=.300, gain=.70, seconds=.246),
        Layer("Foley/body_4.wav", at=.383, gain=.88, seconds=.233),
        Layer("Foley/scrap.wav", at=.388, gain=.43, seconds=.423, highpass=290, lowpass=5600, fade=.075),
    )),
    # A weight scuffs the ground and settles. Keep the actual low decay on the second impact.
    "defeat": Cue(.48, (
        Layer("Footsteps/Recordings/pavement_4.wav", gain=.39, start=.004, seconds=.193,
              speed=.87, lowpass=2500),
        Layer("Foley/Recordings/cavity_3.wav", at=.046, gain=.70, seconds=.290, speed=.88, lowpass=2300),
        Layer("Foley/body_3.wav", at=.253, gain=.84, seconds=.275, speed=.82, lowpass=1650, fade=.065),
    )),
    "draw": Cue(.43, (
        Layer("Foley/Recordings/cavity_1.wav", gain=.72, seconds=.203, highpass=75),
        Layer("Footsteps/impactWood_light_002.wav", at=.003, gain=.29, seconds=.092),
        Layer("Foley/Recordings/cavity_4.wav", at=.202, gain=.72, seconds=.239, highpass=75),
        Layer("Footsteps/impactWood_light_000.wav", at=.205, gain=.29, seconds=.100),
    )),
    "search_found": Cue(.29, (
        Layer("Foley/Recordings/bamboo.wav", gain=.13, start=.062, seconds=.118, highpass=190),
        Layer("Foley/Recordings/shell_tap.wav", at=.074, gain=.25, start=.029, seconds=.085, speed=1.08),
        Layer("Foley/Recordings/cavity_1.wav", at=.078, gain=1.12, start=.119, seconds=.221,
              highpass=100, fade=.043),
    )),
    "task_complete": Cue(.40, (
        Layer("Foley/body_1.wav", gain=.52, start=.007, seconds=.162, lowpass=2400),
        Layer("Footsteps/impactWood_light_002.wav", at=.110, gain=.70, seconds=.167),
        Layer("Foley/Recordings/cavity_2.wav", at=.113, gain=.55, start=.006, seconds=.313, highpass=85),
        Layer("Foley/Recordings/latch_seat.wav", at=.117, gain=.28, start=.046, seconds=.102, lowpass=4600),
    )),
}
