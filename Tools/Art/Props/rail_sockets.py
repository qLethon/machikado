# /// script
# dependencies = ["numpy", "pillow"]
# ///
"""Extract Kenney Toy Car Kit rail sockets from the original GLB geometry.

    uv run Tools/Art/Props/rail_sockets.py

The blue connector tabs are exported as triangles in the same mesh as the
orange rail, not as nodes. Each tab has a wide straight base at the rail's
seam and a narrower rounded tip projecting outward. Use the base midpoint
(not the tip) so the adjoining rail surfaces meet without a gap.
"""

import json

import numpy as np
from convert import KENNEY, OUT, TOY_SCALE, Gltf, longest_side, to_game, triangles


def connected_tabs(faces):
    edges = {}
    for face in faces:
        vertices = [tuple(p) for p in np.round(face, 5)]
        for p in vertices:
            edges.setdefault(p, set()).update(vertices)
    while edges:
        seen = {next(iter(edges))}
        visit = sorted(seen)
        for p in visit:
            for neighbour in sorted(edges.pop(p) - seen):
                seen.add(neighbour)
                visit.append(neighbour)
        yield np.array(sorted(seen))


def rail_sockets(model, geometry, scale):
    material, faces = next(iter(geometry.items()))
    texture = model.doc["materials"][material]["pbrMetallicRoughness"]["baseColorTexture"]
    atlas = np.asarray(model.image(texture).convert("RGB"), dtype=int)
    u, v = faces[:, :, 3:5].mean(1).T
    px = atlas[(v * atlas.shape[0]).astype(int), (u * atlas.shape[1]).astype(int)]
    blue = (px[:, 2] > px[:, 0] + 50) & (px[:, 2] > px[:, 1] + 50)
    top_faces = faces[(px == [101, 141, 214]).all(1)]
    top_centers = top_faces[:, :, :3].mean(1)

    game = to_game(faces, scale)[:, :, :3].reshape(-1, 3)
    lo, hi = game.min(0), game.max(0)
    offset = np.array([-(lo[0] + hi[0]) / 2, -(lo[1] + hi[1]) / 2, -lo[2]])

    def axes(point):
        return np.array([point[0], -point[2], point[1]])

    def rounded(point):
        return [round(float(x), 6) if abs(x) >= .0000005 else 0.0 for x in point]

    result = []
    for tab in connected_tabs(faces[blue, :, :3]):
        center = tab.mean(0)
        _, dimensions, basis = np.linalg.svd(tab-center, full_matrices=False)
        if not np.allclose(dimensions, [.518, .3734, .1225], atol=.001):
            raise ValueError(f"{model.path.name}: not a recognized connector profile")
        side, outward, up = basis
        across, along = (tab-center) @ side, (tab-center) @ outward
        rear_width = np.ptp(across[along < along.min()+.001])
        if rear_width < .2:
            outward, along = -outward, -along
        if not np.isclose(np.ptp(across[along < along.min()+.001]), .3, atol=.001):
            raise ValueError(f"{model.path.name}: connector seam could not be located")
        near = top_faces[np.linalg.norm(top_centers-center, axis=1) < .3]
        if not len(near):
            raise ValueError(f"{model.path.name}: connector has no top faces")
        if np.dot(up, near[:, :, 5:8].mean((0, 1))) < 0:
            up = -up
        position = center + along.min()*outward
        result.append({
            "position": rounded(axes(position)*scale+offset),
            "out": rounded(axes(outward)),
            "up": rounded(axes(up)),
        })
    return sorted(result, key=lambda socket: socket["position"])


def main():
    models = KENNEY / "toy-car-kit/Models/GLB format"
    straight = Gltf(models / "track-narrow-straight.glb")
    scale = .15 * TOY_SCALE / longest_side(triangles(straight)[0].values())
    catalog = {}
    for width in ("narrow", "wide"):
        for path in sorted(models.glob(f"track-{width}-*.glb")):
            model = Gltf(path)
            sockets = rail_sockets(model, triangles(model)[0], scale)
            if len(sockets) != (1 if "-cap-" in path.stem else 2):
                raise ValueError(f"{path.name}: unexpected socket count")
            catalog[f"kenney-toy-car-kit-{path.stem}"] = {"width": width, "sockets": sockets}
    (OUT / "rail-sockets.json").write_text(json.dumps(catalog, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
