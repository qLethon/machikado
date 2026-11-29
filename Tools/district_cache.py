"""Identify compatible generated maps without importing the generation dependencies."""

import hashlib
from pathlib import Path

GENERATOR_MODULES = (
    "build_district", "district_generator", "build_geometry", "district_sources", "district_tiles",
    "build_interface", "survey_buildings", "survey_pavement", "survey_trees", "survey_terrain", "street_points",
    "district_water", "river_surface",
)


def revision():
    tools = Path(__file__).resolve().parent
    digest = hashlib.sha256()
    for name in GENERATOR_MODULES:
        digest.update((tools / (name + ".py")).read_bytes())
    current = digest.hexdigest()[:12]
    # Compatible releases keep successfully generated maps. bdef138d1f89
    # skips an empty clipped tree row that previously aborted generation.
    # The HUD draws the title over older selector images.
    return {"e9b5d4ad27f8": "3d31fa83951d", "12219c85a7ee": "11d7c66ad4f9", "367c92b6d21d": "1d34b9def9e3",
            "166a8d52f671": "1d34b9def9e3", "bdef138d1f89": "06949cbba285"}.get(current, current)
