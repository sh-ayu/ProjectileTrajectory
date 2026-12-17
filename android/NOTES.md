# ProjectileTrajectory for Android (experimental port notes)

## Status (2026-12-17)

Experimental pearl-preview build for **Minecraft Bedrock 1.26.71.1 (arm64-v8a)** on
LeviLauncher Android (`preload-native`, loaded by preloader-android). The host tests and
the ARM64 build/package pass on the PC; nothing has run on a device yet.

## What is implemented

- While the main-hand carried item is an ender pearl, the tick hook (`NormalTick`) reads
  the local player's pitch/yaw, camera position, and the dimension block source, then
  simulates the pearl path through the shared `src/core/pearl_sim.cpp` and
  `android/src/Trajectory.hpp` voxel traversal (open/solid/unknown chunks).
- `MinecraftUIRenderContext::Finish` draws a clipped path line and a hollow landing
  marker with `FillRectangle`; `getFov` supplies the vertical FOV; only first person
  (`getPerspective() == 0`) is used for the camera.
- `config/config.json` is created with `enabled`, `pearl`, `pearlTime`, `bow` (all true),
  matching the Windows config schema and ModMenuBE labels. Changes are polled every
  500 ms on the tick thread and applied without a restart; malformed JSON or a
  non-boolean known key keeps the previous settings.
- If another mod already installed a detour over one of the pinned functions, the
  build ID + on-disk first instruction are checked instead of rejecting the whole
  image; preloader chains the hooks.

## Not ported / limitations

- **Bow trajectory** is not drawn (no verified Android bow-draw ABI is wired).
- **Thrown-pearl in-flight countdown** is not tracked yet; only the aimed preview ETA
  (teal badge below-right of the crosshair) appears. The shared `ActivePearlTracker`
  remains host-tested and ready for an owner/entity adapter once one is verified.
- The accepted camera position is the render camera; third-person view is disabled.
- The path starts at the camera position rather than the player eye, which matches
  first person at the eye but is not a hand-offset model.
- Only the pinned 1.26.71.1 build (`GameImage.hpp` GNU build ID and first-instruction
  bytes, RVAs checked against the Google Play arm64-v8a `libminecraftpe.so`) is accepted.
- No device test has been run: load log, hook chaining with Neat/JavaChat/Sounds,
  config hot reload, and all visual output are unverified on hardware.

## Build

```powershell
cd android
$env:GIT_CONFIG_COUNT=1; $env:GIT_CONFIG_KEY_0='core.longpaths'; $env:GIT_CONFIG_VALUE_0='true'
xmake f -P . -y -p android -a arm64-v8a -m release `
  --ndk=$env:LOCALAPPDATA\Android\Sdk\ndk\28.2.13676358 --ndk_sdkver=28 --ndk_stdcxx=c++_shared
xmake build -P . -y -a
```

`after_build` writes `build/android/arm64-v8a/release/libProjectileTrajectory.so` and
`ProjectileTrajectory.mcmod`, then runs `scripts/verify.py`.

Host tests (Windows, MSVC):

```powershell
xmake f -P . -y -p windows -a x64 -m release -o build/host
xmake build -P . -y -a
xmake run -P . AndroidTrajectoryTest
```

## Verification record

- Build target: `xmake` + NDK r28c (28.2.13676358), API 28, arm64-v8a.
- The 1.26.71.1 ELF build ID in `GameImage.hpp` and all 11 pinned RVAs' first
  8 bytes were verified against the Google Play arm64-v8a split (`libminecraftpe.so`,
  340,430,632 bytes).
- Host `AndroidTrajectoryTest` covers voxel traversal, path/ETA overlay, strict
  settings parsing, and shared tracker countdown/despawn.
