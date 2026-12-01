"""Artist-reviewed groupings: one palette prop per physically separate item."""

# key -> (display name, original GLTF node names). Lids are kept with their
# containers, and duplicate copies of identical chess pieces are not repeated.
SPLIT_SETS = {
    "stationery_supplies": {
        key.replace("_", "-"): (name, (f"stationery_supplies_{key}",))
        for key, name in {
            "pen_red": "赤ペン", "pen_blue": "青ペン", "pen_fancy": "万年筆",
            "pencilcup": "ペン立て", "eraser": "消しゴム",
            "pencil_new_a": "新品の鉛筆 A", "pencil_new_b": "新品の鉛筆 B",
            "pencil_used": "使いかけの鉛筆", "pencil_old": "短い鉛筆",
        }.items()
    },
    "chess_set": {
        "board": ("チェス盤", ("board",)),
        **{
            f"{color}-{key}": (label + name, (f"piece_{key}_{color}{tail}",))
            for color, label in (("white", "白の"), ("black", "黒の"))
            for key, name, tail in (
                ("pawn", "ポーン", "_01"), ("rook", "ルーク", "_01"), ("bishop", "ビショップ", "_01"),
                ("knight", "ナイト", "_01"), ("king", "キング", ""), ("queen", "クイーン", ""),
            )
        },
    },
    "book_encyclopedia_set_01": {
        f"book-{i:02}": (f"百科事典 {i:02}巻", (f"book_encyclopedia_set_01_book{i:02}",))
        for i in range(1, 21)
    },
    "postcard_set_01": {
        f"card-{i:02}": (f"絵はがき {i:02}", (f"postcard_{i:02}",))
        for i in range(1, 21)
    },
    "tea_set_01": {
        key: (name, tuple(f"tea_set_01_{node}" for node in nodes))
        for key, name, nodes in (
            ("teapot", "陶器のティーポット", ("teapot_01", "teapot_01_lid")),
            ("sugar-cup", "砂糖入れ", ("sugar_cup_01", "sugar_cup_01_lid")),
            ("cup-a", "ティーカップ A", ("cup_small_01",)),
            ("cup-b", "ティーカップ B", ("cup_small_02",)),
            ("saucer-a", "ソーサー A", ("saucer_circular_03",)),
            ("saucer-b", "ソーサー B", ("saucer_circular_04",)),
            ("plate-square", "角皿", ("plate_large_square_01",)),
            ("plate-round", "丸皿", ("plate_large_circular_03",)),
        )
    },
    "binder_notebook": {
        "open": ("開いたバインダー", ("binder_notebook",)),
        "closed": ("閉じたバインダー", ("binder_notebook_closed",)),
    },
    "throw_pillows_01": {
        "a": ("クッション A", ("throw_pillows_01_pillow01",)),
        "b": ("クッション B", ("throw_pillows_01_pillow02",)),
    },
    "outdoor_table_chair_set_01": {
        "table": ("屋外のテーブル", ("outdoor_table_chair_set_01_table",)),
        "chair-a": ("屋外の椅子 A", ("outdoor_table_chair_set_01_chair_01",)),
        "chair-b": ("屋外の椅子 B", ("outdoor_table_chair_set_01_chair_02",)),
    },
    "brass_candleholders": {
        str(i): (f"真鍮の燭台 {i}", (f"brass_candleholder_{i:02}",)) for i in range(1, 4)
    },
    "brass_goblets": {
        str(i): (f"真鍮のゴブレット {i}", (f"brass_goblet_{i:02}",)) for i in range(1, 4)
    },
    "long_life_food": {
        key: (name, (f"long_life_food_{key}",))
        for key, name in (("milk", "牛乳パック"), ("tomatoes", "トマトの保存缶"),
                          ("beans", "豆の保存缶"), ("sardines", "イワシの保存缶"))
    },
    "russian_food_cans_01": {
        key: (name, (f"russian_food_cans_01_{node}",))
        for key, name, node in (("box", "塩の箱", "salt_box"), ("milk", "練乳の缶", "can_cond"),
                                ("fish", "魚の缶", "can_fish"))
    },
    "screwdrivers_02": {
        key: (name, (f"screwdrivers_02_{key}",))
        for key, name in (("a", "ドライバー A"), ("b", "ドライバー B"))
    },
    "office_notepads": {
        key.replace("_", "-"): (name, (f"office_notepads_{key}",))
        for key, name in (("yellow_pad", "黄色のメモ帳"), ("note_stack", "メモ用紙の束"),
                          ("sticky_stack", "付箋の束"), ("a4_stack", "コピー用紙の束"))
    },
}
