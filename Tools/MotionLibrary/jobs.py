"""Generate the acting directions shared by the two text-to-motion engines."""
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent
jobs = json.loads((HERE / "performances.json").read_text(encoding="utf8"))
holds = {
    "Spade": "keeps a short toy spade in her right hand by her side, balancing with her free left hand",
    "MachineGun": "holds a compact arcade blaster close to her chest with both hands, elbows tucked in",
    "Shotgun": "holds a long foam blaster with both hands spaced apart across her front",
    "Rifle": "keeps a long narrow toy scope prop close to her shoulder with both hands",
    "Gatling": "cradles a bulky spinning festival toy low in both arms and balances its weight",
    "Bazooka": "supports a large hollow toy tube at her right shoulder with both hands",
    "Grenade": "steadies a round toy drum launcher low in front with both hands",
}
for i, (weapon, hold) in enumerate(holds.items()):
    for moving in (False, True):
        action = ("takes a short running step and springs into a travelling hop, then lands on one foot and keeps running"
                  if moving else "dips both knees, springs straight up once, brings her feet close beneath her, and lands softly on both feet")
        jobs.append(dict(id=weapon+("Leap" if moving else "Jump"), seconds=2.6, seed=8241+10*i+moving,
            prompt=f"A buoyant anime game heroine {hold}. Still holding the toy throughout, she {action}. Her knees stay close, shoulders relaxed, and her gaze stays level. Her hair follows a moment behind."))

def armed_performances():
    from expand import items
    from armed_jobs import performance
    jobs={}
    for clip in items:
        if clip.get('weapon'):
            action,_=performance(clip)
            jobs[action['id']]=action
    return jobs

if __name__ == "__main__":
    import sys
    Path(sys.argv[1]).write_text(json.dumps(jobs, indent=2), encoding="utf8")
