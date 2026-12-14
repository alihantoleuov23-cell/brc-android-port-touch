# `scripts/` — Build Scripts

> **Building from scratch? Start at the repository root — one command does it
> all:**
>
> ```bash
> ./build-from-gog.sh "/path/to/Bomb Rush Cyberfunk"
> ```
>
> It runs AssetRipper → clean-room overlay → Track B patches → Unity Android
> compile → the 86 AssetBundles → the ARM64 APK → the ready-to-import Android
> data folder and ZIP. The script in this directory (`build-from-gog.sh`) is
> the implementation behind that wrapper; everything else here is an optional
> helper for **modding, debugging, standalone asset conversion or release
> signing**.

The root `../build-from-gog.sh` is a thin wrapper that forwards every argument
to `scripts/build-from-gog.sh`, so these two forms are identical:

```bash
./build-from-gog.sh "/path/to/Bomb Rush Cyberfunk"
./scripts/build-from-gog.sh --gog "/path/to/Bomb Rush Cyberfunk"
```

What the main build produces in `./builds/` (or `--out-dir DIR`):

| Artifact | What it is | What to do with it |
|---|---|---|
| `brc-playtest.apk` | Thin ARM64 player (~27 MiB, no game data inside) | Install on the device (`adb install -r …`) |
| `brc-android-data/` | `Assets/` (85 data bundles + `brc_asset_version.json`) + `Languages/` (9 `.fods`) | Copy to the device, import with **Import folder** |
| `brc-android-assets.zip` | The same tree in one STORED (uncompressed) ZIP | Copy to the device, import with **Import ZIP** (one tap) |

Pass `--no-zip` if you only want the folder. See
[`../docs/INSTALL.md`](../docs/INSTALL.md) for the device-side import flow and
[`../docs/BUILDING.md`](../docs/BUILDING.md) for the full build guide.

---

## Scripts in this directory

| Script | What it does | Who needs it |
|---|---|---|
| `build-from-gog.sh` | **Main from-source build.** Headless AssetRipper export → clean-room overlay → zero-fuzz `git apply` of the Track B patches → Unity `2021.3.27f1` Android compile → shader/asset pipeline + 86 AssetBundles → APK lane (`playtest` / `release` / `dev`) → ready-to-import `brc-android-data/` + `brc-android-assets.zip`. Accepts a positional GOG dir or `--gog DIR`, plus `--compile-only`, `--skip-bundles`, `--export-dir`, `--no-zip`, `--export-donor-pack`, `--lane`, `--out-dir`, `--work-dir`. | **Everyone building from source.** Normally invoked through `../build-from-gog.sh`. |
| `brc-android-convert.sh` | **Standalone Unity-free asset conversion** (`tools/brc-android-convert/`). Converts *your* GOG bundles for the published thin APK without Unity, validates a GOG install (`--check-only`), exports the clean-room donor pack (`--export-donor-pack`), verifies output (`--verify`), writes `--zip …`, and can `--adb-push`. | **End users** converting assets for a prebuilt APK (no Unity Editor), **modders** iterating on assets, and **donor-pack maintainers**. |
| `generate-release-keystore.sh` | Creates the 4096-bit RSA / JKS release keystore **outside** the repository (default `~/.brc-android/brc-android-release.jks`, alias `brc-android`, 10,000-day validity), refuses to overwrite an existing key, prints the SHA-256 fingerprint and the next build/verify steps. | **Release maintainers** producing a publishable, release-signed APK (`--lane release`). |
| `run-assetripper.sh` | Launches AssetRipper 2.0.0 (`AssetRipper.GUI.Free`) against a GOG install with the web UI, for an interactive export. Also reports where the binary was found. | **Modders / inspectors** doing the manual workflow, or anyone who prefers the GUI over the headless export inside `build-from-gog.sh`. |
| `decompile-managed.sh` | Runs `ilspycmd` over the GOG install's `Managed/Assembly-CSharp.dll` and `Assembly-CSharp-firstpass.dll`, writing read-only reference C# into `decompiled/` and an 86-bundle inventory into `docs/inventory.txt`. | **Modders / inspection only.** Reference reading — never a build input; a normal build never needs it. |

---

## Manual Step-by-Step Workflow (Modding / Debugging)

`build-from-gog.sh` is the same pipeline the manual steps below perform, just
automated. Use the individual helpers when you need to **inspect, patch or
re-run one stage** — change a shader, add an Editor script, debug a compile
error, or iterate on a single bundle.

All commands are run from the repository root; quote your GOG path.

### 1. Export the Unity project (interactive)

```bash
./scripts/run-assetripper.sh --gog "/path/to/Bomb Rush Cyberfunk"   # web UI on :5050
```

