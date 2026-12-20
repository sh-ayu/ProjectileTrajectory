# Changelog

## [1.0.0] - 2026-12-20

First public release for Minecraft Bedrock 1.26.60.x and LeviLamina 26.60.14 on Windows x64.

### Added

- Pearls, bows and tridents share a vertical white guide in first person. Third person retains the curved path.

- Client-side read-only trajectory overlay for an ender pearl held in the main hand, with a vertical white first-person guide and a blue hit-face highlight on the block face it will hit.
- Bow/arrow trajectory preview while drawing a bow in the main hand, scaled by draw charge, with the same hit-face highlight.
- Thrown-trident trajectory preview while holding a trident in the main hand (Bedrock `thrown_trident` values: power 4, gravity 0.10, drag 0.99, offset (0, -0.1, 0)), with the same hit-face highlight.
- Pearl flight-time ETA badges (`pearlTime`): teal aimed preview ETA and up to 4 amber in-flight thrown-pearl countdowns below-right of the crosshair, continuing after switching hotbar slots.
- Optional ModMenuBE integration via `modmenu.json` with five switches: `enabled`, `pearl`, `pearlTime`, `bow`, `trident`.
- Live `config/config.json` polling (every 500 ms) with safe fallback on malformed JSON, 64 KiB limit, legacy config migration with one-time `config.json.pre-v1.bak` backup, and retention of unknown keys.
- In-game settings panel and F6/F7/F8 toggles removed; all control is through `config/config.json` / ModMenuBE.
- Rendering path stays anchored to the current first-person render camera ray during mouse movement while the hit-face marker remains on the latest tick prediction; third-person camera orbit keeps the tick aim direction.
- Fixed: ender-pearl preview simulation now starts at the player feet (`anchor=origin`, the default in the official `ender_pearl` entity JSON) instead of the eye, removing the ~1.62-block vertical offset.
- Partial-block hit-face shape fitting (`shape_fit`) is now enabled by default; build with `--shape_fit=n` to fall back to full-cell faces.
- Experimental Android `preload-native` port under `android/` for Minecraft Bedrock 1.26.71.1 arm64-v8a (not part of this Windows release).

### Verification

- `pearl_tests`: 373 passed / 0 failed.
- `overlay_budget_tests`: 18 passed / 0 failed.
- `settings_tests`: passed.
- Windows package `ProjectileTrajectory-client-windows-x64.zip` verified by `scripts/verify-package.ps1`.
- User-reported Windows smoke checks: ModMenuBE options, pearl trajectory/ETA, trident trajectory and hit-face marker, and the pearl start-anchor offset. Standing vs sprint-jump pearl throws showed no measurable difference in the user's test. Full in-game checklist, bow physics and the post-smoke accuracy fixes remain to be verified in game.

### 日本語

Minecraft Bedrock 1.26.60.x および LeviLamina 26.60.14（Windows x64）向け初回公開版です。

- メインハンドのエンダーパール、弓（引き絞り中）、トライデントの軌道プレビューと着弾面ハイライトを追加しました。
- 照準右下にパールの予測 ETA と飛行中パール最大 4 件のカウントダウンを表示します（`pearlTime`）。
- ModMenuBE 用 `modmenu.json`（`enabled` / `pearl` / `pearlTime` / `bow` / `trident`）と、500 ms 間隔の設定自動再読込、旧設定マイグレーションを追加しました。
- 設定パネルと F6/F7/F8 切替を廃止し、設定ファイル／ModMenuBE に一本化しました。
- 一人称のマウス移動中も軌道を照準に追従させ、青い着弾面マーカーを消さずに最新 tick 予測へ追従させます。三人称ではカメラ旋回による再照準を行わず tick の照準方向を維持します。
- エンダーパールのプレビュー開始位置を目の位置からプレイヤーの足元（公式 `ender_pearl` entity JSON の既定 `anchor=origin`）へ修正し、約 1.62 ブロックの縦ズレを解消しました。
- 部分ブロックの着弾面フィット（`shape_fit`）を既定で有効にしました。`--shape_fit=n` でフルセル面に戻せます。
- `android/` に実験的な Android 版（1.26.71.1 arm64-v8a、Windows リリース対象外）を追加しました。
