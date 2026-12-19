# Bomb Rush Cyberfunk — Android Touch & Modded Fork

An unofficial, **non-commercial**, **bring-your-own-game** Android ARM64 port of *Bomb Rush Cyberfunk*, forked from [`cyberhead-dev/brc-android-port`](https://github.com/cyberhead-dev/brc-android-port) (rebased on **v1.1.0**).

**Headline feature: on-device CrewBoom 3D character modding (`.cbb` / `.zip`) on Android** — import custom characters directly in-game with automatic PC-to-Android shader conversion, outfit switching, eye-blink support, world-space inline skate & boostpack alignment, and per-character binding.

Built on top of a complete custom touchscreen overlay, live HUD & button customizer, display/resolution scaler, built-in save manager, live gameplay tweaks, and custom audio playback — **no Unity Editor, no `adb`, no root, and no storage permissions required.**

> **Unofficial fan project.** Not affiliated with or endorsed by **Team Reptile B.V.** All game assets, characters, audio, and levels belong to Team Reptile and its licensors. This repository contains **zero game data** — you must convert your own legally owned DRM-free GOG Windows copy. See [`NOTICE`](NOTICE).

## Screenshots

### Latest Version (`v1.2.0-crewboom` — Touch Overlay & Base Gameplay)

> For CrewBoom 3D character screenshots, see the **[Mods & Skins](#mods--skins)** section below.

| Main Menu (Cutout Fix & Auto-Hide) | HUD Editor (`BTN`, `RU·EN` & Key Badges) |
| :---: | :---: |
| ![Main Menu](docs/Screenshot_2026-12-17-16-19-41-138_red.cyberhead.brc.jpg) | ![HUD Editor v2.12](docs/Screenshot_2026-12-17-16-19-53-038_red.cyberhead.brc.jpg) |
| **Gameplay & Shadow V2 (`v1.1.0` Base)** | **Action, Analog Stick & 60 FPS HUD** |
| ![Gameplay Shadow V2](docs/Screenshot_2026-12-17-16-20-13-905_red.cyberhead.brc.jpg) | ![Gameplay Action](docs/Screenshot_2026-12-17-16-20-33-924_red.cyberhead.brc.jpg) |

### Previous Version (`v1.0.0-touch` — Legacy Screenshots)

<details>
<summary>Show screenshots from the older v1.0.0-based version</summary>

| HUD Layout Editor & Toolbar (Old) | Gameplay & Performance Overlay (Old) |
| :---: | :---: |
| ![Old HUD Editor](docs/Screenshot_2026-12-17-00-26-45-633_red.cyberhead.brc.jpg) | ![Old Gameplay FPS](docs/Screenshot_2026-12-17-00-24-02-080_red.cyberhead.brc.jpg) |
| **Touch Controls — Jump & Air (Old)** | **Touch Controls — Exploration (Old)** |
| ![Old Gameplay Jump](docs/Screenshot_2026-12-17-00-23-29-901_red.cyberhead.brc.jpg) | ![Old Gameplay Walk](docs/Screenshot_2026-12-17-00-23-46-013_red.cyberhead.brc.jpg) |

</details>

## Table of Contents
- [Mods & Skins](#mods--skins)
- [Fork Features](#fork-features)
- [Requirements](#requirements)
- [Quick Start & Asset Setup](#quick-start--asset-setup)
- [Core Port Capabilities](#core-port-capabilities)
- [Building From Source](#building-from-source)
- [License & Links](#license--links)

## Mods & Skins

Custom **CrewBoom (`.cbb` / `.zip`)** 3D characters imported directly on Android via the in-game **`MOD`** menu — running at a steady **60 FPS** with automatic PC-to-Android shader conversion, synced animations, skateboards, BMX, and boostpack VFX.

| C.C. — BMX Double Peg Grind & Boost VFX (`60 FPS`) | C.C. — Skateboard & Shader Conversion (`60 FPS`) |
| :---: | :---: |
| ![C.C. CrewBoom BMX Grind](docs/cc_grind.jpg) | ![C.C. CrewBoom Skateboard](docs/cc_skate.jpg) |
| **Yuya — Custom Character Close-Up (`60 FPS`)** | **Yuya — Skateboard & Custom Rig (`60 FPS`)** |
| ![Yuya CrewBoom Close-Up](docs/yuya_1.jpg) | ![Yuya CrewBoom Skateboard](docs/yuya_2.jpg) |

See **[CrewBoom 3D Character Modding](#crewboom-3d-character-modding-cbb--zip--headline-feature)** below for full details on shader cloning, outfits, eye blinking, and world-space prop sync.

## Fork Features

### CrewBoom 3D Character Modding (`.cbb` / `.zip`) — *Headline Feature*
- **On-Device `.cbb` / `.zip` Importer & Converter:** Import PC CrewBoom character bundles straight from the in-game **`MOD`** menu — no PC reconversion, Unity Editor, or root needed. Includes automatic `CharacterDefinition` / outfit discovery (`outfits`, `canBlink`, `freestyleAnim`, `bounceAnim`, `defaultMoveStyle`) and proper 3D humanoid animation sync.
- **No More Magenta Characters (Universal Android Shader Cloning):** PC CrewBoom bundles often ship DX11-only shaders that lack Android Vulkan/GLES3 blobs (`platform 18`). Unsupported shaders are automatically detected and cloned onto supported Android `Reptile/Ambient Character` / alpha-cutout shaders while keeping textures and material settings intact.
- **Universal World-Space Prop Sync (`Inline Skates` & `Boostpack`):**
  - Inline skates match the custom rig's `skateOffsetL` / `skateOffsetR` in **world space** (with parent-scale compensation and clean restore on clear), preventing giant or twisted skates on scaled custom rigs.
  - Boostpack flames and trail (`jetpack` / `boostPos` / `boostpackTrail`) track the custom character's back position directly while preserving BRC's native axis basis and `1.0x` VFX scale.
- **Protected Move-Style Props & Stability:** Reflects `CharacterVisual.moveStyleProps` (class or struct) to protect move-style props (`skateboard`, `specialSkateboard`, `skateL/R`, `bmx*`, `spraycan`, `phone`) by exact `Transform` pointer, avoids redundant character re-initialization on style switches, and throttles background skin checks for smoother frame pacing.
- **Outfits, Per-Character Binding & Diagnostics:** Switch outfits live, bind different CrewBoom skins to any of the 26 BRC characters, restore vanilla characters in one tap, and capture `REC` diagnostic logs (`[SKIN]`, `[MAT_CLONE]`, `[MSP]`, `[SKATE_SYNC]`, `[JETPACK_SYNC]`) if a mod needs inspection.
- **Current Scope:** Core CrewBoom character rendering, outfits, animations, blinking, inline skate offsets, and back VFX work universally. Custom CrewBoom audio/SFX banks, custom graffiti textures, and custom `freestyleAnim`/`bounceAnim` clip overrides are planned follow-ups.

### Touch Controls, Cutout Fixes & HUD Editor (`PAD` / `EDIT` / `BTN` / `CAM` / `RU·EN`)
- **Three Control Modes (`M:HYB` / `M:PAD` / `M:PC`):** Switch between **Hybrid** (360° analog stick + direct touch swipe camera, default), **Gamepad** (360° stick + smooth virtual right-stick camera), and **PC** (WASD + mouse swipe emulation). Upstream v1.1.0's built-in touch buttons are automatically suppressed to avoid conflicts.
- **Smart Context Auto-Hide & Cutscene Controls:** Touch buttons and the virtual stick automatically hide on the title screen, in menus, and during cutscenes/dialogues. In menus, a compact semi-transparent **`PAD`** toggle stays in the top-left corner while **`EDIT`** remains accessible for saves and settings. Cutscenes include **`SKIP`**, an **`A`** button, and bottom-area tap-to-advance; the title screen supports tap-anywhere to start.
- **Tuned Default Layout & Key Hint Badges:** Ergonomic default button positions (`118%` default global scale, `1.10x` stick scale, `2.20` camera sensitivity with `1.90` fast-swipe boost) plus mini key-binding badges (`A`, `B`, `X`, `Y`, `RT`, `LT`, etc.) rendered cleanly along each button edge.
- **Full HUD & Haptics Customization (`EDIT` / `BTN`):** Drag and individually resize buttons, relabel or remap actions, add custom buttons (`+ ADD`), or restore defaults (`RESET`). Open **`BTN`** to adjust global button scale (`50%–180%`), HUD opacity (`15%–100%`) with live preview, vibration feedback (`0%–100%`), and key-hint badge visibility.
- **Camera Tuning (`CAM`):** Adjust swipe sensitivity, fast-swipe acceleration boost, Y-axis inversion, and optional right-stick hybrid camera mode.
- **Bilingual Overlay (`RU` / `EN`):** Instant one-tap switching between Russian and English across all overlay menus, dialogs, and prompts.
- **Punch-Hole / Notch Menu Fix:** Disables upstream `AndroidSafeArea` menu insetting so loading screens and menus fill edge-to-edge without leaving transparent 3D strips on cutout displays.

### Display, Aspect Ratio & Performance (`RES` / `FPS`)
- **Aspect Ratio Switcher:** Switch between **Native Fullscreen**, **`16:9`**, **`16:10`**, **`4:3`**, **`5:4`**, and **`21:9`**, with an optional **Stretch to Fullscreen** toggle.
- **Render Resolution Scaler:** Scale internal rendering resolution (`100%`, `85%`, `75%`, `60%`, `50%`) for higher frame rates or sharper visuals.
- **Low-Overhead Telemetry (`FPS`):** Real-time FPS, frame time (`ms`), and app/system RAM overlay using cached string/text metrics and an idle-stopping `Choreographer` loop (zero per-frame text re-measurement overhead; stops polling when hidden).

### Built-in Save Manager (`SAV`)
- **In-Game File Inspection:** View active save files (`GameSettings.brs`, `GamePlayerStats.brps`, `GameAchievements.bra`, `SaveSlots.brss`, `GameProgress0.brp`).
- **Backup & Cross-Platform Import:** Export saves to `.zip` or import external backups — including **PC saves** (`.brp` / `.zip`, including 100% saves), `brc-saves-*.zip`, and `rushfuture_save_*.zip`.

### In-Game Mod Menu & Custom Music (`MOD`)
- **Live Gameplay Tweaks (No Restart Needed):** Adjust Camera FOV, Movement Speed multiplier, and Jump Height multiplier via sliders, or toggle **Infinite Boost** and **No Police**.
- **On-the-Fly Character & Style Switcher:** Swap between all 26 characters, outfits, and movement styles (On Foot, BMX, Skateboard, Inline Skates, Special Skateboard) at any time.
- **CrewBoom Skin Controls:** Quick access to the **CrewBoom 3D Skins** loader described above (import, outfit switch, reset, and per-character slot binding).
- **Custom Music Player:** Import and play your own `.mp3`, `.ogg`, or `.wav` tracks directly in-game.
- **Native Asset & Plugin Loader *(Experimental)*:** Load Android `AssetBundles`, `.zip` packs, and `arm64-v8a` `.so` plugins *(standard Windows PC `.dll` BepInEx mods are not compatible without Android IL2CPP porting)*.

---

## Requirements
- A legally owned **DRM-free GOG Windows** copy of *Bomb Rush Cyberfunk* (builds `1.0.20385` or `1.0.19975`).
- An Android device running **Android 7.0 (API 24)** or newer (`arm64-v8a`) with **Vulkan** or **OpenGL ES 3.0**.
- A Windows, macOS, or Linux PC to convert your GOG files using the standalone converter tool.

---

## Quick Start & Asset Setup

> **Important:** This APK contains **no game files**. You must convert your own legally owned **DRM-free GOG Windows copy** of *Bomb Rush Cyberfunk* on a PC first.

### Step 1: Download the APK & Converter
Go to the **[Releases](https://github.com/alihantoleuov23-cell/brc-android-port-touch/releases)** page (or grab the converter from the [upstream v1.1.0 release](https://github.com/cyberhead-dev/brc-android-port/releases/tag/v1.1.0)) and download:
1. **The Android APK** (`brc-android-v1.2.0-crewboom.apk`) — install this on your phone.
   > **Updating from an older APK:** Export your saves first via **`SAV` → Export** if you are upgrading from `v1.1.0-touch` (`2026-12-17`). Starting from `v1.2.0-crewboom`, CI supports a persistent signing key (`ANDROID_KEYSTORE_BASE64`) and bumps `versionCode` automatically so all future releases install directly **over** the previous APK without uninstalling.
2. **The Converter for your PC** (no Python required for the standalone builds):
   * **Windows:** `brc-android-convert-1.2.0-win64.zip`
   * **Linux:** `brc-android-convert-1.2.0-linux-x86_64.zip`
   * **macOS:** `brc-android-convert-1.2.0-macos-x86_64.zip`

### Step 2: Convert Your GOG Game Files on PC
1. Extract the downloaded converter `.zip` into a folder on your PC.
2. Open a terminal / Command Prompt inside that extracted folder *(on Windows: click the address bar in File Explorer, type `cmd`, and press Enter)*.
3. Run the command below, replacing the path with your actual GOG game folder:

**Windows:**
~~~cmd
brc-android-convert.exe --gog "C:\GOG Games\Bomb Rush Cyberfunk" --out .\converted --verify --zip brc-android-assets.zip
~~~

**Linux / macOS:**
~~~bash
./brc-android-convert --gog "/path/to/Bomb Rush Cyberfunk" --out ./converted --verify --zip brc-android-assets.zip
~~~

4. Wait ~2–3 minutes. When it finishes, you will get a **`brc-android-assets.zip`** file inside the `converted` folder.

### Step 3: Import & Play on Android
1. Copy **`brc-android-assets.zip`** to your phone's storage (e.g., `Download` folder).
2. Open the installed **Bomb Rush Cyberfunk** app on your phone.
3. On the first-run setup screen, tap **Import ZIP** and select `brc-android-assets.zip`.
4. Wait for the progress bar to finish, tap **Continue**, and enjoy!

## Core Port Capabilities
- **Native ARM64 IL2CPP Runtime:** Built for `arm64-v8a` with **Vulkan** primary rendering and **OpenGL ES 3** fallback.
- **Custom Mobile Shaders & Shadow V2:** Re-authored GLES3/Vulkan shaders plus `Hidden/BRC-ScreenSpaceShadows` and `AndroidShadowIlluminationV2`.
- **High-Refresh-Rate Smoothness & Frame Pacing:** Split FPS options and zero-allocation `DynamicBone` render interpolation keep animations smooth on 90/120 Hz screens with 60 Hz physics intact.
- **Physical Controller Support:** Full Rewired + Android gamepad support alongside the custom touch overlay.
- **Atomic Saves & SAF Import:** Crash-safe save writes with `.bak` recovery and rootless Storage Access Framework asset importing.

---

## Building From Source
The touch overlay APK is automatically built on GitHub Actions from `.github/workflows/build-brc-overlay-apk.yml` (patching the upstream `v1.1.0` APK with `tools/brc-overlay/`).

Building the base Unity port from scratch requires **Unity Editor `2021.3.27f1`** (with Android Build Support) and **AssetRipper 2.0.0**:
~~~bash
./build-from-gog.sh "/path/to/Bomb Rush Cyberfunk"
~~~
Artifacts are output to `./builds/`. See [`docs/BUILDING.md`](docs/BUILDING.md) for manual steps.

---

## License & Links
Original code, shaders, scripts, and tooling are licensed under the **PolyForm Noncommercial License 1.0.0** — see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE). Commercial use is prohibited.

- **Releases:** [`../../releases`](../../releases)
- **Install Guide:** [`docs/INSTALL.md`](docs/INSTALL.md)
- **Build Guide:** [`docs/BUILDING.md`](docs/BUILDING.md)
- **Upstream Project:** [`cyberhead-dev/brc-android-port`](https://github.com/cyberhead-dev/brc-android-port)

*This is a fan project. Support Team Reptile by purchasing Bomb Rush Cyberfunk and its official soundtrack.*
