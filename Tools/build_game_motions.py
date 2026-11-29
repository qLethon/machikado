"""Export lossless animation channels from the published MotionLab GLBs for the game rigs."""
import argparse
import json
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_SOURCE = Path.home() / "Unreal Projects/MotionLab59/SourceAssets/HYMotion/MapwarMotionSet"
KINDS = {"rotation": 0, "translation": 1, "scale": 2}

def label(name):
    encoded = name.encode("ascii")
    return struct.pack("<B", len(encoded)) + encoded

def export(source, destination, rig, catalog):
    data = (source / "Models" / (rig + ".glb")).read_bytes()
    size, = struct.unpack_from("<I", data, 12)
    doc = json.loads(data[20:20 + size])
    blob = memoryview(data)[28 + size:]
    def values(index):
        a = doc["accessors"][index]
        assert a["componentType"] == 5126
        width = {"VEC4":4, "VEC3":3, "SCALAR":1}[a["type"]]
        view = doc["bufferViews"][a["bufferView"]]
        assert view.get("byteStride", width*4) == width*4
        off = view.get("byteOffset", 0) + a.get("byteOffset", 0)
        return [list(row) for row in struct.iter_unpack("<" + "f"*width, blob[off:off+a["count"]*width*4])]
    records = []
    names = []
    for a in doc["animations"]:
        meta = catalog[a["name"]]
        channels = []
        for channel in a["channels"]:
            node = doc["nodes"][channel["target"]["node"]]
            joint, kind = node["name"], channel["target"]["path"]
            if joint.startswith("Prop") and joint != "PropRotor":
                if joint != "Prop" + meta.get("weapon", ""): continue
                joint = "Accessory"
            sampler = a["samplers"][channel["sampler"]]
            assert sampler.get("interpolation", "LINEAR") == "LINEAR"
            timeline = values(sampler["input"])
            total = meta["ticks"]/60
            assert all(abs(t[0]-i*total/(len(timeline)-1)) < 1e-5 for i,t in enumerate(timeline))
            rows = values(sampler["output"])
            assert len(rows) == len(timeline)
            if kind == "translation":
                assert joint == "Pelvis"
                rows = [[v-n for v,n in zip(row,node["translation"])] for row in rows]
            if kind == "scale":
                assert joint == "Accessory" and all(x==y==z for x,y,z in rows)
                rows = [[row[0]] for row in rows]
            if all(row == rows[0] for row in rows): rows=rows[:1]
            if joint not in names: names.append(joint)
            payload=b"".join(struct.pack("<"+"f"*len(row),*row) for row in rows)
            channels.append(struct.pack("<BBH",names.index(joint),KINDS[kind],len(rows))+payload)
        records.append(label(a["name"])+struct.pack("<HBH",meta["ticks"],meta.get("loop",False),len(channels))+b"".join(channels))
    assert {a["name"] for a in doc["animations"]} == set(catalog)
    packet=b"MWM1"+struct.pack("<BH",len(names),len(records))+b"".join(map(label,names))+b"".join(records)
    target=destination/("motion-"+rig.lower()+".bin")
    target.write_bytes(packet)
    print(rig,len(records),"clips,",len(packet),"bytes")

if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source",type=Path,help="Optional complete MotionLab GLB export")
    args=parser.parse_args()
    import sys
    sys.path.insert(0,str(ROOT/"Tools/MotionLibrary"))
    from expand import items
    if args.source:
        catalog={c["id"]:c for c in json.loads((args.source/"MotionIndex.json").read_text(encoding="utf8"))}
        if set(catalog)!={c["id"] for c in items}:
            parser.error("The source must contain the complete current gameplay catalog.")
        for rig in ("Runner","Lumen","Nox"):
            export(args.source,ROOT/"Content/District/FPS",rig,catalog)
    else:
        import shutil
        from tempfile import TemporaryDirectory
        from pack import pack, DATA
        from choices import RIGS, DEFAULT_CHOICE
        with TemporaryDirectory() as tmp:
            for rig in RIGS:
                path=pack((rig,DEFAULT_CHOICE,tmp))
                shutil.copyfile(path,DATA/("motion-"+rig.lower()+".bin"))