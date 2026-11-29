# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "scipy"]
# ///
"""Mix recorded street and subway footfalls into Mapwar's three movement gaits."""

from pathlib import Path

from Audio.recorded_foley import Mix

FLOOR = Path(__file__).resolve().parent / "Audio" / "Footsteps" / "Recordings"


def foot(source, take):
    return FLOOR / f"{source}_{take}.wav"


def prepare_sounds(out):
    for take in range(1, 5):
        subway_lead = (.076, 0, .044, 0)[take-1]
        # Cue the sole at contact. Use the brighter shoe scuff for the release.
        walk = Mix(.15)
        sole = FLOOR.parent / f"footstep_concrete_{take-1:03d}.wav"
        walk.add(sole, .94, highpass=105)
        walk.add(foot("subway", take), .20, .008, start=subway_lead, speed=1.33,
                 highpass=500, length=.115, fade=.030)
        walk.save(out / f"step_{take}.wav", .38)

        run = Mix(.226)
        # Cue the foot contact at the game event; retain the short approach
        # and scuff, trimmed from the longer field recording on each take.
        run_lead = (.064, .073, .059, .069)[take-1]
        run.add(foot("run", take), .94, start=run_lead, speed=1.14, highpass=65)
        run.add(foot("pavement", take), .28, .004, speed=1.29, highpass=260, length=.15)
        run.save(out / f"step_run_{take}.wav", .48)

        crouch = Mix(.26)
        crouch.add(foot("subway", take), .69, start=subway_lead, speed=1.08, highpass=120, lowpass=3600)
        crouch.add(foot("pavement", take), .31, .017, start=.043, highpass=400, lowpass=4250)
        crouch.save(out / f"step_crouch_{take}.wav", .27)

    landing = Mix(.38)
    landing.add(foot("run", 2), .88, start=.073, speed=.91, highpass=53)
    landing.add(foot("run", 4), .71, .039, start=.069, speed=1.05, highpass=92)
    landing.add(foot("subway", 3), .38, .079, start=.035, speed=.91, highpass=390)
    landing.save(out / "landing.wav", .65)


if __name__ == "__main__":
    prepare_sounds(Path(__file__).resolve().parents[1] / "Content" / "District")
