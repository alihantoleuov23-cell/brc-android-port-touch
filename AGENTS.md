# Project Context & AI Assistant Instructions

## Repository & Workflow
- Fork: `https://github.com/alihantoleuov23-cell/brc-android-port-touch`
- The owner develops from Android using **Termux** + **GitHub Actions** (no local PC IDE).
- **Output format expected by the owner**:
  - Respond in **Russian**, concisely.
  - Provide a single copy-pasteable **Termux bash block** starting with `cd ~/brc-android-port-touch && git pull --rebase && ...` and ending with `git add ... && git commit -m "..." && git push`.
  - When modifying files inside the Termux block, use `python3 - << 'EOF'` with `assert` checks on target strings so patches never silently corrupt files.
  - Before giving any code, inspect the actual repository files (and if needed, check `brc-android-v1.1.0.apk` symbols/classes) so there are zero build or runtime surprises.

## Handoff Protocol for Every Future AI Session
- **Always read this file (`AGENTS.md`) first** before proposing any changes.
- **How to work with the owner**:
  - The owner runs everything from Android **Termux** and compiles APKs via **GitHub Actions** (`.github/workflows/build-brc-overlay-apk.yml`), not on a PC.
  - Always give ready-to-paste **Termux bash code** (`cd ~/brc-android-port-touch && git pull --rebase && ... && git add ... && git commit -m "..." && git push`) that applies your edits cleanly (using `git apply` or `python3 - << 'EOF'` with `assert`s) and pushes to trigger the workflow.
  - Explain changes concisely in **Russian** unless asked otherwise.
  - Verify Java 8 syntax (`javac -source 1.8 -target 1.8`, escaping quotes carefully!) and C `-Wall -Wextra` cleanliness before handing code to the user.
- **Always update `AGENTS.md` for the next AI**:
  - Whenever you finish a feature, fix a bug, or approach session/daily limits, append or update a short handoff note in `AGENTS.md` describing:
    1. What was changed and which files were touched.
    2. What was verified vs. what still needs testing/fixing on device or in CI.
    3. Exact next steps and any tricky IL2CPP/Android/shader details discovered so the next AI can pick up immediately without redoing research.

## Architecture & Build Pipeline (`.github/workflows/build-brc-overlay-apk.yml`)
1. Downloads base `brc-android-v1.1.0.apk` (`orig.apk`) and decodes it with `apktool`.
2. `tools/brc-overlay/patch_apk.py prepare` patches `AndroidManifest.xml`, `libil2cpp.so`, and app icons.
3. Compiles native overlay with NDK `aarch64-linux-android24-clang -shared -O2 -fPIC -fvisibility=hidden -Wall -Wextra`:
   - `tools/brc-overlay/jni/brc_overlay.c`
   - `tools/brc-overlay/jni/cbb_convert.c`
   -> `libbrcoverlay.so`
4. Compiles Java stubs (`tools/brc-overlay/stub/com/unity3d/player/*.java`) with `javac -source 1.8 -target 1.8`.
5. Compiles overlay Java classes (`tools/brc-overlay/java/red/cyberhead/brc/*.java`) against the stubs (`-cp work/stub_cls`), converts them to `classes2.dex` via `d8 --min-api 24`, merges into `orig.apk`, zipaligns, signs, and verifies.

## Important Technical Rules
- **CRITICAL — NEVER add or re-enable `cyberhead-dev`'s built-in touch controls**:
  - The owner strictly forbids `cyberhead-dev`'s stock `brc-android-v1.1.0.apk` touch overlay (`AndroidTouchOverlay`, `AndroidTouchOptionsUi`, `AndroidTouchSettings`, `AndroidSaveBackupUi` touch button).
  - Never merge, restore, or enable `cyberhead-dev` touch buttons/joystick/options modals (`AndroidTouchOverlay`, `AndroidTouchOptionsUi`, `AndroidTouchSettings`), and always ensure `tools/brc-overlay/patch_apk.py` permanently patches them out of `libil2cpp.so` at build time alongside runtime `kill_builtin_v110_touch_on_main_thread()`.
- **Native linking (`.github/workflows/build-brc-overlay-apk.yml`)**:
  - Always link `libbrcoverlay.so` with `-ldl -lm -Wl,--no-undefined` so any unresolved symbol fails CI immediately instead of causing a silent `UnsatisfiedLinkError` on Android.
