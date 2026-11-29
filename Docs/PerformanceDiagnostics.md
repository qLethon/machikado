# 対戦中の重さ・通信の診断

通常のゲーム起動で、オンライン対戦中のフレーム時間と通信状態を自動記録します。プレイヤーがコマンドを入力する必要はありません。記録はゲームログに残り、画面には表示されません。

## ログの場所

配布版をこのリポジトリから起動した場合は `Build/Pin/Windows/Mapwar/Saved/Logs/Mapwar.log` を確認します。ZIPを別の場所へ展開した場合は、展開先の `Mapwar/Saved/Logs/Mapwar.log` です。開発版は `Build/Dev/Windows/Mapwar/Saved/Logs/Mapwar.log` です。ログが切り替わると同じフォルダーに `Mapwar-backup-*.log` が残ります。

再現したら、**ホストと参加者の両方**でゲームを終了し、それぞれの `Mapwar.log` を保存します。発生したおおよその時刻と、どちらの画面が重かったかも控えます。ログには接続処理などの既存メッセージも含まれるため、外部へ渡す前に内容を確認してください。

PowerShell で診断行だけ先に見るなら、展開先で次を実行します。

```powershell
Select-String -Path 'Mapwar/Saved/Logs/Mapwar.log' -Pattern 'MAPWAR_(FRAME_SUMMARY|HITCH|NET_SUMMARY|NET_EVENT|PROFILE_SAVE)'
```

## 見る項目

| 行の先頭 | 内容 |
| --- | --- |
| `MAPWAR_FRAME_SUMMARY` | 約10秒間のフレーム数、平均、p50/p95/p99、最長フレーム、33/50/100 ms以上の回数。`background_frames` はゲームが前面にないフレーム数。 |
| `MAPWAR_HITCH` | 引っかかりの発生日時 `utc` とゲーム内時刻、最長フレーム時間、ゲーム処理・通信処理・描画スレッド等の時間。詳細は10秒当たり重いものから最大4件に制限し、省略数は summary の `details_dropped` に記録。 |
| `MAPWAR_NET_SUMMARY` | 約10秒間と接続終了時の経路、往復遅延、QUIC送信パケットの損失判定、入力欠番、予測補正など。`peer` は席番号、`role` は host/guest。 |
| `MAPWAR_NET_EVENT` | 経路変更、損失の急増、接続・切断、送信キュー満杯などの時点。 |
| `MAPWAR_PROFILE_SAVE` | 戦績などの同期保存に8 ms以上かかったときの保存所要時間。 |

`MAPWAR_NET_SUMMARY` の `quic_sent` と `quic_lost` はその集計区間で**送信側のQUICが**送信・損失と判定したパケット数です。`quic_loss_pct` はその比率で、区間に送信がなければ `na` です。以前の区間に送ったパケットが後から損失判定されるため、短い区間では100%を超える場合もあります。これは物理的なUDPパケット損失率そのものではありません。再送、経路変更、接続終了の影響があるため、両端のログと同時刻のフレーム記録を合わせて読みます。`quic_reset` は接続内の累積計数が戻った回数で、その前後の差分を混ぜません。

`app_gap` は入力番号の飛びを検出した回数です。遅延や順序の入れ替わりでも増えます。`app_gap_recovered` は欠番の入力が後で届いた回数、`app_duplicate_batches` は重複した入力バッチです。これらをそのまま「パケロス」と解釈しません。`corrections` はクライアント予測の補正回数です。`urgent_rejected` は急ぎのデータグラムを送信側で受け付けられなかった回数です。

入力の欠番・回復・重複はホストが受け取った移動入力で数え、予測補正は参加者側で数えます。`route` は最後に確認できた接続経路、`rtt_ms` はその経路の往復時間です。`path_selected=0` は現在の統計サンプルでは経路を取得できなかったことを示します。フレーム記録の `session_s` と通信記録の `session_s` は起点が異なるため、両者の突き合わせにはログ行の日時、またはヒッチ詳細の発生日時を使います。

ヒッチ詳細の `online_input_ms`、`room_pump_ms`、`update_players_ms`、`draw_hud_ms` と、保存の `duration_ms` が長いときはローカル処理の候補を調べます。`render_cpu_ms`、`rhi_cpu_ms`、`swap_buffer_ms` はエンジンが報告する描画・RHI・画面提示の時間です。10秒集計では対応する `*_max_ms` を記録します。`gpu_ms=unavailable` はGPU実行時間をこの常時記録から推定していないことを示します。背景でのビルドや別アプリの負荷はゲーム内処理の内訳だけでは特定できないため、発生時に同じPCで動いていた作業も確認します。

## 検証時の負荷

`Play-UE.cmd -Check`、`-Test`、`-Package` など、`Start-UE.ps1` を通るビルド・テスト・配布操作は、Mapwarが起動中なら実行前に停止します。対戦中に検証負荷が重ならないようにするためです。引数なしの `Play-UE.cmd` は、既存の配布版がある場合はそれを直接起動します。明示的に同時実行する必要がある場合だけ `Start-UE.ps1 -AllowConcurrentPlay` を使います。
