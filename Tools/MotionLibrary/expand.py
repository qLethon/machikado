"""Game states with an attached prop. Air phases share a performed jump per weapon."""
from catalog import items, weapons, directions, clip

base = list(items)
phases = {
    "JumpTakeoff": ("踏み切り", (0, .29), 10),
    "JumpRise": ("上昇", (.29, .48), 15),
    "JumpApex": ("頂点", (.48, .57), 10),
    "JumpFall": ("落下", (.57, .76), 17),
    "Land": ("着地", (.76, 1), 16),
}
transitions = {"turn", "reverse", "start", "accelerate", "stop", "brake", "hit", "ko", "respawn"}
for weapon, (label, _, _) in weapons.items():
    clip(weapon+"_Hover","空中で武器を構えて静止",label,"Calm",90,"hover",weapon=weapon,loop=True)
    for direction, (title, dx, dz) in {"Still": ("その場", 0, 0), **directions}.items():
        take = weapon + ("Jump" if direction == "Still" else "Leap")
        for phase, (stage, interval, ticks) in phases.items():
            clip(f"{weapon}_{phase}{direction}", f"{title}ジャンプ・{stage}", label,
                 take, ticks, "jump", weapon=weapon, phase=interval, moving=direction!="Still",
                 dx=dx, dz=dz, jumpDir=direction, stage=phase)
    for c in base:
        if c.get("weapon") or c["id"].startswith("Explore"): continue
        if c["kind"] in transitions or c["id"] == "SprintLoop":
            items.append({**c, "weapon":weapon, "group":label, "id":weapon+"_"+c["id"]})
    # Existing forward, lateral and low-forward use clips retain their public IDs.
    existing={("Walk","F"),("Walk","L"),("Walk","R"),("Low","F")}
    for gait,stance,ticks in (("Walk","歩き",56),("Run","走り",42),("Low","しゃがみ歩き",70)):
        for code,(title,dx,dz) in directions.items():
            if (gait,code) in existing:continue
            source="LowWalk" if gait=="Low" else "Jog" if gait=="Run" else "Back" if dz<0 else "Side" if dx else "Walk"
            clip(f"{weapon}_{gait}{code}Use",stance+"・"+title+("へ移動しながら振る" if weapon=="Spade" else "へ移動しながら撃つ"),
                 label,source,ticks,"layer",weapon=weapon,gait=gait,dx=dx,dz=dz,low=gait=="Low",loop=True)
clip("ExploreFly", "飛行・空中待機", "散策", "Calm", 90, "hover", loop=True)
for c in items:
    if c.get("weapon")=="Spade" and c.get("gait") in ("Run","Sprint") and c["kind"]=="move":
        c["take"]="PencilRun"
assert len(items) == len({c["id"] for c in items})
