"""Repair crossings between the studio exporter's eight orthographic texture plates."""

import numpy as np
from scipy.spatial import cKDTree

# Match portrait_views and project_mesh in export_playable_character.py, in glTF coordinates.
ANGLES = np.arange(8) * np.pi / 4
PROJECTIONS = np.array(
    [
        [
            [np.cos(a), 0, -np.sin(a)],
            [
                0.045 * np.sin(a) / np.hypot(1, 0.045),
                -1 / np.hypot(1, 0.045),
                0.045 * np.cos(a) / np.hypot(1, 0.045),
            ],
        ]
        for a in ANGLES
    ]
) * (1536 / 1.65)
PROBES = np.array(
    [
        [1 / 3] * 3,
        [0.8, 0.1, 0.1],
        [0.1, 0.8, 0.1],
        [0.1, 0.1, 0.8],
        [0.05, 0.475, 0.475],
        [0.475, 0.05, 0.475],
        [0.475, 0.475, 0.05],
    ]
)


def pixels(atlas, coords):
    xy = np.clip(coords.astype(np.int32), 0, np.array(atlas.shape[1::-1]) - 1)
    return atlas[xy[..., 1], xy[..., 0]]


def charts(points, texels):
    error = np.full(len(points), np.inf)
    chart = np.zeros(len(points), int)
    offset = np.zeros((len(points), 2))
    for i, projection in enumerate(PROJECTIONS):
        shift = texels - points @ projection.T
        mean = shift.mean(axis=1)
        delta = np.abs(shift - mean[:, None]).max(axis=(1, 2))
        better = delta < error
        error[better], chart[better], offset[better] = delta[better], i, mean[better]
    return error, chart, offset


def repair_uv(positions, normals, uv, source_tri, source_region, tri, region, atlas, keep_charts=()):
    size = np.array(atlas.shape[1::-1])
    texels = uv.astype('d') * size
    hi = positions[source_tri].astype('d')
    lo = positions[tri].astype('d')
    high_uv, low_uv = texels[source_tri], texels[tri]
    high_error, source_chart, offset = charts(hi, high_uv)
    low_error, _, _ = charts(lo, low_uv)
    needs = (low_error > 0.05) | (pixels(atlas, PROBES @ low_uv)[..., 3].min(1) < 0.22 * 255)
    repaired = low_uv.copy()
    high_keys = np.column_stack((hi.mean(1), normals[source_tri].mean(1) * 0.003))
    for group in np.setdiff1d(np.unique(region[needs]), keep_charts):
        src = np.flatnonzero(source_region == group)
        dst = np.flatnonzero(needs & (region == group))
        lo_probes = PROBES @ lo[dst]
        lo_normals = np.broadcast_to(normals[tri[dst]].mean(1)[:, None, :], lo_probes.shape)
        keys = np.concatenate((lo_probes, 0.003 * lo_normals), axis=-1)
        tree = cKDTree(high_keys[src])
        k = min(len(src), 4)
        _, nearest = tree.query(keys.reshape(-1, 6), k=list(range(1, k + 1)), workers=-1)
        near = src[nearest.reshape(len(dst), len(PROBES), k)]
        reference = np.median(pixels(atlas, high_uv[near].mean(axis=3))[..., :3], axis=2) / 255.0
        best = np.full(len(dst), np.inf)
        for slot in range(-1, len(PROBES) * k):
            if slot < 0:
                corners = low_uv[dst]
                projection_cost = np.minimum(low_error[dst], 400) * 0.02
            else:
                orig = near[:, slot // k, slot % k]
                corners = (
                    np.einsum('nkj,nij->nki', lo[dst], PROJECTIONS[source_chart[orig]])
                    + offset[orig, None, :]
                )
                # Authored garment charts use arbitrary UVs and cannot supply a planar projection.
                projection_cost = np.where(high_error[orig] < 0.025, 0, 1000)
            rgba = pixels(atlas, PROBES @ corners).astype('f') / 255.0
            cost = (
                np.abs(rgba[..., :3] - reference).mean((1, 2))
                + 1.2 * (1 - rgba[..., 3]).mean(1)
                + projection_cost
            )
            better = cost < best
            best[better], repaired[dst[better]] = cost[better], corners[better]
    changed = np.max(np.abs(low_uv - repaired), axis=2) > 0.012
    corners = np.where(changed[..., None], repaired, low_uv)
    # An original vertex can now belong to several texture charts. Split it at the seam.
    keys = np.column_stack((tri.ravel(), np.rint(corners.reshape(-1, 2) * 100).astype('i8')))
    _, first, indices = np.unique(keys, axis=0, return_index=True, return_inverse=True)
    return (
        tri.ravel()[first],
        (corners.reshape(-1, 2)[first] / size).astype('<f4'),
        indices.reshape(-1, 3),
    )
