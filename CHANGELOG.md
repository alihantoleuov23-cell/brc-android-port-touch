# Changelog

All notable changes to this project. Format loosely follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); versions are the
project's own, not the game's.

---

## [Unreleased]

### Added

- **Track B patchset** — 11 unified patches covering **89 modified game files**
  (78 `Assembly-CSharp` files incl. 9 Patch 3 GOG Galaxy
  `#if !UNITY_ANDROID` guards, 9 `ProjectSettings/*` files,
  `Packages/manifest.json`, and `Assets/MonoBehaviour/coreAssetBundleCollection.asset`),
  generated and verified against GOG **`1.0.20385`** (zero-fuzz
  `git apply --check` on an independent fresh export, clean Unity
  `2021.3.27f1` Android compile). Adds **`scripts/build-from-gog.sh`** (headless
  AssetRipper → overlay → patches → Unity build → `apksigner`). See
  [`patches/README.md`](patches/README.md).

### Planned

- **`D4-01` release keystore signing** — release lane implemented
  (`BuildReleaseApk` + `scripts/generate-release-keystore.sh`); the
  maintainer's permanent `.jks` and the signed APK replacing the
  debug-staging artifact are still pending.
- **`D4-02` clean-install end-to-end verification gate** — full uninstall →
  install → first-run setup → SAF import → all 8 stages → controller + haptics →
  save/relaunch.

---

## [1.0.0] — 2026-12-11

First staging release of the thinned, BYO-GOG Android ARM64 port.

### Added

- **`brc-android-convert` v1.2.0** — a Unity-free GOG → Android AssetBundle
  converter.
  - **Compact 5.28 MiB clean-room donor pack** replaces the previous 1.09 GiB
    donor directory. End users no longer need a local Android reference build.
  - Thin-APK output mode: converts the **85 data bundles**, copies the 9 `.fods`,
    and writes **no** `common_game_shaders` — the APK already provides it.
  - GOG **`1.0.19975`** (Unity `2021.3.27f1`) and **`1.0.20385`**
    (Unity `2021.3.20f1`) are both first-class sources.
  - ASTC transcoding (4×4 graffiti/UI/normals, 6×6 world, lossless `RGBA32`
    LUTs) with rebuilt mip chains; `--max-texture-size` downscale cap.
  - `_BRC_EMISSION` material keyword sync, 25-material GPU-instancing allowlist,
    and **safe render-only mesh readability clearing** that still preserves
    **818/818** EasyDecal meshes (plus all `MeshCollider`,
    `SkinnedMeshRenderer` and particle-shape meshes).
  - Per-bundle `m_Dependencies` PPtr remapping so transplanted Android engine
    shaders resolve against the target file's external table.
  - Parallel (`ThreadPoolExecutor`), incremental cache, `--verify`,
    `--zip`, `--adb-push` (md5-verified, atomic rename), `--export-donor-pack`.
  - `pyproject.toml` packaging: installable wheel + `brc-android-convert`
    console script.

- **First-run setup screen + SAF importer** (`AndroidSetupScreen`,
  `AndroidSafImporter`, `BrcSafImporter.java`, `BrcSafPickerActivity.java`).
  - Gamepad + touch IMGUI card; blocks boot until assets are valid.
  - **Folder** import (`ACTION_OPEN_DOCUMENT_TREE` + `DocumentsContract`) and
    **ZIP** import (`ACTION_OPEN_DOCUMENT` + `ZipInputStream`, zip-slip safe).
  - Atomic `.brctmp` → rename per file, live progress, **zero** storage
    permissions, **zero** `adb`, **zero** root.
  - `BrcSafPickerActivity` is not exported.

- **Asset integrity stamp** — `AndroidContent.CheckExternalAssetsStatus()`
  validates 85 external bundles + `common_game_shaders` + `English.fods` +
  `brc_asset_version.json` (`bundleCount == 86`,
  `shaderAbiVersion == 56aec816bd002be3`) in under 5 ms.

- **Thin APK** — `assets/Languages/*.fods` stripped, `common_game_shaders`
  embedded uncompressed (`Stored`) with priority over any on-device copy.
  - `28,146,955 B` (**26.84 MiB**), `arm64-v8a` only, `minSdk 24`,
    `targetSdk 33`, **`VIBRATE`-only** permissions, no `INTERNET`.
  - `android:isGame`, `appCategory="game"`, game-mode XML injected;
    `noCompress` covers all 86 bundle names.

