# Project Context & AI Assistant Instructions

## Repository & Workflow
- Fork: `https://github.com/alihantoleuov23-cell/brc-android-port-touch`
- The owner develops from Android using **Termux** + **GitHub Actions** (no local PC IDE).
- **Output format expected by the owner**:
  - Respond in **Russian**, concisely.
  - Provide a single copy-pasteable **Termux bash block** starting with `cd ~/brc-android-port-touch && git pull --rebase && ...` and ending with `git add ... && git commit -m "..." && git push`.
  - When modifying files inside the Termux block, use `python3 - << 'EOF'` with `assert` checks on target strings so patches never silently corrupt files.
  - Before giving any code, inspect the actual repository files (and if needed, check `brc-android-v1.1.0.apk` symbols/classes) so there are zero build or runtime surprises.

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
- **Java 8 only (`-source 1.8 -target 1.8`)** and pure Android framework APIs (no AndroidX, no external Gradle dependencies).
- **Stub classes (`tools/brc-overlay/stub/com/unity3d/player/`)**: Only used at `javac` compile time; at runtime `classes.dex` from `orig.apk` is used. If `BrcTouchActivity` overrides or calls a method on `UnityPlayerActivity` or `UnityPlayer`, ensure the matching signature exists both in the stub AND in `orig.apk`'s `classes.dex`.
- **C / IL2CPP (`brc_overlay.c`)**: Must compile cleanly with `-Wall -Wextra`. Always guard IL2CPP pointers/methods with NULL and `is_unity_obj_alive(...)` checks and run Unity API calls on the Unity main thread (`tick_*_on_main_thread`).
- **Persistence before `restartGame()`**: `BrcTouchActivity.restartGame()` kills the process immediately (`Process.killProcess`), so any `SharedPreferences` changes needed on next boot must use `.commit()`, not `.apply()`.
- **Unity C# reference**: `unity/Assets/Scripts/AndroidPort/` contains the port's C# sources (e.g. `AndroidFrameRate.cs`, `DynamicBoneManager.cs`, `AndroidLifecycle.cs`) useful for verifying IL2CPP class/method/field names and behavior.
