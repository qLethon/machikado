---
name: kimodo-game-motion
description: Mapwar のプレイアブルキャラクターに動作を追加する、または演技を作り直すとき、Kimodo の実推論からゲーム用モーションを作る。
---

# Kimodo でゲーム用モーションを作る

- 新しい演技はすべて Kimodo で生成する。腕・脚・体幹を含む元テイクを保存する。標準採用は Kimodo A（軽やか）。既存クリップのループや指の接触を直すときは、その動作の保存済み Kimodo テイクを活用する。
- `Tools/MotionLibrary/performances.json` または `jobs.py` に、実際の操作、持ち物、左右の手の役割、動く方向、始めと終わりの姿勢を英文で登録する。UE 同梱の Kimodo を使える Python から `python Tools/MotionLibrary/generate_kimodo.py <演技ID>` を実行する。推論した3テイクを `Samples/Kimodo` に保存し、プロンプト・シード・variation と対応づける。
- `catalog.py` または `expand.py` でゲームの状態に割り当てる。リターゲットは生成された肩・肘・手首、腰・膝・足首の軌跡を基準にする。ゲームの尺、接地、両手と道具の接触に合わせる補正は、元の演技と対応づけて説明できる範囲にする。必要な軌道が元テイクに出ていなければプロンプトやシードを変えて再生成する。
- `python Tools/MotionLibrary/pack.py --default` と `python Tools/MotionLibrary/verify.py` で試写・本編のバンクを照合する。手元が変わる場合は `first_person.py` も実行する。選択画面には使用したテイクのプロンプトを載せる。
- 元テイクとゲーム用の動きを、通常速度とコマ送りで正面・横から比べる。腕は持ち上げる途中・切り返し・振り終わりの肘の向き、前腕のねじれ、袖の潰れ、指と道具の位置を確認する。最後に本編で入力して一人称・三人称を確認する。

この開発機では `MotionLab59` の Python と RTX 5070 Ti 対応の PyTorch で推論を確認済み。リポジトリのルートで実行する例。

```powershell
$env:PYTHONPATH = "$env:LOCALAPPDATA/MapwarTools/hy-motion-gpu"
& "$env:USERPROFILE/Unreal Projects/MotionLab59/Intermediate/PipInstall/Scripts/python.exe" Tools/MotionLibrary/generate_kimodo.py SpadeOverhead
```

`hy-motion-gpu` は共有の PyTorch 環境。生成スクリプトが呼び出すモデルは UE の Kimodo。実行例の演技 ID は今回登録したものに置き換える。

## モーションと効果音を合わせる

- 音を伴う動作は、制作時に「何が起きた瞬間に、どの音が聞こえるか」を決める。足音は左右それぞれの靴底が着いた瞬間、着地音は体重を受け始める瞬間に合わせる。道具を振る風切り音は振りが最も速いところ、打音は実際に当たった瞬間に合わせる。
- 本編で再生する姿勢やゲームの接触イベントを発音の基準にする。移動には既存の `gameaudio::Footsteps` を使う。操作が効く時刻がゲーム側で決まっている動作は、そのイベントにモーションと音の両方を合わせる。
- 本編を操作して映像と音を一緒に収録し、まず通常速度でリズムを確かめる。ずれたら接触フレームと音の立ち上がりを照合する。ループする動作は速度変更と継ぎ目、途中で止められる動作はキャンセルも試し、音の抜け・二重鳴り・停止後の余分な一音を確認する。足音と着地音には実機テスト `Mapwar.Audio.Footsteps` を使える。