In the AssetRipper UI use *Script Content Level 2*, *C# 9.0*,
*GroupByBundleName*, *PNG* textures, *Dummy Shader*, then *Open Folder* →
`Bomb Rush Cyberfunk_Data` → *Export All Files (Export Unity Project)* and move
`ExportedProject` to `unity-project/`. Exact settings and the flatten step are
in [`../docs/BUILDING.md`](../docs/BUILDING.md#step-1--extract-a-pristine-unity-project).

> Faster: `./build-from-gog.sh "/path/to/Bomb Rush Cyberfunk" --compile-only`
> performs the headless export, overlay, patches and Android compile gate, then
> stops so you can continue by hand.

### 2. Decompile the managed assemblies (optional reference)

```bash
./scripts/decompile-managed.sh "/path/to/Bomb Rush Cyberfunk"
```

Writes read-only reference C# to `decompiled/` and the bundle/language
inventory to `docs/inventory.txt`. **Not** a build input and **not** the patch
baseline — see [`../patches/README.md`](../patches/README.md).

### 3. Overlay the clean-room trees and apply the patches

Copy the clean-room files from `unity/` onto your export (the exact `cp -a`
commands are in
[`../docs/BUILDING.md`](../docs/BUILDING.md#step-2--overlay-the-clean-room-trees)),
then apply the Track B patchset by hand:

```bash
cd unity-project
for p in ../patches/*.patch; do
  git apply --check "$p" && git apply "$p" || echo "FAILED: $p"
done
cd ..
```

Every patch applies with **zero fuzz** (`git apply --check`) against a fresh
GOG `1.0.20385` export.

### 4. Compile and rebuild bundles in Unity

```bash
UNITY_EDITOR="$HOME/Unity/Hub/Editor/2021.3.27f1/Editor/Unity"

"$UNITY_EDITOR" -batchmode -nographics -quit -projectPath unity-project \
  -buildTarget Android -executeMethod FixWindowsOnlyPlugins.Apply \
  -logFile logs/fix-windows-only-plugins.log

"$UNITY_EDITOR" -batchmode -nographics -quit -projectPath unity-project \
  -buildTarget Android -executeMethod BuildAndroidAssetBundles.RebuildAll \
  -logFile logs/android-bundles.log
```

(`-nographics` is mandatory on headless Linux hosts. Bundle rebuild expects
`Built 86/86 bundles` and `VERIFIED: exact 86/86 match`.)

### 5. Standalone asset conversion (no Unity)

For the published thin APK you do **not** need Unity at all — convert your own
GOG copy:

```bash
./scripts/brc-android-convert.sh --check-only --gog "/path/to/Bomb Rush Cyberfunk"
./scripts/brc-android-convert.sh --gog "/path/to/Bomb Rush Cyberfunk" \
    --out ./converted --zip ./brc-android-assets.zip --verify
```

Output is `converted/Assets/` (85 bundles + `brc_asset_version.json`) and
`converted/Languages/` (9 `.fods`) — the exact structure the Android player
imports. `common_game_shaders` already ships inside the APK.

To export the clean-room engine-shader donor pack from a Unity bundle build:

```bash
./scripts/brc-android-convert.sh \
    --export-donor-pack out/brc-android-donor-pack.zip \
    --android-donor-dir builds/AndroidAssetBundles
```

### 6. Release signing

```bash
./scripts/generate-release-keystore.sh        # once; keep the keystore + passwords offline
export BRC_KEYSTORE_PATH=$HOME/.brc-android/brc-android-release.jks
export BRC_KEYSTORE_PASS='…' BRC_KEY_ALIAS=brc-android BRC_KEY_PASS='…'
./build-from-gog.sh "/path/to/Bomb Rush Cyberfunk" --lane release
```

`--lane release` calls `BuildAndroidApk.BuildReleaseApk`; all four `BRC_KEYSTORE_*`
variables must be set together (a partial set fails the build, all-unset falls
back to a loud debug-signed warning). See
[`../docs/BUILDING.md`](../docs/BUILDING.md#step-5--build-and-sign-the-thin-arm64-apk)
and [`../docs/INSTALL.md`](../docs/INSTALL.md) for the one-time
debug→release migration.

### 7. Debugging shortcuts inside the main script

| Flag | What it does |
|---|---|
| `--compile-only` | Stop after export + overlay + patches + the Android batchmode compile gate |
| `--skip-bundles` | Reuse existing `AndroidAssetBundles/` instead of rebuilding all 86 |
| `--export-dir DIR` | Reuse an existing AssetRipper export and skip AssetRipper |
| `--export-donor-pack` | Also export `brc-android-donor-pack.zip` to `--out-dir` |
| `--no-zip` | Skip `brc-android-assets.zip` (the `brc-android-data/` folder is still written) |
| `--work-dir DIR` / `--out-dir DIR` | Keep generated `unity-project/`, logs, bundles and outputs out of the defaults |

Environment overrides: `UNITY_EDITOR`, `BRC_ASSETRIPPER`, `BRC_PYTHON`,
`BRC_KEYSTORE_PATH`, `BRC_KEYSTORE_PASS`, `BRC_KEY_ALIAS`, `BRC_KEY_PASS`.

---

See also: [`../docs/BUILDING.md`](../docs/BUILDING.md) ·
[`../docs/INSTALL.md`](../docs/INSTALL.md) ·
[`../docs/ARCHITECTURE.md`](../docs/ARCHITECTURE.md) ·
[`../docs/CLEANROOM.md`](../docs/CLEANROOM.md) ·
[`../patches/README.md`](../patches/README.md)
