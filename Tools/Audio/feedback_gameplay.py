"""Recorded contact, movement and decay for Mapwar's in-game feedback."""

from feedback_recipe import Cue, Layer

BODY_1 = "Foley/body_1.wav"
BODY_2 = "Foley/body_2.wav"
BODY_3 = "Foley/body_3.wav"
BODY_4 = "Foley/body_4.wav"
CLASP = "Foley/clasp.wav"
METAL = "Foley/scrap.wav"
SPRING = "Foley/toy_spring.wav"
TOY_LATCH = "Foley/toy_latch.wav"
PULL = "Foley/Recordings/latch_pull.wav"
SEAT = "Foley/Recordings/latch_seat.wav"
RAIL = "Foley/Recordings/fore_end.wav"
BOLT_PULL = "Foley/Recordings/bolt_pull.wav"
BOLT_RETURN = "Foley/Recordings/bolt_return.wav"
WIND = "Foley/Recordings/bamboo.wav"
AIR = "Foley/Recordings/lift.wav"
PLASTIC = "Foley/Recordings/shell_tap.wav"
CASE_1 = "Foley/Recordings/cavity_1.wav"
CASE_2 = "Foley/Recordings/cavity_2.wav"
CASE_3 = "Foley/Recordings/cavity_3.wav"
CASE_4 = "Foley/Recordings/cavity_4.wav"
WOOD_A = "Footsteps/impactWood_light_000.wav"
WOOD_B = "Footsteps/impactWood_light_002.wav"
STEPS = "Footsteps/Recordings/"


