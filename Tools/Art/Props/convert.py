# /// script
# dependencies = ["numpy", "pillow"]
# ///
"""Convert the downloaded Poly Haven and Kenney presets into map-builder props.

    uv run Tools/Art/Props/convert.py
    uv run Tools/Art/Props/convert.py --tabletop  # update only the tabletop kits

Input: Tools/Art/Props/Vendor/<id>/*.gltf (see fetch_polyhaven.py and sources.json).
Output: Content/District/Props/<id>/prop.mesh, Facades/Kannai_<n>.jpg and
Content/District/Props/props.json.

The game's runner is 1.55 game metres tall. Toy Wars' figures are about 3 cm
(its Checkmate table, ~1 m across, is ~50 game metres; see
Tools/Art/Stages/README.md), so every real object is enlarged TOY_SCALE times. The output uses the
district format so a placed prop can be appended to a map unchanged: prop.mesh
is an MWZ4 (zlib) MW04 mesh whose first district::materialCount batches are
empty and whose remaining batches are one per glTF material. Batch n samples
Facades/Kannai_n.jpg, as the district loader does for custom maps.

Geometry, UVs and the original 2K colour images are kept as delivered. The
district photo material only reads base colour, so each sheet is the glTF base
colour times its base colour factor, with the occlusion channel multiplied in
at AO_STRENGTH so carved and recessed detail stays visible without the normal
map. Clear parts (glass, lenses, flames) are left out because they would hide
what is behind them. The district material has no alpha test, so any other
see-through material (leaves, bristles, fringes, labels) would draw as dark
cards: such models are listed under "excluded" in props.json until the game
gains a cut-out material. The boombox grille keeps its holes as dark texels.

Poly Haven publishes each model's real dimensions. A model whose geometry is
off by more than a factor of two (wrong export units) is rescaled to them.

Axes: glTF is +Y up and -Z forward. The game is +Z up, +X east, +Y north, so
(x, y, z) -> (x, -z, y), a proper rotation that keeps the winding. Each prop is
centred on its footprint with its lowest point on z = 0.
"""
import argparse
import io
import json
import struct
import zlib
from pathlib import Path