- **`DynamicBone` 120 Hz smoothing** — the stock 60 Hz Verlet solver is kept
  bit-identical while zero-allocation per-particle render interpolation removes
  panel-rate choppiness. Android-only 30 Hz clamp on non-player chains removed;
  visibility culling retained.

- **`Hidden/BRC-ScreenSpaceShadows`** — original Built-in RP screen-space shadow
  implementation: widened 5×5 tent PCF (1.35×), sky/out-of-range early-outs,
  FP16 tent weights, rebalanced cascade splits, dual GLES3/Vulkan programs.

- **48 clean-room shaders** — 42 game shaders + 6 third-party interface
  re-implementations (EasyDecal ×2, Graphy ×2, ProBuilder ×2), written for
  OpenGL ES 3.0 / Vulkan.

- **Pass 9 performance defaults** — `Il2CppCodeGeneration.OptimizeSize`
  promoted for release/playtest builds: `libil2cpp.so` −12.2 MiB (−29.4 %),
  p90 frame time halved (16.64 → 8.32 ms), dropped frames 12.46 % → 8.63 %,
  native heap −8.6 MiB on the reference handheld.

- **Documentation** — `README.md`, `NOTICE`, `docs/INSTALL.md`,
  `docs/BUILDING.md`, `docs/ARCHITECTURE.md`, `docs/CLEANROOM.md`,
  `patches/README.md`, this changelog, `CONTRIBUTING.md` and GitHub templates.

### Changed

- Stage bundle retention is **diff-based**: only the bundles the next stage
  actually needs stay loaded, followed by `Resources.UnloadUnusedAssets()`.
- `AndroidLifecycle` applies stage renderer hygiene (light/reflection probes off,
  force-no-motion where provably unused), `allowHDR` off on screen cameras, and
  PPv2 `stopNaNPropagation` off — all after audit proving zero visual loss.
- Quality presets are **data/save owned**; Android no longer clobbers a chosen
  preset at boot.
- Texture imports: mipmaps enabled on 32 3D textures, disabled on 33 2D/LUT
  textures, anisotropy 0 on 970 non-perspective textures.

### Fixed

- **Jetpack flame black quads** — `ShaderCatalog` now indexes only the 48
  canonical container shaders, so full-variant per-bundle engine shader copies
  (`Particles/Standard Unlit`, `Standard`) survive instead of being repointed at
  variant-starved helpers.
- **Save crash on stage transition** — `StorageAndroid` detects that the
  serializer closed the `FileStream` and reopens the staged file without
  truncation, preserving the fsync-before-replace guarantee.
- **Dance on D-pad Down** — Unity fallback ORs dance into
  `GetButtonHeld/New/Up(17)`, hat-axis sanitisation removes the bogus
  boost/slide remap conflict, and split-axis bindings persist across relaunch.
- **Y-invert wiped after one save round-trip** — `invert` is carried through for
  every axis binding, plus a self-heal pass for already-saved settings.
- **Sky rendered pure black** — the panoramic skybox HDR decode was
  `a*w + 1 − a`; corrected to `w*(a−1) + 1` across all 10 copies.
- **Lens-flare white square** — removed the declared `_FlareTexture` property so
  the engine-supplied flare texture is used, as the original does.
- **Baked shadows vanished past `shadowDistance`** — restored
  `unity_ShadowMask` sampling via UV1 × `unity_LightmapST` in all six
  lightmapped Ambient shaders, and fixed the lightmap variant stripping so
  `LIGHTMAP_ON` / `SHADOWS_SHADOWMASK` variants actually compile.
- **Prelude police-station opaque white floor** — the re-authored
  `Unlit/Transparent Color` read vertex colour instead of `_Color`; corrected to
  match the original's `tex × clamp(_Color)`.
- **Sideways LOD pop-in** — synthetic empty trailing LOD plus a 0.25 crossfade
  width turns Unity's fade-out-only cull into bidirectional dithering.
- **Empty `.fods`-less first boot** — the setup screen replaces a silent failure
  with an actionable import prompt.

### Security / Privacy

- Release staging runs a strict automated clean-room audit (forbidden binary and
  asset extensions, no decompiled game code, no personal paths or device
  serials, exact file counts).

---

## Version map

| This project | Converter | GOG sources | Unity | APK |
|---|---|---|---|---|
| `1.0.0` | `1.2.0` | `1.0.19975`, `1.0.20385` | `2021.3.27f1` | thin, `arm64-v8a` |