GAMEPLAY = {
    # The health case opens, the cap pops out and lightly taps the hollow lid.
    # Ammunition instead rattles along loose metal before its weight lands.
    "health_pickup": Cue(.39, (
        Layer(TOY_LATCH, gain=.38, start=.078, seconds=.034, speed=1.04, highpass=440, lowpass=3600),
        Layer(CASE_4, .020, .80, start=.004, seconds=.094, speed=1.18, highpass=110, lowpass=3200),
        Layer(PLASTIC, .102, .73, start=.013, seconds=.112, speed=1.24, highpass=260, lowpass=4100),
        Layer(CASE_1, .134, .31, start=.018, seconds=.144, speed=1.31, highpass=360, lowpass=2800),
    )),
    "ammo_pickup": Cue(.40, (
        Layer(METAL, gain=.74, start=.070, seconds=.180, speed=1.29, highpass=540, lowpass=5500),
        Layer(BOLT_PULL, .040, .47, start=.041, seconds=.056, speed=1.12, highpass=680, lowpass=4500),
        Layer(CLASP, .090, .42, start=.136, seconds=.044, speed=.89, highpass=850, lowpass=5000),
        Layer(CASE_2, .134, .85, start=.006, seconds=.147, speed=.98, highpass=90, lowpass=2200),
    )),
    "reload_start": Cue(.33, (
        Layer(PULL, gain=.82, start=.016, seconds=.113, speed=.94, highpass=240, lowpass=4800),
        Layer(RAIL, .065, .88, start=.039, seconds=.106, speed=.83, highpass=210, lowpass=4500),
        Layer(BOLT_PULL, .171, .56, start=.021, seconds=.109, speed=.82, highpass=360, lowpass=3500),
        Layer(CASE_1, .209, .25, start=.018, seconds=.110, speed=.89, highpass=180, lowpass=1700),
    )),
    "reload_ready": Cue(.37, (
        Layer(CASE_4, gain=.74, start=.008, seconds=.100, speed=1.02, highpass=120, lowpass=2050),
        Layer(SEAT, .018, .93, start=.052, seconds=.125, speed=1.21, highpass=330, lowpass=4700),
        Layer(BOLT_RETURN, .092, .64, start=.268, seconds=.125, speed=1.13, highpass=650, lowpass=4750),
    )),
    "empty_trigger": Cue(.25, (
        Layer(TOY_LATCH, gain=.87, start=.079, seconds=.029, speed=1.16, highpass=570, lowpass=4350, fade=.007),
        Layer(SPRING, .017, .42, start=.033, seconds=.051, speed=1.24, highpass=1100, lowpass=4100, fade=.012),
        Layer(PLASTIC, .020, .16, start=.017, seconds=.041, speed=.85, highpass=320, lowpass=1700),
    )),
    # Each successive tooth arrives earlier. The sustained scrape is the recording's
    # own chatter, while distinct rail and spring contacts supply the accelerating edge.
    "spin_up": Cue(.34, (
        Layer(RAIL, gain=.70, start=.050, seconds=.081, speed=.87, highpass=170, lowpass=2700),
        Layer(SPRING, .079, .67, start=.002, seconds=.086, speed=.78, end_speed=.98, highpass=480, lowpass=3900),
        Layer(METAL, .117, .79, start=.024, seconds=.331, speed=.79, end_speed=1.48, highpass=300, lowpass=3500, fade=.051),
        Layer(BOLT_PULL, .158, .38, start=.047, seconds=.053, speed=1.24, highpass=500, lowpass=3800),
        Layer(SPRING, .208, .43, start=.021, seconds=.075, speed=1.32, end_speed=1.52, highpass=660, lowpass=4200),
    )),
    # A binding rotor vents air, catches against a stop, then settles against the case.
    "overheat": Cue(.43, (
        Layer(METAL, gain=.77, start=.095, seconds=.286, speed=1.28, end_speed=.67, highpass=420, lowpass=2900, fade=.046),
        Layer(AIR, .007, .83, start=.412, seconds=.260, speed=.96, highpass=850, lowpass=5250, fade=.068),
        Layer(RAIL, .167, .70, start=.184, seconds=.111, speed=.88, highpass=210, lowpass=3400),
        Layer(BODY_1, .196, .63, start=.010, seconds=.126, speed=.78, lowpass=1650),
        Layer(TOY_LATCH, .273, .30, start=.080, seconds=.044, speed=.83, highpass=620, lowpass=3000),
    )),
    "weapon_ready": Cue(.23, (
        Layer(BOLT_RETURN, gain=.78, start=.276, seconds=.065, speed=1.17, highpass=380, lowpass=3200),
        Layer(PLASTIC, .024, .37, start=.013, seconds=.061, speed=1.09, highpass=220, lowpass=2450),
    )),
    # Preserve the impact at every streak level. Only the container's hollow ring
    # and the resonating metal edge move up the scale during playback.
    "kill_confirm": Cue(.62, (
        Layer(TOY_LATCH, gain=.71, start=.080, seconds=.034, speed=1.05, highpass=550, lowpass=4150, fade=.008),
        Layer(BODY_3, .003, 1.10, start=.006, seconds=.105, speed=.98, highpass=75, lowpass=2100),
        Layer(WOOD_A, .011, .66, start=.001, seconds=.111, speed=.97, highpass=95, lowpass=1900),
        Layer(CASE_1, .019, .56, start=.012, seconds=.140, speed=1.12, highpass=315, lowpass=2250, streak=True),
        Layer(METAL, .026, .69, start=.092, seconds=.300, speed=1.04, highpass=530, lowpass=3000, fade=.064, streak=True),
    )),
    "death": Cue(.44, (
        Layer(BODY_2, gain=.83, start=.008, seconds=.117, speed=.91, lowpass=1600),
        Layer(STEPS+"subway_3.wav", .041, .90, start=.045, seconds=.122, speed=.78, highpass=90, lowpass=2500),
        Layer(WOOD_B, .143, .92, start=.001, seconds=.210, speed=.77, highpass=65, lowpass=1400),
        Layer(CASE_3, .154, .69, start=.007, seconds=.188, speed=.76, highpass=65, lowpass=1000),
        Layer(METAL, .195, .35, start=.110, seconds=.209, speed=.72, highpass=420, lowpass=2200, fade=.056),
    )),
    "respawn": Cue(.42, (
        Layer(WIND, gain=.62, start=.035, seconds=.134, speed=.93, highpass=260, lowpass=3050),
        Layer(AIR, .038, .67, start=.255, seconds=.234, speed=1.01, highpass=690, lowpass=4200, fade=.050),
        Layer(STEPS+"run_2.wav", .179, .76, start=.065, seconds=.142, speed=1.02, highpass=95, lowpass=1900),
        Layer(STEPS+"subway_4.wav", .223, .54, start=.008, seconds=.102, speed=1.08, highpass=240, lowpass=2500),
        Layer(SEAT, .271, .42, start=.053, seconds=.090, speed=1.16, highpass=580, lowpass=3650),
    )),
    # Pull the latch out and lift the cell free. Returning it reverses the action:
    # slide the cell along the dock, seat the pack, then engage the small contacts.
    "battery_take": Cue(.45, (
        Layer(PULL, gain=.79, start=.038, seconds=.100, speed=.97, highpass=330, lowpass=4100),
        Layer(RAIL, .034, .68, start=.048, seconds=.102, speed=1.15, highpass=255, lowpass=3600),
        Layer(CASE_2, .108, .84, start=.006, seconds=.156, speed=1.10, highpass=95, lowpass=2450),
        Layer(PLASTIC, .159, .40, start=.014, seconds=.069, speed=1.25, highpass=320, lowpass=2850),
    )),
    "battery_stolen": Cue(.48, (
        Layer(BOLT_PULL, gain=.90, start=.049, seconds=.082, speed=1.19, highpass=330, lowpass=3950),
        Layer(METAL, .007, .50, start=.084, seconds=.303, speed=.96, highpass=620, lowpass=3100, fade=.060),
        Layer(RAIL, .137, .95, start=.189, seconds=.098, speed=1.01, highpass=320, lowpass=4250),
        Layer(BOLT_RETURN, .281, .95, start=.268, seconds=.113, speed=.91, highpass=230, lowpass=4600),
        Layer(BODY_4, .290, .68, start=.008, seconds=.109, speed=.98, highpass=100, lowpass=1950),
    )),
    "battery_drop": Cue(.45, (
        Layer(WOOD_B, gain=.87, start=.001, seconds=.146, speed=.91, lowpass=2500),
        Layer(CASE_3, .004, .91, start=.002, seconds=.156, speed=.82, highpass=75, lowpass=2600),
        Layer(CASE_4, .127, .65, start=.008, seconds=.103, speed=1.01, highpass=160, lowpass=2700),
        Layer(PLASTIC, .204, .42, start=.013, seconds=.069, speed=1.16, highpass=250, lowpass=3000),
        Layer(CLASP, .255, .18, start=.139, seconds=.035, speed=1.07, highpass=620, lowpass=3900),
    )),
    "battery_return": Cue(.45, (
        Layer(CASE_1, gain=.44, start=.005, seconds=.087, speed=.95, highpass=165, lowpass=2300),
        Layer(RAIL, .013, .76, start=.028, seconds=.185, speed=.92, highpass=185, lowpass=3000),
        Layer(SEAT, .177, 1.0, start=.045, seconds=.140, speed=.93, highpass=200, lowpass=3650),
        Layer(BOLT_RETURN, .223, .44, start=.270, seconds=.080, speed=1.14, highpass=690, lowpass=4600),
    )),
    # Home scores throw the scoreboard ratchet through two teeth and strike its
    # metal plate. A point for the other side shuts a heavy stop in two beats.
    "battery_score": Cue(.49, (
        Layer(WOOD_A, gain=.80, start=.002, seconds=.111, speed=1.09, highpass=110, lowpass=2900),
        Layer(SPRING, .073, .66, start=.018, seconds=.092, speed=1.23, highpass=450, lowpass=4250),
        Layer(CASE_4, .163, .92, start=.007, seconds=.153, speed=1.22, highpass=195, lowpass=3400),
        Layer(METAL, .167, .83, start=.084, seconds=.317, speed=1.16, highpass=620, lowpass=4250, fade=.070),
        Layer(CLASP, .183, .32, start=.137, seconds=.040, speed=1.20, highpass=880, lowpass=5700),
    )),
    "enemy_score": Cue(.46, (
        Layer(BODY_1, gain=.81, start=.007, seconds=.122, speed=.84, highpass=80, lowpass=1750),
        Layer(RAIL, .021, .64, start=.134, seconds=.155, speed=.81, highpass=205, lowpass=2550),
        Layer(WOOD_B, .193, .95, start=.001, seconds=.217, speed=.73, highpass=60, lowpass=1420),
        Layer(CASE_2, .201, .74, start=.002, seconds=.172, speed=.70, highpass=64, lowpass=1380),
        Layer(METAL, .234, .28, start=.172, seconds=.175, speed=.79, highpass=510, lowpass=2180, fade=.054),
    )),
    "jump": Cue(.20, (
        Layer(STEPS+"pavement_3.wav", gain=.66, start=.072, seconds=.092, speed=1.03, highpass=155, lowpass=2750),
        Layer(STEPS+"subway_2.wav", .007, .44, start=.096, seconds=.053, speed=1.06, highpass=900, lowpass=3700),
        Layer(WIND, .022, .51, start=.041, seconds=.140, speed=1.12, highpass=350, lowpass=2900, fade=.038),
    )),
    "air_jump": Cue(.33, (
        Layer(TOY_LATCH, gain=.44, start=.078, seconds=.045, speed=1.12, highpass=450, lowpass=4000),
        Layer(SPRING, .007, .82, start=.004, seconds=.116, speed=1.07, highpass=385, lowpass=4070),
        Layer(WIND, .027, .83, start=.018, seconds=.196, speed=1.21, end_speed=1.36, highpass=235, lowpass=3400),
        Layer(AIR, .060, .40, start=.425, seconds=.147, speed=1.20, highpass=960, lowpass=4450, fade=.048),
    )),
    "jump_pad": Cue(.46, (
        Layer(WOOD_A, gain=.59, start=.001, seconds=.113, speed=.82, highpass=88, lowpass=1900),
        Layer(CASE_3, .002, .79, start=.004, seconds=.155, speed=.83, highpass=75, lowpass=2000),
        Layer(SPRING, .030, .89, start=.001, seconds=.168, speed=.82, end_speed=1.12, highpass=285, lowpass=4200),
        Layer(AIR, .055, .94, start=.245, seconds=.347, speed=1.02, end_speed=1.27, highpass=740, lowpass=5100, fade=.072),
        Layer(METAL, .086, .44, start=.040, seconds=.263, speed=1.04, highpass=490, lowpass=3050, fade=.062),
    )),
}