import numpy as np
from PIL import Image
from prop_sets import SPLIT_SETS

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent
VENDOR = HERE / "Vendor"
OUT = ROOT / "Content/District/Props"
MATERIAL_COUNT = 9  # district::materialCount
TOY_SCALE = 50.0
# Kenney's town kits are miniatures whose doors are about 0.3 units tall.
# Eight times puts a door at about 2.4 m and a storey near 3.3 m, so the 1.55 m
# figure walks the model town as in Toy Wars' factory and castle dioramas
# (checked against the runner-height post in review.py).
KENNEY_SCALE = 8.0
# Longest side of an ordinary desk object, in real metres. Use one uniform
# factor per model so its proportions and base geometry are unchanged.
DESK_ITEMS = {
    "bear": ("クマのぬいぐるみ", .24), "books": ("本の束", .23),
    "cardboardBoxClosed": ("卓上のふた付き箱", .23), "cardboardBoxOpen": ("卓上の開いた箱", .25),
    "computerKeyboard": ("キーボード", .44), "computerMouse": ("マウス", .11),
    "computerScreen": ("PCモニター", .49), "kitchenBlender": ("ミキサー", .35),
    "kitchenCoffeeMachine": ("コーヒーメーカー", .32), "lampRoundTable": ("丸台の卓上ランプ", .32),
    "lampSquareTable": ("角台の卓上ランプ", .37), "laptop": ("ノートPC", .34),
    "plantSmall1": ("ミニ観葉植物（丸葉）", .15), "plantSmall2": ("ミニ観葉植物（細葉）", .17),
    "plantSmall3": ("ミニ観葉植物（多肉）", .12), "pottedPlant": ("鉢植え", .30),
    "radio": ("卓上ラジオ", .25), "speakerSmall": ("小型スピーカー", .18),
    "televisionAntenna": ("アンテナ付きミニテレビ", .28), "televisionModern": ("卓上テレビ", .43),
    "televisionVintage": ("レトロな卓上テレビ", .34), "toaster": ("トースター", .26),
}
TOY_NAMES = {
    "vehicle-drag-racer": "ドラッグレーサー", "vehicle-monster-truck": "モンスタートラック",
    "vehicle-racer-low": "低車高レーサー", "vehicle-racer": "レーシングカー",
    "vehicle-speedster": "オープンカー", "vehicle-suv": "SUV", "vehicle-truck": "トラック",
    "vehicle-vintage-racer": "クラシックレーサー", "gate": "コースゲート", "gate-finish": "ゴールゲート",
    "item-banana": "おもちゃのバナナ", "item-box": "おもちゃの箱",
    "item-coin-bronze": "銅色のコイン", "item-coin-gold": "金色のコイン", "item-coin-silver": "銀色のコイン",
}
FOOD_ITEMS = {
    "apple": ("りんご", .088), "banana": ("バナナ", .170),
    "beet": ("ビーツ", .085), "bowl": ("小鉢", .130),
    "bowl-cereal": ("シリアル入りの器", .150), "bread": ("食パンの一枚", .120),
    "can-open": ("開いた缶", .105), "can-small": ("小さい缶", .072),
    "candy-bar": ("一口チョコバー", .066), "candy-bar-wrapper": ("包み入りチョコバー", .090),
    "carton-small": ("小さい紙パック", .105), "cheese-cut": ("カットチーズ", .075),
    "cherries": ("さくらんぼ", .048), "chocolate": ("ひとかけのチョコ", .056),
    "chopstick": ("箸", .220), "cookie": ("クッキー", .056),
    "corn-dog": ("アメリカンドッグ", .135), "croissant": ("クロワッサン", .125),
    "cup-coffee": ("コーヒーカップ", .100), "cup-saucer": ("ソーサー付きカップ", .142),
    "cupcake": ("カップケーキ", .076), "donut-sprinkles": ("トッピングドーナツ", .086),
    "egg": ("たまご", .058), "egg-cup": ("エッグスタンド", .058),
    "fries": ("ポテトフライ", .108), "ginger-bread": ("ジンジャークッキー", .081),
    "glass": ("コップ", .110), "lemon": ("レモン", .079),
    "lollypop": ("棒付きキャンディ", .095), "maki-roe": ("いくら巻き", .046),
    "maki-salmon": ("サーモン巻き", .047), "maki-vegetable": ("野菜巻き", .043),
    "muffin": ("マフィン", .077), "mug": ("マグカップ", .115),
    "mushroom": ("マッシュルーム", .058), "orange": ("オレンジ", .083),
    "pear": ("洋なし", .100), "plate": ("小皿", .145),
    "popsicle-stick": ("アイスの棒", .094), "pudding": ("プリン", .080),
    "radish": ("ラディッシュ", .060), "rice-ball": ("おにぎり", .078),
    "sandwich": ("サンドイッチ", .127), "shaker-salt": ("塩入れ", .078),
    "soda-can": ("炭酸飲料の缶", .122), "soda-can-crushed": ("つぶれた空き缶", .083),
    "strawberry": ("いちご", .042), "sushi-egg": ("たまご寿司", .062),
    "sushi-salmon": ("サーモン寿司", .065), "waffle": ("ワッフル", .098),
}
# Game-metre heights for sturdy snacks and containers used as jumpable props.
# Thin items that look better as steps keep their ordinary tabletop proportions.
FOOD_COVER_HEIGHTS = {
    "apple": 1.65, "beet": 1.54, "bowl-cereal": 1.63, "can-open": 1.68, "can-small": 1.49,
    "candy-bar-wrapper": 1.31, "carton-small": 1.65, "cheese-cut": 1.42, "corn-dog": 1.35,
    "croissant": 1.48, "cup-coffee": 1.50, "cup-saucer": 1.55, "cupcake": 1.70,
    "egg-cup": 1.36, "fries": 1.58, "glass": 1.46, "lemon": 1.36,
    "muffin": 1.66, "mug": 1.61, "mushroom": 1.50, "orange": 1.60, "pear": 1.70,
    "pudding": 1.57, "radish": 1.35, "rice-ball": 1.63, "sandwich": 1.50,
    "shaker-salt": 1.41, "soda-can": 1.65, "soda-can-crushed": 1.32, "strawberry": 1.39,
}
TABLETOP_KITS = {"furniture-kit", "toy-car-kit", "food-kit", "brick-kit"}
# The standard racer should be about 3.7 game metres long next to a 1.55 m
# runner. Resize the cars separately so prebuilt course joints are unchanged.
TOY_CAR_SCALE_MULTIPLIER = 2.5
CLEAR = ("glass", "lens", "flame")
DARK_HOLES_OK = {"boombox"}


