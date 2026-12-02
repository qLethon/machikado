# 開発ガイド

## Windows の開発環境

ゲーム本体は Unreal Engine 5.8 の C++ プロジェクトです。UE 5.8、MSVC の x64 C++ ビルドツール、Windows SDK、.NET Framework 4.8.1 Developer Pack、Git、uv、Python 3.11 以降を用意します。PowerShell で `py -3 --version` が実行できることを確認してください。uv はゲーム内で街を生成するワーカーと、同梱の関内マップの準備に使います。P2P 通信プログラムを作り直す場合は Rust、ゲーム用キャラクターメッシュを調整して書き出す場合は Node.js も必要です。

リポジトリ直下の PowerShell で実行します。初回の街の生成では公開データを取得するため、インターネットに接続してください。

```powershell
.\Play-UE.cmd -Check
```

| 操作 | コマンドまたは出力先 |
| --- | --- |
| Unreal Editor で開く | `.\Play-UE.cmd -Editor` |
| ビルドしてゲームプレイを検証する | `.\Play-UE.cmd -Check` |
| 部屋の作成・参加を含めて検証する | `.\Play-UE.cmd -Check -RoomTest` |
| 通信プログラムを再ビルドして検証する | `.\Play-UE.cmd -Check -BuildPeer -RoomTest` |
| 検証済みの開発ビルドを起動する | `Build/Dev/Windows/Mapwar.exe` |
| 開発ビルドで個別テストを実行する | `.\Play-UE.cmd -Test -Suite Mapwar.Gameplay.IndoorWalk` |
| テストを通した Windows 版を ZIP にする | `.\Play-UE.cmd -Package` → `Build/Pin/Mapwar-Online-Windows.zip` |

標準以外の場所にエンジンを置いた場合は `-EnginePath` で指定できます。実行ごとのテスト結果とログは `Saved/Tests/` に保存されます。

## ソースを読む

| 場所 | 内容 |
| --- | --- |
| `Source/Mapwar/`、`Config/` | ゲームのルール、プレイヤー入力、描画、オンラインの部屋、UE の設定 |
| `Content/District/` | マップ、プレイアブルキャラクター、音声、地図表示用の画像 |
| `Online/` | Rust と iroh を使った P2P 通信。直接接続できない場合はリレーを使用 |
| `Tools/Art/`、`Tools/Audio/` | キャラクターやマップの制作データ、音の録音素材と生成スクリプト |
| `Tools/Build/`、`Tools/Test/`、`Tools/Release/` | ビルド、ゲームの自動テスト、リリースの作成と検証 |

スキャンルームとおちゃづけ・イン・ザ・ハウスは、ゲームで使うマップのデータを公開しています。撮影元の画像、間取りの原図、室内の編集用資料は制作者が手元で管理しています。

