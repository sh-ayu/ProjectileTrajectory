# ProjectileTrajectory

English | [日本語](README.ja.md)

ProjectileTrajectory is a client-side LeviLamina mod for Minecraft Bedrock (Windows x64) that draws a read-only trajectory preview on the HUD:

- while holding an ender pearl in the **main hand**, it predicts the throw arc and highlights the block face it will hit;
- while **drawing a bow** in the main hand, it predicts the arrow arc for the current draw charge and highlights the hit face;
- while **holding a trident** in the main hand, it predicts the thrown trident arc and highlights the hit face;
- with `pearlTime` enabled, it shows flight-time ETA badges near the crosshair (an aimed preview and in-progress pearl countdowns, up to 4).

Everything runs locally on the client. The mod sends no packets, does not write gameplay state, and never auto-throws or auto-shoots. Only main-hand items are considered; the off-hand is ignored.

> **Verification status (v1.0.0):** the Windows release DLL builds with the xmake package route and the unit tests pass: `pearl_tests` 368 passed / 0 failed, `overlay_budget_tests` 18 passed / 0 failed, and `settings_tests` passed. Windows in-game smoke checks were reported by the user: the ModMenuBE options, the ender-pearl trajectory/ETA overlay, and the trident trajectory and hit-face marker were observed on 1.26.60.05. **The full checklist below (bow values, all config edge cases, multiplayer, third person, etc.) is not fully verified yet**, and the trident physics constants are taken from the official bedrock-samples behavior pack rather than measured in-game. Accuracy fixes after the first smoke check (pearl origin anchor, partial-block face fit enabled by default, third-person aim reuse) are built and unit-tested; their in-game confirmation is pending. See the checklist below.
>
> An experimental Android port is in `android/` (see [Android (experimental)](#android-experimental)). It is **not** part of the Windows v1.0.0 release and has not been run on a device.

## Features

| Feature | Behavior |
|---|---|
| Ender pearl trajectory | Shown while holding an ender pearl in the main hand: one thin, translucent black line that tapers with distance, with no border or shadow. |
| Hit-face highlight | A translucent blue tint with a thin blue edge on **only the face of the block the predicted flight hits**. Free flights that leave range draw the path but no marker. |
| Bow trajectory | Shown only while drawing a bow in the main hand (the use key is held); the arc grows with draw charge. Merely holding a bow shows nothing. |
| Trident trajectory | Shown while holding a trident in the main hand: predicted thrown-trident arc with the same hit-face highlight. (Bedrock thrown_trident research values: power 4, gravity 0.10, drag 0.99; unverified in game.) |
| Pearl ETA badges (`pearlTime`) | A teal aimed preview ETA appears when holding a pearl and aiming at a block hit; amber countdown rows appear for up to 4 local-player thrown pearls still in flight in the same dimension. Values use 5x7 pixel glyphs in seconds with 2 decimals (`1.35s`, capped at `99.99s`), stacked just below-right of the crosshair. Countdowns continue after switching to another hotbar slot. |
| No key toggles | The old in-game settings panel and F6/F7/F8 hotkeys were removed. All control is through the config file and optional ModMenuBE. |
| Optional ModMenuBE | A bundled `modmenu.json` exposes the five settings in ModMenuBE when that mod is installed. ProjectileTrajectory works without it. |

## Visibility rules

- Hidden when there is no local player, when not in game, or when the screen is not `hud_screen` (menus, pause, inventory, chat, loading).
- Hidden when the main hand is neither an ender pearl, a bow being drawn, nor a trident.
- A block highlight appears only when the simulated flight hits a known block. Flights that end by range/time/bottom-of-world (300 ticks, 1024 blocks, or below Y=-128) show the path without a bogus marker.
- `enabled` gates everything. `pearl` gates the pearl trajectory and hit face, and also gates the ETA badges together with `pearlTime`. `pearlTime` gates only the ETA badges (preview and countdowns); turning it off keeps the trajectory and hit-face highlight. `bow` gates the bow branch independently. `trident` gates the trident branch independently.

## Configuration

The config file is `mods/ProjectileTrajectory/config/config.json` (relative to the game instance). On first load/tick the mod creates it with all five keys set to `true`:

```json
{
  "enabled": true,
  "pearl": true,
  "pearlTime": true,
  "bow": true,
  "trident": true
}
```

| Key | Default | Effect |
|---|---|---|
| `enabled` | `true` | Master switch for every overlay and ETA badge. |
| `pearl` | `true` | Ender pearl trajectory and hit-face highlight; also required for pearl ETA badges. |
| `pearlTime` | `true` | Pearl ETA badges (aimed preview and in-flight countdowns). When `false`, the trajectory and hit-face highlight still draw. |
| `bow` | `true` | Bow/arrow trajectory while drawing and its hit-face highlight. |
| `trident` | `true` | Thrown-trident trajectory and its hit-face highlight. |

Reload behavior:

- The file is polled at most every 500 ms on the client tick. Save an edit and it applies within about half a second, without restarting the game.
- Missing keys default to `true`, so older partial configs keep working.
- Malformed JSON, embedded NUL bytes, files over 64 KiB, or a known key whose value is not a boolean: the mod ignores the bad read, keeps its current (last valid) settings, and never overwrites the file. If no valid read has happened yet, defaults remain in effect.
- The old `openKey` key is ignored. The settings panel and direct F6/F7/F8 toggles no longer exist.
- Startup migration: if an existing valid config lacks any of the five keys, the mod appends the missing keys with `true`, preserves unknown keys and the rest of the file, and writes a one-time backup `config.json.pre-v1.bak`. A legacy `openKey` stays in the file untouched and is ignored. If migration or parsing fails, the mod logs `ProjectileTrajectory: config migration skipped, check config.json` and keeps safe settings.

### Optional ModMenuBE integration

The package includes `modmenu.json` for ModMenuBE. It maps `config/config.json` with `listedOnly: true` and `restartRequired: false` in a section titled "Projectile Trajectory" / "軌道プレビュー", with options for `enabled`, `pearl`, `pearlTime`, `bow`, and `trident`. If ModMenuBE is installed, edit the toggles there and they are written to `config/config.json` and picked up by the mod's automatic reload. ModMenuBE is optional; this mod has no dependency on it.

## Requirements and compatibility

- Windows x64 (release package). The Android build is experimental and not part of the Windows v1.0.0 release.
- Minecraft Bedrock 1.26.60.x.
- LeviLamina 26.60.14 (`lip.toml` dependency: `>=26.60.14 <26.61.0`).
- ModMenuBE is optional.
- Server rules: this mod sends nothing extra, so servers see a normal client. Some servers prohibit trajectory/overlay mods, so **check the server's rules before using it in multiplayer**. Single-player and local worlds are unaffected.

## Installation

Choose one method:

1. **LeviLauncher link:** `levilauncher://install/github.com/sh-ayu/ProjectileTrajectory?version=1.0.0`
2. **lip:** `lip install github.com/sh-ayu/ProjectileTrajectory`
3. **Manual:** download `ProjectileTrajectory-client-windows-x64.zip` from the v1.0.0 GitHub release and extract its `ProjectileTrajectory/` folder into the instance's `mods/` folder next to LeviLamina (for example `%LOCALAPPDATA%\LeviLauncher\Instances\<instance>\mods\ProjectileTrajectory\`).

Launch the game and hold an ender pearl in the main hand, or start drawing a bow, or hold a trident. Each overlay logs once per session on first draw:

- `ProjectileTrajectory: overlay drawn (pearl held, hud_screen)`
- `ProjectileTrajectory: overlay drawn (bow drawing, hud_screen)`
- `ProjectileTrajectory: overlay drawn (trident held, hud_screen)`

A HUD frame that qualifies but emits no rectangles logs `ProjectileTrajectory: qualified HUD emitted no rects (...)` once per session.

## Build (Windows)

Prerequisites: xmake 3.0+, Windows x64 build tools (MSVC and LLVM clang-cl 23.1.x; the mod target uses `clang-cl`, tests build with MSVC), and the pinned packages from the xmake-repo.

```powershell
xmake f -c -y -m release --with_mod=y
xmake build -y ProjectileTrajectory
xmake build -y pearl_tests overlay_budget_tests settings_tests
xmake run pearl_tests
xmake run overlay_budget_tests
xmake run settings_tests
```

- The standard build uses the `levilamina 26.60.14` (client) and `rapidjson 2025.02.05` xmake packages; no local SDK checkout or import library is required.
- `--shape_fit` enables the partial-block collision-shape query for the hit face and is **on by default**; pass `--shape_fit=n` to build with full-cell hit-face spans. Query failures still fall back to the full-cell span. Validation on slabs, stairs and fences in game is still pending.
- The tests are LeviLamina-free (`pearl_tests`, `overlay_budget_tests`) or only need rapidjson (`settings_tests`).

### Windows package scripts

Run after building the `ProjectileTrajectory` target (the release DLL is `bin/ProjectileTrajectory/ProjectileTrajectory.dll`):

```powershell
pwsh -File scripts/package.ps1
pwsh -File scripts/verify-package.ps1 -ZipPath release/ProjectileTrajectory-client-windows-x64.zip
```

- `scripts/package.ps1` checks that the versions in `manifest.json`, `lip.toml`, and `xmake.lua` (`modVersion`) match, checks that the DLL is an x64 PE binary, and builds `release/ProjectileTrajectory-client-windows-x64.zip` atomically with forward-slash entry names under `ProjectileTrajectory/`. It packages the root `manifest.json` (never the possibly stale `bin/` copy), `ProjectileTrajectory.dll`, `modmenu.json`, the modmenu icon, `README.md`, `README.ja.md`, `LICENSE`, and optional `CHANGELOG.md` if present. It prints the archive path, size, and SHA-256, then invokes the verifier.
- `scripts/verify-package.ps1` rejects unexpected entries (for example PDB files or `config/config.json`), checks required files, manifest fields, `modmenu.json` wiring (`client` badge, `listedOnly: true`, `restartRequired: false`, keys `enabled`/`pearl`/`pearlTime`/`bow`/`trident`, linked icon), x64 PE validity, and compares packaged files against the current checkout (`manifest.json`, DLL, modmenu, icon, READMEs, LICENSE). Use `-NoSourceCrossCheck` to validate a standalone zip against its own contents only. It exits non-zero and prints `FAIL:` lines on any problem.

## Physics models (assumptions, not re-verified in game)

### Ender pearl

Vanilla 1.26.60 values from research (gravity 0.025, power 1.5, inertia/liquid inertia 1, radius 0.125), not independently re-verified in-game:

| Parameter | Value used |
|---|---|
| Gravity | 0.025 / tick2 |
| Initial speed | 1.5 blocks/tick along the view vector |
| Air drag | 1.0 (none) |
| Integration order | `pos += vel; vel.y -= gravity` per tick |
| Start | Player feet position (`anchor=origin`, the entity JSON schema default), no offset |
| Max ticks / range | 300 ticks / 1024 blocks / stops below Y=-128 (no marker) |

Deliberate simplifications: thrower movement velocity is not added (a user side-by-side test of standing vs sprint-jump throws did not show a measurable difference); entity hits are ignored (only block hits stop the simulation); the pearl radius (0.125) is not modeled (center ray); water does not slow the prediction. Treat the overlay as an estimate.

### Trident

Bedrock `thrown_trident` research values (from the vanilla behavior pack JSON, **not independently verified in-game**):

| Parameter | Value used |
|---|---|
| Gravity | 0.10 / tick2 |
| Power | 4.0 blocks/tick |
| Air drag / liquid inertia | 0.99 / 0.99 (no water slowdown) |
| Integration order | `vel *= drag; vel.y -= gravity; pos += vel` per tick |
| Start | Player eye + (0, -0.1, 0) |
| Charge | not modeled: the full throw power is shown while the trident is held |
| Max ticks / range | 300 ticks / 1024 blocks / stops below Y=-128 (no marker) |

Riptide, Loyalty return flights, Channeling and entity hits are not modeled.

### Bow / arrow

Research values for Bedrock 1.26.60 (not independently re-verified in-game):

| Parameter | Value used |
|---|---|
| Gravity | 0.05 / tick2 |
| Base power (`player_arrow`) | 3.0 blocks/tick at full charge |
| Air drag ("inertia") | 0.99 (velocity x 0.99 per tick) |
| Liquid drag | 0.6 (velocity x 0.6 per tick while inside liquid) |
| Integration order | `vel *= drag; vel.y -= gravity; pos += vel` per tick |
| Start | Player eye + (0, -0.1, 0) |
| Draw charge | x = clamp(elapsed/20, 0, 1); power = (x2 + 2x)/3; launch speed = 3.0 x power |
| Max ticks / range | 300 ticks / 1024 blocks / stops below Y=-128 (no marker) |

Uncertainty that is explicitly **not** claimed as fact: the charge curve and 0.1 minimum power are Java-parity inferences, the per-tick order is a Java-parity choice, and draw detection uses `Player::mItemInUse` and `PlayerItemInUse::getUsedDuration` (present in the SDK, live values unconfirmed in-game). Enchantments, entities, arrow radius, and thrower movement velocity are ignored; liquid slowdown samples block materials per tick.

## Rendering approach and thread model

- **Game tick (`ClientLevelTickEvent`, 20 Hz)** reads the main-hand item, bow draw state, player eye/view/feet, camera snapshot, item entities, and performs all `BlockSource::clip` collision queries for both the aimed preview and tracked in-flight pearls. The result is published as an immutable shared snapshot.
- **UI event (`AfterUIRenderEvent`)** only reads the snapshot, projects points with our own pinhole math, and draws with `fillRectangle`; it does not query blocks or entity lists. When the current first-person render camera has turned away from the tick snapshot (mouse movement), it rebuilds only the unobstructed air path from the current camera ray so the line stays anchored to the crosshair (pearls use the render-space feet anchor). In third person the path keeps the tick aim direction instead of being re-aimed by the orbiting camera. The blue hit-face marker stays on the latest tick prediction instead of disappearing while the mouse moves, and updates on the next tick.
- All shapes are axis-aligned `fillRectangle` calls: path width tapers with depth (`kLineWorldHalf = 0.021`, clamped to 0.5-1.2 UI units), black line alpha 0.40, hit-face fill blue alpha 0.30 (up to 120 scan strips), face edge blue alpha 0.95 (up to 400 rects); path budget is 500 rects, so a frame is bounded at 1,020 rectangles.
- Camera position/direction prefer the same-frame `LevelRendererPlayer` world-render capture (`setupCamera` / `$renderEntityEffects`), otherwise the legacy LRP camera fields or eye/view fallback; vertical FOV is the live `LevelRendererPlayer::getFov(1.0, true)` scalar when valid in [3, 170] degrees, else the user's `FieldOfView` option (fallback 60 degrees).
- The overlay is drawn after the UI without depth testing, so the hit face shows through terrain in front of it; the highlight is the hit face only, never a full cube, to avoid spilling onto neighbouring blocks.
- An optional BedrockPackLab (`simpRec.dll` / `BedrockPackLab.dll`) handoff submits the same rect batch through `BplSubmitOverlayV1` when present; any refusal falls back to local draws and retires stale batches.
- `hud_screen` is the vanilla HUD view name assumption; a mismatch hides the overlay (fail-safe). The mod does not cancel or rewrite any input, sends no packets, and writes no gameplay state.

## Limitations (known, unverified points)

1. **No in-game test yet.** Overlay visibility, line width, highlight translucency (whether `fillRectangle`'s alpha argument blends in this pass), line contrast over sky/clouds/snow/dark terrain, screen mapping, `mFacing` axis conventions, and hit-face span are unconfirmed on a real client.
2. `hud_screen` name: if a pack/server renames the HUD view, the overlay stays hidden (fail-safe, never misdrawn).
3. Vertical FOV is the live `getFov(1.0, true)` scalar when finite within [3, 170] degrees, else the `FieldOfView` option; if the live read fails silently in-game, dots shift relative to the true path (the marker block is still predicted from `clip`).
4. Screen mapping uses `getFullClippingRectangle()` as the UI coordinate space (origin offset applied at draw); GUI scale/aspect behavior is unconfirmed in-game.
5. Pearl throws start at the player feet (`anchor=origin` from the official entity JSON default), with no hand offset; thrower movement velocity, entity collisions, water slowdown, and pearl radius are deliberately not modeled. Arrows start at eye + (0, -0.1, 0) and model water slowdown; enchantments, entities, arrow radius, and movement velocity are not modeled. In multiplayer servers that do not sync projectile owner IDs, in-flight tracking uses a recent-hold + spawn-near-eye + view-direction fallback that can be approximate.
6. Bow draw duration comes from `PlayerItemInUse::getUsedDuration`; a live misbehavior would make the arrow charge (and whole arc) wrong. Any read failure hides the bow overlay. Trident values (power 4, gravity 0.10, drag 0.99, offset -0.1) are research values from the Bedrock entity JSON and are not verified in-game; Bedrock trident charge (half-charge minimum) is not modeled.
7. Start-of-flight point handling skips behind-camera/near-plane prefixes, splits runs at gaps without bridging, and drops near-plane blow-up segments rather than spraying; fully-behind paths fall back to the legacy frame.
8. The engine projection matrix is deliberately unused (layout/NDC conventions unverified); camera roll is not represented by the fallback world-up basis, so a fast camera move can lag the overlay by up to one frame.
9. `BlockSource::clip` maxDistance semantics and unloaded-chunk behavior are unverified; a non-Tile result continues the flight without a marker (never fabricated), which may under-predict through unloaded terrain.
10. Rect budgets cap the per-frame draw count (1,020); when a pass hits its budget, steps get coarser (continuous but slightly more stair-stepped). Real frame time has not been profiled in-game.
11. Partial-block face fit (`shape_fit`) is enabled by default; failures fall back to the full-cell face. Validation on stairs/slabs/fences in game is pending, and `--shape_fit=n` restores full-cell spans.

## In-game validation checklist

1. [ ] Hold a pearl in the main hand, aim at open sky: thin black arc, no blue face highlight; readable over sky, clouds, snow, sand, grass, caves, night.
2. [ ] Aim at floor/wall/slab/edge: translucent blue tint and thin edge on exactly one hit face, texture visible through it, nothing spilling onto neighbours.
3. [ ] Throw a pearl: actual landing matches the marker within about 1 block (note distance/angle; a sprint-jump difference was not reproduced in an earlier user test; entity/water differences are still expected).
4. [ ] Throw straight up: arc rises, peaks, falls; no marker if it does not hit a block, and the arc is not cut off mid-air.
5. [ ] Switch hotbar slot / empty hand: overlay hides; in-flight ETA rows keep counting down until impact.
6. [ ] Open inventory / pause / chat with a pearl in hand: overlay hides.
7. [ ] Off-hand pearl with empty main hand: overlay stays hidden.
8. [ ] Press F6, F7, F8 while holding a pearl or drawing a bow: no settings panel opens and nothing switches.
9. [ ] Look straight up/down: no crash, projection sane.
10. [ ] Third person (front/back): marker still on the hit block; projection follows the camera.
11. [ ] Change FOV slider and hold-zoom: overlay spread tracks the effective FOV without restart.
12. [ ] Log shows `ProjectileTrajectory: overlay drawn ...` once; no error spam.
13. [ ] Lag check: pearl aimed at a wall/floor 1-3 blocks away; frame rate close to empty-hand baseline.
14. [ ] Config auto-reload: edit `config/config.json` while running; `enabled=false` hides everything within ~0.5 s; `pearl=false` hides pearl path/face/ETA while bow/trident still work; `pearlTime=false` hides ETA badges only; `bow=false` hides bow only; `trident=false` hides trident only. No restart, no error spam.
15. [ ] Invalid config safety: malformed JSON or `"enabled": "yes"` keeps previous settings, does not crash, and does not rewrite the file; valid JSON restores reload.
16. [ ] Legacy config migration: older partial config with `openKey` gets missing keys appended as `true`, backup `config.json.pre-v1.bak` appears once, unknown keys and `openKey` remain ignored.
17. [ ] ModMenuBE: five toggles appear under "Projectile Trajectory"; editing a toggle saves to config and applies within ~0.5 s.
18. [ ] ETA badges: aimed preview teal `X.XXs` below-right of crosshair; thrown pearls show amber countdown rows (max 4) that decrease smoothly; `pearlTime=false` hides both; two-decimal format and 99.99s cap confirmed.
19. [ ] Bow: holding without drawing hides; drawing shows growing arc; full draw hits highlighted face; release/switch hides; short draw vs full draw and water effect documented.
19b. [ ] Trident: holding a trident shows the arc and hit-face highlight; moving the mouse keeps the blue hit-face marker visible (no flicker on 20 Hz ticks); switching slots hides it.
20. [ ] Disable/remove mod: game runs identically with no leftover state; no extra network traffic.

## Android (experimental)

The `android/` directory contains an experimental `preload-native` port for **Minecraft Bedrock 1.26.71.1 (arm64-v8a)** on LeviLauncher Android using preloader-android. It requires the exact pinned ELF build ID and first-instruction checks in `android/src/GameImage.hpp` and shares `src/core/pearl_sim.cpp` and the ETA badge layout.

Implemented: first-person pearl preview path + landing marker + aimed preview ETA, strict config schema, 500 ms config polling, and detour-safe chaining when another mod already hooked a prologue. Not implemented: bow trajectory and thrown-pearl in-flight tracking. **No Android device test has been run.** See [`android/NOTES.md`](android/NOTES.md) for build commands, verification record, and limitations.

## Credits and license

Inspired by the Fabric mod [Projectile Preview](https://modrinth.com/mod/projectile.preview). ProjectileTrajectory is an independent implementation; no code or assets from that project are bundled. Its default line is opaque white; this mod's colour, translucency, hit-face highlight, and ETA badges are its own choices. Android offset/RVA conventions follow BedrockTools (MIT); see `android/THIRD_PARTY_NOTICES.md`.

MIT License. Copyright (c) 2026 sh-ayu. See [LICENSE](LICENSE).
