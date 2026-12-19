# v1.1.0-touch-v2.13 — CrewBoom 3D Skins Overhaul & Persistent APK Updates

## Headline: Universal On-Device CrewBoom 3D Character Modding (`.cbb` / `.zip`)

This release puts **CrewBoom custom 3D characters** front and center on Android — no PC reconversion, no Unity Editor, and no root required:

- **Fixed Magenta PC Characters (Universal Shader Fix):** CrewBoom `.cbb` bundles often use PC DX11 shaders without Android Vulkan/GLES3 blobs (`platform 18`). Unsupported shaders are now detected and cloned onto supported Android `Reptile/Ambient Character` / alpha-cutout shaders automatically, preserving textures and material properties.
- **Fixed Giant / Twisted Inline Skates (`skateOffsetL` / `skateOffsetR`):** Inline skates now sync in **world space** to the custom character's `skateOffsetL` / `skateOffsetR` (with parent-scale compensation and clean restore when removing a skin), fixing ~3× oversized and rotated skates on scaled custom rigs (e.g., `0.32x`).
- **Fixed Boostpack Flame & Trail Alignment (`jetpack`):** The boostpack flame and yellow trail now track the custom character's actual back (`jetpack` / `jetpackPos`) every frame on all move styles (On Foot, Skateboard, Special Skateboard, Inline Skates, BMX) while keeping BRC's native axis orientation and `1.0x` VFX scale.
- **Move-Style Prop Protection & Diagnostics:**
  - Added reflection over `CharacterVisual.moveStyleProps` (class or valuetype struct) to protect move-style props (`skateboard`, `specialSkateboard`, `skateL/R`, `bmx*`, `spraycan`, `phone`) by exact `Transform` pointer instead of substring guesses alone.
  - Added one-time `[MSP]`, `[SKATE_SYNC]`, `[JETPACK_SYNC]`, and `[HIDE_PAR]` diagnostic logs plus expanded `[KEEP]`/`[HIDE]` logs (`48`/`24`) so any remaining mod-specific prop issues can be diagnosed in a single `REC` log.
- **`canBlink`, Outfits & Stability:**
  - Added `CharacterDefinition` fallback scanning plus `canBlink` apply/restore (`BlinkPatch` parity) and automatic supported cutout-shader discovery.
  - Guarded `do_look` against redundant `SetCharacter` / `InitVisual` calls on the same character (stops `+5 meshHandcuffs` duplication per apply and unnecessary full skin reloads), deduplicated `g_orig_rends[]`, and raised `MAX_ORIG_RENDS` to `128`.
- **Lighter Per-Frame Overhead (FPS):**
  - Throttled `keep_orig_renderers_hidden()` (every 12 frames), `watch_orig_props_diag()` (every 15 frames), and `sync_custom_animator()` phase drift checks (every 6 frames when the animator state hash is unchanged).

## In-Place APK Updates & Versioning
- **`versionCode` & `versionName` bump:** `patch_apk.py` now bumps `versionCode` (`+1` via `BRC_VC_BUMP`) and sets `versionName` to `1.1.0-touch-v2.13` in `apktool.yml`.
- **Persistent signing key support in CI:** `.github/workflows/build-brc-overlay-apk.yml` now signs with repository secrets (`ANDROID_KEYSTORE_BASE64`, `ANDROID_KEYSTORE_PASSWORD`, `ANDROID_KEY_ALIAS`, `ANDROID_KEY_PASSWORD`) so future releases can install directly **over** the previous APK.
- **Important note when upgrading from `v1.1.0-touch` (`2026-12-17`):** The earlier `v1.1.0-touch` APK was signed with an ephemeral CI debug key that cannot be reused. Please **export your saves first (`SAV` → Export)**, uninstall the old APK once, install `brc-android-v1.1.0-touch-v2.13.apk`, and re-import your saves. All future updates signed with the same keystore will install directly over this build.

## Known Scope / Next Steps
- **Not yet ported from PC CrewBoom:** custom voice/SFX banks, custom graffiti art textures, and custom `freestyleAnim` / `bounceAnim` clip overrides.
- If a specific skin's special skateboard or prop still looks hidden or misplaced, capture a short **`REC`** log and attach `brc-diag-*.log`.

## Assets
- **Android APK:** `brc-android-v1.1.0-touch-v2.13.apk` *(upload manually from GitHub Actions artifact `BRC-Android-TouchOverlay`)*
- **Converter (unchanged):** grab `brc-android-convert-1.2.0-*.zip` from the `v1.0.0-touch` release (or upstream `v1.1.0`).