- **Java 8 only (`-source 1.8 -target 1.8`)** and pure Android framework APIs (no AndroidX, no external Gradle dependencies).
- **Stub classes (`tools/brc-overlay/stub/com/unity3d/player/`)**: Only used at `javac` compile time; at runtime `classes.dex` from `orig.apk` is used. If `BrcTouchActivity` overrides or calls a method on `UnityPlayerActivity` or `UnityPlayer`, ensure the matching signature exists both in the stub AND in `orig.apk`'s `classes.dex`.
- **Native stack limit (`cbb_convert.c`, `brc_overlay.c`)**: Never allocate large structs (`CbDef`, `SkinManifest`, `BoneMap` ~1.1 MB each) on the stack! Java `Thread` and Unity main thread stacks on Android ART are ~1 MB — use `calloc`/`free` or static globals (`g_active_manifest`).
- **C / IL2CPP (`brc_overlay.c`)**: Must compile cleanly with `-Wall -Wextra`. Always guard IL2CPP pointers/methods with NULL and `is_unity_obj_alive(...)` checks and run Unity API calls on the Unity main thread (`tick_*_on_main_thread`).
- **Persistence before `restartGame()`**: `BrcTouchActivity.restartGame()` kills the process immediately (`Process.killProcess`), so any `SharedPreferences` changes needed on next boot must use `.commit()`, not `.apply()`.
- **Unity C# reference**: `unity/Assets/Scripts/AndroidPort/` contains the port's C# sources (e.g. `AndroidFrameRate.cs`, `DynamicBoneManager.cs`, `AndroidLifecycle.cs`) useful for verifying IL2CPP class/method/field names and behavior.
## CrewBoom Custom Skins Architecture & Handoff Notes

- **Converter (`tools/brc-overlay/jni/cbb_convert.c`)**:
  - Converts PC `.cbb` (UnityFS + `.cbb` STREAM footer / `CharacterDefinition` MonoBehaviour) into an Android-loadable `.bundle` + `skin_manifest.json`.
  - Decompresses PC-only BC1/BC3/BC4/BC5/BC7 textures to RGBA32 (because Android GLES/Vulkan lacks BPTC/DXT) and injects material container keys into the bundle's `AssetBundle` `m_Container` so `AssetBundle.LoadAsset` can load outfit materials individually without `LoadAllAssets` crashes.
  - Parses LD-CrewBoom (Layout A), Standard CrewBoom (Layout B), and minimal CrewBoom (Layout C) `CharacterDefinition`s, plus both `bool[] UseShader` and single-`bool UseShader` in `CharacterOutfitRenderer`.
  - Extracts all 4 `CharacterOutfit`s (`outfits[0..3]`), `enabledRenderers`, per-material `useShader` & `cutout` flags, `defaultMovestyle`, `freestyleAnim`, `bounceAnim`, `canBlink`, `id`.
- **Runtime Bridge (`tools/brc-overlay/jni/brc_overlay.c`)**:
  - Reads `skin_manifest.json` beside the `.bundle`.
  - Instantiates `primaryPrefab` under `CharacterVisual.tf`, sets layer recursively without forcing inactive outfit children active, and applies `outfits[outfit_idx]` (`GameObject.SetActive` + `Renderer.enabled` + shader cloning).
  - Replaces PC shaders with verified `brc-android-v1.1.0.apk` shaders: `Reptile/celShaderAlphaCutoff` (`_MainTex`, `_Color`, `_AlphaCutoff`) for cutouts and `Reptile/Ambient Character` (`_MainTex`, `_Emission` + `_BRC_EMISSION` keyword, `Light = 1.0f`) for opaque materials. Since `Ambient Character` has no `_Color` property, solid colors are baked into a cached 2x2 `Texture2D`.
  - Hides ONLY `CharacterVisual.characterObject` renderers (preserving `moveStyleProps` and VFX) and restores them before `DestroyImmediate`.
  - Humanoid prefabs (`Animator.get_isHuman()`) use live `Animator` state/layer/speed/float-param sync (`il2cpp_object_unbox` on `AnimatorStateInfo`, `Play(shortNameHash, layer, normalizedTime)`); non-humanoid prefabs fall back to `SkinnedMeshRenderer` bone remapping.
  - Reparents props (`skateOffsetL/R`, `propl/r`, `jetpackPos`, `handL/R`, `footL/R`, `boostpackBone`) to the custom rig, watches `childCount` via `sync_dynamic_props()` so props attached later (movestyle switches, spraycan, phone) auto-reparent cleanly, and restores all props to original parents/local transforms BEFORE `DestroyImmediate`.
  - `nativeGetSkinDiag()` bitmask: `1`=request, `2`=bundle loaded, `4`=prefab spawned, `8`=mesh fallback, `16`=tex fallback, `32`=outfit/mats, `64`=humanoid anim, `128`=props moved, `256`=!Syms, `512`=!Load, `1024`=!Prefab, `2048`=!Inst, `4096`=!CV.
