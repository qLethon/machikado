# Mapwar モーション試写室

ブラウザーでルーメン・ノクス・ランナーのゲーム用動作を選ぶローカルアプリ。配布フォルダーの「モーションを選ぶ.cmd」で起動する。武器を持つ動作は左右で Kimodo の生成テイクを比較できる。素手の動作は Kimodo と HY-Motion 1.0 を同じ再生位置で比較できる。A は軽やか、B は弾む演技、C は控えめな演技。英語は各モデルへ送った元の指示文。

7武器のジャンプは、その場と8方向それぞれに踏み切り・上昇・頂点・落下・着地がある。「ジャンプ全体」を選ぶと5区間をまとめて採用できる。上の区間メニューで1区間だけ変更することもできる。移動ジャンプの試写速度は 3.5 m/s。本編ではプレイヤーの速度、地形、空中操作で飛距離が変わる。

選択はキャラクターごとに `%LOCALAPPDATA%/Mapwar/MotionStudio/<character>.mws` に保存され、次回のゲーム起動で読み込まれる。本編と書き出し用ZIPの標準は Kimodo の A「軽やか」。「選択を解除」でその動作を標準に戻せる。

「採用セットを書き出す（ZIP）」で3キャラ分の完成したゲーム用バンクと選択索引を出力する。ZIP内の `Content/District/FPS/motion-*.bin` を同じパスに入れてパッケージ化すると、その選択を配布版の標準として使える。

## 素材を更新する

`performances.json` と `jobs.py` に41種類の演技と元のシードがある。各モデルの3テイクを共通骨格に変換したデータは `Samples` に収録。`expand.py` と `catalog.py` がゲームの状態とタイミングを定義し、`bake.py` が各体格、接地、向き、玩具のグリップに合わせる。

武器付きの演技は `jobs.py` の `armed_performances()` から取得する。`generate_armed.py` は実際の玩具の持ち手からフレームごとの左右手首の位置・向きを作り、Kimodo に渡す。片手持ちの赤えんぴつは左手が柄に乗るフレームだけ両手を指定する。ジャンプの各区間と両手振りの各区間は一続きの元テイクを共有する。条件・英文指示・シード・3テイク分の全身骨格は `Samples/Kimodo/Armed` に保存する。生成環境で `python Tools/MotionLibrary/generate_armed.py` を実行すると、条件が変わった演技を再生成する。単体の例は `python Tools/MotionLibrary/generate_kimodo.py Gatling_Ready`。

NumPy と SciPy の入った Python で次を実行する。初期出力先は `~/Unreal Projects/MotionLab59/SourceAssets/GameMotionStudio`。ブラウザー用バンドルの生成には Node.js、three、esbuild を使う。

```powershell
python Tools/MotionLibrary/pack.py --default
python Tools/MotionLibrary/first_person.py
python Tools/MotionLibrary/preview_rig.py
node Tools/MotionLibrary/bundle.cjs
python Tools/MotionLibrary/verify.py
```

試写と本編は同じ MWM1 の骨格トラックを使う。選択用ファイルは JSON の選択索引と、採用したトラックのみを収める。ゲーム側で骨格・長さ・ループ・チャンネルが一致することを検証してから差し替える。モデルやシードを変えるには推論から、グリップやゲームの区間を変えるには保存済みのテイクから再生成する。
