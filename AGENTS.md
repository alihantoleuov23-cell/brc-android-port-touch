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
6. **Workflow trigger note**: `build-brc-overlay-apk.yml` only auto-runs on pushes touching `tools/brc-overlay/**` or `.github/workflows/build-brc-overlay-apk.yml` (pushing `AGENTS.md` alone does **not** trigger an APK build).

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
  - **Kept `moveStyleProps`/VFX visible, preserved prop offsets, cutout fallback & Animator sync layer guard (`4d0d6ec`, `brc_overlay.c`)**:
    - Preserves `moveStyleProps`, `boostMesh`, `sparkMesh`, `ParticleIdle`, `ParticleSparks`, `boostpackTrail(Clone)`, `phoneInHand(Clone)`, `spraycan(Clone)`, `Bmx*`, and `skateboard(Clone)` during original-renderer hiding.
    - Cutout shader lookup chains `Reptile/celShaderAlphaCutoff` -> `Reptile/Ambient Environment Cutout` -> `Reptile/Ambient Environment Cutout No Lightmap` -> `ambient` fallback.
    - `sync_custom_animator()` skips `Play()` on inactive or Unity Synchronized layers (`is_sync_or_off`).
  - **Fixed instant black-screen `SIGSEGV` on skin selection + auto-saved crash logs to `Download` (`3a420d2`, `brc_overlay.c`, `BrcTouchActivity.java`)**:
    - Confirmed root cause: `CharacterVisual.moveStyleProps` is a struct/plain class, NOT a `UnityEngine.Object` (`msp=0x0 msp_ref=0` verified on-device). Reading it blindly via `s_field_get` and invoking `Component.get_transform()` crashed immediately.
    - Added `is_field_unity_obj_ref()` (`il2cpp_field_get_type` -> `il2cpp_class_from_type` -> `!il2cpp_class_is_valuetype` && subclass of `UnityEngine.Object`) before reading `characterObject`/`mainRenderer`/`moveStyleProps`.
    - Added `set_crash_step()` breadcrumbs, async-signal-safe native crash handler (writes `brc-crash-last.log` + `/sdcard/Download/brc-crash-last.log`), and Java `UncaughtExceptionHandler` + `nativeDumpRingBuffer()` exported via `MediaStore.Downloads` to `Download/brc-crash-YYYYMMDD-HHmmss.log` (API 29+ scoped storage friendly).
  - **Fixed `jetpack -> jetpackPos` dynamic prop theft, finger-bone stealing & inline-skate hiding (`b4188c3`, `brc_overlay.c`) — pending CI build & on-device test**:
    - Proven by `brc-diag-20261218-211050.log` + screenshots: Loop 1 moved `jetpack` from `orig.jetpackPos` to `custom.jetpackPos`, then Loop 2 read `CharacterVisual.boostpackBone` (which IS `jetpack`!) and ripped `boostPos` out of `jetpack` (`21:10:46.082`, `lpos=(-0.12,-0.00,-0.01)`) AND hooked `jetpack -> jetpackPos`. At `21:11:55.071` BRC attached `skateboard(Clone)` to `jetpack`, and `sync_dynamic_props()` ripped `skateboard(Clone)` onto `custom.jetpackPos` (`lpos=(-0.04,0.00,-0.02)`), breaking its parent/orientation (vertical 90° skateboard on idle/jump screenshots `21:12:18`/`21:12:23`).
    - Added `is_tf_descendant_or_same()` guards in `move_prop_children()`, `record_prop_hook()`, `attach_props_to_inst()` (`cv_bones[0..4]` skips any bone already under `inst_tf`), and `sync_dynamic_props()` (checked only when `cnt != last_cnt`, zero extra per-frame IL2CPP calls).
    - Added `is_brc_finger_bone()` (`f<1-2 digits>[lr]`) to `is_skeleton_child_name()` so BRC's `f1l/f4l/f7l/f10l/f1r/f4r/f7r/f10r` aren't stolen onto custom hands.
    - Added `"skateleft"` / `"skateright"` to `is_prop_or_vfx_name()` so `skateLeft(Clone)`/`skateRight(Clone)` are never hidden even transiently.
    - Extended `[PROP]` log (cap 32) to include `lrot=(x,y,z,w)` and `lscale=(x,y,z)`.

  - **Switched props to native `orig` rig, added `CharacterDefinition` structural scanner & `Resources` cutout shader fallback (`brc_overlay.c`, `cbb_convert.c`) — pending CI build & on-device test**:
    - Proven by `brc-diag-20261218-234558.log` + 5 screenshots (and comparing real CrewBoom `Patches/ConstructorPatches.cs` / `Utility/CharUtil.cs`):
      1. `attach_props_to_inst()`/`move_prop_children()` reparented `jetpack`, `skateLeft(Clone)`, `skateRight(Clone)`, `spraycan(Clone)`, `phoneInHand(Clone)`, and `PlayerCuff(Clone)` onto `C.C`'s `0.32x`-scale / axis-mismatched rig, baking `q_delta` (`ang=117.1°` on `jetpack`, `159–164°` on skates/spraycan/cuffs) and `lscale=(3.16,3.16,3.16)` while the custom `Animator` later drove `spine middle`—double-rotating `jetpack` so `boostpackTrail(Clone)`/`boostMesh`/`sparkMesh` fired sideways from her left shoulder and corrupting stowed `skateboard(Clone)` offsets.
      2. Real CrewBoom replaces `CharacterConstructor.CreateNewCharacterVisual` via Harmony so BRC initializes `CharacterVisual` directly on the custom prefab; without Harmony, keeping ALL BRC props natively on the live, hidden-mesh `orig` (`skate(Clone)`) rig preserves exact `1.0x` scale, BRC bone axes, and animations.
      3. `cbb_convert.c` missed `C.C`'s `CharacterDefinition` (`cb=0 rends=0 outfits=0`), and all 6 `cd_cand` slots were drowned out by `sz=68` `CharacterOutfit`s (`Autumn`/`Spring`/`Summer`/`Winter`).
      4. `find_cutout_shader()` returned `sh_ambient` (`Reptile/Ambient Character`) even though `Reptile/celShaderAlphaCutoff` exists in `common_game_shaders`.
    - Removed prop reparenting (`move_prop_children`/`attach_props_to_inst`/`sync_dynamic_props`); added read-only `register_orig_prop_watch()`/`watch_orig_props_diag()` (`[PROP_WATCH]` on `skateboard`, `jetpack`, `jetpackPos`, `footl`, `footr`) to verify `skateboard(Clone)` parent/rot/scale on-device during `SKATEBOARD` mode.
    - Added `is_valid_outfit_obj()` + structural fallback scanner in `cbb_convert.c` (`[CBB] cd_scan_hit`), `mfid==0` checks in `try_parse_chardef_body()`, and `obz >= 100` preference for `cd_cand` fallback logging.
    - Added `Resources.FindObjectsOfTypeAll(typeof(Shader))` fallback + extra cutout shader candidates in `find_cutout_shader()` and logged resolved shader names in `[SKIN] shaders ambient=...('%s') cutoff=...('%s')`.
  - **2026-12-19 (device log verified on `de2414b`, universal CrewBoom shader fix)**:
    - Checked upstream `LazyDuchess/LD-CrewBoom-Plugin` (`CustomCharacter.FixCharacterShader`, `CharUtil.PropBones`, `PlayerStreamingComponent`, `CharacterDefinitionExtensions.SetOutfit`):
      - Upstream only replaces material shaders with `Reptile/Ambient Character` when `UseShaderForMaterial[i] == true`; when `false`, it leaves the PC DX11 shader intact. On Android (Vulkan/GLES3), ANY `.cbb` skin with `UseShaderForMaterial[i] == false` lacks `platform 18` shader blobs and renders bright magenta.
      - Upstream keeps `boostpackTrail(Clone)` and `boostPos` inside `jetpack <- jetpackPos` on the spine bone — verified on-device that skateboard orientation/grinding and back VFX position now match original BRC/CrewBoom (`[PROP_WATCH]` native at `ws=(1.00,1.00,1.00)`).
      - `cbb_convert.c`'s `CharacterOutfitRenderer` layout (`Material[]`, `bool[]`) matches upstream CrewBoom (`cd_scan_hit ... outfits=4` works universally).
    - Fixed `clone_mat_android_ex()` in `brc_overlay.c` universally for all CrewBoom skins: resolve `Shader.get_isSupported`, keep `old_mat` verbatim ONLY when `osh` is literally BRC's pre-resolved `sh_ambient`/`sh_cutoff` pointer and supported, fix `use_cutoff_branch` when `sh_cutoff == sh_ambient` so `Reptile/Ambient Character` properties (`Light=1`, `_Emission`, solid-tex fallback) are always applied, and log `[MAT_CLONE]` (capped at 16 per outfit apply).
  - **2026-12-19 (incremental CrewBoom parity on top of `5f052aa`)**:
    - Added `is_shader_supported_safe()` + one-time `[SHADERS]` dump + automatic supported `cutoff`/`cutout`/`alphatest` shader discovery in `find_cutout_shader()`.
    - Added `canBlink` / `freestyleAnim` / `bounceAnim` parsing to `SkinManifest`, applied & restored `CharacterVisual.canBlink` (`BlinkPatch`), implemented `skateOffsetL` / `skateOffsetR` onto `skateLeft(Clone)` / `skateRight(Clone)` (`InlineSkatesTransformPatch`), and added one-time `[CB_API]` probe for `GetCharacterFreestyleAnim`, `GetCharacterBounceAnim`, `GraffitiArt`, `AudioManager`, and `SfxCollection`.

  - **2026-12-19 (world-space CrewBoom prop sync, moveStyleProps reflection, reapply guard & FPS throttle)**:
    - Root cause of giant crooked inline skates: `skateOffsetL/R` are authored in the custom rig's `footl/footr` space (e.g. `ws=0.32`, `lscale=1.87/2.07 -> world 0.60/0.66`); applying those local values onto BRC's `ws=1.00` `skateLeft/Right(Clone)` blew them up ~3x and twisted them. Fixed universally by matching `skateLeft/Right(Clone)` in world space (`set_position`/`set_rotation` + parent-compensated `localScale`) to custom `skateOffsetL/R` (or position-only fallback to custom `footl/footr` if no offset exists), with full restore on clear.
    - Root cause of detached boostpack flame/trail on skateboard: original `jetpackPos` (`s2`) and custom `jetpackPos` (`spine middle`) differ in proportions/lean, with a fixed `(-0.5,-0.5,-0.5,0.5)` basis permutation between BRC and Humanoid axes. Fixed universally by syncing `orig_jetpack_tf.position` to `custom_jetpack_tf.position` (preserving BRC's axis basis and `1.0x` VFX scale).
    - Reflected `CharacterVisual.moveStyleProps` (class or valuetype struct) to protect all move-style props (including `specialSkateboard`) by exact Transform pointer (`g_msp_tfs[]`), logged `[MSP]` once, raised `[KEEP]`/`[HIDE]` caps (`48`/`24`), deduplicated `g_orig_rends[]`, bumped `MAX_ORIG_RENDS` to `128`, guarded `do_look` against redundant `SetCharacter`/`InitVisual` calls on the same character (avoiding `+5 meshHandcuffs`/apply), and throttled `keep_orig_renderers_hidden()`, `watch_orig_props_diag()`, and `sync_custom_animator()` phase polling.
  - **2026-12-19 (`d46d2e7`, `86339bd`, `90cda96`, `4359979`, `9710ea3`) — Boostpack/Hand/Anim parity, CI persistent signing & `LateUpdate` post-Animator fix**:
    - `61df108` / `9850a16` / `45ca957` / `6b92e46`: Set version to `v1.2.0-crewboom`, added persistent keystore signing logic in `.github/workflows/build-brc-overlay-apk.yml`, added `docs/cc_grind.jpg`, `docs/cc_skate.jpg`, `docs/yuya_1.jpg`, `docs/yuya_2.jpg`, and added `## Mods & Skins` section to `README.md` (keep `README.md` in English).
    - `d46d2e7`: Added `CharacterVisual.boostpackBone` priority + fallback back-bone chain (`jetpack` -> `jetpackPos` -> `UpperChest(54)` -> `Chest(8)` -> `Spine(7)` -> name search) scaled by `g_custom_rig_scale`, `Player.heightToHead` update + restore, `nativeSetBoostVfxConfig(hideVfx, offY, offZ)` + `enforce_boost_vfx_visibility()` (hides only boostpack flame/trail renderers while keeping grind sparks), plus `Hide Boostpack VFX` switch + per-skin `Y` (`-0.60..+0.60m`) / `Z` (`-0.50..+0.50m`) sliders + Auto-reset in `showCharacterSkinDialog()` (`TouchControlsView.java` + `BrcTouchActivity.java`).
    - `86339bd`: Added world-space `pos`/`rot` (no scale) sync for `propL`/`propR` / `handL`/`handR` (fallback `LeftHand(17)` / `RightHand(18)`), `Player.headTf` & `Player.phoneDirBone` update + restore, `dlsym` lookup for `il2cpp_method_get_flags`, and `Animator.Play` overrides for `GetCharacterFreestyleAnim` & `GetCharacterBounceAnim` in `sync_custom_animator()` (compares `shortNameHash` when `is_cb_override == 1` so dance animations do not restart every 6 frames).
    - `90cda96`: Rotated both `total_up` and `-total_back` by `cv_rot` instead of adding `total_up` to world `tp.y`; added `g_boost_sync_tfs[]` + `[BOOST_VFX_TF]` log for any boost VFX transform not descended from `g_orig_jetpack_tf`.
    - `4359979`: Fixed in-place APK update versioning (`BRC_VC_BUMP: "0"`, `export BRC_VERSION_CODE=$((100 + BRC_RUN_NUM))` in `.github/workflows/build-brc-overlay-apk.yml`). Before this, `BRC_VC_BUMP: "1"` always produced `versionCode = 3` (`2 + 1`).
    - **Persistent CI signing (verified working on run #69 -> `versionCode = 169`)**:
      - Owner added all 4 GitHub Repository Secrets (`ANDROID_KEYSTORE_BASE64`, `ANDROID_KEYSTORE_PASSWORD`, `ANDROID_KEY_ALIAS`, `ANDROID_KEY_PASSWORD`) — **NOT** Environment secrets! Never store keystores or passwords in the repo or `AGENTS.md`.
      - Common gotcha if `apksigner` throws `java.io.EOFException` in `PKCS12KeyStore.engineLoad`: `ANDROID_KEYSTORE_BASE64` was truncated when copied from Termux.
      - Owner uninstalled old `(3)` (temp debug key) once and installed `(169)` signed with the persistent key; all future builds (`170+`) install cleanly in-place via "Update" with saves preserved.
    - `9710ea3` (**CRITICAL ROOT-CAUSE FIX — needs on-device verification**):
      - **Why previous `jetpack`/`hand`/`skate` fixes had zero visible effect**: `mod_tick_on_main_thread()` ran inside `Input.GetAxisRaw("MouseAxis1")` / `Input.get_touchCount()` (Input/`Update()` phase — **BEFORE** Unity evaluates `Animator`!). Every frame Unity's `Animator` ran right after and **overwrote** `orig_jetpack_tf`, `orig_hand_l/r`, and `orig_skate_l/r` back onto the invisible vanilla `metalHead(Clone)` skeleton!
      - Added `hook_late_update_invoker()` + `install_late_update_hook()` hooking `LateUpdate` via writable IL2CPP `MethodInfo` offset `+0x08` (`invoker_method`), verified at runtime against `MethodInfo` v29 layout (`[0x00]=methodPointer`, `[0x08]=invoker_method`, `[0x10]=name == s_method_get_name(mi)`). Uses an ARM64 ABI-safe 5-arg `void*` wrapper (`(mp, mi, obj, args, ret)`), tries `Reptile.Player` -> `CharacterVisual` -> `GameplayCamera` -> `WorldHandler`, skips `Update()` prop sync once `g_late_hook_hits >= 2`.
      - Added `Animator.get_humanScale` lookup + `[SCALE_CMP]` log (`cv_hs`, `cust_hs`, `ratio`, `rig_scale`, `inst_ls`, `cv_ls`), `[LATE_HOOK]`, `[LATE_SYNC]` (measures `jp_anim` vs `jp_cust` `drift`), and `[BOARD_LATE]` (`orig` `skateboard` pos vs `custom` `foot_l/r` midpoint & `custom_skateboard_tf`).
## Verified BRC / CrewBoom Runtime Facts (Device: Xiaomi M2007J3SG, Android 12, SDK 31)
- **`CharacterVisual.moveStyleProps`** is NOT a `UnityEngine.Object` (`msp_ref=0`). Always gate `s_field_get` + `Component`/`GameObject` calls with `is_field_unity_obj_ref()`.
- **`CharacterVisual.boostpackBone` IS `jetpack`**, which lives under `jetpackPos`. `boostPos` (with `boostMesh`, `sparkMesh`, `ParticleIdle`, `ParticleSparks`) and temporarily stowed `skateboard(Clone)` are children of `jetpack`. Never hook or flatten an ancestor/descendant pair (`is_tf_descendant_or_same`).
- **Boostpack visuals**: stock BRC (`metalHead`) has NO bulky backpack mesh—the boostpack is compact thrusters/VFX (`boostMesh`/`sparkMesh`/`ParticleIdle`/`ParticleSparks` + `boostpackTrail(Clone)`) at `boostPos`.
- **`inf_boost` cheat (`g_mod_inf_boost`)**: only sets `player.boostCharge = player.maxBoostCharge` each tick; it does not touch moveStyle, skateboard, rig, or boostpack meshes.
- **Shaders on `brc-android-v1.1.0.apk`**: log showed `shaders ambient=0x... cutoff=0x...` with identical pointers — `Shader.Find("Reptile/celShaderAlphaCutoff")` and the two cutout fallbacks fell back to `Reptile/Ambient Character`. Check this if a skin needs real alpha-cutout hair/clothes.
- **Harmless logcat noise to ignore**: `Tayx.Graphy` `ArgumentNullException: shader` on resume, `Desired shader compiler platform 18 is not available in shader blob` (PC shaders prior to cloning), and `The referenced script (CrewBoomMono.*) on this Behaviour is missing!` warnings on prefab load.
- **How to read diagnostic logs**:
  - Live log: `Android/data/red.cyberhead.brc/files/Mods/logs/brc-diag-YYYYMMDD-HHmmss.log` (via `REC`).
  - Auto crash logs: `Download/brc-crash-YYYYMMDD-HHmmss.log` (Java + ring buffer) and `Download/brc-crash-last.log` (native signal handler).
  - Key tags: `[SKIN]`, `[KEEP]`, `[HIDE]`, `[PROP]`, `[PROP_SKIP]`, `[MAT]`, `[PREFAB]`, `[CBB]`, `[DISP]`, `[TOUCH_SCALE]`.

## Additional Verified Runtime Facts (`brc-diag-20261219-203122.log`, skin `mixamoyuya.cbb`)
- **All 4 boost VFX transforms are children of `orig jetpack`**:
  - `Player.boostpackTrail`, `boostpackEffect`, `boostpackBlueEffect` all logged `under_jp=1 par=[boost<-boostPos<-jetpack]`, `sync_tfs=0`.
- **Vanilla vs `mixamoyuya` `jetpack` / `boostPos` discrepancy**:
  - Vanilla `metalHead`: `jetpack` `lpos=(0.06,0.11,-0.34)` `wrot=(0.03,0.71,0.71,-0.03)` (90°-permuted rig axis); `boostPos` `lpos=(-0.12,0.00,-0.01)`.
  - `mixamoyuya`: `jetpackPos`/`jetpack` `lpos=(0,0,0)` on `mixamorig:Spine1` `wrot=(-0.04,0.64,-0.01,-0.76)`; **`boostPos` `lpos=(0,-0.84,0)`** (0.84m away — do NOT blindly copy custom `boostPos`!).
  - Do NOT blindly copy `custom_jetpack_tf`'s raw world rotation onto `orig_jetpack_tf` because of the 90° axis difference (flame fires sideways).
- **Stowed vs riding skateboard (`[PROP_WATCH]`)**:
  - Stowed (`children 1->0`): `skateboard(Clone)` is reparented onto `orig jetpack` (`lscale=(0.63,0.63,0.63)`).
  - Riding (`children 0->1`): `skateboard(Clone)` is reparented onto `metalHead(Clone)/skateboard` (`ws=(1.00,1.00,1.00)`).
- **Yuya size vs PC screenshot (`mixamoyuya`)**:
  - On `mixamoyuya`, `rig_scale=0.81` (`h = head.y - root.y ≈ 1.26m`). In BMX comparison screenshots, PC (`sgi_common_thumbs`) looks slightly bigger relative to the BMX (partly tighter portrait crop vs Android `2400x1080` wide camera, possibly real `humanScale` mismatch too — check `[SCALE_CMP]` in the next log before adding any auto-scaling!).
- **Core architectural gap vs PC `LazyDuchess/LD-CrewBoom-Plugin` (`PlayerStreamingComponent.cs`)**:
  - PC CrewBoom completely replaces `Player.characterVisual` (single `Animator`, calls `InitVFX` & `InitMoveStyleProps` directly on the custom prefab).
  - Current Android port runs **two parallel `Animator`s**: invisible vanilla `metalHead(Clone)` (owns `skateboard`, `BMX`, `jetpack`, `boostpackTrail`, `spraycan`, `phone`) + `mixamoyuya_character(Clone)` mirroring `Play(sh_hash)`. Because `g_orig_skateboard_tf` is NOT synced to Yuya's feet, sharp poses (`Andrecht Invert`, `Wallride`) leave feet misaligned with the board.
- **Minor harmless log quirk**: `[SKIN] inst=... human=0` prints *before* `Animator.isHuman` is checked; the real result is `[SKIN] apply ok ... human=1`.
- **Other harmless warnings**: `Tayx.Graphy` `ArgumentNullException: shader`, `Desired shader compiler platform 18 is not available`, `The referenced script (CrewBoomMono.*) ... is missing!`, `BoxColliders does not support negative scale`, `Cheese1` LODGroup warnings, and `Material ... doesn't have a texture property '_Emission'`.
- **Key diagnostic tags**: `[LATE_HOOK]`, `[LATE_SYNC]`, `[BOARD_LATE]`, `[SCALE_CMP]`, `[BOOST_VFX_TF]`, `[JETPACK_SYNC]`, `[HAND_SYNC]`, `[SKATE_SYNC]`, `[SKATE_OFF]`, `[CB_ANIM]`, `[MSP]`, `[PROP_WATCH]`, `[PROP_TF]`, `[MAT_CLONE]`, `[SKIN]`, `[KEEP]`, `[HIDE]`, `[CBB]`.
- **CI minor non-blocking warnings**: `cbb_convert.c:622` `-Wunterminated-string-initialization` (`strbuf[12]="Object\0Base\0"`) and `cbb_convert.c:65` unused `bbi64l`.
- **UI & build notes**:
  - CrewBoom/mod dialogs live in `tools/brc-overlay/java/red/cyberhead/brc/TouchControlsView.java` (`M3Ui.sliderCard`, `M3Ui.SwitchRow`, `M3Ui.pillButton`, `M3Ui.BTN_OUTLINED`).
  - Shared prefs (`brc_touch_layout_v1`) & JNI bridges live in `tools/brc-overlay/java/red/cyberhead/brc/BrcTouchActivity.java`.
  - `javac` may not exist in AI sandbox containers — be extra careful with Java 8 syntax. Always test `brc_overlay.c` with `gcc -Wall -Wextra -Werror -std=gnu11 -fsyntax-only -I/tmp/jni_stub`.
  - **Local repo files warning**: Do NOT touch AI Studio web app template files (`/app/applet`) — work via `/tmp/brc-check` and deliver Termux bash blocks.
  - **External reference repo**: `https://github.com/LazyDuchess/LD-CrewBoom-Plugin` (shallow clone into `/tmp/cb-upstream` when comparing CrewBoom behavior).

## Open Items & Next Steps (after `9710ea3`)
1. **Verify `9710ea3` (build `#70` / `versionCode = 170`) on device (install in-place over `169`!)**:
   - Record a short 3–5 sec `REC` log (`brc-diag-*.log`) on **Yuya with skateboard** (riding, boosting, grinding, wallride/invert) + send screenshot(s).
   - Check in log:
     - `[LATE_HOOK] installed ...` (confirm it hooked `Reptile.Player::LateUpdate` or fallback).
     - `[LATE_SYNC] hits=... drift=...` (confirm `drift > 0` proves `Animator` was overwriting us and `jp_after` matches `jp_cust`).
     - `[SCALE_CMP] cv_hs=... cust_hs=... ratio=...` (decide whether to auto-match or add a per-skin `Scale` slider if `ratio != ~1.0`).
     - `[BOARD_LATE] orig=... foot_mid=... d_mid=...` (exact data needed to fix feet-off-skateboard on `Andrecht Invert` / `Wallride` without guessing!).
2. **Fix Yuya's feet-off-skateboard & boostpack alignment based on `[LATE_SYNC]` + `[BOARD_LATE]`**:
   - If `boostpack` flame moves properly now, fine-tune Y/Z offset or check if `orig boostPos` (`-0.12, 0, -0.01`) still causes any slight offset on `Frontside 50-50`.
   - If `skateboard` is still offset on `Andrecht Invert` / `Wallride`, use `[BOARD_LATE]` data to decide between syncing `g_orig_skateboard_tf` in `LateUpdate` vs evaluating single-`Animator` `CharacterVisual` replacement (`PlayerStreamingComponent.cs` parity).
   - If `LATE_HOOK` did **not** install (e.g. `raw_name != api_name` or `hits == 0`), inspect actual `MethodInfo` layout / hook another post-Animator callback instead of guessing.
3. **Remaining PC CrewBoom parity features (after feet/boostpack/scale are solid)**:
   - Custom character names / `isGirl` flag (`NamePatches`).
   - Custom graffiti art (`charGraffiti` / `GraffitiArt`).
   - Custom voice/SFX banks (`VoicePatches` / `AudioManager` / `SfxCollection`).
   - Standalone extra character slots (`27+`) instead of replacing one of the 26 vanilla slots.
4. **Other minor pending items**:
   - Alpha-cutout shader lookup (`Reptile/celShaderAlphaCutoff` fallback check) if a skin needs cutout hair/clothes.
   - Optional reply follow-up for YouTube user (`@Janwintapic`, Redmi 15C / Helio G81 Ultra freeze after "95 files converted") if they reply.

## Local Verification Recipe (before sending Termux patch)
- **Strict C syntax check** (no NDK needed, catches warnings/typos/type bugs):
  - Create a temp `/tmp/jni_stub/jni.h` with `typedef const struct JNINativeInterface* JNIEnv;`, `jchar`, `JNI_TRUE`/`JNI_FALSE`, `NewString`, etc. (include `_GNU_SOURCE` if checking `dladdr` in standalone snippets).
  - Run `gcc -Wall -Wextra -Werror -std=gnu11 -fsyntax-only -I/tmp/jni_stub tools/brc-overlay/jni/brc_overlay.c`.
- **Clean compilation flags in CI** (`.github/workflows/build-brc-overlay-apk.yml`):
  - `aarch64-linux-android24-clang -shared -O2 -fPIC -fvisibility=hidden -Wall -Wextra tools/brc-overlay/jni/brc_overlay.c tools/brc-overlay/jni/cbb_convert.c -ldl -lm -Wl,--no-undefined` (NO `-llog`).
  - `javac -source 1.8 -target 1.8` + `d8 --min-api 24`.

## Latest Handoff (2026-12-19 — Spray Anim Sync + BMX 2-Bone Arm IK)
- **Verified on `brc-diag-20261219-212320.log` (`mixamoyuya`)**:
  - `LATE_HOOK` installed on `Reptile.Core::LateUpdate` (`inv_off=0x10`) and works (`jp_after` matches `JETPACK_SYNC` target; old `drift=0.164` was raw `jp_cust` without `total_back`).
  - `SCALE_AUTO` applied `1.186` (`head_h`), `SCALE_CMP` returned `cv_hs=-1.000 cust_hs=-1.000`.
  - Log showed 31x `Calling Animator.GotoState on Synchronize layer` right before spray screenshots (`21:24:22`, `21:24:26`).
  - BMX screenshot (`21:25:05`): hands hovered wider/higher than grips because `mixamoyuya` has wider Mixamo proportions + `1.186x` root scale and no IK.
- **Changed (`tools/brc-overlay/jni/brc_overlay.c`)**:
  - Upgraded `sync_custom_animator()`: resolves `GetLayerName`, `IsInTransition`, `AnimatorStateInfo.get_loop`, `get_parameters`/`GetBool`/`SetBool`/`GetInteger`/`SetInteger`; tracks Unity Synchronized layers (`g_anim_layer_sync_hits[]`) so `Play()` is skipped on synced layers; clamps `play_nt` for non-looping clips; resets layer state on weight wake-up; syncs all cached Float/Int/Bool params per controller (with 6-float fallback); adds `[ANIM_LAYERS]`, `[ANIM_SYNC]`, `[ANIM_PARAMS]` logs.
  - Added analytic 2-bone arm IK (`sync_bmx_hands_ik`) running in `LateUpdate` when `moveStyle == 1` (`BMX`) before `HAND_SYNC`, pulling custom `Left/RightHand` to live `orig handL/handR` while preserving elbow bend plane; logs `[BMX_IK]`.
  - Added `m_hs=%p` to `[SCALE_CMP]` and `jp_tgt` to `[LATE_SYNC]`.
  - Locally verified with `gcc -Wall -Wextra -Werror -std=gnu11 -fsyntax-only` (0 warnings) and 500-pose Python IK test (`max_err <= 0.12 mm`).
- **Next step on device**: install new CI APK in-place, record short `REC` log testing **spray** (near graffiti wall) and **BMX** riding, inspect `[ANIM_LAYERS]`, `[ANIM_SYNC]`, `[ANIM_PARAMS]`, `[BMX_IK]`, `[SCALE_CMP]`, and `[LATE_SYNC]`.

##### Latest Handoff (2026-12-19 — CrewBoom Single-Animator CharacterVisual Replacement)
- **Previous push note**: Termux commit `1a28b9e` succeeded locally; `git push` failed only due to a paste typo (`git 'push'`).
- **Root cause (all CrewBoom skins)**: Dual-Animator mode ran two separate Animators with no native `OnAnimatorIK` on the custom rig and auto-scaled by `head_h`, breaking spray animations/spraycan, BMX handlebar hands, skateboard feet, and authored proportions.
- **Changed (`tools/brc-overlay/jni/brc_overlay.c`)**:
  - Ported upstream PC `LD-CrewBoom-Plugin` single-Animator swap (`try_crewboom_replace_player_visual`, `cb_restore_orig_visual`, `apply_cb_inline_skate_offsets`): replaces `Player.characterVisual` with an initialized `CharacterVisual` at authored `1.0x` scale, attaches `AnimationEventRelay` and calls `Init()`, runs `InitVFX`/`InitMoveStyleProps`/`SetMoveStyleSkinsForCharacter`, rebinds `boostpackTrail`/`spraypaintParticles`/`ringParticles`, resets/restores `MoveStyle`, applies manifest `canBlink`/`freestyleAnim`/`bounceAnim`, handles outfit switching (`mainRenderer`/`characterMesh`), re-reads `pl.characterVisual` after apply, and falls back to dual-Animator on non-Humanoid rigs or missing symbols.
  - Verified locally with `gcc -Wall -Wextra -Werror -std=gnu11 -fsyntax-only` (0 errors, 0 warnings).
- **Next steps on-device**: install new CI APK in-place, test spray (wall + spraycan), BMX hands IK, skateboard feet, boostpack, outfit switch, skin toggle off/on; inspect `[CB_SWAP_SYMS]` and `[CB_SWAP] OK ...` (or `fallback`) in the `REC` diagnostic log.

##### Latest Handoff (2026-12-19 — Re-apply CB_SWAP with Red Height Scaling, Jetpack Offset & BMX Probe)
- **Rule from user**: ALL skin fixes must stay universal for every CrewBoom skin (never per-skin hacks).
- **Changed (`tools/brc-overlay/jni/brc_overlay.c`)**:
  - Reverted `9d68c6b` to restore `929e243` (single-Animator `CB_SWAP` + `AnimationEventRelay` + spray/VFX/MoveStyle parity).
  - Restored `auto_match_custom_scale_to_cv` inside `try_crewboom_replace_player_visual` so custom skins match the replaced character's height (e.g. Red).
  - Added `cb_setup_jetpack_and_vfx()` + `apply_cb_jetpack_back_offset()` (offsets non-bone `jetpack`/`boostPos` behind `UpperChest`/`Chest`/`Spine` with `0.17 * rig_scale` + `offY`/`offZ`, runs `enforce_boost_vfx_visibility()`, logs `[CB_JP_DIAG]` and `[CB_JP_SYNC]`).
  - Cached custom Humanoid arm bones and added one-shot `[BMX_RIG]` logger in `LateUpdate` on `MoveStyle.BMX`.
  - Verified locally with `gcc -Wall -Wextra -Werror -std=gnu11 -fsyntax-only` (0 errors, 0 warnings).
- **Next step on-device**: install new CI APK, test standing height vs Red, boostpack/boost VFX, and BMX riding with `REC`; inspect `[SCALE_AUTO]`, `[CB_JP_DIAG]`, `[CB_JP_SYNC]`, and `[BMX_RIG]`.

### Standing Rule — Character Size / Scaling (DO NOT SHRINK)
- **Do NOT shrink custom CrewBoom character sizes** (do NOT disable/remove `auto_match_custom_scale_to_cv()` or force `1.0x` scale on smaller rigs like `mixamoyuya`).
- **Why (explicitly confirmed by repo owner, 2026-12-20)**: The game's animations (grinds, tricks, BMX, skateboard, props, IK) were authored for the larger vanilla **Red** character (`ch=3`, `cv_h ≈ 1.492m`). Smaller custom skins (e.g. `mixamoyuya`, `cust_h ≈ 1.261m`) are intentionally scaled up to match vanilla Red (`applied ≈ 1.184x`). If any future AI agent proposes changing character size or scaling logic, it **must** account for the fact that vanilla animations target the larger Red rig and confirm any size change with the owner first.

#### Latest Handoff (2026-12-19 — Universal CB_SWAP Jetpack & Scale Fix)
- **Fixed in `tools/brc-overlay/jni/brc_overlay.c` (universal for ALL CrewBoom skins)**:
  - Removed broken `&& plen < 0.04f` gate in `cb_setup_jetpack_and_vfx()`; now triggers fallback whenever `jlen < 0.04f || low_stuck` (`bp_wp.y - wr_wp.y < 0.45f * est_hth`).
  - `apply_cb_jetpack_back_offset()` now also repositions detached `g_boost_sync_tfs[]` (and runs even when `move_tf == NULL`).
  - Added `sc=%.3f` (`model_tf.localScale.y`) to `[CB_SWAP] OK` and `low`/`bp_w`/`wr_w`/`bk_w` to `[CB_JP_DIAG]`.
  - Verified locally with `gcc -Wall -Wextra -Werror -std=gnu11 -fsyntax-only` (0 errors, 0 warnings).
- **Note**: `build-brc-overlay-apk.yml` uploads APKs ONLY to GitHub Actions Artifacts (`BRC-Android-TouchOverlay`), not Releases.
#### Latest Handoff (2026-12-20 — Fix `b833e97` False `fb=1` Jetpack Fallback & Low `boostPos` Guard)
- **Diagnosis on `brc-diag-20261220-003106.log` + 2 screenshots (`mixamoyuya`, `ch=3`)**:
  - Character size (`sc=1.184`) is **intentional** — kept untouched per owner confirmation.
  - `b833e97` dropped `&& plen < 0.04f`, so `jlen=0.000` forced `fb=1` even though `jetpack` is already at spine height (`low=0`, `bp_w.y=18.44`, `wr_w.y=17.30`), stacking `base_back=0.163m` with saved slider `offZ=0.50m` (`0.664m` detached boost VFX).
  - Child `boostPos` on `mixamoyuya` sits at `lpos=(0,-0.843,0)` (`wpos.y=17.445`, near feet).
- **Fix (`tools/brc-overlay/jni/brc_overlay.c` — universal for ALL CrewBoom skins)**:
  - Only trigger `jetpack` fallback when `low_stuck` or when world positions are unavailable and `jlen < 0.04f && plen < 0.04f`.
  - When `jetpack` is at spine height (`low_stuck == 0`), if direct non-bone child `boostPos` is both far (`lpos len > 0.45m`) and low (`bpos_wp.y - wr_wp.y < 0.45 * est_hth`), move only `boostPos` behind `jetpack` (`base_back=0.17 * rig_scale`).
  - Added `bpos_fix=%d` and `bpos_w=(...)` to `[CB_JP_DIAG]`.

#### Latest Handoff (2026-12-20 — Separate Boost Burst Toggle + Tighter `bpos_fix` & Rotation Probe)
- **User request (screenshots `09-30-00` / `09-30-10`)**: keep the existing toggle hiding both trail & bursts, add a second toggle hiding **only** the spiky flame/burst effects (`boostEffect` / `boostBlueEffect`), and note that bursts still looked displaced/tilted.
- **Changed (`brc_overlay.c`, `BrcTouchActivity.java`, `TouchControlsView.java`)**:
  - Packed `hideFlags` into existing `nativeSetBoostVfxConfig(int, float, float)` signature: bit 0 = hide all, bit 1 = hide bursts only (keeps `TrailRenderer` / `"trail"` visible).
  - Tracked `g_boost_vfx_is_trail[]` and `g_boost_vfx_forced_off[]` for clean per-renderer toggle/restore.
  - Added `skin_hide_boost_burst` pref and second switch directly under `hideBoostSw`.
  - Tightened `bpos_fix` `base_back` from `0.17f` to `0.12f` and added `tot`, `cv_q`, `mv_q` to `[CB_JP_SYNC]`.

#### Latest Handoff (2026-12-20 — Separate Boost Burst Toggle + Tighter `bpos_fix` & Rotation Probe)
- **User request**: keep existing toggle hiding both trail & bursts, add a second toggle hiding **only** the spiky flame/burst effects (`boostEffect` / `boostBlueEffect`), tighten `bpos_fix` `base_back` (`0.17f` -> `0.12f`), and log `tot`, `cv_q`, `mv_q` in `[CB_JP_SYNC]`.
- **Changed (`brc_overlay.c`, `BrcTouchActivity.java`, `TouchControlsView.java`)**: packed bitflags into `nativeSetBoostVfxConfig(int, float, float)` (bit 0 = hide all, bit 1 = hide bursts only), tracked `g_boost_vfx_is_trail[]`/`g_boost_vfx_forced_off[]`, added `skin_hide_boost_burst` pref and `hideBoostBurstSw`.

#### Latest Handoff (2026-12-20 — Fix Invisible BMX / Inline Skates / Special Skateboard / VFX)
- **Root cause confirmed in `brc-diag-20261220-093256.log` (`movestyle=1` BMX, `3` Inline, `4` Special Skateboard)**:
  - On initial `CB_SWAP`: `[MAT] outfit=0 ... rlen=1 custom_mats=1`.
  - Every MoveStyle switch called `nativeSetPlayerLook(ch, 0, st)` (`ch>=0` -> `g_skin_gen++`), triggering `try_inplace_outfit_switch()` -> `apply_outfit_and_mats_to_inst(g_custom_prefab_go, ...)` (same path as legitimate outfit switches `0->1->2->3`).
  - Because `InitMoveStyleProps()` and `InitVFX()` parent all 32 runtime prop/VFX renderers under `g_custom_prefab_go`, `GetComponentsInChildren<Renderer>(true)` returned `rlen=33` and disabled ALL 32 BMX / inline / special skateboard / VFX renderers.
  - Also confirmed in the same log: `96a860f`'s `bpos_fix=1` worked, while saved `offZ=0.50` was still active (`0.663m` offset in `[CB_JP_SYNC]`).
- **Universal fix (`tools/brc-overlay/jni/brc_overlay.c`)**:
  - Snapshot the skin prefab's **own authored renderers** (`g_cb_own_rends[]` + GC handles, cleared in `cb_clear_swap_handles()`) BEFORE `InitMoveStyleProps()`/`InitVFX()` run.
  - In `apply_outfit_and_mats_to_inst()` and `try_inplace_outfit_switch()` `first_smr` lookup, when `inst == g_custom_prefab_go && g_cb_swapped_active && g_cb_own_rend_count > 0`, iterate ONLY `g_cb_own_rends[]`.
  - Fallback guard: never disable `is_vfx_renderer(r)` even when `g_cb_own_rend_count == 0`. Logged `own_r=%d` in `[CB_SWAP] OK`.

#### Latest Handoff (2026-12-20 — Special Skateboard Fix + Inline Offset Lookup & Rig Diagnostics)
- **Confirmed on `brc-diag-20261220-094742.log` + 5 screenshots (`77bdc41`)**:
  - `own_r=1` fixed BMX & Inline visibility (`rlen=1 custom_mats=1` on both); 60 FPS (`16.7ms`, max `21-24ms`); burst-only boost toggle (`mode=2 hidden=8`) worked.
  - Saved `offZ=0.50` is still active in user prefs (`tot=(0.00,0.62)`); remind user to reset to Auto when checking boost VFX placement.
  - **Special Skateboard (`movestyle=4`) invisible**: `apply_player_movestyle()` returned early after `SetCurrentMoveStyleEquipped(4, 1, 1)` succeeded, skipping `SetMoveStyle(4, prop=1, anim=1, special=1)`.
  - **Inline Skates (`movestyle=3`) rotated sideways (~75-90 deg)**: `inline skateOffset L/R applied` was never logged because `cb_cache_inline_skate_offsets()` only checked direct children of `footL`/`footR`.
  - **BMX (`movestyle=1`)**: `Can Can Footplant` screenshot showed bars close to face/chest; need exact parent/prop/hand/IK data before adjusting anything.
- **Changed (`tools/brc-overlay/jni/brc_overlay.c`)**:
  - `apply_player_movestyle()`: when `ms == 4`, fall through to invoke `SetMoveStyle(4, 1, 1, 1)` and log one-shot `[SPEC_SKATE_DIAG]` (player style flags, `PlayerMoveStyleProps` and `CharacterVisual` `skate`/`board`/`special`/`hover` fields with `activeSelf`/`activeInHierarchy`, `parent`, `rlen`, renderer `enabled`, `lpos`/`lscale`/`wpos`).
  - `cb_cache_inline_skate_offsets()`: upgraded `skateOffsetL`/`skateOffsetR` lookup to recursive case-insensitive `find_tf_by_name_ci()` (under `footL`/`footR`, fallback to `cv_tf`), and added one-shot `[SKATE_DIAG]` logging offsets (even when NULL), `footL`/`footR` direct children, `skateL`/`skateR` transforms/activity/renderers, `HumanBodyBones` `5,6,19,20`, and `cv.wfwd`.
  - `log_cb_bmx_rig_once()`: added parent names/activity/renderers for `bmx*`/`handle*`/`grip*`, plus `cv.handL`/`handR`/`footL`/`footR`, `propL`/`propR`, and bool `*ik*` fields on `CharacterVisual`.

#### Latest Handoff (2026-12-20 — Vanilla `orig_cv` `boostPos` Offset & Rotation)
- **Changed (`tools/brc-overlay/jni/brc_overlay.c`)**:
  - In `cb_setup_jetpack_and_vfx()`, sample `g_cb_orig_cv`'s `jetpack -> boostPos` relative offset and rotation in `orig_cv` space (height-scaled by `est_hth / g_cb_orig_hth`, clamped to `<= 0.45m`) and log `[CB_JP_ORIG]`.
  - In `apply_cb_jetpack_back_offset()`, when `bpos_fix` is active (`g_cb_jp_use_orig_off && g_cb_orig_jp_valid`), apply vanilla's exact relative offset (plus user slider `offY`/`offZ`); whenever `g_cb_jp_is_fallback && g_cb_orig_jp_valid`, also align `boostPos` world rotation to `cv_rot * g_cb_orig_jp_rel_rot`.

#### Latest Handoff (2026-12-20 — Inline Skate Fallback, Boost VFX Children & BMX Elbow Tuck)
- **Confirmed on `brc-diag-20261220-102446.log` + 7 screenshots (`2f1c32d`)**:
  - Inline skates (`movestyle=3`): `offL=NULL, offR=NULL` on `mixamoyuya`; both skates sit upright but rotated sideways across Mixamo's `footl`/`footr` rest axes (`+Z` up, `+Y` toe).
  - Boost VFX (`CB_JP_ORIG`): `o_bpos_q=(-0.50,0.50,0.50,0.50)` (`rel_q=(-0.50,-0.50,-0.50,0.50)`) matched on `boostPos`, user set `offZ=0.00` (trail line right), but flame cone still points wrong.
  - BMX (`movestyle=1`): neither `b71ef20` nor `2f1c32d` touched BMX logic; change stems from `e1d0466` (`CB_SWAP` native `CharacterVisual` IK vs legacy `1a28b9e` 2-bone IK pole), causing flared horizontal elbows on broad/scaled rigs (`mixamoyuya`, `sc=1.184`).
- **Changed (`tools/brc-overlay/jni/brc_overlay.c`)**:
  - Added universal `skateOffset` fallback (`[SKATE_ORIG]`, `[SKATE_FB]`): samples vanilla `orig_cv` `(foot->toes, up)` orthonormal basis vs `skateLeft`/`skateRight` (or `foot` fallback) and cancels custom foot-bone rest-axis roll via `set_localRotation` only when `offL`/`offR` are missing.
  - Enriched `[CB_JP_DIAG]` with `lrot`/`wrot`/`lsc`/`ws` and added `[CB_JP_CHILD]` sampling/restoring vanilla `orig_cv` `localRotation` for `boost`, `boostEffect`, and `boostBlueEffect` in `apply_cb_jetpack_back_offset()`.
  - Added universal `apply_cb_bmx_elbow_tuck()` in `LateUpdate` (`CB_SWAP`, `ms == 1`): swivels flared elbows (`dot_up > -0.35`) smoothly down/back around the `Shoulder -> Wrist` chord (keeping hands 0mm locked on grips and preserving wrist rotation; logs `[BMX_ELBOW]`).

#### Latest Handoff (2026-12-20 — Inline Skate Scale/Ground Clearance & BMX IK-Gated Elbow Tuck)
- **Confirmed on `brc-diag-20261220-104229.log` + 6 screenshots (`2e91bce`)**:
  - Boost burst VFX (`[CB_JP_CHILD]`): **FIXED & CONFIRMED** on device (`10-44-19`).
  - Inline skates orientation (`[SKATE_ORIG]`, `[SKATE_FB]`): **FIXED & CONFIRMED** on device. Remaining: oversized (`1.184x` from `model_tf`) and green wheels buried below floor when standing (`10-43-57`, `10-44-42`).
  - BMX (`movestyle=1`, `10-43-32`): `BMX_ELBOW` logged `w_drift=0.0000` (cannot move wrist), left hand was near face/chin, right elbow still flared high/out.
- **Changed (`tools/brc-overlay/jni/brc_overlay.c`)**:
  - Resolved `Renderer.get_bounds` (`cb_go_get_min_max_y`) and `CharacterVisual` `handIKActiveL`/`handIKActiveR`/`feetIK`.
  - Inline skate fallback (when `skateOffsetL/R` are NULL): compensates `localScale` by `o_ws / parent_lossyScale` (restores vanilla `1.0x` skate size without shrinking character), applies vanilla `o_skate` relative offset if non-zero, and latches a one-shot standing ground-clearance lift using live `Renderer.bounds` (`[SKATE_LIFT]`).
  - BMX elbow tuck: gated per arm on `handIKActiveL`/`handIKActiveR` and `dist(hand, bmxHandlebars) <= 0.85m` so free/trick arms are never twisted; refined downward tuck (`dot_up > -0.55`, `0.80x` up to `66 deg`), and added throttled `[BMX_STATE]` probe (max 12 snapshots) logging `anim`, `ik`, `bar_d`, `h_vs_head`, `duL/R`, `sw`, `wd`.

#### Latest Handoff (2026-12-20 — Inline Skate Ground Lift Fix & Smooth BMX Elbow Tuck)
- **Confirmed on `brc-diag-20261220-110829.log`, `brc-diag-20261220-111144.log` + 8 screenshots (`b4ddfcd`)**:
  - Boost burst VFX: **FIXED & CONFIRMED** (`10-44-19`).
  - Inline skates orientation & scale (`0.845 = 1.0x`): **FIXED & CONFIRMED** (`11-04-52`).
  - Inline skate ground sink (`11-04-48`, `11-04-58`, `11-06-51` vs Red `11-06-31`/`11-06-55`): `[SKATE_LIFT]` never fired because `vec3_dot(sk_up, cv_up) > 0.88f` tested BRC skate mesh local `+Y` (`wup.y == 0.00`; local `+Z` points up). Logs confirmed vanilla Red `o_fh=0.150m` vs `mixamoyuya` `f_h=0.077m` (`7.3cm` delta = exact buried wheel height).
  - BMX (`movestyle=1`): `[BMX_STATE]` proved hard step cliffs at `dot_up == -0.55f` (`duL=-0.51 -> +28.1 deg` vs `duR=-0.56 -> 0.0 deg`) and `plen < 0.03f` / `d_sw > 0.94*(l1+l2)` (L/R snapping `57-63 deg` vs `0.0 deg` during `anim=1349952704` pedaling).
  - Special skateboard (`movestyle=4`): still awaiting first test log/screenshot.
- **Changed (`tools/brc-overlay/jni/brc_overlay.c`)**:
  - Replaced broken `sk_up` guard in `[SKATE_LIFT]` with mesh-axis-agnostic `foot->toe` flatness check (`d_ft_ay < 0.72f`, `t_h` near floor), saved `g_cb_orig_skate_fh[2]` as fallback (`src=bounds` / `src=fh_fb` / `src=fail`), and always logs `[SKATE_LIFT]`.
  - Added `cb_smoothstep()` and replaced all hard step cliffs in `cb_apply_one_bmx_elbow_tuck()` with smooth C1-continuous weights (`w_du`, `w_ext`, `w_plen`, `w_q`, `w_bar`; max `~60 deg`, `0.72f`), keeping `wd=0.0000` and logging `w=(%.2f,%.2f)` in `[BMX_STATE]`.

## Master Handoff Summary (2026-12-20 — Read This First)

This section consolidates everything completed through commit **`3492259`** so the next AI can continue safely without breaking working fixes or repeating solved investigations.

### 1. Commit Timeline (All Applied & Pushed on `main`)
- **`b833e97` / `96a860f`**: Fixed universal origin/pelvis-stuck `jetpack` / detached boost VFX fallback (`jlen < 0.04f || low_stuck`), logged `sc=%.3f` in `[CB_SWAP]`, guarded low `boostPos`, documented standing Red scaling rule.
- **`cead709`**: Added separate toggle to hide only spiky boost burst flames (`boostEffect`/`boostBlueEffect`), kept trail line toggle, tightened `bpos_fix` back offset (`0.17 -> 0.12`), logged VFX quaternions.
- **`77bdc41`**: **Fixed invisible BMX / Inline Skates / Special Skateboard / VFX** by snapshotting the custom skin prefab's own authored renderers (`g_cb_own_rends[]`) BEFORE `InitMoveStyleProps()`/`InitVFX()` attach 32 prop/VFX renderers under `g_custom_prefab_go`.
- **`b71ef20`**: Fixed `apply_player_movestyle()` skipping `SetMoveStyle(4, 1, 1, 1)` for special skateboard (`movestyle=4`); added `[SPEC_SKATE_DIAG]`, recursive case-insensitive `skateOffsetL/R` lookup, `[SKATE_DIAG]`, and richer `[BMX_RIG]` diagnostics.
- **`2f1c32d`**: Sampled vanilla `g_cb_orig_cv`'s `jetpack -> boostPos` relative offset and rotation (`[CB_JP_ORIG]`) and aligned `boostPos` world rotation to `cv_rot * g_cb_orig_jp_rel_rot`.
- **`2e91bce`**: Added universal `skateOffset` basis fallback (`[SKATE_ORIG]`, `[SKATE_FB]`) for rigs without `skateOffsetL/R` (e.g. Mixamo); sampled/restored vanilla `orig_cv` `localRotation` for `boost`/`boostEffect`/`boostBlueEffect` (`[CB_JP_CHILD]`); added `apply_cb_bmx_elbow_tuck()` (`[BMX_ELBOW]`).
- **`b4ddfcd`**: Resolved `Renderer.get_bounds` (`cb_go_get_min_max_y`) and `CharacterVisual` `handIKActiveL`/`handIKActiveR`/`feetIK`; compensated inline skate `localScale` by `o_ws / parent_lossyScale` (restores `1.0x` skate size without shrinking character); applied vanilla `o_skate` relative offset and one-shot `[SKATE_LIFT]`; gated BMX elbow tuck on `handIKActive` & `bar_d <= 0.85m`; added throttled `[BMX_STATE]` probe (max 12 snapshots).
- **`3492259`** *(HEAD — awaiting first CI APK + on-device test)*:
  - Fixed `[SKATE_LIFT]` upright guard (replaced broken `vec3_dot(sk_up, cv_up) > 0.88f` with mesh-axis-agnostic `foot -> toe` flatness check `d_ft_ay < 0.72f` + toe height `t_h` near floor; saved `g_cb_orig_skate_fh[2]` fallback `src=fh_fb`; always logs `[SKATE_LIFT]`).
  - Replaced all hard step-function cliffs in `cb_apply_one_bmx_elbow_tuck()` with C1-continuous `cb_smoothstep()` weights (`w_du`, `w_ext`, `w_plen`, `w_q`, `w_bar`, `0.72f`, max `~60 deg`), keeping `wd=0.0000` and logging `w=(%.2f,%.2f)` in `[BMX_STATE]`.

### 2. Confirmed FIXED on Device — DO NOT REGRESS
- **60 FPS performance**: Confirmed steady `16.7ms` (max `21–24ms`) in `brc-diag-20261220-094742.log` and later runs. Do NOT add heavy per-frame IL2CPP scans or unbounded logging in `LateUpdate`.
- **Prop & VFX visibility (`own_r=1` snapshot, `77bdc41`)**: BMX, inline skates, and VFX all render properly (`rlen=1 custom_mats=1`). Never let `apply_outfit_and_mats_to_inst()` iterate all child renderers of `g_custom_prefab_go` after `InitMoveStyleProps()`/`InitVFX()` run, and never disable `is_vfx_renderer(r)`.
- **Boost burst flame orientation & toggles (`[CB_JP_ORIG]` + `[CB_JP_CHILD]`, `2e91bce`)**: Confirmed fixed on device (`10-44-19`). Both user toggles work (`skin_hide_boost_vfx` hides all, `skin_hide_boost_burst` hides only flame cones/bursts; user currently uses `offY=0.10, offZ=0.00, hide_burst=1`). **Do NOT touch `cb_setup_jetpack_and_vfx()` or `apply_cb_jetpack_back_offset()` unless a new log proves a regression.**
- **Inline skate orientation (`[SKATE_ORIG]`, `[SKATE_FB]`, `2e91bce`)**: Confirmed fixed on device (`10-43-57`, `11-04-52`).
- **Inline skate scale (`o_ws / parent_lossyScale`, `b4ddfcd`)**: Confirmed fixed on device (`lsc=(0.845,0.845,0.845)` on `mixamoyuya`'s `1.184x` rig -> skates render at exact vanilla `1.00x`, mid-air `11-04-52` looks right).
- **Android shader compatibility (`clone_mat_android_ex`)**: Keep `old_mat` verbatim only when shader matches BRC's supported `sh_ambient`/`sh_cutoff`; otherwise clone to Android-supported `Reptile/Ambient Character` / cutout shader so CrewBoom skins lacking Vulkan/GLES3 (`platform 18`) blobs never turn magenta.
- **Crash guard (`is_field_unity_obj_ref`)**: `CharacterVisual.moveStyleProps` is NOT a `UnityEngine.Object` — always guard before invoking `Component` methods on reflected fields.

### 3. Critical Technical Facts & Non-Negotiable Rules
1. **DO NOT SHRINK custom characters**: Never disable/remove `auto_match_custom_scale_to_cv()`. BRC animations/IK/grinds/props target vanilla **Red** (`ch=3`, `cv_h ≈ 1.492m`). Smaller skins (e.g. `mixamoyuya`, `cust_h ≈ 1.261m`) are intentionally scaled up (`~1.184x`). Compensate **props** (like inline skates `o_ws / pws`), NOT the character.
2. **All fixes MUST be universal for ALL CrewBoom skins**: Never add per-skin name checks, hardcoded bone offsets for `mixamoyuya`, or skin-specific hacks.
3. **BRC `skateLeft(Clone)` / `skateRight(Clone)` mesh axes**:
   - Local **`+Z`** points **UP** (`wfwd.y = 0.90`).
   - Local **`+Y`** is **HORIZONTAL** (`wup.y = 0.00`).
   - Vanilla `orig_cv` `skate` relative quaternion is `(-0.500, 0.500, 0.500, 0.500)`.
   - Never assume `quat_rotate_vec3(skate_rot, {0,1,0})` is world up! That exact bug prevented `[SKATE_LIFT]` from firing in `b4ddfcd`.
4. **Why inline skates sank on `mixamoyuya`**:
   - Vanilla Red has chunky boots (`o_fh = footl.y - cv.y = 0.150m`).
   - `mixamoyuya` has flat dress shoes (`f_h = footl.y - cv.y = 0.077m`, `toesl.y == cv.y`).
   - The **`0.073m` delta** exactly matched the buried green wheels in screenshots `11-04-48`, `11-04-58`, `11-06-51` vs Red `11-06-31`, `11-06-55`.
   - Note: when standing flat, `d_ft = toes - foot` has `fabsf(d_ft.y / len) ≈ 0.55` on `mixamoyuya`, so do NOT tighten `d_ft_ay < 0.72f` below `~0.60f` or flat shoes will stop triggering lift.
5. **Why `cb_apply_one_bmx_elbow_tuck()` looked unnatural in `b4ddfcd`**:
   - `[BMX_STATE]` proved `ik=1/1` and `wd=0.0000` (wrist never moved!), **but** hard cliffs at `dot_up == -0.55f` (`duL=-0.51 -> +28.1°` vs `duR=-0.56 -> 0.0°`) and `plen < 0.03f` / `d_sw > 0.94*(l1+l2)` caused single-frame `28–63°` snaps and L/R flip-flopping during pedaling (`anim=1349952704`).
   - `3492259` fixes this with `cb_smoothstep()` weights (`w_du`, `w_ext`, `w_plen`, `w_q`, `w_bar`). If BMX still looks off visually after `3492259`, **ask for BMX screenshots (idle + riding/pedaling)** and inspect `w=(...,...)`, `sw=(...,...)`, `duL/R`, and `h_vs_head` in `[BMX_STATE]` before changing anything.
   - Rotating `upper_tf` around `chord = normalize(W - S)` and restoring `H_rot` on `hand_tf` guarantees `wd = 0.0000` (wrist locked to handlebar grips). Keep that invariant.
6. **`UnityBounds` / `Renderer.get_bounds` layout**: `typedef struct { Vec3 center; Vec3 extents; } UnityBounds;` (24 bytes), read at boxed object offset `+0x10` on il2cpp arm64.
7. **Always keep `cb_clear_swap_handles()` in sync** whenever adding any new `g_cb_*` state variable so toggling skins off/on or switching characters resets cleanly.
8. **Avoid `SKATE_ORIG` false-missing assumptions**: When re-applying a skin while `orig_cv` is already deactivated, `o_skate` can be `0x0` in `[SKATE_ORIG]` (defaults cleanly to `o_ws=(1,1,1)` and `o_fh` may be `0.0f` — `src=bounds` still handles lift independently).
9. **Local workspace & CI rules**:
   - Build output APKs live ONLY in **GitHub Actions Artifacts** (`BRC-Android-TouchOverlay`), not Releases.
   - CI clang command: `aarch64-linux-android24-clang -shared -O2 -fPIC -fvisibility=hidden -Wall -Wextra tools/brc-overlay/jni/brc_overlay.c tools/brc-overlay/jni/cbb_convert.c -ldl -lm -Wl,--no-undefined` (NO `-llog`).
   - Always test C changes locally with `gcc -Wall -Wextra -Werror -std=gnu11 -fsyntax-only` (0 warnings).
   - Deliver changes to the repo owner as ONE standalone, idempotent Termux `python3` heredoc script (verify Run 1 = `OK`, Run 2 = `SKIP`), followed by `git add`/`commit`/`push`. Never re-send scripts already committed. Respond concisely in Russian.

### 4. Immediate Next Steps (After `3492259` CI APK Is Tested on Device)
User needs to record a short `REC` log + screenshots covering all 3 items:
1. **Inline skates (`movestyle=3`)**: standing (side + back) and mid-air jump.
   - Verify `[SKATE_LIFT]` appears for BOTH `L` and `R`!
   - Check `src=` (`bounds` preferred; `fh_fb` means `Renderer.get_bounds` failed or was outside `(0.05, 0.65)`), `min_y`, `max_y`, `cv_y`, `toes_y`, `sink`, `lift`, `lpos`.
   - Expected lift on `mixamoyuya`: `~0.06–0.08m`, placing green wheels cleanly ON TOP of floor tiles like vanilla Red (`11-06-31`, `11-06-55`).
   - If `bounds` returns `lift=0.000` while wheels still visibly sink, compare `min_y` vs `cv_y` vs `toes_y` — possibly `init_lp` or mesh local bounding box includes something unexpected, or `o_fh - f_h` (`~0.073m`) can cross-check it.
2. **BMX (`movestyle=1`)**: normal riding/pedaling (`anim=1349952704`) + standing idle + screenshot(s).
   - Verify in `[BMX_STATE]` that `w=(...,...)` and `sw=(...,...)` transition smoothly with no sudden `0 -> 60°` L/R spikes and `wd=(0.0000,0.0000)`.
   - If the rider STILL looks unnatural on BMX **with smooth `sw`**, compare a screenshot vs vanilla Red BMX — likely the underlying cause is native `CharacterVisual` IK shoulder/torso posture on a scaled `1.184x` Mixamo rig (NOT elbow swivel), or `hint` direction (`cv_out=0.30, cv_up=-0.88, cv_fwd=-0.36`) pulling elbows too far in/back, or `swiv` over-tucking (`0.72f` -> try softer `0.45f–0.55f` or disabling tuck altogether if `sw=0` actually looks better!).
3. **Special skateboard (`movestyle=4`)**: still UNTESTED in `110829.log` / `111144.log`!
   - Inspect `[SPEC_SKATE_DIAG]` if it is still invisible: check `SetMoveStyle(4,1,1,1)` invocation, `activeSelf`/`activeInHierarchy`, `parent`, `rlen`, renderer `enabled`, `lpos`/`lscale`/`wpos` on `skate`/`board`/`special`/`hover` fields.

### 5. Diagnostic Log Tags Cheat Sheet
- `[CB_SWAP] OK ... sc=%.3f own_r=%d` — swap succeeded, applied character scale, authored renderer count.
- `[MAT] outfit=... rlen=... custom_mats=...` — should show `rlen=1` (own renderers only, not 33!).
- `[CB_JP_ORIG]` / `[CB_JP_CHILD]` / `[CB_JP_SYNC]` — vanilla `boostPos` offset/rot, child flame rotations, live sync.
- `[SKATE_DIAG]` — `offL`/`offR` lookup, children, bone IDs `5,6,19,20`.
- `[SKATE_ORIG]` — vanilla Red reference `d_cv`, `rel_q`, `o_lpos`, `o_ws`, `o_fh`.
- `[SKATE_FB]` — fallback applied `lrot`, `lsc`, `pws`, `o_ws`, `wfwd`, `wup`.
- `[SKATE_LIFT]` — ground-clearance lift `src`, `f_h`, `o_fh`, `t_h`, `d_fty`, `min_y`, `max_y`, `cv_y`, `sink`, `lift`, `lpos`, `init`.
- `[BMX_ELBOW]` — one-shot first tuck per side (`dot_up`, `applied`, `w_drift`).
- `[BMX_STATE]` — throttled snapshots (max 12): `anim`, `ik=L/R/F`, `bar_d`, `h_vs_head`, `duL/R`, `w=(L,R)`, `sw=(L,R)`, `wd=(L,R)`.
- `[SPEC_SKATE_DIAG]` — special skateboard (`movestyle=4`) player flags, props, renderers, hierarchy.

---

- **Ideas for Future Extensions (if requested later)**:
  - Custom CrewBoom SFX/voice bank playback, custom graffiti textures from the `Graffiti` PPtr, and custom `freestyleAnim` / `bounceAnim` overrides via `AnimatorOverrideController` or `AnimationClip` swap.

---

## CrewBoom Audit & Fixes (after `84b6267`)
- **`tools/brc-overlay/jni/brc_overlay.c`**:
  - Fixed GC handle leak in `try_inplace_outfit_switch()` (always free `prev_gcs[i]` even when material pointer is reused).
  - Converted `g_cb_custom_voice_gcs` to per-slot tracking (`[SM_VOICE_SLOTS][SM_MAX_VOICE_CLIPS]`) so re-applying voices never leaks/overflows handles; guarded `ov->containers_arr` with `is_obj_alive()` and non-NULL `orig_clips[s]` on restore; added `miss=` count and container `clipID` dump when `slots==0` in `[CB_VOICE]`.
  - Hardened graffiti: resolved `g_t_graf_loader` fallback (`GraffitiLoader.graffitiArtInfo`), added `is_unity_obj_alive(og->art)` guard on restore, added `_BaseMap`/`_BaseColorMap`/`_Albedo`/`_AlbedoMap`/`_Diffuse`/`_Tex` fallback when loading from Material, and set/restored `"_MainTex"` via `SetTexture`.
  - Hardened `try_crewboom_replace_player_visual()`: moved `head` pre-check before cloning materials, added `cb_rollback_mats_from()` on `AddComponent`/`Init` failure, invoked `cb_ensure_special_skateboard()` immediately when `was_eq && eq_ms == 4`, and logged `blink`/`fs`/`bn`/`dms` in `[CB_SWAP] OK`.
- **`tools/brc-overlay/jni/cbb_convert.c`**:
  - Removed unused `bbi64l()` and fixed `-Wunterminated-string-initialization` on `strbuf[12]`.
  - Extended `find_material_maintex_pid()` with fallback texture aliases (`_BaseMap`, `_BaseColorMap`, `_Albedo`, `_AlbedoMap`, `_Diffuse`, `_Tex`).
  - Checked `add_container_extra()` return value before storing graffiti/voice asset keys in `skin_manifest.json`.


## CrewBoom Turn 2 Fixes (after `001bb1a`)
- **Diagnosed from `brc-diag-20261220-160639.log` + 3 screenshots (`mixamoyuya`, HEAD `001bb1a`)**:
  - **BMX seating + Skateboard `Andrecht Invert`**: commit `84b6267` bypassed `auto_match_custom_scale_to_cv()` for `ratio=1.184` (`< 1.35`), violating the Standing Rule above and leaving `mixamoyuya` `18.4%` shorter (`1.261m` vs Red `1.492m`). Unity Humanoid `bodyPosition` scaled down while BMX/skateboard stayed `1.0x`.
  - **`get_humanScale` returned `-1.000`**: added `il2cpp_class_get_property_from_name` + `il2cpp_property_get_get_method` fallback and logged `hs_fn`, `cv_a`, `cu_a`, `e_cv`, `e_cu` + post-`Init()` `[CB_SWAP_HS]`.
  - **Inline skate `+0.150m` over-lift**: non-readable `skateLeft/Right` fell back to clamped AABB `bounds_cy` and lifted by raw `cv_y - min_y = 0.148m -> 0.150m` without subtracting vanilla Red's baseline (`o_fh=0.150` vs `fh=0.135/0.132`).
  - **`[SKATEBOARD_POS]` blind to tricks**: only logged once per `ms` (idle), missing `Andrecht Invert`.
  - **GC handle leak**: `cb_restore_voices()` skipped freeing `ov->orig_clips_gc[s]` when `ov->containers_arr` was dead.
- **Changes (`tools/brc-overlay/jni/brc_overlay.c` — universal, zero per-skin hacks)**:
  - Restored Red-target height scaling (`fabsf(ratio - 1.0f) > 0.03f`, clamped `[0.70, 1.65]`) in `auto_match_custom_scale_to_cv()`.
  - Added `il2cpp_class_get_property_from_name` / `il2cpp_property_get_get_method` fallback for `Animator.humanScale`, extra `[SCALE_AUTO]` fields, and post-`Init()` `[CB_SWAP_HS]`.
  - Added `cb_go_try_mesh_bounds_obb_y()` (8-corner world OBB projection of `MeshFilter.sharedMesh.bounds`, zero AABB tilt inflation) + 3D `lb_c`/`lb_e` in `[SKATE_MESH]`.
  - Sampled `orig_cv` inline skate OBB baseline (`o_sink`/`o_drop`/`bot_ok`), `[BMX_ORIG]`, and `[BOARD_ORIG]` **before** `orig_cv_go` is deactivated; updated `SKATE_LIFT` to subtract `orig_sink` (or match `orig_fh`), clamped to `[0.00, 0.12]`, `calm >= 5`.
  - Added `[BMX_SEAT]` (bike-local `(fwd, up, right)` vs wheel midpoint + `bmxFrame` `lpos`/`lrot`) and `hips_d_frame` in `[BMX_SCALE]`.
  - Upgraded `[SKATEBOARD_POS]` to capture up to 6 distinct `(ms, anim)` states (`>= 600ms` apart) with `lrot`, `hips_y`, `b_up`, `dHL`, `dHR`.
  - Fixed `cb_restore_voices()` GC handle leak and reset all new `g_cb_*` globals in `cb_clear_swap_handles()`.
- **Next device `REC` test checklist**:
  1. **BMX (`ms=1`)**: side view + back view + pedaling (`[BMX_ORIG]`, `[BMX_SEAT]`, `[BMX_SCALE]`).
  2. **Skateboard (`ms=2`)**: standing idle + trick like `Andrecht Invert` (`[BOARD_ORIG]`, multi-anim `[SKATEBOARD_POS]`).
  3. **Inline skates (`ms=3`)**: standing level (`[SKATE_ORIG]`, `[SKATE_OBB]`, `[SKATE_LIFT]`).
  4. **Special skateboard (`ms=4`)**: equip & ride (`[SPEC_SKATE_DIAG]`, `[SKATEBOARD_POS]`).

## CrewBoom Turn 3 — Pure PC CrewBoom 1:1 Parity (Owner Directive)
- **Explicit owner override**: **supersedes** the old Standing Rule that forced `auto_match_custom_scale_to_cv()` scaling up to Red's height.
- **Proven by `brc-diag-20261220-163528.log` + 8 screenshots (`mixamoyuya`, Turn 2)**:
  - Re-enabling `sc=1.184` made BMX hands hover above handlebars (`handL.y - cv_y = 1.154m`, `bar_d = 0.638m` vs `0.475m` at `1.000x`).
  - Inline skates sank into the ground (`SKATE_FB` forced `lsc=0.845`/`lrot`, `SKATE_LIFT` got `lift=0.000 -> 0.006`, `SKATE_OBB` over-estimated `o_sink=0.259` even on vanilla Red).
  - `cb_normalize_board_scale()` shrunk skateboard to `0.84x` under `pws=1.18x`.
- **Removed completely from `tools/brc-overlay/jni/brc_overlay.c`**:
  - `auto_match_custom_scale_to_cv()`, `g_m_anim_get_hscale`/`CB_SWAP_HS`, `il2cpp_class_get_property_from_name`/`il2cpp_property_get_get_method`.
  - `apply_cb_bmx_vanilla_scale()`, `cb_cache_bmx_bones()`, `cb_restore_bmx_bone_scale()`, `apply_cb_bmx_elbow_tuck()`, `cb_apply_one_bmx_elbow_tuck()`, `cb_cache_bmx_bars_tf()`.
  - `cb_normalize_board_scale()`.
  - `SKATE_FB`, `SKATE_LIFT`, `cb_go_try_mesh_verts_y()`, `cb_go_try_mesh_bounds_obb_y()`, `cb_go_get_min_max_y()`, `cb_sample_orig_inline_skate_basis()`, `cb_make_foot_basis()`, `cb_quat_from_basis()`.
- **Kept (exact PC CrewBoom 1:1 + Android essentials)**:
  - `CustomCharacter.CreateVisual()` + `ConstructorCreateVisualPatch` + `PlayerStreamingComponent.UpdateCharacterModel()` at native `1.000x` scale.
  - `apply_cb_inline_skate_offsets()` matches `CharacterPatches.InlineSkatesTransformPatch` strictly (only applies `skateOffsetL/R` when present).
  - Android essentials preserved: shader cloning, `own_r`, GC handles, voices/graffiti, `ms==4` special skateboard fallback, boost VFX hide/burst toggle + `boostPos` offset, read-only diagnostics.

### Turn 4 1:1 PC CrewBoom parity
- `CustomCharacter.CreateVisual()`: preserve authored prefab root transform on `SetParent(wrap_tf, false)`.
- `PlayerStreamingComponent.UpdateCharacterModel()`: gate VFX rebind (`boostpackTrail`, `spraypaint`, `ring`, `SetDustEmission`, `SetRingEmission`) on `CharacterVisual.hasEffects`.
- `CharacterDefinitionExtensions.SetOutfit()`: sync `Reptile.StoryBlinkAnimation.mainRenderer` & `characterMesh` on in-place outfit switch.
- `CharacterPatches.InlineSkatesTransformPatch`: check direct child `skateOffsetL/R` under `footL/footR` first before recursive fallback.

### Turn 5 Live 3D Skin Tuner & Standalone Overlay Slots
- Imported CrewBoom skins default to standalone overlay slot (`targetChar = -1`), leaving vanilla characters untouched unless explicitly overridden.
- Added floating translucent live 3D prefab tuner (`openSkin3DTuner`) in `TouchControlsView` with Model (`rootY/Z/Scale/Yaw`), Skates (`skateOffsetL/R` pos/rot/scale with mirror toggle), and Boost (`boostPos Y/Z`) tabs plus live stance buttons (`Foot/BMX/Skate/Inline`).
- Added `nativeSetSkinTunerConfig` in `brc_overlay.c` applying pure user deltas on top of authored prefab/native transforms (zero changes when all sliders are at default `0 / 1.0`).

### Turn 6 Independent 6-Object Scale/Offset & Live 3D Direct-Touch Gizmo
- Split skin tuner into 6 fully independent objects (`0=Model`, `1=Board`, `2=BMX`, `3=SkateL`, `4=SkateR`, `5=Boost`), each with independent `X/Y/Z`, `Pitch/Yaw/Roll`, and `Scale`.
- Added parent `1/rootScale` compensation on attached props (`skateboard`, `specialSkateBoard`, top-level `bmx*`, `skateL/R`, `boostpack`) so scaling the character never scales the board/BMX/skates/boost.
- Added live `Camera.main.WorldToScreenPoint` anchor projection (`nativeSetTunerGizmoActive` / `nativeGetTunerAnchors`) and full-screen transparent `Skin3DGizmoView` direct-touch manipulation (tap any object in 3D, drag X/Y/Z arrows, pinch to scale selected object only, drag empty space to orbit camera).

### Turn 7 Clean Full-Screen 3D Tuner UX
- `openSkin3DTuner` now dismisses parent `activeModDlg` and hides `TouchControlsView` buttons while active (restoring them on dismiss).
- Replaced overlapping object labels with subtle dots for non-selected objects, crisp single gizmo for selected object, and persistent top-left readout badge.
- Replaced tall 2-row dock with ultra-compact single-row scrollable chip strip (stance + 6 objects + Move/Scale/Rot), minimal top-right actions (Exact/Reset/Fold/Done), and right-side `265dp` slider drawer leaving the character fully visible.
