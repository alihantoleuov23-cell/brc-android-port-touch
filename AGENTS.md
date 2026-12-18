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

## Open Items & Next Steps (after `b4188c3`)
1. Test `b4188c3` APK on device (with `REC` on):
   - Confirm `[PROP_SKIP] cv_bone 'jetpack' already under custom inst` appears, `boostPos` and `skateboard(Clone)` are NOT moved onto `jetpackPos`, and `f1l..f10r` are NOT moved onto `handl`/`handr`.
   - Test riding skateboard, jumping, grinding, boosting (with & without infinite boost), and toggling `BRD` / other moveStyles (inline skates, BMX).
   - If the skateboard or any prop is STILL rotated 90° or misplaced, inspect `[PROP] ... lrot=(...) lscale=(...)` in the new `brc-diag-*.log` to see whether a specific socket's local axes on the custom `.cbb` rig differ from BRC's `metalHead` rig (potential fix: compute relative rotation offset from `orig` bone or keep stowed/active `skateboard` parented cleanly to its animated bone).
2. If the user asks about alpha-cutout hair/edges looking solid, inspect which cutout shader actually exists inside `brc-android-v1.1.0.apk` rather than guessing `Shader.Find` names.
3. If the user reports the giant yellow horizontal beam from rail grinding again (seen in `21:11:40` screenshot), capture a `REC` log right when it happens and check whether `boostpackTrail(Clone)` / `sparkMesh` / `boostMesh` is stretching when `boostPos` stays inside `jetpack`.

## Local Verification Recipe (before sending Termux patch)
- **Strict C syntax check** (no NDK needed, catches warnings/typos/type bugs):
  - Create a temp `/tmp/jni_stub/jni.h` with `typedef const struct JNINativeInterface* JNIEnv;`, `jchar`, `JNI_TRUE`/`JNI_FALSE`, `NewString`, etc. (include `_GNU_SOURCE` if checking `dladdr` in standalone snippets).
  - Run `gcc -Wall -Wextra -Werror -std=gnu11 -fsyntax-only -I/tmp/jni_stub tools/brc-overlay/jni/brc_overlay.c`.
- **Clean compilation flags in CI** (`.github/workflows/build-brc-overlay-apk.yml`):
  - `aarch64-linux-android24-clang -shared -O2 -fPIC -fvisibility=hidden -Wall -Wextra tools/brc-overlay/jni/brc_overlay.c tools/brc-overlay/jni/cbb_convert.c -ldl -lm -Wl,--no-undefined` (NO `-llog`).
  - `javac -source 1.8 -target 1.8` + `d8 --min-api 24`.

- **Ideas for Future Extensions (if requested later)**:
  - Custom CrewBoom SFX/voice bank playback, custom graffiti textures from the `Graffiti` PPtr, and custom `freestyleAnim` / `bounceAnim` overrides via `AnimatorOverrideController` or `AnimationClip` swap.
