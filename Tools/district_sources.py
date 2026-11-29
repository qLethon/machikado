"""Location, source discovery and shared download cache for 500 m districts."""

import hashlib
import filecmp
import math
import os
import re
import tempfile
from dataclasses import dataclass
from pathlib import Path
from urllib.parse import urlencode, urlparse
import json
import time

import numpy as np
import requests


CACHE = Path(os.environ.get("MAPWAR_SOURCE_CACHE", Path(tempfile.gettempdir()) / "mapwar-geo"))
KANNAI = (35.4466, 139.6345)


def fetch(url, path, refresh=False, timeout=(10, 90)):
    if path.is_file() and not refresh:
        return path
    path.parent.mkdir(parents=True, exist_ok=True)
    with requests.get(url, stream=True, timeout=timeout) as response:
        response.raise_for_status()
        with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
            part = Path(stream.name)
            try:
                for chunk in response.iter_content(1024 * 1024):
                    stream.write(chunk)
                stream.close()
                os.replace(part, path)
            finally:
                stream.close()
                part.unlink(missing_ok=True)
    return path


@dataclass(frozen=True)
class Location:
    lat: float
    lon: float

    def __post_init__(self):
        if not (-85 <= self.lat <= 85 and -180 <= self.lon <= 180):
            raise ValueError("Latitude must be within [-85, 85] and longitude within [-180, 180].")

    @property
    def lon_scale(self):
        return 111320 * math.cos(math.radians(self.lat))

    def bounds(self, radius):
        dx, dy = radius / self.lon_scale, radius / 110950
        return self.lon - dx, self.lat - dy, self.lon + dx, self.lat + dy

    def ring(self, text):
        points = np.fromstring(text, sep=" ").reshape(-1, 3)
        return np.column_stack(((points[:, 1] - self.lon) * self.lon_scale,
                                (points[:, 0] - self.lat) * 110950))


@dataclass(frozen=True)
class SurveyFile:
    url: str

    @property
    def folder(self):
        return CACHE / "citygml" / hashlib.sha256(self.url.encode()).hexdigest()[:24]

    @property
    def cache_path(self):
        return self.folder / Path(urlparse(self.url).path).name

    def local(self):
        try:
            return fetch(self.url, self.cache_path)
        except requests.HTTPError as error:
            if error.response.status_code != 404:
                raise
            alternate = public_building_url(self.url)
            if not alternate:
                raise
            return fetch(alternate, self.cache_path)


def public_building_url(url):
    # Some catalog entries omit the "_op" suffix of the published building file.
    if re.search(r"/udx/bldg/[0-9]{6,11}_bldg_6697\.gml$", url):
        return url[:-4] + "_op.gml"
    return None


def distinct_building_files(sources):
    # Neighbouring municipalities sometimes distribute the exact same GML tile.
    # A matching mesh name alone can also denote different or complementary data.
    by_name = {}
    for source in sources:
        others = by_name.setdefault(source.cache_path.name, [])
        if any(filecmp.cmp(source.local(), other.local(), shallow=False) for other in others):
            continue
        others.append(source)
        yield source


def survey_meshes(bounds):
    """Third-order meshes to query, and the intersecting parent and subdivision codes."""
    west, south, east, north = bounds
    x0, x1 = (west - 100) * 80, (east - 100) * 80
    y0, y1 = south * 120, north * 120
    if x0 == x1:
        x1 = math.nextafter(x1, math.inf)
    if y0 == y1:
        y1 = math.nextafter(y1, math.inf)
    third, intersects = [], set()
    for row in range(math.floor(y0), math.ceil(y1)):
        for col in range(math.floor(x0), math.ceil(x1)):
            code = f"{row//80:02}{col//80:02}{row%80//10}{col%80//10}{row%10}{col%10}"
            third.append(code)
            intersects.add(code[:6])
            tiles = [(code, col, row, 1)]
            while tiles:
                key, x, y, size = tiles.pop()
                if x >= x1 or y >= y1 or x + size <= x0 or y + size <= y0:
                    continue
                intersects.add(key)
                if len(key) < 11:
                    half = size / 2
                    # JIS mesh quadrants run southwest, southeast, northwest, northeast.
                    tiles.extend((key + str(n+1), x + (n%2)*half, y + (n//2)*half, half) for n in range(4))
    return third, intersects


def survey_files(location, radius, kinds):
    if not (20 <= location.lat <= 46.5 and 122 <= location.lon <= 154.5):
        return {kind: [] for kind in kinds}
    bounds = location.bounds(radius)
    third, intersects = survey_meshes(bounds)
    base = "https://api.plateauview.mlit.go.jp/datacatalog/citygml/"
    query = "?" + urlencode({"types": ",".join(kinds)})
    # r: can omit a mesh crossed by a narrow rectangle. m: includes all
    # the requested meshes plus their coarser and finer CityGML sources.
    url = base + "m:" + ",".join(third) + query
    path = CACHE / "catalog" / (hashlib.sha256(url.encode()).hexdigest() + ".json")
    try:
        fetch(url, path, refresh=path.exists() and time.time()-path.stat().st_mtime > 86400)
    except requests.RequestException as error:
        if error.response is not None and error.response.status_code == 404:
            return {kind: [] for kind in kinds}
        if not path.exists():
            # Retain previously downloaded pins offline. A later successful
            # mesh query fills any missing source tiles in these legacy results.
            bbox = ",".join(f"{value:.9f}" for value in bounds)
            legacy_url = base + "r:" + bbox + query
            path = CACHE / "catalog" / (hashlib.sha256(legacy_url.encode()).hexdigest() + ".json")
            if not path.is_file():
                raise
    files = {kind: {} for kind in kinds}
    # Some municipalities publish the same mesh for multiple survey years.
    for city in sorted(json.loads(path.read_bytes())["cities"], key=lambda c: int(c["year"])):
        for kind in kinds:
            meshes = {}
            for item in city["files"].get(kind, []):
                if item["code"] in intersects:
                    meshes.setdefault(item["code"], []).append(SurveyFile(item["url"]))
            for code, sources in meshes.items():
                files[kind][city["cityCode"], code] = sources
    return {kind: list(dict.fromkeys(file for mesh in group.values() for file in mesh))
            for kind, group in files.items()}