武器の設定と計測条件、キャラクター音声の生成元、実機での性能計測はそれぞれの資料にあります。[装備の仕様](https://github.com/qLethon/machikado/blob/main/Docs/WeaponVariants.md) · [武器の挙動](https://github.com/qLethon/machikado/blob/main/Docs/WeaponBehavior.md) · [バランスの評価](https://github.com/qLethon/machikado/blob/main/Docs/WeaponBalance.md) · [ノクスの音声](https://github.com/qLethon/machikado/blob/main/Docs/NoxVoice.md) · [性能計測](https://github.com/qLethon/machikado/blob/main/Docs/PerformanceDiagnostics.md)

## 手作りの対戦アリーナを更新する

`uv run Tools/Art/Stages/arenas.py` で印刷工房、レコード修理室、積み木の車庫、製本棚の回廊、ラジオ試験台のメッシュ・ナビ・地図画像を再生成します。元の形状、出現地点、スキャナーやジャンプ台は同じスクリプトで編集します。

この5枚では、小型マップの下限をキャストの床面（90 × 45 m、4,050 m²）とします。円環などは、外接寸法の中にある穴を除いた床面積で比べます。

## 座標から街を生成する

同梱の関内とゲーム内のピンは、同じ生成処理を使います。東京駅を中心に500 m四方の街を作り、ゲームで開く例です。

```powershell
$map = uv run Tools/build_district.py --lat 35.6812 --lon 139.7671
.\Play-UE.cmd -District "$map"
```

生成物は `Saved/Districts/` に座標と生成プログラムの版ごとに保存されます。PLATEAU の収録範囲では建物・写真・道路形状を使い、地物が足りない範囲を OpenStreetMap などで補います。現地の収録状況によって高さや道幅に推定値を含みます。

- `uv run Tools/build_district.py --prepare-common` で、路面や植生などの共通素材を準備できます。
- `uv run Tools/Test/audit_facades.py $map --output Saved/Tests/facades.csv` で、建物の外壁に使った写真と貼り付け座標を確認できます。
- `py -3 Tools/Test/bench_district.py` で、ピンを選んでから操作できるまでの時間や、保存済みマップの再開時間を計測できます。

## main から Windows 版を公開する

`main` が更新されると、GitHub Actions がコミットごとにリリースの下書きを用意します。Unreal Engine のある Windows ビルド用PCが同じコミットを取得し、ゲームプレイと通信をテストします。配布物の個人情報チェックとアップロード後の SHA-256 照合が通ると、ZIP と検証用の `.sha256` が公開されます。進捗はコミットの `release/windows` ステータスで確認できます。[GitHub Releases](https://github.com/qLethon/machikado/releases)

ビルド用PCには上記の開発環境のほか、GitHub CLI が必要です。リリースとコミットステータスを書き込めるアカウントで GitHub CLI にログインし、次のコマンドで定期実行を登録します。

```powershell
powershell -NoProfile -ExecutionPolicy RemoteSigned -File .\Tools\Release\install_windows_builder.ps1
```

登録した Windows ユーザーがサインインしている間、5分ごとに下書きを確認します。PC がオフラインの間は予約が残ります。登録を解除するには同じコマンドに `-Uninstall` を追加します。

## 地図と素材の出典

- 関内は国土交通省 Project PLATEAU で公開された横浜市の「3D都市モデル（Project PLATEAU）横浜市（2024年度）」を加工して使用しています。建物、外観の写真、道路、街路設備、植生は収録されたモデルに基づきます。[横浜市の配信データ](https://api.plateauview.mlit.go.jp/datacatalog/citygml/mm:53391530?types=bldg) · [PLATEAU の利用条件](https://www.mlit.go.jp/plateau/site-policy/)
- 大阪・関西万博のマップには、国土交通省 Project PLATEAU が公開する夢洲の会場モデルを加工して使用しています。このマップを含む配布版は非営利利用に限られます。[会場モデルの出典](https://www.geospatial.jp/ckan/dataset/plateau-27999-osaka-shi-2025) · [専用の利用規約](../ThirdParty/OsakaExpo-PLATEAU-License.pdf)
- 地図と地形には、国土地理院の標高タイルと空中写真、© OpenStreetMap contributors、OpenFreeMap、OpenMapTiles、Tilezen のデータを使用しています。日本の位置図には Natural Earth のデータを使用しています。[地理院タイル](https://maps.gsi.go.jp/development/ichiran.html) · [OpenStreetMap](https://www.openstreetmap.org/copyright) · [OpenFreeMap](https://openfreemap.org/) · [OpenMapTiles](https://openmaptiles.org/) · [Tilezen の出典一覧](https://github.com/tilezen/joerd/blob/master/docs/attribution.md) · [Natural Earth](https://www.naturalearthdata.com/about/terms-of-use/)
- 街路樹の樹形には Poly Haven の CC0 モデル「Tree Small 02」、HUD には Noto Sans JP のサブセットを使用しています。[Tree Small 02](https://polyhaven.com/a/tree_small_02) · [Noto Sans JP のライセンス](../ThirdParty/NotoSansJP-OFL.txt)
- ノクスのオリジナルボイスはAIで生成しました。Built with Fish Audio. 武器や操作の効果音には実物の打撃音や機構音を収録した素材を使っています。[音声のクレジット](../ThirdParty/MapwarNoxVoice.txt) · [Fish Audio 利用条件](../ThirdParty/FishAudioCommunityLicense.txt) · [録音素材の出典](../ThirdParty/MapwarPulseAudio.txt)