class NeedsCutout(Exception):
    pass
KENNEY = VENDOR / "kenney"
AO_STRENGTH = 0.6

NAMES = {
    "SchoolDesk_01": "学校の机", "WoodenTable_01": "木のローテーブル", "coffee_table_round_01": "丸いコーヒーテーブル",
    "modern_coffee_table_01": "モダンなコーヒーテーブル", "Sofa_01": "ソファ", "ArmChair_01": "アームチェア",
    "Ottoman_01": "オットマン", "painted_wooden_cabinet": "白い戸棚", "painted_wooden_shelves": "赤い小棚",
    "painted_wooden_table": "青いテーブル", "painted_wooden_chair_01": "白い椅子", "painted_wooden_stool": "白いスツール",
    "wooden_display_shelves_01": "マス目の棚", "side_table_01": "木のサイドテーブル", "drawer_cabinet": "引き出し棚",
    "modern_wooden_cabinet": "木のテレビ台", "plastic_monobloc_chair_01": "プラスチックの椅子",
    "rubber_duck_toy": "アヒルのおもちゃ", "gamepad": "ゲームパッド", "gaming_console": "ゲーム機",
    "chess_set": "チェスセット", "alarm_clock_01": "目覚まし時計", "book_encyclopedia_set_01": "百科事典",
    "binder_notebook": "バインダー", "stationery_supplies": "文房具", "boombox": "ラジカセ", "Television_01": "テレビ",
    "american_football": "アメフトのボール", "baseball_01": "野球ボール", "plastic_crate_01": "プラスチックの箱",
    "cardboard_box_01": "段ボール箱", "carved_wooden_elephant": "木の象", "throw_pillows_01": "クッション",
    "tea_set_01": "ティーセット", "strawberry_chocolate_cake": "いちごのケーキ", "food_apple_01": "りんご",
    "lemon": "レモン", "wooden_cutting_board": "まな板", "Ukulele_01": "ウクレレ", "wicker_basket_02": "かご",
    "vintage_suitcase": "スーツケース",
}

COMPONENTS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
TYPES = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}


class Gltf:
    def __init__(self, path):
        self.path = path
        if path.suffix.lower() == ".glb":  # Header, JSON chunk, then the binary chunk.
            data = path.read_bytes()
            magic, _, _ = struct.unpack_from("<4sII", data)
            json_length, json_type = struct.unpack_from("<I4s", data, 12)
            if magic != b"glTF" or json_type != b"JSON":
                raise ValueError(f"{path.name} is not a GLB file")
            self.doc = json.loads(data[20:20 + json_length])
            offset = 20 + json_length
            binary = b""
            if offset < len(data):
                bin_length, bin_type = struct.unpack_from("<I4s", data, offset)
                binary = data[offset + 8:offset + 8 + bin_length] if bin_type[:3] == b"BIN" else b""
            self.buffers = [binary if "uri" not in b else (path.parent / b["uri"]).read_bytes()
                            for b in self.doc["buffers"]]
        else:
            self.doc = json.loads(path.read_text(encoding="utf-8"))
            self.buffers = [(path.parent / b["uri"]).read_bytes() for b in self.doc["buffers"]]

    def accessor(self, index):
        a = self.doc["accessors"][index]
        view = self.doc["bufferViews"][a["bufferView"]]
        dtype = np.dtype(TYPES[a["componentType"]])
        width = COMPONENTS[a["type"]]
        start = view.get("byteOffset", 0) + a.get("byteOffset", 0)
        stride = view.get("byteStride", dtype.itemsize * width)
        raw = np.frombuffer(self.buffers[view["buffer"]], np.uint8, count=stride * (a["count"] - 1) +
                            dtype.itemsize * width, offset=start)
        rows = np.lib.stride_tricks.as_strided(raw, (a["count"], dtype.itemsize * width), (stride, 1))
        data = np.ascontiguousarray(rows).view(dtype).reshape(a["count"], width)
        if a.get("normalized"):
            data = data.astype(np.float32) / np.iinfo(dtype).max
        return data.astype(np.float32) if width > 1 or dtype == np.float32 else data

    def image(self, texture):
        image = self.doc["images"][self.doc["textures"][texture["index"]]["source"]]
        if "uri" in image:
            return Image.open(self.path.parent / image["uri"])
        view = self.doc["bufferViews"][image["bufferView"]]
        start = view.get("byteOffset", 0)
        return Image.open(io.BytesIO(self.buffers[view["buffer"]][start:start + view["byteLength"]]))

    def world_matrices(self):
        nodes = self.doc["nodes"]
        result = {}

        def local(node):
            if "matrix" in node:
                return np.array(node["matrix"], dtype=np.float64).reshape(4, 4).T
            t = np.eye(4)
            t[:3, 3] = node.get("translation", [0, 0, 0])
            x, y, z, w = node.get("rotation", [0, 0, 0, 1])
            r = np.eye(4)
            r[:3, :3] = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
            s = np.diag(node.get("scale", [1, 1, 1]) + [1])
            return t @ r @ s

        def walk(index, parent):
            matrix = parent @ local(nodes[index])
            result[index] = matrix
            for child in nodes[index].get("children", []):
                walk(child, matrix)

        scene = self.doc["scenes"][self.doc.get("scene", 0)]
        for root in scene["nodes"]:
            walk(root, np.eye(4))
        return result