- **Android UI & Persistence (`BrcTouchActivity.java`, `TouchControlsView.java`)**:
  - `mapCrewBoomCharName` maps both `Reptile.Characters` and CrewBoom `BrcCharacter` names (note: `DotExeMember`->11 `boarder`, `Solace`->19 `wideKid`, `Mesh`->7 `eightBall`).
  - `activateSkinItem(si, outfitIdx, applyDefaultStyle)` immediately switches `Player` character (`nativeSetPlayerLook`), optional default movestyle, outfit (`0..3`), and custom skin, and persists `active_skin_path` + `selectedOutfit` + `skin_apply_default_style`.
  - `TouchControlsView.showCharacterSkinDialog()` displays live diagnostics (`getSkinDiag()`), one-tap skin selection, `M3Ui.SegmentedGroup` outfit switcher, target character picker, and default-movestyle toggle.
- **Latest Polish & Root-Cause Fixes**:
  - **Fixed `libbrcoverlay.so` `UnsatisfiedLinkError` (`cbb_convert.c`, `build-brc-overlay-apk.yml`)**: commit `4486f44` introduced `ldexpf` in `cbb_convert.c` without `-lm` or `-Wl,--no-undefined`, causing `System.loadLibrary("brcoverlay")` to fail silently on Android (`•-- FPS`, CrewBoom non-functional, custom overlay hidden outside `EDIT`, and `cyberhead-dev` controls never killed). Removed `<math.h>`/`ldexpf` using bit-exact integer IEEE-754 `half_to_float` and added `-ldl -lm -Wl,--no-undefined` to CI.
  - **Permanently binary-patched `cyberhead-dev` touch controls (`patch_apk.py`, `brc_overlay.c`)**: `AndroidTouchOverlay`, `AndroidTouchOptionsUi`, `AndroidTouchSettings`, and `AndroidSaveBackupUi::OnTouchControlsClicked` are patched out directly in `libil2cpp.so` at build time, plus `kill_builtin_v110_touch_on_main_thread()` now runs in `mod_tick_on_main_thread()` unconditionally.
  - **CrewBoom finish (`brc_overlay.c`, `cbb_convert.c`, `BrcTouchActivity.java`, `TouchControlsView.java`)**: `manifestVer: 2` + `root_prefab_key`, instant `try_inplace_outfit_switch` (with `keep_orig_renderers_hidden()`), `_Mode >= 0.5 && <= 3.5` cutout matching, wrapped `[0, 1)` `play_nt` in `sync_custom_animator`, and `!SO ERR` + `Toast` diagnostics if native loading ever fails.
  - **Fixed CrewBoom stack overflow `SIGSEGV` (`cbb_convert.c`, `brc_overlay.c`)**: moved `CbDef` (~2.26 MB) and `SkinManifest` (~1.15 MB) off Android's 1 MB Java/Unity thread stacks onto `calloc`/static globals (`g_active_manifest`), resolving conversion and apply-time crashes.
  - **Fixed unsorted `m_Container`, missing prefab fallback & 32 FPS retry loop (`cbb_convert.c`, `brc_overlay.c`, `TouchControlsView.java`)**: `patch_assetbundle_container()` now `qsort`s all `m_Container` keys (`strcmp`) for Unity's binary search; `find_prefab_in_bundle()` falls back to `AssetBundle.LoadAllAssets(GameObject)`; `tick_character_and_skin_on_main_thread()` uses `g_skin_apply_failed` to stop per-frame `LoadFromFile`/`Unload` retries; active skin cards show `3D OK` or `!Syms`/`!Load`/`!Prefab`/`!Inst`/`!CV`.
  - **Fixed CrewBoom `!Load (ab=0x0)` + added one-tap `REC` Blackbox Diagnostic Recorder (`cbb_convert.h`, `cbb_convert.c`, `brc_overlay.c`, `BrcTouchActivity.java`, `TouchControlsView.java`)**:
    - Verified in `brc-android-v1.1.0.apk`: `SerializedFile::ReadMetadata` rejects any `sf_uv != "2021.3.27f1"`; `tt == 0` triggers script/class hash rejection in `libunity.so` (`0x783444`) while `tt == 1` bypasses it (`0x7834b4`); `AssetBundle.LoadAllAssets`/`GetAllAssetNames` are stripped from `global-metadata.dat` so we fall back to native icall `UnityEngine.AssetBundle::GetAllAssetNames`.
    - `cbb_convert.c` now forces `uv`/`sf_uv` to `"2021.3.27f1"`, `targetPlatform=13`, upgrades `tt=0 -> tt=1` with a valid minimal 1-node `TypeTree` (`nodesCount=1`, `strbuf="Object\0Base\0"`, `depsCount=0`), recomputes `m_MetadataSize`/`m_FileSize`/`m_DataOffset` (16-byte aligned), and exposes `brc_repair_bundle_file()` to auto-repair existing `.bundle` files in place before `LoadFromFile`.
    - Added one-tap `REC` / `● REC` blackbox recorder (top bar beside `PAD` outside `EDIT`, Skins modal, `MOD` menu) logging `logcat` (with tail before REC), UI events, CBB converter/repair logs, and IL2CPP skin trace into `Mods/logs/brc-diag-*.log` with instant `.log` export via `ACTION_CREATE_DOCUMENT`.
    - Verified locally with `gcc -O2 -Wall -Wextra -Werror -Wl,--no-undefined -ldl -lm`, round-trip tests on `common_game_shaders` and synthetic `.cbb` fixtures, and JNI/Java 8 balance checks. Pending CI APK build + on-device test.
  - **Fixed CrewBoom `Failed to decompress data for the AssetBundle` (`bfl & 0x40` Streamed LZ4 bug) & `RES` touch-offset shift (`cbb_convert.c`, `brc_overlay.c`, `BrcTouchActivity.java`)**:
    - Proven in `libunity.so` (`brc-android-v1.1.0.apk`): `block.flags & 0x40` (`StorageBlockFlags.Streamed`) routes LZ4 blocks through `0x511e34 -> 0x511e50 -> vtable+0x30` (`0xb423cc`), which is literally `mov w0, wzr; ret` (always fails). Non-streamed blocks (`0x03`/`0x00`) take `vtable+0x18` (`LZ4_decompress_safe`).
    - `pack_unityfs()` now matches stock Unity 2021.3.27f1 Android bundles: `fmt=8`, header flags `0x243`/`0x240`, 16-byte zero-padded `bp0`/`dp0`, and block flags `0x03`/`0x00` (no `0x40`). `parse_unityfs_ex()` + `brc_repair_bundle_file()` detect old `fmt<7` / missing `0x200` / `bfl & 0x40` bundles (`need_ufs`) and auto-repair existing `.bundle` files in place. Added `cd_cand` logs when `CharacterDefinition` fails to parse (`cb=0`).
    - Removed redundant `Screen.SetResolution()` calls from `brc_overlay.c` (per `patches/07-frame-pacing.patch`), latched `g_orig_scr_w`/`g_orig_scr_h` on first valid read, and updated `BrcTouchActivity.applyDisplayMode()` to save/restore `origUnityLayoutParams`, skip no-op default applies, and call `requestApplyInsets()` on reset so toggling `RES` Max FPS and back no longer shifts touches/insets. Added `[DISP]` and `[SKIN]` `find_prefab`/`apply_prefab` blackbox logs.
  - **Fixed Unity UI touch offset when `RES` render scale `< 100%` or stretched (`BrcTouchActivity.java`)**:
    - Confirmed on-device (`brc-diag-20261218-203417.log`): CrewBoom `c.c` loaded & applied cleanly (`LoadFromFile -> ab=0x6d1cc0eb80`, `diag=0xc7`), while `holder.setFixedSize(renderW, renderH)` (`2040x918` at `85%`, `1800x810` at `75%`) left Android `MotionEvent` coords in `SurfaceView` layout pixels (`2400x1080`) without scaling to Unity's surface buffer size (resetting to `100%` worked because `2400x1080 == 2400x1080`).
    - Installed `mUnityPlayer.setOnTouchListener` plus `onTouchEvent`/`onGenericMotionEvent` fallback (and `sendMouseButton`) calling `dispatchScaledEventToUnity()`, which reads `SurfaceHolder.getSurfaceFrame()` (falling back to `unityRenderW`/`unityRenderH`), scales a copied `MotionEvent` by `(bw/vw, bh/vh)` via `Matrix` + `copy.transform(...)` before `mUnityPlayer.injectEvent(copy)`, leaves 1:1 untouched, and logs throttled `[TOUCH_SCALE]` diagnostics.
- **Ideas for Future Extensions (if requested later)**:
  - Custom CrewBoom SFX/voice bank playback, custom graffiti textures from the `Graffiti` PPtr, and custom `freestyleAnim` / `bounceAnim` overrides via `AnimatorOverrideController` or `AnimationClip` swap.
