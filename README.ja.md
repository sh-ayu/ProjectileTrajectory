# ProjectileTrajectory

[English](README.md) | 日本語

ProjectileTrajectory は Minecraft Bedrock（Windows x64）向けの LeviLamina クライアント Mod です。HUD 上に読み取り専用の軌道プレビューを描画します。

- **メインハンド**にエンダーパールを持っているとき、投擲軌道と衝突するブロック面のハイライトを表示します。
- メインハンドで**弓を引いている**とき、現在の引き強さに応じた矢の軌道と着弾面のハイライトを表示します。
- メインハンドに**トライデントを持っている**とき、投擲トライデントの軌道と着弾面のハイライトを表示します。
- `pearlTime` が有効なとき、照準付近に飛行時間の ETA バッジ（照準先の予測 ETA と、飛行中の自分のパールのカウントダウン最大 4 件）を表示します。

処理はすべてクライアント内で完結します。パケットの送受信、ゲーム状態の書き換え、自動投擲・自動射撃は行いません。メインハンドのアイテムのみが対象で、オフハンドは無視されます。

> **検証状況（v1.0.0）:** Windows 用リリース DLL は xmake パッケージ経路でビルドに成功し、ユニットテストは `pearl_tests` 368 passed / 0 failed、`overlay_budget_tests` 18 passed / 0 failed、`settings_tests` passed です。Windows 実機での簡易確認として、ユーザーから ModMenuBE の設定項目表示、エンダーパールの軌道・ETA 表示、トライデントの軌道と着弾面マーカーが動作すると報告されています。**下のチェックリスト全体（弓の全数値、設定の全エッジケース、マルチプレイ、三人称など）はまだ完全には検証されていません。** またトライデントの物理定数は公式 bedrock-samples の behavior pack 由来で、ゲーム内実測ではありません。初回簡易確認後の精度修正（パールの足元起点アンカー、部分ブロック着弾面フィットの既定有効化、三人称での照準方向維持）はビルド・ユニットテスト済みですが、実機での再確認はまだです。下のチェックリストを参照してください。
>
> `android/` に実験的な Android 移植版があります（[Android（実験的）](#android実験的)）。Windows v1.0.0 リリースには含まれず、実機での動作確認も未実施です。

## 機能

| 機能 | 挙動 |
|---|---|
| エンダーパールの軌道 | メインハンドにエンダーパールを持っている間、奥ほど細くなる半透明の黒い 1 本線（枠・影なし）を表示します。 |
| 着弾面ハイライト | 予測軌道が当たる**ブロックの面だけ**に半透明の青い塗りと細い青い縁を表示します。射程外まで飛ぶ軌道は線のみで、着弾マーカーは出しません。 |
| 弓の軌道 | メインハンドで弓を使用キーで引き絞っている間のみ表示し、引き強さに応じて軌道が伸びます。持っているだけでは表示しません。 |
| トライデントの軌道 | メインハンドにトライデントを持っている間、投擲トライデントの軌道と着弾面ハイライトを表示します（Bedrock `thrown_trident` の調査値: power 4、重力 0.10、drag 0.99。ゲーム内未検証）。 |
| パール ETA バッジ（`pearlTime`） | パールを持ってブロック着弾点を狙っているときはティール色の予測 ETA、投擲済みの自分のパール（同ディメンション）は飛行中最大 4 件のアンバー色カウントダウンを表示します。5x7 ピクセルフォントで `1.35s` のように小数 2 桁（上限 `99.99s`）、照準の右下に縦積みします。別スロットに持ち替えても着弾までカウントダウンを継続します。 |
| キー切替なし | 以前の設定パネルと F6/F7/F8 の直接切替は削除しました。設定は設定ファイル（および任意の ModMenuBE）で行います。 |
| 任意の ModMenuBE 連携 | 同梱の `modmenu.json` により、ModMenuBE 導入環境では 5 項目を ModMenuBE から変更できます。ModMenuBE がなくても動作します。 |

## 表示条件

- ローカルプレイヤーがいない、ゲーム外、または画面が `hud_screen` でない（メニュー、ポーズ、インベントリ、チャット、ローディング）ときは非表示です。
- メインハンドがエンダーパール、引き絞っている弓、またはトライデントでないときは非表示です。
- ブロックのハイライトは、シミュレーションが既知のブロックに当たったときのみ表示します。射程・時間・ワールド下端（300 tick、1024 ブロック、Y=-128 未満）で終わる飛行は、偽のマーカーを出さずに軌道だけ表示します。
- `enabled` は全体の親スイッチです。`pearl` はパールの軌道と着弾面、および `pearlTime` と合わせて ETA バッジを制御します。`pearlTime` は ETA バッジ（予測とカウントダウン）のみを制御し、OFF でも軌道と着弾面は残ります。`bow` は弓の系統を、`trident` はトライデントの系統を独立して制御します。

## 設定

設定ファイルは `mods/ProjectileTrajectory/config/config.json`（ゲームインスタンスからの相対パス）です。初回ロード／初回 tick 時に 5 キーすべて `true` で自動作成されます。

```json
{
  "enabled": true,
  "pearl": true,
  "pearlTime": true,
  "bow": true,
  "trident": true
}
```

| キー | 既定値 | 効果 |
|---|---|---|
| `enabled` | `true` | すべてのオーバーレイと ETA バッジの親スイッチ。 |
| `pearl` | `true` | エンダーパールの軌道と着弾面。ETA バッジにも必要。 |
| `pearlTime` | `true` | パール ETA バッジ（予測と飛行中カウントダウン）。`false` でも軌道と着弾面は描画されます。 |
| `bow` | `true` | 弓を引いている間の矢の軌道と着弾面。 |
| `trident` | `true` | トライデントの投擲軌道と着弾面。 |

再読込の仕様:

- ファイルはクライアント tick で最大 500 ms 間隔でポーリングされ、保存から約 0.5 秒以内に再起動なしで反映されます。
- キーが欠けている場合は `true` として扱うため、旧形式の部分設定も動作します。
- 壊れた JSON、NUL バイトを含むファイル、64 KiB を超えるファイル、既知キーに真偽値以外が入っている場合は、その読み込みを無視して直前の有効な設定を維持し、ファイルを上書きしません。最初から無効な場合は既定値のままです。
- 旧 `openKey` は無視されます。設定パネルと F6/F7/F8 の直接切替は存在しません。
- 起動時マイグレーション: 既存の有効な設定に 5 キーのいずれかが欠けている場合、未知のキーと既存内容を残したまま不足キーを `true` で追記し、一度だけ `config.json.pre-v1.bak` を作成します。旧 `openKey` はファイルに残りますが無視されます。マイグレーションまたは解析に失敗した場合は `ProjectileTrajectory: config migration skipped, check config.json` をログに出し、安全な設定を維持します。

### ModMenuBE 連携（任意）

パッケージには ModMenuBE 用の `modmenu.json` が含まれます。`config/config.json` を `listedOnly: true`、`restartRequired: false` で紐付け、セクション「Projectile Trajectory」／「軌道プレビュー」に `enabled`、`pearl`、`pearlTime`、`bow`、`trident` の 5 オプションを並べます。ModMenuBE が導入されていればそこで切り替えでき、保存内容は `config/config.json` に書き込まれて本 Mod の自動再読込で反映されます。ModMenuBE は任意であり、本 Mod の依存ではありません。

## 動作環境・互換性

- Windows x64（リリースパッケージ）。Android 版は実験的で Windows v1.0.0 リリースには含まれません。
- Minecraft Bedrock 1.26.60.x。
- LeviLamina 26.60.14（`lip.toml` の依存: `>=26.60.14 <26.61.0`）。
- ModMenuBE は任意です。
- サーバールール: 追加パケットを送らないため、サーバーからは通常のクライアントに見えます。軌道・オーバーレイ系 Mod を禁止するサーバーもあるため、**マルチプレイで使う前にサーバーのルールを確認してください**。シングルプレイとローカルワールドには影響しません。

## インストール

いずれかの方法を選んでください。

1. **LeviLauncher リンク:** `levilauncher://install/github.com/sh-ayu/ProjectileTrajectory?version=1.0.0`
2. **lip:** `lip install github.com/sh-ayu/ProjectileTrajectory`
3. **手動:** v1.0.0 の GitHub Releases から `ProjectileTrajectory-client-windows-x64.zip` をダウンロードし、中の `ProjectileTrajectory/` フォルダを LeviLamina と同じ `mods/` フォルダへ配置します（例: `%LOCALAPPDATA%\LeviLauncher\Instances\<instance>\mods\ProjectileTrajectory\`）。

ゲームを起動し、メインハンドにエンダーパールを持つか弓を引き始めるか、トライデントを持ちます。各オーバーレイはセッションごとに初回描画時へ 1 回だけログを出します。

- `ProjectileTrajectory: overlay drawn (pearl held, hud_screen)`
- `ProjectileTrajectory: overlay drawn (bow drawing, hud_screen)`
- `ProjectileTrajectory: overlay drawn (trident held, hud_screen)`

HUD 条件を満たしたのに矩形を出さなかったフレームは、セッションに 1 回だけ `ProjectileTrajectory: qualified HUD emitted no rects (...)` を記録します。

## ビルド（Windows）

前提: xmake 3.0 以上、Windows x64 ビルドツール（MSVC と LLVM clang-cl 23.1.x。Mod ターゲットは `clang-cl`、テストは MSVC）、および xmake-repo の固定パッケージ。

```powershell
xmake f -c -y -m release --with_mod=y
xmake build -y ProjectileTrajectory
xmake build -y pearl_tests overlay_budget_tests settings_tests
xmake run pearl_tests
xmake run overlay_budget_tests
xmake run settings_tests
```

- 標準ビルドは xmake パッケージの `levilamina 26.60.14`（client）と `rapidjson 2025.02.05` を使用し、ローカルの SDK チェックアウトやインポートライブラリは不要です。
- `--shape_fit` は着弾面の部分ブロック衝突形状クエリを有効にするオプションで、**既定で ON** です。フルセルの着弾面に戻す場合は `--shape_fit=n` を指定してビルドします。クエリ失敗時は従来どおりフルセルへフォールバックします。階段・スラブ・フェンスでの実機検証はまだ未実施です。
- `pearl_tests` と `overlay_budget_tests` は LeviLamina 非依存、`settings_tests` は rapidjson のみ必要です。

### Windows パッケージスクリプト

`ProjectileTrajectory` ターゲットのビルド後（リリース DLL は `bin/ProjectileTrajectory/ProjectileTrajectory.dll`）に実行します。

```powershell
pwsh -File scripts/package.ps1
pwsh -File scripts/verify-package.ps1 -ZipPath release/ProjectileTrajectory-client-windows-x64.zip
```

- `scripts/package.ps1` は `manifest.json`、`lip.toml`、`xmake.lua`（`modVersion`）のバージョン一致と x64 PE 妥当性を確認し、`ProjectileTrajectory/` 配下のフラットなファイル名（区切りは `/`）で `release/ProjectileTrajectory-client-windows-x64.zip` を一時ファイル経由で原子的に作成します。ルート `manifest.json`（古い可能性のある `bin/` コピーではなく）、`ProjectileTrajectory.dll`、`modmenu.json`、ModMenu アイコン、`README.md`、`README.ja.md`、`LICENSE`、存在すれば `CHANGELOG.md` を同梱し、ZIP のパス・サイズ・SHA-256 を表示して検証スクリプトを呼びます。
- `scripts/verify-package.ps1` は想定外エントリ（PDB や `config/config.json` など）を拒否し、必須ファイル、manifest の必須項目、`modmenu.json` の連携（`client` バッジ、`listedOnly: true`、`restartRequired: false`、`enabled`/`pearl`/`pearlTime`/`bow`/`trident` キー、参照アイコン）、x64 PE の妥当性を検査し、同梱ファイルを現在のチェックアウト（`manifest.json`、DLL、modmenu、アイコン、README 類、LICENSE）と照合します。ZIP 単体で検証する場合は `-NoSourceCrossCheck` を付けます。問題があれば `FAIL:` 行を表示して非ゼロ終了します。

## 物理モデル（前提・ゲーム内未検証）

### エンダーパール

調査に基づく Vanilla 1.26.60 の値（重力 0.025、初速 1.5、慣性／液体慣性 1、半径 0.125）。ゲーム内で独立検証はしていません。

| パラメータ | 使用値 |
|---|---|
| 重力 | 0.025 / tick2 |
| 初速 | 視線方向に 1.5 ブロック/tick |
| 空気抵抗 | 1.0（なし） |
| 積分順 | 毎 tick `pos += vel; vel.y -= gravity` |
| 開始位置 | プレイヤーの足元（entity JSON の schema 既定 `anchor=origin`、オフセットなし） |
| 上限 | 300 tick / 1024 ブロック / Y=-128 未満で停止（マーカーなし） |

意図的な簡略化: 投擲者の移動速度は加算しない（ユーザーによる静止投げとスプリントジャンプ投げの比較では計測上の差を確認できなかった）、エンティティ衝突は無視（ブロック衝突のみ）、パール半径 0.125 は未モデル化（中心レイ）、水による減速なし。表示は予測値として扱ってください。

### トライデント

Bedrock `thrown_trident` の調査値（Vanilla ビヘイビアパック JSON 由来、**ゲーム内未検証**）:

| パラメータ | 使用値 |
|---|---|
| 重力 | 0.10 / tick2 |
| 威力 | 4.0 ブロック/tick |
| 空気抵抗／液体慣性 | 0.99 / 0.99（水による減速なし） |
| 積分順 | 毎 tick `vel *= drag; vel.y -= gravity; pos += vel` |
| 開始位置 | プレイヤーの目 + (0, -0.1, 0) |
| チャージ | 未モデル化（トライデント所持中は常にフル威力の軌道を表示） |
| 上限 | 300 tick / 1024 ブロック / Y=-128 未満で停止（マーカーなし） |

リプル、ロイヤルティの帰還軌道、チャネリング、エンティティ衝突は未モデル化です。

### 弓・矢

Bedrock 1.26.60 の調査値（ゲーム内未検証）:

| パラメータ | 使用値 |
|---|---|
| 重力 | 0.05 / tick2 |
| 基本威力（`player_arrow`） | フルチャージで 3.0 ブロック/tick |
| 空気抵抗（慣性） | 0.99（毎 tick 速度 x0.99） |
| 液体抵抗 | 0.6（液体中で毎 tick 速度 x0.6） |
| 積分順 | 毎 tick `vel *= drag; vel.y -= gravity; pos += vel` |
| 開始位置 | プレイヤーの目 + (0, -0.1, 0) |
| 引き強さ | x = clamp(elapsed/20, 0, 1); power = (x2 + 2x)/3; 初速 = 3.0 x power |
| 上限 | 300 tick / 1024 ブロック / Y=-128 未満で停止（マーカーなし） |

事実として主張しない不確実点: 引き強さ曲線と最小 0.1 の威力は Java 版準拠の推測、tick 順序も Java 準拠の選択、描画判定は `Player::mItemInUse` と `PlayerItemInUse::getUsedDuration` を使用（SDK には存在するが実機値は未確認）。エンチャント、エンティティ、矢の半径、投擲者の移動速度は無視し、液体減速は毎 tick ブロックマテリアルをサンプリングします。

## 描画方式とスレッド構成

- **ゲーム tick（`ClientLevelTickEvent`、20 Hz）**でメインハンドのアイテム、弓の引き状態、目の位置・視線・足元位置、カメラスナップショット、アイテムエンティティを読み取り、照準プレビューと飛行中パール追跡のすべての `BlockSource::clip` 衝突判定を実行します。結果は不変の共有スナップショットとして公開されます。
- **UI イベント（`AfterUIRenderEvent`）**はスナップショットを読んで自前のピンホール投影を行い、`fillRectangle` で描画するだけです。UI スレッドからブロック照会やエンティティ一覧の走査は行いません。一人称で現在のレンダーカメラが tick スナップショットからずれた場合は、現在のカメラ光線から障害物なしの空気中軌道だけを再生成して線を照準に固定します（パールはレンダー空間の足元アンカーを使用）。三人称ではカメラの旋回に合わせて照準を作り直さず、tick の照準方向を維持します。青い着弾面マーカーはマウス移動中に消さず、直近の tick 予測の位置に表示したまま次の tick で更新します。
- 図形はすべて軸平行の `fillRectangle` のみです。軌道は奥行きで幅をテーパー（`kLineWorldHalf = 0.021`、0.5〜1.2 UI 単位にクランプ）、黒・アルファ 0.40、着弾面の塗りは青・アルファ 0.30（最大 120 スキャンストリップ）、縁は青・アルファ 0.95（最大 400 矩形）、軌道は最大 500 矩形で、1 フレームの上限は 1,020 矩形です。
- カメラ位置・方向は同じフレームの `LevelRendererPlayer` ワールド描画キャプチャ（`setupCamera` / `$renderEntityEffects`）を優先し、なければ従来の LRP カメラフィールドまたは目の位置・視線へフォールバックします。垂直 FOV は有効な範囲 [3, 170] 度の `LevelRendererPlayer::getFov(1.0, true)` 実値、なければユーザーの `FieldOfView` オプション（既定 60 度）です。
- オーバーレイは UI の後、深度テストなしで描画されるため、手前の地形越しに着弾面が見えることがあります。ハイライトは隣のブロックへはみ出さないよう着弾面のみで、立方体全体は描きません。
- BedrockPackLab（`simpRec.dll` / `BedrockPackLab.dll`）が存在する場合、同じ矩形バッチを `BplSubmitOverlayV1` へ渡す任意連携があります。拒否・未導入時はローカル描画へフォールバックし、古いバッチは破棄します。
- `hud_screen` は Vanilla HUD ビューの名前という前提です。一致しない場合は安全側に倒して非表示にします。入力のキャンセルや書き換え、パケット送信、ゲーム状態の書き込みは行いません。

## 制限事項（既知・未検証）

1. **ゲーム内テスト未実施。** オーバーレイの表示、線幅、ハイライトの半透明（`fillRectangle` のアルファ引数が実際にブレンドされるか）、空・雲・雪・暗い地形でのコントラスト、画面写像、`mFacing` の軸規約、着弾面の範囲は実クライアントで未確認です。
2. `hud_screen` の名前: リソースパックやサーバーで HUD ビュー名が変わるとオーバーレイは非表示になります（安全側で誤描画しない）。
3. 垂直 FOV は [3, 170] 度の有効な `getFov(1.0, true)` 実値、なければ `FieldOfView` オプションです。実値の読み取りがゲーム内で失敗すると軌道が実際とずれます（マーカーのブロックは `clip` の予測のまま）。
4. 画面座標は `getFullClippingRectangle()` を UI 座標空間として使用します（描画時に原点オフセットを適用）。GUI スケールやアスペクトの実機挙動は未確認です。
5. パールはプレイヤーの足元から投擲開始します（公式 entity JSON の既定 `anchor=origin`、手元オフセットなし）。投擲者の移動速度、エンティティ衝突、水による減速、パール半径はモデル化していません。矢は目 + (0, -0.1, 0) から始まり水の減速を考慮しますが、エンチャント、エンティティ、矢の半径、移動速度はモデル化していません。マルチサーバーで projectile owner ID が同期されない場合、飛行中追跡は「直近のパール保持・目の近くへの出現・視線方向との一致」でフォールバックするため近似になります。
6. 弓の引き時間は `PlayerItemInUse::getUsedDuration` から取得します。実機で値が壊れていると矢のチャージ（軌道全体）がずれます。読み取り失敗時は弓のオーバーレイを非表示にします。トライデントの値（power 4、重力 0.10、drag 0.99、オフセット -0.1）は Bedrock エンティティ JSON 由来の調査値で、ゲーム内未検証です。Bedrock のトライデントのチャージ（半分以上で投擲）はモデル化していません。
7. 飛行開始点は背後カメラ／ニアプレーン付近の先頭をスキップし、途中のギャップで分割して橋渡しせず、ニアプレーンで肥大化する区間は破棄します。全点が背後の場合はレガシーフレームへフォールバックします。
8. エンジン投影行列は意図的に不使用（レイアウト／NDC 規約が未検証）です。フォールバックのワールドアップ基底はカメラロールを表現しないため、速いカメラ移動では最大 1 フレーム程度遅れることがあります。
9. `BlockSource::clip` の maxDistance 仕様と未ロードチャンクの挙動は未検証です。Tile 以外の結果ではマーカーを出さずに飛行を続けるため、未ロード地形では着弾を過小予測することがあります。
10. 矩形予算は 1 フレーム 1,020 個で上限です。予算到達時はステップが粗くなります（連続性は維持、階段状になる）。実機フレーム時間は未計測です。
11. 部分ブロック着弾面フィット（`shape_fit`）は既定で ON です。失敗時はフルセルへフォールバックします。階段・スラブ・フェンスでの実機検証は未実施で、`--shape_fit=n` でフルセルの面に戻せます。

## ゲーム内検証チェックリスト

1. [ ] メインハンドにパールを持ち、空に向ける: 細い黒い弧が出て青い面ハイライトは出ない。空・雲・雪・砂・草・洞窟・夜で視認できる。
2. [ ] 床・壁・スラブ・端に向ける: 当たった 1 面だけに半透明の青い塗りと細い縁が付き、隣へはみ出さず、ブロックの模様が透ける。
3. [ ] パールを投げる: 実際の着弾がマーカーと約 1 ブロック以内で一致する（距離・角度を記録。スプリントジャンプの差は以前のユーザー比較では再現せず、エンティティ・水の差は想定内）。
4. [ ] 真上に投げる: 弧が上がって頂点を越え落下する。ブロックに当たらなければマーカーなし、途中で切れない。
5. [ ] ホットバーを切り替える／空手にする: オーバーレイは消え、飛行中 ETA 行は着弾までカウントダウンを続ける。
6. [ ] パールを持ったままインベントリ・ポーズ・チャットを開く: オーバーレイは非表示。
7. [ ] オフハンドにパール、メインハンドは空: オーバーレイは非表示。
8. [ ] パール保持中・弓を引き中に F6、F7、F8 を押す: 設定パネルは開かず、何も切り替わらない。
9. [ ] 真上・真下を見る: クラッシュせず投影が破綻しない。
10. [ ] 三人称（前・後ろ）: マーカーは着弾ブロック上に残る。投影はカメラに追従する。
11. [ ] FOV スライダー変更とホールドズーム: 再起動なしでオーバーレイの広がりが実効 FOV に追従する。
12. [ ] ログに `ProjectileTrajectory: overlay drawn ...` が 1 回出て、エラー連発がない。
13. [ ] 重さ確認: 1〜3 ブロック先の壁・床に向けたままにし、フレームレートが空手時と大きく変わらない。
14. [ ] 設定自動再読込: 起動中に `config/config.json` を編集。`enabled=false` で約 0.5 秒以内にすべて消え、`pearl=false` でパールの軌道・面・ETA が消えて弓は動作、`pearlTime=false` で ETA バッジのみ消え、`bow=false` で弓のみ、`trident=false` でトライデントのみ消える。再起動不要、エラー連発なし。
15. [ ] 不正設定の安全動作: 壊れた JSON や `"enabled": "yes"` で直前の設定を維持し、クラッシュせずファイルを上書きしない。有効な JSON に戻すと再読込される。
16. [ ] 旧設定マイグレーション: `openKey` を含む部分設定で不足キーが `true` で追記され、`config.json.pre-v1.bak` が一度だけ作られ、未知キーと `openKey` は残るが無視される。
17. [ ] ModMenuBE: 「Projectile Trajectory」の下に 5 つのトグルが表示され、変更が保存されて約 0.5 秒以内に反映される。
18. [ ] ETA バッジ: 照準先のティール色 `X.XXs` が照準右下に出る。投擲するとアンバー色のカウントダウン行が最大 4 件まで滑らかに減り、`pearlTime=false` で両方消える。小数 2 桁と 99.99s 上限を確認。
19. [ ] 弓: 持っているだけでは非表示、引き始めると弧が伸びる、フルチャージで壁・床に面ハイライト、離す／持ち替えで非表示。短い引きとフルの差、水を通過したときの短縮を確認。
19b. [ ] トライデント: 持つと軌道と着弾面ハイライトが表示される。マウス移動中も青い着弾面マーカーが消えない（20Hz tick でちらつかない）。別スロットに持ち替えると非表示。
20. [ ] Mod を無効化・削除してもゲームは通常通り動作し、残留状態や追加のネットワーク通信がない。

## Android（実験的）

`android/` には LeviLauncher Android 向けの実験的な `preload-native` 移植版（**Minecraft Bedrock 1.26.71.1 / arm64-v8a**、preloader-android 使用）があります。`android/src/GameImage.hpp` に固定した ELF ビルド ID と先頭命令チェックが必要で、`src/core/pearl_sim.cpp` と ETA バッジ配置を共用します。

実装済み: 一人称のパール軌道プレビュー・着弾マーカー・照準プレビュー ETA、厳密な設定スキーマ、500 ms の設定ポーリング、他 Mod がプロローグをフック済みの場合のチェーン対応。未実装: 弓の軌道、飛行中パールの追跡。**Android 実機テストは未実施です。** ビルド手順、検証記録、制限は [`android/NOTES.md`](android/NOTES.md) を参照してください。

## クレジット・ライセンス

Fabric Mod [Projectile Preview](https://modrinth.com/mod/projectile.preview) に着想を得ています。ProjectileTrajectory は独立した実装で、同プロジェクトのコードやアセットは同梱していません。同 Mod の既定線は不透明な白ですが、本 Mod の色・半透明度・着弾面ハイライト・ETA バッジは独自の選択です。Android のオフセット／RVA 規約は BedrockTools（MIT）に従います。詳細は `android/THIRD_PARTY_NOTICES.md` を参照してください。

MIT License. Copyright (c) 2026 sh-ayu. 詳細は [LICENSE](LICENSE) を参照してください。