def sheet(gltf, material):
    pbr = material.get("pbrMetallicRoughness", {})
    factor = np.array(pbr.get("baseColorFactor", [1, 1, 1, 1]), dtype=np.float32)
    if "baseColorTexture" not in pbr:  # A flat-coloured material: one texel of its factor.
        base = Image.new("RGBA", (4, 4), (255, 255, 255, 255))
    else:
        base = gltf.image(pbr["baseColorTexture"]).convert("RGBA")
    rgba = np.asarray(base, dtype=np.float32) / 255 * factor
    rgb = rgba[..., :3]
    if material.get("alphaMode") == "MASK":
        rgb = rgb * rgba[..., 3:4]
    if "occlusionTexture" in material:
        occlusion = gltf.image(material["occlusionTexture"]).convert("RGB")
        if occlusion.size != base.size:
            occlusion = occlusion.resize(base.size, Image.Resampling.LANCZOS)
        ao = np.asarray(occlusion, dtype=np.float32)[..., :1] / 255
        rgb = rgb * (1 - AO_STRENGTH + AO_STRENGTH * ao)
    return Image.fromarray(np.clip(rgb * 255 + .5, 0, 255).astype(np.uint8), "RGB")


def triangles(gltf, nodes=None):
    """Return {material index: (N,3,8) vertices} in glTF metres, plus the glass count skipped."""
    out, skipped = {}, 0
    matrices = gltf.world_matrices()
    for node_index, node in enumerate(gltf.doc["nodes"]):
        if "mesh" not in node or node_index not in matrices or (nodes is not None and node.get("name") not in nodes):
            continue
        matrix = matrices[node_index]
        normal_matrix = np.linalg.inv(matrix[:3, :3]).T
        for primitive in gltf.doc["meshes"][node["mesh"]]["primitives"]:
            if primitive.get("mode", 4) != 4:
                raise ValueError(f"{gltf.path.name}: only triangle lists are supported")
            material_index = primitive["material"]
            material = gltf.doc["materials"][material_index]
            # On this desk toy the jar is the silhouette between the lid
            # and base. Keep the original geometry, rendering it like
            # frosted plastic with the opaque district photo material.
            frosted_jar = gltf.path.stem == "kitchenBlender" and material.get("name", "").lower() == "glass"
            if material.get("alphaMode", "OPAQUE") != "OPAQUE" and not frosted_jar:
                if any(word in material.get("name", "").lower() for word in CLEAR):
                    skipped += 1
                    continue
                if gltf.path.parent.name not in DARK_HOLES_OK:
                    raise NeedsCutout(f"see-through material {material.get('name')}")
            attributes = primitive["attributes"]
            uv_set = material.get("pbrMetallicRoughness", {}).get("baseColorTexture", {}).get("texCoord", 0)
            position = gltf.accessor(attributes["POSITION"]).astype(np.float64)
            index = gltf.accessor(primitive["indices"]).reshape(-1) if "indices" in primitive else np.arange(len(position))
            uv_key = f"TEXCOORD_{uv_set}"
            uv = gltf.accessor(attributes[uv_key]) if uv_key in attributes else np.zeros((len(position), 2), np.float32)
            transform = (material.get("pbrMetallicRoughness", {}).get("baseColorTexture", {})
                         .get("extensions", {}).get("KHR_texture_transform"))
            if transform:  # uv' = offset + R(rotation) * (scale * uv), as the extension defines.
                sx, sy = transform.get("scale", [1, 1])
                angle = transform.get("rotation", 0)
                c, s_ = np.cos(angle), np.sin(angle)
                scaled = uv * [sx, sy]
                uv = np.stack([c * scaled[:, 0] + s_ * scaled[:, 1], -s_ * scaled[:, 0] + c * scaled[:, 1]], 1)
                uv = (uv + transform.get("offset", [0, 0])).astype(np.float32)
            if "NORMAL" in attributes:
                normal = gltf.accessor(attributes["NORMAL"]).astype(np.float64)
            else:  # Flat normals from the faces that use each vertex.
                tri = position[index.reshape(-1, 3)]
                face = np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0])
                normal = np.zeros_like(position)
                for corner in range(3):
                    np.add.at(normal, index.reshape(-1, 3)[:, corner], face)
            position = position @ matrix[:3, :3].T + matrix[:3, 3]
            normal = normal @ normal_matrix.T
            normal /= np.maximum(np.linalg.norm(normal, axis=1, keepdims=True), 1e-12)
            if np.linalg.det(matrix[:3, :3]) < 0:  # A mirrored node reverses the winding.
                index = index.reshape(-1, 3)[:, ::-1].reshape(-1)
            vertices = np.concatenate([position, uv, normal], axis=1)[index].reshape(-1, 3, 8)
            out.setdefault(material_index, []).append(vertices)
    return {k: np.concatenate(v) for k, v in out.items()}, skipped


