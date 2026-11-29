import os
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

default_out = Path(__file__).resolve().parents[1] / "Content" / "District"
fonts = Path(os.environ["WINDIR"]) / "Fonts"
paper = (232, 229, 214)
dark = (22, 33, 38)
mint = (146, 190, 175)
orange = (247, 159, 93)


def font(size, bold=False):
    return ImageFont.truetype(
        str(fonts / ("YuGothB.ttc" if bold else "YuGothM.ttc")), size
    )


def latin(size):
    return ImageFont.truetype(str(fonts / "bahnschrift.ttf"), size)


def render(out, lat, lon, stats):
    im = Image.new("RGB", (1280, 720), dark)
    d = ImageDraw.Draw(im)
    d.rectangle((494, 0, 1279, 719), fill=(32, 46, 50))


    def txt(x, y, s, f, col):
        d.text((x, y), s, font=f, fill=col, anchor="lt")


    txt(52, 116, "選択した地点", font(47, True), paper)
    txt(54, 181, f"{lat:.6f},  {lon:.6f}", latin(19), mint)
    d.line((53, 229, 439, 229), fill=(66, 82, 82))
    txt(53, 254, "スタート地点を選択", font(24, True), paper)
    txt(53, 303, "右の地図をクリックして街に入ります。", font(16), paper)
    txt(53, 336, "60秒で光のビーコンをいくつ撃てるか", font(16), paper)
    txt(53, 366, "挑戦してみよう。", font(16), paper)
    txt(53, 411, "Enter　ピンの近くから出発", font(16, True), orange)
    count = stats["textured_buildings"]
    label = f"現地の外壁写真あり　{count} 棟" if count else "この範囲の外壁写真は未収録"
    txt(53, 462, label, font(18, True), mint)
    d.line((53, 602, 439, 602), fill=(66, 82, 82))
    txt(53, 619, "WASD  移動    /    Shift  ダッシュ", font(15), paper)
    txt(53, 646, "Space  ジャンプ    /    Ctrl  しゃがむ", font(15), paper)
    txt(53, 673, "マウス  視点    /    左クリック  射撃    /    Esc  一時停止", font(15), paper)
    txt(574, 36, "出発地点", font(19, True), paper)
    txt(1010, 40, "500 m  ×  500 m", latin(16), mint)
    chart = Image.open(out / "chart.png").resize((584, 584), Image.Resampling.LANCZOS)
    im.paste(chart, (574, 72))
    px, py = 574 + 292, 72 + 292
    d.ellipse((px-9, py-9, px+9, py+9), fill=dark, outline=paper, width=2)
    d.ellipse((px-4, py-4, px+4, py+4), fill=orange)
    d.rectangle((574, 72, 1157, 655), outline=(176, 190, 174), width=2)
    d.polygon(((1188, 110), (1194, 89), (1200, 110), (1194, 106)), fill=paper)
    txt(1189, 65, "N", latin(14), mint)
    txt(
        574,
        675,
        "© OpenStreetMap contributors · OpenFreeMap · © OpenMapTiles",
        font(12),
        mint,
    )
    elevation = stats["elevation_source"]
    credit = []
    if stats["ground_texture"] == "GSI seamlessphoto" or "GSI DEM" in elevation:
        credit.append("国土地理院（加工）")
    if "Mapzen" in elevation:
        credit.append("Mapzen Terrain Tiles")
    if stats["road_sources"] or stats["building_sources"] or "PLATEAU" in elevation or stats["surveyed_trees"] or stats["surveyed_fixtures"]:
        credit.append("Project PLATEAU")
    txt(574, 693, " ／ ".join(credit), font(11), mint)
    im.save(out / "selector.png")
