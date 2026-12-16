# Bomb Rush Cyberfunk — Android Touch & Modded Fork

An unofficial, **non-commercial**, **bring-your-own-game** Android ARM64 port of *Bomb Rush Cyberfunk*, forked from [`cyberhead-dev/brc-android-port`](https://github.com).

This fork transforms the controller-only port into a full touchscreen experience with an on-screen HUD editor, display and resolution scaling, a built-in save manager, live gameplay tweaks, custom audio playback, and experimental modding tools — **no Unity Editor, no `adb`, no root, and no storage permissions required.**

> **Unofficial fan project.** Not affiliated with or endorsed by **Team Reptile B.V.** All game assets, characters, audio, and levels belong to Team Reptile and its licensors. This repository contains **zero game data** — you must convert your own legally owned DRM-free GOG Windows copy. See [`NOTICE`](NOTICE).

---

## Table of Contents

- [Fork Features](#fork-features)
- [Requirements](#requirements)
- [Quick Start & Asset Setup](#quick-start--asset-setup)
- [Core Port Capabilities](#core-port-capabilities)
- [Building From Source](#building-from-source)
- [License & Links](#license--links)

---

## Fork Features

### Touch Controls & Layout Editor (`PAD` / `EDIT` / `CAM`)
- **Three Control Modes:** Switch between **Hybrid** (360° virtual stick + direct touch swipe camera, recommended), **Gamepad** (360° stick + smooth virtual right-stick), and **PC** (on-screen WASD + mouse emulation).
- **Full HUD Customization:** Drag buttons anywhere on screen, resize individual elements, customize button labels, remap keys/actions, add new custom buttons (`+ ADD`), or restore defaults (`RESET`).
- **Camera Tuning (`CAM`):** Adjust camera sensitivity, fast-swipe acceleration, Y-axis inversion, and an experimental right-stick camera mode (`x35`).

### Display, Aspect Ratio & Performance (`RES` / `FPS`)
- **Aspect Ratio Switcher:** Switch between Native fullscreen, `16:9`, `5:3`, `4:3`, and other ratios, with an optional **Stretch to Fullscreen** toggle.
- **Render Resolution Scaler:** Lower or raise internal render scale percentage to balance visual clarity and frame rate.
- **Real-Time Telemetry (`FPS`):** Toggle a live overlay showing current FPS, frame time (`ms`), and active/total RAM usage.

### Built-in Save Manager (`SAV`)
- **In-Game File Inspection:** View active save files (`GameSettings.brs`, `GamePlayerStats.brps`, `GameAchievements.bra`, `SaveSlots.brss`, `GameProgress0.brp`).
- **Backup & Cross-Platform Import:** Export saves to `.zip` or import external backups — including **PC saves** (`.brp` / `.zip`, including 100% saves), `brc-saves-*.zip`, and `rushfuture_save_*.zip` (Dallas port).

### In-Game Mod Menu & Live Cheats (`MOD`)
- **Live Gameplay Tweaks (No Restart Needed):** Adjust Camera FOV, Movement Speed multiplier, and Jump Height multiplier via sliders, or toggle **Infinite Boost** and **No Police**.
- **On-the-Fly Character & Style Switcher:** Swap your active character, outfit, and movement style (Skateboard, Inline Skates, BMX) mid-stage at any time.
- **Custom Music Player:** Import and play your own `.mp3`, `.ogg`, or `.wav` tracks directly inside the game.
- **Asset & Plugin Loader *(WIP)*:** Import Android `AssetBundles`, `.zip` packs, ARM64 `.so` plugins, and experimental **CrewBoom** (`.cbb`) character/skin mods *(in active development; standard PC `.dll` mods without Android IL2CPP porting are not supported)*.

---

## Requirements

- A legally owned **DRM-free GOG Windows** copy of *Bomb Rush Cyberfunk* (builds `1.0.20385` or `1.0.19975`).
- An Android device running **Android 7.0 (API 24)** or newer (`arm64-v8a`) with **Vulkan** or **OpenGL ES 3.0**.
- A Windows, macOS, or Linux PC to convert your GOG files using the standalone converter tool.

---

## Quick Start & Asset Setup

1. **Download the APK & Converter:** Grab the latest APK from [**Releases**](../../releases) along with the `brc-android-convert` package for your PC OS.
2. **Convert Your GOG Copy:** Run the converter against your installed GOG folder to generate the 85 Android AssetBundles, language files, and version manifest:
   ```bash
   # Windows
   brc-android-convert.exe --gog "C:\GOG\Bomb Rush Cyberfunk" --out .\converted --verify --zip brc-android-assets.zip

   # Linux / macOS
   ./brc-android-convert --gog "/path/to/Bomb Rush Cyberfunk" --out ./converted --verify --zip brc-android-assets.zip
   ```
3. **Import on Android:** Copy `brc-android-assets.zip` (or the `converted` folder) to your phone, launch the APK, tap **Import ZIP** (or **Import folder**) on the first-run screen, and press **Continue**.

For detailed instructions and troubleshooting, see [`docs/INSTALL.md`](docs/INSTALL.md).

---

## Core Port Capabilities

- **Native ARM64 IL2CPP Runtime:** Built for `arm64-v8a` with **Vulkan** primary rendering and **OpenGL ES 3** fallback.
- **Custom Mobile Shaders:** 48 re-authored GLES3/Vulkan shaders plus an original `Hidden/BRC-ScreenSpaceShadows` implementation.
- **120 Hz Smoothness:** Zero-allocation `DynamicBone` render interpolation eliminates animation stutter on high-refresh-rate screens while keeping 60 Hz physics intact.
- **Physical Controller Support:** Full Rewired + Android gamepad support alongside the new touch controls.
- **Atomic Saves & SAF Import:** Crash-safe save writes with `.bak` recovery and rootless Storage Access Framework asset importing.

---

## Building From Source

Requires **Unity Editor `2021.3.27f1`** (with Android Build Support) and **AssetRipper 2.0.0**. Run the single-command pipeline against your GOG directory:

```bash
./build-from-gog.sh "/path/to/Bomb Rush Cyberfunk"
```

Artifacts are output to `./builds/`. See [`docs/BUILDING.md`](docs/BUILDING.md) for manual steps.

---

## License & Links

Original code, shaders, scripts, and tooling are licensed under the **PolyForm Noncommercial License 1.0.0** — see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE). Commercial use is prohibited.

- **Releases:** [`../../releases`](../../releases)
- **Install Guide:** [`docs/INSTALL.md`](docs/INSTALL.md)
- **Build Guide:** [`docs/BUILDING.md`](docs/BUILDING.md)
- **Upstream Project:** [`cyberhead-dev/brc-android-port`](https://github.com)

*This is a fan project. Support Team Reptile by purchasing Bomb Rush Cyberfunk and its official soundtrack.*
