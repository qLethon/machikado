"""Bake an editor export into the game's existing district file format."""

import argparse
import json
import math
import re
import shutil
import struct
import tempfile
import zlib
from pathlib import Path

MATERIAL_COUNT = 9
U32 = struct.Struct("<I")
VERTEX = struct.Struct("<8f")
ID = re.compile(r"[A-Za-z0-9_-]{1,128}")


def mesh_batches(path):
    data = path.read_bytes()
    if data[:4] == b"MWZ4":
        raw = zlib.decompress(data[8:])
        if len(raw) != U32.unpack_from(data, 4)[0]:
            raise ValueError(f"Mesh size mismatch: {path}")
    else:
        raw = data
    count = U32.unpack_from(raw, 4)[0]
    if raw[:4] != b"MW04" or not MATERIAL_COUNT <= count <= 1024:
        raise ValueError(f"Invalid mesh header: {path}")
    out, cursor = [], 8
    for _ in range(count):
        size = U32.unpack_from(raw, cursor)[0]
        cursor += 4
        if size % 3 or size > 1_000_000 or cursor + size * 32 > len(raw):
            raise ValueError(f"Invalid mesh batch: {path}")
        out.append(raw[cursor : cursor + size * 32])
        cursor += size * 32
    if cursor != len(raw):
        raise ValueError(f"Trailing mesh content: {path}")
    return out


def jpeg_aspect(path):
    """Read the encoded JPEG pixel aspect without a Python image dependency."""
    data = path.read_bytes()
    if not data.startswith(b"\xff\xd8"):
        raise ValueError(f"Invalid block texture: {path}")
    at = 2
    while at + 4 <= len(data) and data[at] == 255:
        at += 1
        while at < len(data) and data[at] == 255:
            at += 1
        if at + 3 > len(data):
            break
        marker = data[at]
        at += 1
        (size,) = struct.unpack_from(">H", data, at)
        if marker in (0xDA, 0xD9) or size < 2 or at + size > len(data):
            break
        if (
            marker
            in (
                0xC0,
                0xC1,
                0xC2,
                0xC3,
                0xC5,
                0xC6,
                0xC7,
                0xC9,
                0xCA,
                0xCB,
                0xCD,
                0xCE,
                0xCF,
            )
            and size >= 8
        ):
            height, width = struct.unpack_from(">HH", data, at + 3)
            if width and height:
                return width / height
            break
        at += size
    raise ValueError(f"Invalid JPEG dimensions: {path}")


def append_placement(
    out,
    batch,
    position,
    yaw,
    reflected,
    scale=1.0,
    box=None,
    texture_aspect=None,
    hollow=False,
):
    if type(scale) not in (int, float) or not 0.25 <= scale <= 4:
        raise ValueError("Invalid prop scale")
    dimensions = [scale] * 3 if box is None else [side * scale for side in point(box)]
    if box is not None and (
        not all(0.1 <= side <= 200 for side in box)
        or not all(0.1 <= side <= 200 for side in dimensions)
    ):
        raise ValueError("Invalid block dimensions")
    if (
        not reflected
        and yaw == 0
        and position == [0, 0, 0]
        and scale == 1
        and box is None
    ):
        out.extend(batch)
        return
    c, s = math.cos(yaw), math.sin(yaw)
    px, py, pz = position
    thickness = min(0.25, *(side * 0.22 for side in dimensions)) if hollow else 0
    for inside in range(1 + int(hollow)):
        for start in range(0, len(batch), 96):
            for index in (0, 2, 1) if (reflected != bool(inside)) else (0, 1, 2):
                x, y, z, u, v, nx, ny, nz = VERTEX.unpack_from(
                    batch, start + index * 32
                )
                dx, dy, dz = dimensions
                inset = thickness * inside
                dx, dy, dz = dx - 2 * inset, dy - 2 * inset, dz - 2 * inset
                x, y, z = x * dx, y * dy, z * dz + inset
                if inside:
                    nx, ny, nz = -nx, -ny, -nz
                if texture_aspect is not None:
                    u *= (dy if abs(nx) > 0.5 else dx) * 0.5 / texture_aspect
                    v *= (dy if abs(nz) > 0.5 else dz) * 0.5
                if reflected:
                    y, ny = -y, -ny
                out.extend(
                    VERTEX.pack(
                        px + c * x - s * y,
                        py + s * x + c * y,
                        pz + z,
                        u,
                        v,
                        c * nx - s * ny,
                        s * nx + c * ny,
                        nz,
                    )
                )


def point(value):
    if (
        not isinstance(value, list)
        or len(value) != 3
        or not all(
            type(v) in (int, float) and math.isfinite(v) and abs(v) <= 2048
            for v in value
        )
    ):
        raise ValueError("Invalid placement coordinate")
    return value