def to_game(vertices, scale):
    """glTF metres (Y up) -> game metres (Z up), enlarged by scale."""
    v = vertices.copy()
    v[..., 0], v[..., 1], v[..., 2] = vertices[..., 0], -vertices[..., 2], vertices[..., 1]
    v[..., 5], v[..., 6], v[..., 7] = vertices[..., 5], -vertices[..., 7], vertices[..., 6]
    v[..., :3] *= scale
    return v


def write_mesh(path, batches):
    blocks = [np.empty((0, 3, 8), np.float32)] * MATERIAL_COUNT + batches
    raw = bytearray(struct.pack("<4sI", b"MW04", len(blocks)))
    for block in blocks:
        raw += struct.pack("<I", len(block) * 3)
        raw += block.astype("<f4", copy=False).tobytes()
    path.write_bytes(struct.pack("<4sI", b"MWZ4", len(raw)) + zlib.compress(bytes(raw), 9))


def longest_side(groups):
    xyz = np.concatenate([vertices[..., :3].reshape(-1, 3) for vertices in groups])
    return float(np.ptp(xyz, axis=0).max())


def convert(asset_id, path, scale, meta, real_mm=None, desk_metres=None, nodes=None, sheet_cache=None):
    gltf = path if isinstance(path, Gltf) else Gltf(path)
    by_material, skipped = triangles(gltf, nodes)
    order = sorted(by_material)
    if desk_metres:
        scale = desk_metres * TOY_SCALE / longest_side(by_material.values())
    elif real_mm:
        largest = longest_side(by_material.values())
        expected = max(real_mm) / 1000
        # Only wrong export units are corrected: leaving out glass (a lamp
        # chimney, say) legitimately makes a model smaller than published.
        if largest > 0 and not .5 < largest / expected < 2:
            print(f"{asset_id:40s} rescaled: geometry {largest:.3f} vs published {expected:.3f} m")
            scale *= expected / largest
    batches = [to_game(by_material[m], scale) for m in order]
    corners = np.concatenate([b[..., :3].reshape(-1, 3) for b in batches])
    lo, hi = corners.min(0), corners.max(0)
    shift = np.array([-(lo[0] + hi[0]) / 2, -(lo[1] + hi[1]) / 2, -lo[2]])
    for b in batches:
        b[..., :3] += shift
    folder = OUT / asset_id
    (folder / "Facades").mkdir(parents=True, exist_ok=True)
    for old in (folder / "Facades").glob("Kannai_*.jpg"):
        old.unlink()
    for n, material_index in enumerate(order):
        output = folder / "Facades" / f"Kannai_{n}.jpg"
        if sheet_cache is None:
            sheet(gltf, gltf.doc["materials"][material_index]).save(output, quality=95, subsampling=0)
        else:
            if material_index not in sheet_cache:
                image = io.BytesIO()
                sheet(gltf, gltf.doc["materials"][material_index]).save(image, format="JPEG", quality=95, subsampling=0)
                sheet_cache[material_index] = image.getvalue()
            output.write_bytes(sheet_cache[material_index])
    write_mesh(folder / "prop.mesh", batches)
    size = (hi - lo).round(3).tolist()
    triangles_total = int(sum(len(b) for b in batches))
    print(f"{asset_id:40s} {size[0]:6.2f} x {size[1]:6.2f} x {size[2]:6.2f} m  {triangles_total:6d} tris"
          f"  {len(batches)} sheets{f'  ({skipped} glass parts left out)' if skipped else ''}")
    return {**meta, "scale": round(scale, 4), "size_m": size, "triangles": triangles_total, "sheets": len(batches)}