def bake(source, target, catalog):
    from tunnel_bake import carve, parse_tunnels, sync_walk_batch

    if target.exists():
        raise FileExistsError(f"Choose a new output directory: {target}")
    if source.stat().st_size > 8 * 1024 * 1024:
        raise ValueError("Export is too large")
    doc = json.loads(source.read_text(encoding="utf-8-sig"))
    cuts, liners = parse_tunnels(doc)
    if (
        doc["version"] != 1
        or not ID.fullmatch(doc["stage"])
        or len(doc["items"]) > 4096
    ):
        raise ValueError("Unknown export format or invalid stage")
    stage = catalog / "Stages" / doc["stage"]
    manifest = json.loads((stage / "district.json").read_text(encoding="utf-8"))
    batches = mesh_batches(stage / "district.mesh")
    sheets = [
        stage / "Facades" / f"Kannai_{i}.jpg"
        for i in range(len(batches) - MATERIAL_COUNT)
    ]
    remaining = sum(
        VERTEX.unpack_from(batches[0], at)[3] == -2
        for at in range(0, len(batches[0]), 96)
    )
    first_walk = len(batches)
    while remaining > 0 and first_walk > MATERIAL_COUNT:
        first_walk -= 1
        remaining -= len(batches[first_walk]) // 96
    if remaining != 0 or first_walk == len(batches):
        raise ValueError("The stage has no matching trailing walk batches")
    merged, placed, spawns = {}, {}, []
    scanner = None
    volumes = []
    volume_sizes = {
        "wall-box": (4, 0.4, 3),
        "wall-cylinder": (2, 2, 3),
        "fall-box": (4, 4, 1),
    }
    aspects = {}
    for item in doc["items"]:
        pos, kind, yaw = point(item["position"]), item["kind"], item["yaw_rad"]
        if not math.isfinite(yaw) or abs(yaw) > math.pi + 0.001:
            raise ValueError("Invalid rotation")
        if kind == "pad":
            manifest["jump_pads"].append(
                {"center": pos, "landing": point(item["landing"]), "radius": 0.8}
            )
        elif kind in ("red", "blue"):
            spawns.append({"team": kind, "position": pos, "yaw_rad": yaw})
        elif kind == "antenna":
            # The sabotage scanner appears on this floor point.
            if scanner is not None or abs(pos[2]) > 1000:
                raise ValueError("A map has at most one valid antenna")
            scanner = pos
        elif (
            kind == "prop"
            and ID.fullmatch(item["prop"])
            and type(item["reflected"]) is bool
        ):
            name = item["prop"]
            if name.startswith("volume-") and name[7:] in volume_sizes:
                kind = name[7:]
                scale = item.get("scale", 1)
                if (
                    type(scale) not in (int, float)
                    or not 0.25 <= scale <= 4.253529332981611e37
                    or abs(pos[2]) > 1000
                ):
                    raise ValueError("Invalid gameplay volume")
                volumes.append(
                    {
                        "kind": kind,
                        "position": pos,
                        "yaw_rad": yaw,
                        "size": [side * scale for side in volume_sizes[kind]],
                    }
                )
                continue
            if name == "terrain-block":
                library = catalog / "Props/TerrainMaterials"
                key = item["texture"]
                if not isinstance(key, str) or not ID.fullmatch(key) or len(key) > 64:
                    raise ValueError("Invalid block texture")
                custom = key.startswith("user-")
                if custom and not re.fullmatch(r"user-[0-9a-f]{32}", key):
                    raise ValueError("Invalid imported texture ID")
                sheet_path = (source.parent / "Textures" if custom else library) / (
                    key + ".jpg"
                )
                if not sheet_path.is_file():
                    raise ValueError(f"Missing block texture: {key}")
                if sheet_path not in aspects:
                    aspects[sheet_path] = jpeg_aspect(sheet_path)
                if name not in placed:
                    placed[name] = mesh_batches(library / "block.mesh")[MATERIAL_COUNT:]
                chunks = merged.setdefault(sheet_path, [bytearray()])
                if len(chunks[-1]) + len(placed[name][0]) > 999_999 * 32:
                    chunks.append(bytearray())
                append_placement(
                    chunks[-1],
                    placed[name][0],
                    pos,
                    yaw,
                    item["reflected"],
                    item.get("scale", 1.0),
                    item["box_size"],
                    aspects[sheet_path],
                    item.get("hollow", False),
                )
                continue
            folder = catalog / "Props" / name
            if name not in placed:
                placed[name] = mesh_batches(folder / "prop.mesh")[MATERIAL_COUNT:]
            for i, batch in enumerate(placed[name]):
                if batch:
                    chunks = merged.setdefault(
                        folder / "Facades" / f"Kannai_{i}.jpg", [bytearray()]
                    )
                    if len(chunks[-1]) + len(batch) > 999_999 * 32:
                        chunks.append(bytearray())
                    append_placement(
                        chunks[-1],
                        batch,
                        pos,
                        yaw,
                        item["reflected"],
                        item.get("scale", 1.0),
                    )
        else:
            raise ValueError(f"Unknown placement: {kind}")
    if cuts:
        batches = [carve(b, cuts) for b in batches]
        batches[0] = sync_walk_batch(batches[0], batches[first_walk:])
    added_batches = [carve(b, cuts) for chunks in merged.values() for b in chunks]
    added_sheets = [path for path, chunks in merged.items() for _ in chunks]
    for name, vertices in liners:
        if (
            not isinstance(name, str)
            or not ID.fullmatch(name)
            or len(name) > 64
            or (
                name.startswith("user-")
                and not re.fullmatch(r"user-[0-9a-f]{32}", name)
            )
        ):
            raise ValueError("Invalid tunnel texture")
        sheet = (
            source.parent / "Textures"
            if name.startswith("user-")
            else catalog / "Props/TerrainMaterials"
        ) / (name + ".jpg")
        if vertices:
            aspect = jpeg_aspect(sheet)
            if aspect != 1:
                vertices = b"".join(
                    VERTEX.pack(x, y, z, u / aspect, v, nx, ny, nz)
                    for x, y, z, u, v, nx, ny, nz in VERTEX.iter_unpack(vertices)
                )
            added_batches.append(vertices)
            added_sheets.append(sheet)
    result = batches[:first_walk] + added_batches + batches[first_walk:]
    if len(result) > 1024 or any(len(batch) > 999_999 * 32 for batch in result):
        raise ValueError("The map exceeds the game's mesh limits")
    split = first_walk - MATERIAL_COUNT
    for data in manifest["stage"]["materials"].values():
        index = int(Path(data["sheet"]).stem.removeprefix("Kannai_"))
        if index >= split:
            data["sheet"] = f"Facades/Kannai_{index + len(added_batches)}.jpg"
    manifest["name"] = source.name.removesuffix(".mapwar.json")
    # The unchanged game ignores this authoring metadata; leave it for later integration.
    manifest["authored_spawns"] = spawns
    if scanner is not None:
        manifest["scanner_spot"] = scanner
    if volumes:
        manifest.setdefault("builder_volumes", []).extend(volumes)
    manifest.pop("survey_texture_indices", None)
    # Redraw the minimap from the placed props and tunnels, over the playable square only.
    from chart_render import chart_pixels, chart_square, heightmap, place_panel, read_png, write_png
    surfaces = manifest["stage"]["build_surface"]
    center, half = chart_square(surfaces)
    floor_z = max(s["z"] for s in surfaces)
    chart_size = 800
    top = heightmap(result, VERTEX, center, half, chart_size, floor_z + 30)
    chart = chart_pixels(top, chart_size, floor_z)
    manifest["chart"] = {"center": center, "extent": half}
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as work:
        files = Path(work) / "district"
        facades = files / "Facades"
        facades.mkdir(parents=True)
        for i, photo in enumerate(sheets[:split] + added_sheets + sheets[split:]):
            shutil.copyfile(photo, facades / f"Kannai_{i}.jpg")
        shutil.copyfile(stage / "district.nav", files / "district.nav")
        write_png(files / "chart.png", chart_size, chart_size, chart)
        width, height, selector = read_png(stage / "selector.png")
        write_png(files / "selector.png", width, height, place_panel(selector, chart, chart_size))
        raw = bytearray(struct.pack("<4sI", b"MW04", len(result)))
        for batch in result:
            raw += U32.pack(len(batch) // 32) + batch
        (files / "district.mesh").write_bytes(
            struct.pack("<4sI", b"MWZ4", len(raw)) + zlib.compress(raw, 6)
        )
        (files / "district.json").write_text(
            json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
        )
        files.rename(target)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("export", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument(
        "--catalog",
        type=Path,
        default=Path(__file__).resolve().parents[2] / "Content/District",
    )
    args = cli.parse_args()
    try:
        bake(args.export.resolve(), args.output.resolve(), args.catalog.resolve())
    except (ValueError, OSError, KeyError, TypeError, struct.error, zlib.error) as ex:
        cli.exit(1, f"{ex}\n")
    print(args.output.resolve())


if __name__ == "__main__":
    main()