def sources():
    """Yield (prop id, model file, scale, manifest fields) for every registered model."""
    polyhaven = json.loads((HERE / "sources.json").read_text(encoding="utf-8"))
    for asset_id, record in sorted(polyhaven.items(), key=lambda kv: (kv[1]["role"] != "terrain", kv[0].lower())):
        model = next((VENDOR / asset_id).glob("*.gltf"), None)
        if model:
            yield asset_id, model, TOY_SCALE, {
                "name": NAMES.get(asset_id, record["name"]), "role": record["role"], "kit": "polyhaven",
                "source": record["page"], "authors": record["authors"], "license": record["license"]}, \
                record.get("dimensions_mm")
    ledger = HERE / "sources-kenney.json"
    kits = json.loads(ledger.read_text(encoding="utf-8")) if ledger.exists() else {}
    for kit, record in sorted(kits.items()):
        if kit in TABLETOP_KITS:
            continue
        for model in sorted((KENNEY / kit).rglob("GLB format/*.glb")):
            yield f"kenney-{kit}-{model.stem}", model, KENNEY_SCALE, {
                "name": model.stem.replace("-", " "), "role": "building", "kit": kit,
                "source": record["page"], "authors": [record["author"]], "license": record["license"]}, None


def tabletop_sources(selected=None):
    kits = json.loads((HERE / "sources-kenney.json").read_text(encoding="utf-8"))
    for kit in sorted(TABLETOP_KITS if selected is None else selected):
        models = {p.stem: p for p in (KENNEY / kit / "Models").rglob("*.glb")}
        if kit == "furniture-kit":
            for key, (name, size) in DESK_ITEMS.items():
                yield kit, kits[kit], models[key], name, "cover", TOY_SCALE, size
        elif kit == "food-kit":
            for key, (name, size) in FOOD_ITEMS.items():
                if key in FOOD_COVER_HEIGHTS:
                    by_material, _ = triangles(Gltf(models[key]))
                    xyz = np.concatenate([v[..., :3].reshape(-1, 3) for v in by_material.values()])
                    dimensions = np.ptp(xyz, axis=0)
                    size = FOOD_COVER_HEIGHTS[key] / TOY_SCALE * dimensions.max() / dimensions[1]
                yield kit, kits[kit], models[key], name, "cover", TOY_SCALE, size
        elif kit == "brick-kit":
            # One scale preserves stud spacing. Broad bricks are ~1.49 m high:
            # above the regular jump (~1.07 m), below the Spade double jump (~2.14 m).
            base, _ = triangles(Gltf(models["bevel-hq-brick-1x1"]))
            xyz = np.concatenate([v[..., :3].reshape(-1, 3) for v in base.values()])
            scale = 1.04 / np.ptp(xyz[:, 0])
            for key, model in sorted(models.items()):
                if not key.startswith("bevel-hq-"):
                    continue  # Same shapes in other detail/edge treatments.
                shape = key.removeprefix("bevel-hq-")
                kind, _, shape = shape.partition("-")
                form = shape.replace("slope-corner-outside-inverted", "外角逆スロープ")
                form = form.replace("slope-corner-inside-inverted", "内角逆スロープ")
                form = form.replace("slope-corner-outside", "外角スロープ").replace("slope-corner-inside", "内角スロープ")
                form = form.replace("slope-inverted", "逆スロープ").replace("slope", "スロープ")
                form = form.replace("corner", "角").replace("round", "丸").replace("-", " ").replace("x", "×")
                name = ("ブロック " if kind == "brick" else "薄型ブロック ") + form
                yield kit, kits[kit], model, name, "cover", scale, None
        else:
            # Set a short narrow track section to 15 cm and keep the track
            # pieces and supports at the same scale so they still fit together.
            tracks, _ = triangles(Gltf(models["track-narrow-straight"]))
            scale = .15 * TOY_SCALE / longest_side(tracks.values())
            for key, model in sorted(models.items()):
                if key == "smoke" or key.startswith("track-striped-"):
                    continue  # effect, or cosmetic duplicate of the same shape
                role = "terrain" if key.startswith(("track-", "supports")) else "cover"
                variant_scale = scale * TOY_CAR_SCALE_MULTIPLIER if key.startswith("vehicle-") else scale
                yield kit, kits[kit], model, TOY_NAMES.get(key, key.replace("-", " ")), role, variant_scale, None


def add_tabletop(manifest, selected=None):
    source = list(tabletop_sources(selected))  # Validate selected inputs before writing anything.
    for kit, record, path, name, role, scale, target in source:
        key = f"kenney-{kit}-{path.stem.lower()}"
        meta = {"name": name, "role": role, "kit": kit, "source": record["page"],
                "authors": [record["author"]], "license": record["license"]}
        manifest["props"][key] = convert(key, path, scale, meta, desk_metres=target)


def add_single_props(manifest):
    props = manifest["props"]
    for parent, pieces in SPLIT_SETS.items():
        meta = props[parent]
        gltf = Gltf(next((VENDOR / parent).glob("*.gltf")))
        names = {node.get("name") for node in gltf.doc["nodes"] if "mesh" in node}
        if any(not set(nodes) <= names for _, nodes in pieces.values()):
            raise ValueError(f"{parent}: the original assembly changed")
        cache = {}
        for part, (name, nodes) in pieces.items():
            key = f"{parent}-{part}"
            piece = {field: meta[field] for field in ("role", "kit", "source", "authors", "license")}
            piece.update(name=name, split_from=parent, source_nodes=nodes)
            props[key] = convert(key, gltf, meta["scale"], piece, nodes=nodes, sheet_cache=cache)
            if min(props[key]["size_m"]) <= 0:
                raise ValueError(f"{key}: no usable volume")
        meta["catalog_hidden"] = True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tabletop", action="store_true", help="only add tabletop packs; keep existing prop files")
    parser.add_argument("--kit", action="append", choices=sorted(TABLETOP_KITS), help="limit --tabletop to a named kit")
    parser.add_argument("--split-sets", action="store_true", help="derive single items from authored layouts only")
    args = parser.parse_args()
    if args.kit and not args.tabletop:
        parser.error("--kit requires --tabletop")
    ledger = OUT / "props.json"
    if args.tabletop or args.split_sets:
        manifest = json.loads(ledger.read_text(encoding="utf-8"))
        if args.tabletop:
            add_tabletop(manifest, set(args.kit) if args.kit else None)
        if args.split_sets:
            add_single_props(manifest)
        ledger.write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        return
    manifest = {
        "toy_scale": TOY_SCALE,
        "units": "game metres; z up, origin at the centre of the footprint on the floor",
        "credit": "Models from Poly Haven (polyhaven.com) and Kenney (www.kenney.nl), CC0 1.0. "
                  "Scaled and recoloured for Mapwar by Tools/Art/Props/convert.py.",
        "props": {},
        "excluded": {},
    }
    failed = []
    for asset_id, model, scale, meta, real_mm in sources():
        try:
            manifest["props"][asset_id] = convert(asset_id, model, scale, meta, real_mm)
        except NeedsCutout as reason:
            manifest["excluded"][asset_id] = f"needs a cut-out material ({reason})"
            print(f"{asset_id:40s} excluded: {reason}")
        except (OSError, ValueError, KeyError, IndexError, struct.error, np.linalg.LinAlgError) as error:
            failed.append(asset_id)
            print(f"{asset_id:40s} FAILED {type(error).__name__}: {error}")
    if failed:
        raise SystemExit(f"{len(failed)} not converted: {', '.join(failed)}")
    add_tabletop(manifest)
    add_single_props(manifest)
    for folder in OUT.iterdir():  # Drop props from earlier runs that are no longer produced.
        if folder.is_dir() and folder.name not in manifest["props"] and (folder / "prop.mesh").exists():
            for file in sorted(folder.rglob("*"), reverse=True):
                file.unlink() if file.is_file() else file.rmdir()
            folder.rmdir()
    ledger.write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
