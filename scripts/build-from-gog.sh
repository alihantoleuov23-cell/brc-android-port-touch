#!/usr/bin/env bash
# build-from-gog.sh — portable end-to-end Android (arm64-v8a) build from a
# legally owned, DRM-free GOG Windows copy of Bomb Rush Cyberfunk.
#
# Pipeline:
#   1. AssetRipper 2.0.0 headless export (HTTP API; stdout/stderr are never piped)
#   2. Overlay the clean-room unity/ tree (the GOG install is never modified)
#   3. Apply the Track B patches with zero fuzz (git apply --check / git apply)
#   4. Fix Windows-only plugin exclusions + clean Android batchmode compile gate
#   5. Asset/shader pipeline + rebuild all 86 Android AssetBundles
#   6. Optional clean-room donor pack export (tools/brc-android-convert)
#   7. Build the APK lane (playtest/release/dev) and verify it with apksigner
#   8. Package the ready-to-import Android data: <out-dir>/brc-android-data/
#      (Assets/ + Languages/ + brc_asset_version.json) and, unless --no-zip,
#      <out-dir>/brc-android-assets.zip for the in-app SAF importer
#
# Usage:
#   ./build-from-gog.sh "/path/to/Bomb Rush Cyberfunk" [options]
#   ./scripts/build-from-gog.sh --gog "/path/to/Bomb Rush Cyberfunk" [options]
#
# Requirements: bash, git, python3, Unity 2021.3.27f1 with Android Build
# Support, and AssetRipper 2.0.0 (for the GOG export). All build artifacts and
# logs are written under --work-dir and --out-dir.
set -euo pipefail

PROG="$(basename "$0")"
TOTAL_T0=$SECONDS

# ---------------------------------------------------------------------------
# Defaults
# ---------------------------------------------------------------------------
GOG_DIR=""
WORK_DIR="./brc-build-work"
OUT_DIR="./builds"
EXPORT_DIR=""
RIPPER_ARG=""
UNITY_ARG=""
REPO_ROOT_ARG=""
LANE="playtest"
COMPILE_ONLY=0
SKIP_BUNDLES=0
EXPORT_DONOR_PACK=0
MAKE_ZIP=1
POSITIONAL_GOG=""

# ---------------------------------------------------------------------------
# Resolved values (populated below)
# ---------------------------------------------------------------------------
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
SCRIPT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd -P)"
REPO_ROOT=""
UNITY_BIN=""
RIPPER_BIN=""
GOG_DATA_DIR=""
EXPORT_SRC=""
UNITY_PROJECT=""
LOGS_DIR=""
BUNDLES_DIR=""
BUNDLES_OUT=""
STEP_T0=$SECONDS
LAST_STEP_LABEL=""

# ---------------------------------------------------------------------------
# Logging / formatting helpers
# ---------------------------------------------------------------------------
fmt_dur() {
  local total="$1"
  if (( total >= 3600 )); then
    printf '%dh %02dm %02ds' \
      "$((total / 3600))" "$(((total % 3600) / 60))" "$((total % 60))"
  elif (( total >= 60 )); then
    printf '%dm %02ds' "$((total / 60))" "$((total % 60))"
  else
    printf '%ds' "$total"
  fi
}

log_line() {
  printf '  - %s\n' "$*"
}

warn() {
  printf 'WARNING: %s\n' "$*" >&2
}

die() {
  printf '\nERROR: %s\n' "$*" >&2
  exit 1
}

usage_error() {
  printf 'error: %s\n' "$*" >&2
  printf "Try '%s --help' for usage.\n" "$PROG" >&2
  exit 2
}

step_begin() {
  LAST_STEP_LABEL="$1"
  STEP_T0=$SECONDS
  printf '\n============================================================\n'
  printf '==> [Step %s] %s\n' "$LAST_STEP_LABEL" "$2"
  printf '============================================================\n'
}

step_done() {
  printf '<== [Step %s] done in %s\n' "$LAST_STEP_LABEL" "$(fmt_dur "$((SECONDS - STEP_T0))")"
}

step_skip() {
  printf '\n==> [Step %s] %s (skipped)\n' "$1" "$2"
}

print_usage() {
  cat <<'USAGE'
Usage:
  build-from-gog.sh [options] "GOG_DIR"
  build-from-gog.sh --gog "GOG_DIR" [options]

Build Bomb Rush Cyberfunk for Android (arm64-v8a) from your own DRM-free GOG
Windows copy using this repository's clean-room sources and Track B patches.

One command produces everything a device needs:
  <out-dir>/brc-playtest.apk            the thin arm64-v8a APK (lane-dependent name)
  <out-dir>/brc-android-data/           ready-to-import Assets/ + Languages/
  <out-dir>/brc-android-assets.zip      one-tap import archive (unless --no-zip)

Required (one of):
  GOG_DIR                Positional shorthand for --gog DIR (quote the path)
  --gog DIR              GOG install root or its Bomb Rush Cyberfunk_Data/ dir
  --export-dir DIR       Reuse an existing AssetRipper export (ExportedProject/
                         or its parent) and skip AssetRipper

Options:
  --work-dir DIR         Working directory for unity-project/ and logs/
                         (default: ./brc-build-work)
  --out-dir DIR          Output directory for the APK, brc-android-data/,
                         brc-android-assets.zip, AndroidAssetBundles and the
                         optional donor pack (default: ./builds)
  --no-zip               Do not create <out-dir>/brc-android-assets.zip
                         (brc-android-data/ is still written)
  --ripper BIN           AssetRipper 2.0.0 binary (default: auto-detect
                         ./tools/assetripper/AssetRipper.GUI.Free,
                         AssetRipper.GUI.Free on PATH, or $BRC_ASSETRIPPER)
  --unity BIN            Unity 2021.3.27f1 Editor binary (default: $UNITY_EDITOR,
                         ~/Unity/Hub/Editor/2021.3.27f1/Editor/Unity, or
                         unity-editor on PATH)
  --repo-root DIR        Directory containing unity/ and patches/ (default:
                         repo root, or <repo>/release/github-repo if present)
  --lane release|playtest|dev
                         APK lane to build (default: playtest). release uses
                         BuildAndroidApk.BuildReleaseApk with BRC_KEYSTORE_*
                         (all unset => Unity debug-key fallback warning).
                         dev also puts common_game_shaders into brc-android-data/
                         (playtest/release embed it inside the APK instead).
  --compile-only         Stop after export, overlay, patches, plugin fix-up and
                         a clean Android batchmode compile (-quit, 0 error CS)
  --skip-bundles         Skip rebuilding the 86 AssetBundles (reuse existing
                         <work-dir>/builds/AndroidAssetBundles or
                         <out-dir>/AndroidAssetBundles)
  --export-donor-pack    Also export brc-android-donor-pack.zip to --out-dir
  -h, --help             Show this help

Environment:
  UNITY_EDITOR, BRC_ASSETRIPPER, BRC_PYTHON,
  BRC_KEYSTORE_PATH, BRC_KEYSTORE_PASS, BRC_KEY_ALIAS, BRC_KEY_PASS

Examples:
  ./build-from-gog.sh "$HOME/Games/Bomb Rush Cyberfunk"
  ./scripts/build-from-gog.sh --gog "/path/to/Bomb Rush Cyberfunk"
  ./scripts/build-from-gog.sh --gog /path/to/game --export-donor-pack
  ./scripts/build-from-gog.sh --gog /path/to/game --no-zip
  ./scripts/build-from-gog.sh --export-dir /path/to/ExportedProject --compile-only
USAGE
}

# ---------------------------------------------------------------------------
# Small utilities
# ---------------------------------------------------------------------------
resolve_executable() {
  local p="$1"
  if [[ "$p" == */* ]]; then
    [[ -x "$p" ]] || return 1
    local d b
    d="$(cd "$(dirname "$p")" && pwd -P)" || return 1
    b="$(basename "$p")"
    printf '%s/%s\n' "$d" "$b"
    return 0
  fi
  local found
  found="$(command -v "$p" 2>/dev/null || true)"
  if [[ -n "$found" && -x "$found" ]]; then
    printf '%s\n' "$found"
    return 0
  fi
  return 1
}

ensure_abs_dir() {
  local d="$1"
  if [[ -z "$d" || "$d" == "/" ]]; then
    die "refusing to use unsafe directory: '$d'"
  fi
  mkdir -p "$d" || die "cannot create directory: $d"
  (cd "$d" && pwd -P) || die "cannot resolve directory: $d"
}

resolve_repo_root() {
  if [[ -n "$REPO_ROOT_ARG" ]]; then
    [[ -d "$REPO_ROOT_ARG" ]] || die "--repo-root directory not found: $REPO_ROOT_ARG"
    REPO_ROOT="$(cd "$REPO_ROOT_ARG" && pwd -P)"
  elif [[ -d "$SCRIPT_ROOT/unity" && -d "$SCRIPT_ROOT/patches" ]]; then
    REPO_ROOT="$SCRIPT_ROOT"
  elif [[ -d "$SCRIPT_ROOT/release/github-repo/unity" && -d "$SCRIPT_ROOT/release/github-repo/patches" ]]; then
    REPO_ROOT="$SCRIPT_ROOT/release/github-repo"
  else
    die "clean-room repo root not found (need unity/ and patches/). Run from the repository or pass --repo-root DIR."
  fi
  [[ -d "$REPO_ROOT/unity" ]] || die "repo root is missing unity/: $REPO_ROOT"
  [[ -d "$REPO_ROOT/patches" ]] || die "repo root is missing patches/: $REPO_ROOT"
}

detect_unity() {
  local resolved=""
  local candidate=""

  if [[ -n "${UNITY_ARG:-}" ]]; then
    resolved="$(resolve_executable "$UNITY_ARG" || true)"
    [[ -n "$resolved" ]] || die "--unity is not an executable file: $UNITY_ARG"
    printf '%s\n' "$resolved"
    return 0
  fi
  if [[ -n "${UNITY_EDITOR:-}" ]]; then
    resolved="$(resolve_executable "$UNITY_EDITOR" || true)"
    [[ -n "$resolved" ]] || die "UNITY_EDITOR is set but not executable: $UNITY_EDITOR"
    printf '%s\n' "$resolved"
    return 0
  fi
  candidate="$HOME/Unity/Hub/Editor/2021.3.27f1/Editor/Unity"
  if [[ -x "$candidate" ]]; then
    resolved="$(resolve_executable "$candidate" || true)"
    if [[ -n "$resolved" ]]; then
      printf '%s\n' "$resolved"
      return 0
    fi
  fi
  if command -v unity-editor >/dev/null 2>&1; then
    resolved="$(resolve_executable "unity-editor" || true)"
    if [[ -n "$resolved" ]]; then
      printf '%s\n' "$resolved"
      return 0
    fi
  fi
  if command -v Unity >/dev/null 2>&1; then
    resolved="$(resolve_executable "Unity" || true)"
    if [[ -n "$resolved" ]]; then
      printf '%s\n' "$resolved"
      return 0
    fi
  fi
  die "Unity 2021.3.27f1 Editor not found. Pass --unity BIN, set UNITY_EDITOR, or use the Unity Hub default path."
}

detect_ripper() {
  local resolved=""
  local candidate=""

  if [[ -n "${RIPPER_ARG:-}" ]]; then
    resolved="$(resolve_executable "$RIPPER_ARG" || true)"
    [[ -n "$resolved" ]] || die "--ripper is not an executable file: $RIPPER_ARG"
    printf '%s\n' "$resolved"
    return 0
  fi
  if [[ -n "${BRC_ASSETRIPPER:-}" ]]; then
    resolved="$(resolve_executable "$BRC_ASSETRIPPER" || true)"
    [[ -n "$resolved" ]] || die "BRC_ASSETRIPPER is set but not executable: $BRC_ASSETRIPPER"
    printf '%s\n' "$resolved"
    return 0
  fi
  for candidate in \
    "$REPO_ROOT/tools/assetripper/AssetRipper.GUI.Free" \
    "./tools/assetripper/AssetRipper.GUI.Free"; do
    if [[ -x "$candidate" ]]; then
      resolved="$(resolve_executable "$candidate" || true)"
      if [[ -n "$resolved" ]]; then
        printf '%s\n' "$resolved"
        return 0
      fi
    fi
  done
  if command -v AssetRipper.GUI.Free >/dev/null 2>&1; then
    resolved="$(resolve_executable "AssetRipper.GUI.Free" || true)"
    if [[ -n "$resolved" ]]; then
      printf '%s\n' "$resolved"
      return 0
    fi
  fi
  die "AssetRipper 2.0.0 binary not found. Pass --ripper BIN, set BRC_ASSETRIPPER, place it at tools/assetripper/AssetRipper.GUI.Free, or add AssetRipper.GUI.Free to PATH."
}

# ---------------------------------------------------------------------------
# Unity batchmode runner + log helpers
# ---------------------------------------------------------------------------
count_log_pattern() {
  local pattern="$1"
  local file="$2"
  local n
  n="$(grep -cE "$pattern" "$file" 2>/dev/null || true)"
  printf '%s' "${n:-0}"
}

print_unity_log_errors() {
  local log="$1"
  echo "---- relevant lines from $log ----" >&2
  grep -nE 'error CS[0-9]+|BuildFailedException|Aborting batchmode|Exception' "$log" 2>/dev/null \
    | head -n 40 >&2 || true
  echo "---------------------------------" >&2
}

# run_unity_method <label> <executeMethod> <log-file-name> [required-log-marker]
run_unity_method() {
  local label="$1"
  local method="$2"
  local log_name="$3"
  local required_marker="${4:-}"
  local log="$LOGS_DIR/$log_name"
  local t0=$SECONDS
  local rc=0

  printf '  -> %s (%s)\n' "$label" "$method"
  printf '     log: %s\n' "$log"
  rm -f "$log" || true

  "$UNITY_BIN" -batchmode -nographics -quit \
    -projectPath "$UNITY_PROJECT" \
    -buildTarget Android \
    -executeMethod "$method" \
    -logFile "$log" || rc=$?

  local dt=$((SECONDS - t0))
  if [[ $rc -ne 0 ]]; then
    print_unity_log_errors "$log"
    die "Unity step '$method' failed with exit code $rc after $(fmt_dur "$dt"). Log: $log"
  fi

  local err_count
  err_count="$(count_log_pattern 'error CS[0-9]+' "$log")"
  if [[ "$err_count" -gt 0 ]]; then
    print_unity_log_errors "$log"
    die "Unity step '$method' logged $err_count C# compile error(s) after $(fmt_dur "$dt"). Log: $log"
  fi

  if grep -qE 'Aborting batchmode due to failure' "$log" 2>/dev/null; then
    print_unity_log_errors "$log"
    die "Unity step '$method' aborted in batchmode after $(fmt_dur "$dt"). Log: $log"
  fi

  if [[ -n "$required_marker" ]] && ! grep -qF -- "$required_marker" "$log" 2>/dev/null; then
    print_unity_log_errors "$log"
    die "Unity step '$method' did not log the expected marker '$required_marker'. Log: $log"
  fi

  printf '     done in %s\n' "$(fmt_dur "$dt")"
}

# ---------------------------------------------------------------------------
# Step 1 — AssetRipper export
# ---------------------------------------------------------------------------
run_assetripper_export() {
  local log="$LOGS_DIR/assetripper.log"
  local rc=0

  # The helper launches AssetRipper with stdout=DEVNULL/stderr=DEVNULL (never a
  # pipe that could fill at 64 KB and deadlock the process), waits for the HTTP
  # API, applies settings, loads the GOG data folder and exports the Unity
  # project into <work-dir>/assetripper-out, then moves ExportedProject to
  # <work-dir>/unity-project.
  python3 - "$RIPPER_BIN" "$GOG_DATA_DIR" "$WORK_DIR" "$log" <<'PY' || rc=$?
import os
import shutil
import signal
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request


def fail(msg, log_path=None):
    print("ERROR: " + msg, file=sys.stderr, flush=True)
    if log_path:
        try:
            with open(log_path, "r", encoding="utf-8", errors="replace") as fh:
                lines = fh.read().splitlines()
            print("---- last %d line(s) of %s ----" % (min(20, len(lines)), log_path),
                  file=sys.stderr)
            for line in lines[-20:]:
                print(line, file=sys.stderr)
            print("---- end of log ----", file=sys.stderr)
        except OSError:
            print("(log file not readable: %s)" % log_path, file=sys.stderr)
    sys.exit(1)


def main():
    if len(sys.argv) < 5:
        fail("internal error: expected <ripper-bin> <data-dir> <work-dir> <log-path>")
    ripper_bin, data_dir, work_dir, log_path = sys.argv[1:5]
    out_root = os.path.join(work_dir, "assetripper-out")
    unity_project = os.path.join(work_dir, "unity-project")

    if not os.path.isfile(ripper_bin) or not os.access(ripper_bin, os.X_OK):
        fail("AssetRipper binary is not executable: %s" % ripper_bin)
    if not os.path.isdir(data_dir):
        fail("GOG data directory not found: %s" % data_dir)

    os.makedirs(work_dir, exist_ok=True)
    os.makedirs(os.path.dirname(log_path) or ".", exist_ok=True)
    if os.path.isdir(out_root):
        shutil.rmtree(out_root)
    try:
        os.remove(log_path)
    except OSError:
        pass

    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    finally:
        sock.close()

    def on_term(signum, _frame):
        raise SystemExit(128 + signum)

    signal.signal(signal.SIGTERM, on_term)

    # CRITICAL: standalone AssetRipper must not inherit a pipe on stdout or
    # stderr — if nothing drains it, the buffer fills at 64 KB and deadlocks.
    proc = subprocess.Popen(
        [ripper_bin, "--headless", "--port", str(port), "--log-path", log_path],
        stdin=subprocess.DEVNULL,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        cwd=work_dir,
    )
    base = "http://127.0.0.1:%d" % port

    def read_log():
        try:
            with open(log_path, "r", encoding="utf-8", errors="replace") as fh:
                return fh.read()
        except OSError:
            return ""

    def log_has_error():
        return "[Error] :" in read_log()

    def wait_for(predicate, timeout, what):
        deadline = time.time() + timeout
        while time.time() < deadline:
            if predicate():
                return
            if log_has_error():
                fail("AssetRipper logged an error while %s" % what, log_path)
            if proc.poll() is not None:
                fail("AssetRipper exited unexpectedly while %s (exit %s)"
                     % (what, proc.returncode), log_path)
            time.sleep(0.5)
        fail("timed out after %ds while %s" % (timeout, what), log_path)

    def post_form(path, fields, timeout):
        data = urllib.parse.urlencode(fields).encode("utf-8")
        req = urllib.request.Request(
            base + path,
            data=data,
            headers={"Content-Type": "application/x-www-form-urlencoded"},
            method="POST",
        )
        try:
            with urllib.request.urlopen(req, timeout=timeout) as resp:
                resp.read()
                return resp.status
        except urllib.error.HTTPError as exc:
            fail("POST %s failed: HTTP %s %s" % (path, exc.code, exc.reason), log_path)
        except Exception as exc:
            fail("POST %s failed: %s" % (path, exc), log_path)

    try:
        print("  AssetRipper pid=%d, port=%d" % (proc.pid, port), flush=True)
        deadline = time.time() + 120
        ready = False
        while time.time() < deadline:
            if proc.poll() is not None:
                fail("AssetRipper exited during startup (exit %s)" % proc.returncode, log_path)
            try:
                with urllib.request.urlopen(base + "/", timeout=2) as resp:
                    if resp.status == 200:
                        ready = True
                        break
            except Exception:
                time.sleep(0.25)
        if not ready:
            fail("timed out waiting for the AssetRipper HTTP API on port %d" % port, log_path)

        settings = [
            ("DefaultVersion", "0.0.0a0"),
            ("TargetVersion", "0.0.0a0"),
            ("BundledAssetsExportMode", "GroupByBundleName"),
            ("ScriptContentLevel", "Level2"),
            ("AudioExportFormat", "Default"),
            ("ImageExportFormat", "Png"),
            ("LightmapTextureExportFormat", "Yaml"),
            ("SpriteExportMode", "Yaml"),
            ("ShaderExportMode", "Dummy"),
            ("TextExportMode", "Parse"),
            ("ScriptLanguageVersion", "CSharp9_0"),
            ("ScriptExportMode", "Hybrid"),
            ("PreferOriginalTextureExtension", "on"),
        ]
        print("  applying AssetRipper export settings ...", flush=True)
        post_form("/Settings/Update", settings, timeout=60)

        print("  loading GOG data folder: %s (this can take several minutes)" % data_dir, flush=True)
        post_form("/LoadFolder", {"Path": data_dir}, timeout=1800)
        if "Finished processing assets" not in read_log():
            wait_for(lambda: "Finished processing assets" in read_log(), 1800,
                     "processing the loaded GOG data")

        print("  exporting Unity project to: %s (this can take several minutes)" % out_root, flush=True)
        post_form("/Export/UnityProject", {"Path": out_root}, timeout=3600)

        def export_finished():
            log = read_log()
            if "Finished post-export" in log:
                return True
            if proc.poll() is not None and os.path.isdir(os.path.join(out_root, "ExportedProject", "Assets")):
                return True
            return False

        wait_for(export_finished, 3600, "exporting the Unity project")
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=15)
            except subprocess.TimeoutExpired:
                proc.kill()
                try:
                    proc.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    pass

    candidates = [os.path.join(out_root, "ExportedProject"), out_root]
    exported = None
    for candidate in candidates:
        if (os.path.isdir(os.path.join(candidate, "Assets"))
                and os.path.isdir(os.path.join(candidate, "ProjectSettings"))):
            exported = candidate
            break
    if exported is None:
        fail("AssetRipper export did not produce ExportedProject/Assets + ProjectSettings under %s"
             % out_root, log_path)

    if os.path.isdir(unity_project):
        shutil.rmtree(unity_project)
    shutil.move(exported, unity_project)
    print("  moved exported project -> %s" % unity_project, flush=True)


if __name__ == "__main__":
    main()
PY

  if [[ $rc -ne 0 ]]; then
    die "AssetRipper export failed (exit $rc). Log: $log"
  fi
}

# ---------------------------------------------------------------------------
# Step 2 — clean-room overlay helpers
# ---------------------------------------------------------------------------
copy_tree_required() {
  local rel_src="$1"
  local rel_dst="$2"
  local src="$REPO_ROOT/unity/$rel_src"
  local dst="$UNITY_PROJECT/$rel_dst"
  [[ -d "$src" ]] || die "clean-room overlay directory missing: $src"
  mkdir -p "$dst" || die "cannot create overlay destination: $dst"
  cp -a "$src/." "$dst/" || die "overlay copy failed: $src -> $dst"
  log_line "dir  unity/$rel_src -> $rel_dst"
}

copy_file_required() {
  local rel_src="$1"
  local rel_dst="$2"
  local src="$REPO_ROOT/unity/$rel_src"
  local dst="$UNITY_PROJECT/$rel_dst"
  [[ -f "$src" ]] || die "clean-room overlay file missing: $src"
  mkdir -p "$(dirname "$dst")" || die "cannot create overlay destination directory: $(dirname "$dst")"
  cp -a "$src" "$dst" || die "overlay copy failed: $src -> $dst"
  log_line "file unity/$rel_src -> $rel_dst"
}

overlay_clean_room_tree() {
  copy_tree_required "Assets/Scripts/AndroidPort" "Assets/Scripts/AndroidPort"
  copy_tree_required "Assets/Editor/AndroidPort" "Assets/Editor/AndroidPort"
  copy_tree_required "Assets/Resources/AndroidPort" "Assets/Resources/AndroidPort"
  copy_tree_required "AndroidJava" "AndroidJava"
  copy_file_required "Assets/link.xml" "Assets/link.xml"
  copy_file_required "Assets/link.xml.meta" "Assets/link.xml.meta"
  copy_tree_required "Assets/AssetBundles/common_game_shaders/Shader" \
                     "Assets/AssetBundles/common_game_shaders/Shader"
  copy_file_required "Assets/AssetBundles/common_game_shaders/BRCGameplayShaders.shadervariants" \
                     "Assets/AssetBundles/common_game_shaders/BRCGameplayShaders.shadervariants"
  copy_file_required "Assets/AssetBundles/common_game_shaders/BRCGameplayShaders.shadervariants.meta" \
                     "Assets/AssetBundles/common_game_shaders/BRCGameplayShaders.shadervariants.meta"

  # Repositories may keep the screen-space shadow shader under Assets/Resources/
  # or Assets/Shaders/; copy it from whichever location exists to that same
  # relative path (the .meta GUID must stay with the shader).
  local sss_rel=""
  local sss_found=0
  for sss_rel in \
    "Assets/Resources/Hidden_BRC-ScreenSpaceShadows.shader" \
    "Assets/Shaders/Hidden_BRC-ScreenSpaceShadows.shader"; do
    if [[ -f "$REPO_ROOT/unity/$sss_rel" ]]; then
      copy_file_required "$sss_rel" "$sss_rel"
      copy_file_required "$sss_rel.meta" "$sss_rel.meta"
      sss_found=1
    fi
  done
  if [[ $sss_found -eq 0 ]]; then
    die "clean-room overlay missing Hidden_BRC-ScreenSpaceShadows.shader (looked under unity/Assets/Resources and unity/Assets/Shaders)"
  fi

  if [[ -d "$REPO_ROOT/unity/Assets/AndroidAppIcon" ]]; then
    mkdir -p "$UNITY_PROJECT/Assets/AndroidAppIcon"
    cp -a "$REPO_ROOT/unity/Assets/AndroidAppIcon/." "$UNITY_PROJECT/Assets/AndroidAppIcon/" \
      || die "overlay copy failed: unity/Assets/AndroidAppIcon"
    if [[ -f "$REPO_ROOT/unity/Assets/AndroidAppIcon.meta" ]]; then
      cp -a "$REPO_ROOT/unity/Assets/AndroidAppIcon.meta" "$UNITY_PROJECT/Assets/AndroidAppIcon.meta" \
        || die "overlay copy failed: unity/Assets/AndroidAppIcon.meta"
    fi
    log_line "dir  unity/Assets/AndroidAppIcon -> Assets/AndroidAppIcon (optional)"
  fi
}

# The fresh export carries the original ~1.6 GB Windows bundles under
# Assets/StreamingAssets/Assets. They must not be packaged into the thin APK
# (which ships only the embedded common_game_shaders). Keep Languages/ so the
# .fods staging behaviour matches the documented build.
prune_windows_streaming_assets() {
  local sa_bundles="$UNITY_PROJECT/Assets/StreamingAssets/Assets"
  local sa_meta="$UNITY_PROJECT/Assets/StreamingAssets/Assets.meta"
  if [[ -e "$sa_bundles" || -e "$sa_meta" ]]; then
    local backup="$WORK_DIR/windows-streamingassets-backup"
    rm -rf "$backup"
    mkdir -p "$backup"
    if [[ -e "$sa_bundles" ]]; then
      mv "$sa_bundles" "$backup/Assets" || die "failed to move Windows StreamingAssets bundles to $backup"
    fi
    if [[ -e "$sa_meta" ]]; then
      mv "$sa_meta" "$backup/Assets.meta" || die "failed to move StreamingAssets/Assets.meta to $backup"
    fi
    log_line "moved Windows StreamingAssets bundles out of the project -> $backup"
  else
    log_line "no Assets/StreamingAssets/Assets directory to prune"
  fi
}

# ---------------------------------------------------------------------------
# Step 3 — patch application
# ---------------------------------------------------------------------------
apply_track_b_patches() {
  local patch_log="$LOGS_DIR/patch-apply.log"
  : > "$patch_log"
  local -a patch_list=()
  local p=""
  shopt -s nullglob
  for p in "$REPO_ROOT"/patches/*.patch; do
    patch_list+=("$p")
  done
  shopt -u nullglob

  if [[ ${#patch_list[@]} -eq 0 ]]; then
    die "no *.patch files found in $REPO_ROOT/patches"
  fi

  for p in "${patch_list[@]}"; do
    local name
    name="$(basename "$p")"
    printf '  applying %s\n' "$name"
    printf '== %s\n' "$name" >> "$patch_log"

    local check_out=""
    local apply_out=""
    if ! check_out="$(cd "$UNITY_PROJECT" && git apply --check "$p" 2>&1)"; then
      printf '%s\n' "$check_out" >&2
      die "patch --check failed (zero fuzz): $p"
    fi
    if ! apply_out="$(cd "$UNITY_PROJECT" && git apply "$p" 2>&1)"; then
      printf '%s\n' "$apply_out" >&2
      die "patch apply failed: $p"
    fi
  done
  log_line "applied ${#patch_list[@]} patch file(s) in sorted order (log: $patch_log)"
}

# ---------------------------------------------------------------------------
# Step 6 — donor pack export
# ---------------------------------------------------------------------------
run_donor_pack_export() {
  local donor_dir=""
  if [[ -d "$WORK_DIR/builds/AndroidAssetBundles" ]]; then
    donor_dir="$WORK_DIR/builds/AndroidAssetBundles"
  elif [[ -d "$OUT_DIR/AndroidAssetBundles" ]]; then
    donor_dir="$OUT_DIR/AndroidAssetBundles"
  else
    die "--export-donor-pack needs existing Android bundles under $WORK_DIR/builds/AndroidAssetBundles or $OUT_DIR/AndroidAssetBundles (run without --skip-bundles first)"
  fi
  [[ -f "$donor_dir/common_game_shaders" ]] \
    || die "donor pack export: $donor_dir/common_game_shaders is missing"

  local donor_zip="$OUT_DIR/brc-android-donor-pack.zip"
  local log="$LOGS_DIR/donor-pack-export.log"
  rm -f "$donor_zip" || true

  local conv_script="$REPO_ROOT/scripts/brc-android-convert.sh"
  local pkg_main="$REPO_ROOT/tools/brc-android-convert/__main__.py"
  local -a conv_cmd=()
  if [[ -f "$conv_script" ]]; then
    conv_cmd=(bash "$conv_script")
  elif [[ -f "$pkg_main" ]]; then
    local py="${BRC_PYTHON:-python3}"
    if ! command -v "$py" >/dev/null 2>&1; then
      die "python3 is required to run tools/brc-android-convert (set BRC_PYTHON to override)"
    fi
    conv_cmd=(env "PYTHONPATH=$REPO_ROOT/tools${PYTHONPATH:+:$PYTHONPATH}" "$py" -m "brc-android-convert")
  else
    die "converter not found: need $conv_script or $pkg_main"
  fi

  log_line "donor dir : $donor_dir"
  log_line "output    : $donor_zip"
  local rc=0
  set +e
  "${conv_cmd[@]}" --export-donor-pack "$donor_zip" --android-donor-dir "$donor_dir" 2>&1 | tee "$log"
  rc=${PIPESTATUS[0]}
  set -e
  if [[ $rc -ne 0 ]]; then
    die "donor pack export failed (exit $rc). Log: $log (ensure Python 3.11+ deps from tools/brc-android-convert/requirements.txt are available, or set BRC_PYTHON)"
  fi
  [[ -s "$donor_zip" ]] || die "donor pack export reported success but $donor_zip is missing/empty. Log: $log"
  log_line "donor pack OK: $donor_zip"
}

# ---------------------------------------------------------------------------
# Step 7 — apksigner verification
# ---------------------------------------------------------------------------
detect_apksigner() {
  local unity_dir
  unity_dir="$(dirname "$UNITY_BIN")"
  local -a sdk_roots=()
  local candidate=""

  for candidate in \
    "$unity_dir/Data/PlaybackEngines/AndroidPlayer/SDK" \
    "$unity_dir/../PlaybackEngines/AndroidPlayer/SDK"; do
    if [[ -d "$candidate/build-tools" ]]; then
      sdk_roots+=("$candidate")
    fi
  done
  if [[ -n "${ANDROID_HOME:-}" && -d "${ANDROID_HOME}/build-tools" ]]; then
    sdk_roots+=("$ANDROID_HOME")
  fi
  if [[ -n "${ANDROID_SDK_ROOT:-}" && -d "${ANDROID_SDK_ROOT}/build-tools" ]]; then
    sdk_roots+=("$ANDROID_SDK_ROOT")
  fi

  local root=""
  for root in "${sdk_roots[@]}"; do
    local -a matches=()
    local path=""
    for path in "$root"/build-tools/*/apksigner "$root"/build-tools/*/apksigner.bat; do
      if [[ -f "$path" && ( -x "$path" || "$path" == *.bat ) ]]; then
        matches+=("$path")
      fi
    done
    if [[ ${#matches[@]} -eq 0 ]]; then
      continue
    fi
    local listing=""
    listing="$(printf '%s\n' "${matches[@]}")"
    local sorted=""
    if printf '%s\n' "$listing" | sort -V >/dev/null 2>&1; then
      sorted="$(printf '%s\n' "$listing" | sort -V)"
    else
      sorted="$(printf '%s\n' "$listing" | sort)"
    fi
    local last=""
    last="$(printf '%s\n' "$sorted" | tail -n 1)"
    if [[ -n "$last" ]]; then
      printf '%s\n' "$last"
      return 0
    fi
  done

  if command -v apksigner >/dev/null 2>&1; then
    command -v apksigner
    return 0
  fi
  return 1
}

detect_java_home() {
  local candidate=""
  if [[ -n "${JAVA_HOME:-}" && -x "${JAVA_HOME}/bin/java" ]]; then
    printf '%s\n' "$JAVA_HOME"
    return 0
  fi
  local unity_dir
  unity_dir="$(dirname "$UNITY_BIN")"
  for candidate in \
    "$unity_dir/Data/PlaybackEngines/AndroidPlayer/OpenJDK" \
    "$unity_dir/../PlaybackEngines/AndroidPlayer/OpenJDK"; do
    if [[ -x "$candidate/bin/java" ]]; then
      printf '%s\n' "$candidate"
      return 0
    fi
  done
  return 1
}

verify_apk_signature() {
  local apk="$1"
  local apksigner_bin=""
  apksigner_bin="$(detect_apksigner 2>/dev/null || true)"
  if [[ -z "$apksigner_bin" ]]; then
    warn "apksigner not found (Unity Android SDK build-tools / PATH); skipping APK signature verification"
    return 0
  fi

  local java_home=""
  java_home="$(detect_java_home 2>/dev/null || true)"
  local log="$LOGS_DIR/apksigner-verify.log"
  log_line "apksigner : $apksigner_bin"
  if [[ -n "$java_home" ]]; then
    log_line "java home : $java_home"
  fi

  local rc=0
  set +e
  if [[ -n "$java_home" ]]; then
    env "JAVA_HOME=$java_home" "PATH=$java_home/bin:$PATH" \
      "$apksigner_bin" verify --print-certs "$apk" 2>&1 | tee "$log"
    rc=${PIPESTATUS[0]}
  else
    "$apksigner_bin" verify --print-certs "$apk" 2>&1 | tee "$log"
    rc=${PIPESTATUS[0]}
  fi
  set -e

  if [[ $rc -ne 0 ]]; then
    die "apksigner verification failed (exit $rc). Log: $log"
  fi
  if [[ "$LANE" == "release" ]] && grep -qF 'CN=Android Debug' "$log" 2>/dev/null; then
    warn "release APK is debug-signed (CN=Android Debug); set BRC_KEYSTORE_PATH/BRC_KEYSTORE_PASS/BRC_KEY_ALIAS/BRC_KEY_PASS and rebuild before publishing"
  fi
}

# ---------------------------------------------------------------------------
# Step 8 — ready-to-import Android data (Assets/ + Languages/ + ZIP)
# ---------------------------------------------------------------------------
find_bundle_manifest() {
  local candidate=""
  for candidate in \
    "$REPO_ROOT/unity/Assets/Resources/AndroidPort/assetbundle_manifest.txt" \
    "$UNITY_PROJECT/Assets/Resources/AndroidPort/assetbundle_manifest.txt"; do
    if [[ -f "$candidate" ]]; then
      printf '%s\n' "$candidate"
      return 0
    fi
  done
  return 1
}

find_android_content_cs() {
  local candidate=""
  for candidate in \
    "$REPO_ROOT/unity/Assets/Scripts/AndroidPort/AndroidContent.cs" \
    "$UNITY_PROJECT/Assets/Scripts/AndroidPort/AndroidContent.cs"; do
    if [[ -f "$candidate" ]]; then
      printf '%s\n' "$candidate"
      return 0
    fi
  done
  return 1
}

find_languages_dir() {
  local candidate=""
  local -a candidates=()
  if [[ -n "${GOG_DATA_DIR:-}" ]]; then
    candidates+=("$GOG_DATA_DIR/StreamingAssets/Languages")
  fi
  candidates+=("$UNITY_PROJECT/Assets/StreamingAssets/Languages")
  for candidate in "${candidates[@]}"; do
    if [[ -d "$candidate" ]] && compgen -G "$candidate/*.fods" >/dev/null 2>&1; then
      printf '%s\n' "$candidate"
      return 0
    fi
  done
  return 1
}

# Package <out-dir>/brc-android-data/{Assets,Languages} (plus the version stamp
# the APK's setup gate reads) and, unless --no-zip, <out-dir>/brc-android-assets.zip.
# The ZIP is STORED (uncompressed): the bundles are already LZ4-compressed, so
# storing them is fast and wastes no CPU.
package_android_data() {
  local bundles_dir="${BUNDLES_OUT:-}"
  if [[ -z "$bundles_dir" || ! -d "$bundles_dir" ]]; then
    warn "no AndroidAssetBundles directory found; skipping the ready-to-import data package"
    return 0
  fi

  local manifest_path=""
  manifest_path="$(find_bundle_manifest 2>/dev/null || true)"
  [[ -n "$manifest_path" ]] || die "bundle manifest not found (looked under \$REPO_ROOT/unity/Assets/Resources/AndroidPort and \$UNITY_PROJECT/Assets/Resources/AndroidPort): assetbundle_manifest.txt"

  local languages_dir=""
  languages_dir="$(find_languages_dir 2>/dev/null || true)"
  [[ -n "$languages_dir" ]] || die "no .fods language documents found (looked in the GOG StreamingAssets/Languages and \$UNITY_PROJECT/Assets/StreamingAssets/Languages)"

  local content_cs=""
  content_cs="$(find_android_content_cs 2>/dev/null || true)"

  local data_out="$OUT_DIR/brc-android-data"
  local zip_out="$OUT_DIR/brc-android-assets.zip"
  local py="${BRC_PYTHON:-python3}"
  if ! command -v "$py" >/dev/null 2>&1; then
    die "python3 is required to package brc-android-data (set BRC_PYTHON to override)"
  fi

  rm -rf "$data_out"
  if [[ $MAKE_ZIP -eq 1 ]]; then
    rm -f "$zip_out" || true
  fi

  log_line "bundles   : $bundles_dir"
  log_line "manifest  : $manifest_path"
  log_line "languages : $languages_dir"
  if [[ -n "$content_cs" ]]; then
    log_line "abi       : $content_cs"
  fi
  log_line "data out  : $data_out"
  if [[ $MAKE_ZIP -eq 1 ]]; then
    log_line "data zip  : $zip_out"
  fi

  local rc=0
  "$py" - "$bundles_dir" "$manifest_path" "$data_out" "$languages_dir" "$LANE" "$content_cs" "$MAKE_ZIP" "$zip_out" <<'PY' || rc=$?
import hashlib
import json
import os
import re
import shutil
import sys
import zipfile

(bundles_dir, manifest_path, data_out, languages_dir,
 lane, content_cs, make_zip, zip_path) = sys.argv[1:9]
make_zip = (make_zip == "1")

SHADER_BUNDLE = "common_game_shaders"
EXPECTED_BUNDLES = 86
EXPECTED_LANGUAGES = 9


def fail(msg):
    print("ERROR: " + msg, file=sys.stderr, flush=True)
    sys.exit(1)


# --- 1. authoritative 86-bundle name list -----------------------------------
with open(manifest_path, "r", encoding="utf-8", errors="replace") as fh:
    names = [line.strip() for line in fh if line.strip()]
if len(names) != EXPECTED_BUNDLES:
    fail("bundle manifest lists %d name(s), expected %d: %s"
         % (len(names), EXPECTED_BUNDLES, manifest_path))
if SHADER_BUNDLE not in names:
    fail("bundle manifest does not list %s: %s" % (SHADER_BUNDLE, manifest_path))

missing = [n for n in names
           if not os.path.isfile(os.path.join(bundles_dir, n))]
if missing:
    fail("bundle directory is missing %d of %d manifest bundle(s): %s"
         % (len(missing), len(names), ", ".join(missing[:5])))

thin = (lane != "dev")
assets_out = os.path.join(data_out, "Assets")
langs_out = os.path.join(data_out, "Languages")
os.makedirs(assets_out, exist_ok=True)
os.makedirs(langs_out, exist_ok=True)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def copy_with_sha256(src, dst):
    h = hashlib.sha256()
    with open(src, "rb") as fin, open(dst, "wb") as fout:
        while True:
            chunk = fin.read(1024 * 1024)
            if not chunk:
                break
            h.update(chunk)
            fout.write(chunk)
    return h.hexdigest()


# --- 2. Assets/: 85 external data bundles (86 on the dev lane) ---------------
entries = {}
copied = 0
for name in names:
    src = os.path.join(bundles_dir, name)
    size = os.path.getsize(src)
    if name == SHADER_BUNDLE and thin:
        # Thin APKs embed common_game_shaders in assets/Assets/ (D1-03), so it
        # is stamped as bundledInApk and never copied into the external set.
        entries[name] = {
            "bundledInApk": True,
            "size": size,
            "sha256": sha256_file(src),
        }
        continue
    digest = copy_with_sha256(src, os.path.join(assets_out, name))
    entries[name] = {"size": size, "sha256": digest}
    if name == SHADER_BUNDLE:
        entries[name]["bundledInApk"] = False
    copied += 1

# --- 3. Languages/: the 9 .fods localisation documents ----------------------
langs = sorted(
    n for n in os.listdir(languages_dir)
    if n.endswith(".fods") and os.path.isfile(os.path.join(languages_dir, n))
)
if len(langs) != EXPECTED_LANGUAGES:
    fail("expected %d .fods file(s) in %s, found %d"
         % (EXPECTED_LANGUAGES, languages_dir, len(langs)))
lang_entries = {}
for name in langs:
    src = os.path.join(languages_dir, name)
    dst = os.path.join(langs_out, name)
    shutil.copy2(src, dst)
    lang_entries[name] = {"size": os.path.getsize(dst), "sha256": sha256_file(dst)}

# --- 4. brc_asset_version.json (AndroidContent.cs contract) -----------------
abi = ""
if content_cs and os.path.isfile(content_cs):
    try:
        with open(content_cs, "r", encoding="utf-8", errors="replace") as fh:
            match = re.search(r'ExpectedShaderAbiVersion\s*=\s*"([^"]+)"', fh.read())
        if match:
            abi = match.group(1).strip()
    except OSError:
        abi = ""
if not abi:
    abi = entries[SHADER_BUNDLE]["sha256"][:16]
    print("  note: ExpectedShaderAbiVersion not parsed from %s; "
          "using common_game_shaders sha256 prefix %s" % (content_cs or "<none>", abi))

document = {
    "bundleCount": EXPECTED_BUNDLES,
    "externalBundleCount": copied,
    "commonGameShadersBundledInApk": bool(thin),
    "converterVersion": "build-from-gog",
    "shaderAbiVersion": abi,
    "bundles": dict(sorted(entries.items())),
    "languages": dict(sorted(lang_entries.items())),
}
version_path = os.path.join(assets_out, "brc_asset_version.json")
with open(version_path, "w", encoding="utf-8") as fh:
    json.dump(document, fh, indent=1, sort_keys=True)
    fh.write("\n")

# --- 5. <out-dir>/brc-android-assets.zip (STORED, one-tap SAF import) -------
if make_zip:
    tmp = zip_path + ".tmp"
    if os.path.exists(tmp):
        os.remove(tmp)
    zipped = 0
    with zipfile.ZipFile(tmp, "w", compression=zipfile.ZIP_STORED) as zf:
        for root, dirnames, filenames in os.walk(data_out):
            dirnames.sort()
            for fname in sorted(filenames):
                path = os.path.join(root, fname)
                arc = os.path.relpath(path, data_out).replace(os.sep, "/")
                zf.write(path, arc)
                zipped += 1
    os.replace(tmp, zip_path)
    print("  zipped %d file(s) -> %s (STORED / uncompressed)" % (zipped, zip_path))

print("  Assets/   : %d bundle file(s)%s (+ brc_asset_version.json)"
      % (copied,
         " (common_game_shaders is embedded in the APK)" if thin
         else " (including common_game_shaders)"))
print("  Languages/: %d .fods file(s)" % len(langs))
print("  stamp     : bundleCount=%d externalBundleCount=%d "
      "commonGameShadersBundledInApk=%s shaderAbiVersion=%s"
      % (document["bundleCount"], document["externalBundleCount"],
         str(document["commonGameShadersBundledInApk"]).lower(), abi))
PY

  if [[ $rc -ne 0 ]]; then
    die "packaging ready-to-import Android data failed (exit $rc)"
  fi

  [[ -f "$data_out/Assets/brc_asset_version.json" ]] \
    || die "packaging finished but $data_out/Assets/brc_asset_version.json is missing"
  [[ -d "$data_out/Languages" ]] \
    || die "packaging finished but $data_out/Languages is missing"
  if [[ $MAKE_ZIP -eq 1 ]]; then
    [[ -s "$zip_out" ]] || die "packaging finished but $zip_out is missing/empty"
    log_line "ready-to-import folder : $data_out"
    log_line "ready-to-import zip    : $zip_out ($(du -h "$zip_out" 2>/dev/null | cut -f1))"
  else
    log_line "ready-to-import folder : $data_out"
  fi
}

# ---------------------------------------------------------------------------
# Summaries
# ---------------------------------------------------------------------------
print_compile_only_summary() {
  printf '\n============================================================\n'
  printf 'SUCCESS — clean Android batchmode compile verified (compile-only)\n'
  printf '  elapsed     : %s\n' "$(fmt_dur "$((SECONDS - TOTAL_T0))")"
  printf '  project     : %s\n' "$UNITY_PROJECT"
  printf '  compile log : %s\n' "$LOGS_DIR/fix-windows-only-plugins.log"
  printf '  logs        : %s\n' "$LOGS_DIR"
  printf '============================================================\n'
}

print_build_summary() {
  local final_apk="$1"
  printf '\n============================================================\n'
  printf 'SUCCESS — %s APK build complete\n' "$LANE"
  printf '  elapsed     : %s\n' "$(fmt_dur "$((SECONDS - TOTAL_T0))")"
  printf '\n  Ready-to-use Android artifacts:\n'
  printf '    APK                     : %s (%s)\n' "$final_apk" "$(du -h "$final_apk" 2>/dev/null | cut -f1)"
  printf '    Ready-to-import folder  : %s\n' "$OUT_DIR/brc-android-data"
  if [[ $MAKE_ZIP -eq 1 ]]; then
    printf '    Ready-to-import ZIP     : %s (%s)\n' \
      "$OUT_DIR/brc-android-assets.zip" \
      "$(du -h "$OUT_DIR/brc-android-assets.zip" 2>/dev/null | cut -f1)"
  fi
  printf '\n  1. Install the APK:            adb install -r "%s"\n' "$final_apk"
  printf '  2. Copy the data folder or ZIP to the device.\n'
  printf '  3. Launch the game and pick it in the first-run setup screen\n'
  printf '     ("Import folder" or "Import ZIP") — no adb, no permissions.\n'
  printf '\n  bundles     : %s\n' "${BUNDLES_OUT:-$OUT_DIR/AndroidAssetBundles}"
  if [[ $EXPORT_DONOR_PACK -eq 1 ]]; then
    printf '  donor pack  : %s\n' "$OUT_DIR/brc-android-donor-pack.zip"
  fi
  printf '  project     : %s\n' "$UNITY_PROJECT"
  printf '  logs        : %s\n' "$LOGS_DIR"
  printf '============================================================\n'
}

# ===========================================================================
# Argument parsing
# ===========================================================================
while [[ $# -gt 0 ]]; do
  case "$1" in
    -h|--help)
      print_usage
      exit 0
      ;;
    --gog)
      [[ $# -ge 2 ]] || usage_error "--gog requires a directory argument"
      GOG_DIR="$2"
      shift 2
      ;;
    --gog=*)
      GOG_DIR="${1#*=}"
      shift
      ;;
    --work-dir)
      [[ $# -ge 2 ]] || usage_error "--work-dir requires a directory argument"
      WORK_DIR="$2"
      shift 2
      ;;
    --work-dir=*)
      WORK_DIR="${1#*=}"
      shift
      ;;
    --out-dir)
      [[ $# -ge 2 ]] || usage_error "--out-dir requires a directory argument"
      OUT_DIR="$2"
      shift 2
      ;;
    --out-dir=*)
      OUT_DIR="${1#*=}"
      shift
      ;;
    --export-dir)
      [[ $# -ge 2 ]] || usage_error "--export-dir requires a directory argument"
      EXPORT_DIR="$2"
      shift 2
      ;;
    --export-dir=*)
      EXPORT_DIR="${1#*=}"
      shift
      ;;
    --ripper)
      [[ $# -ge 2 ]] || usage_error "--ripper requires a binary path"
      RIPPER_ARG="$2"
      shift 2
      ;;
    --ripper=*)
      RIPPER_ARG="${1#*=}"
      shift
      ;;
    --unity)
      [[ $# -ge 2 ]] || usage_error "--unity requires a binary path"
      UNITY_ARG="$2"
      shift 2
      ;;
    --unity=*)
      UNITY_ARG="${1#*=}"
      shift
      ;;
    --repo-root)
      [[ $# -ge 2 ]] || usage_error "--repo-root requires a directory argument"
      REPO_ROOT_ARG="$2"
      shift 2
      ;;
    --repo-root=*)
      REPO_ROOT_ARG="${1#*=}"
      shift
      ;;
    --lane)
      [[ $# -ge 2 ]] || usage_error "--lane requires release, playtest or dev"
      LANE="$2"
      shift 2
      ;;
    --lane=*)
      LANE="${1#*=}"
      shift
      ;;
    --compile-only)
      COMPILE_ONLY=1
      shift
      ;;
    --skip-bundles)
      SKIP_BUNDLES=1
      shift
      ;;
    --export-donor-pack)
      EXPORT_DONOR_PACK=1
      shift
      ;;
    --no-zip)
      MAKE_ZIP=0
      shift
      ;;
    -*)
      usage_error "unknown option: $1"
      ;;
    *)
      # Positional GOG directory shorthand:
      #   ./build-from-gog.sh "/path/to/Bomb Rush Cyberfunk" [options]
      if [[ -n "$POSITIONAL_GOG" ]]; then
        usage_error "unexpected argument: $1 (only one positional GOG directory is allowed; pass --gog DIR for an explicit path)"
      fi
      POSITIONAL_GOG="$1"
      shift
      ;;
  esac
done

if [[ -n "$POSITIONAL_GOG" ]]; then
  if [[ -n "$GOG_DIR" ]]; then
    usage_error "got both a positional GOG directory and --gog DIR (pass only one)"
  fi
  GOG_DIR="$POSITIONAL_GOG"
fi

case "$LANE" in
  release|playtest|dev) ;;
  *) usage_error "invalid --lane '$LANE' (expected release, playtest, or dev)" ;;
esac

if [[ -z "$GOG_DIR" && -z "$EXPORT_DIR" ]]; then
  usage_error "--gog DIR is required unless --export-dir DIR is given"
fi

# ---------------------------------------------------------------------------
# Resolve inputs and tools before starting the long build
# ---------------------------------------------------------------------------
resolve_repo_root

if [[ -n "$EXPORT_DIR" ]]; then
  [[ -d "$EXPORT_DIR" ]] || die "--export-dir directory not found: $EXPORT_DIR"
  EXPORT_DIR="$(cd "$EXPORT_DIR" && pwd -P)"
  if [[ -d "$EXPORT_DIR/ExportedProject/Assets" && -d "$EXPORT_DIR/ExportedProject/ProjectSettings" ]]; then
    EXPORT_SRC="$EXPORT_DIR/ExportedProject"
  elif [[ -d "$EXPORT_DIR/Assets" && -d "$EXPORT_DIR/ProjectSettings" ]]; then
    EXPORT_SRC="$EXPORT_DIR"
  else
    die "--export-dir must point at an AssetRipper ExportedProject/ directory or its parent (Assets/ + ProjectSettings/ not found): $EXPORT_DIR"
  fi
else
  [[ -d "$GOG_DIR" ]] || die "GOG directory not found: $GOG_DIR"
  GOG_ABS="$(cd "$GOG_DIR" && pwd -P)"
  if [[ -d "$GOG_ABS/Bomb Rush Cyberfunk_Data" ]]; then
    GOG_DATA_DIR="$GOG_ABS/Bomb Rush Cyberfunk_Data"
  elif [[ "$(basename "$GOG_ABS")" == "Bomb Rush Cyberfunk_Data" ]]; then
    GOG_DATA_DIR="$GOG_ABS"
  elif [[ -d "$GOG_ABS/StreamingAssets" && ( -f "$GOG_ABS/globalgamemanagers" || -d "$GOG_ABS/Managed" ) ]]; then
    GOG_DATA_DIR="$GOG_ABS"
  else
    die "--gog must be the game root or its 'Bomb Rush Cyberfunk_Data' directory: $GOG_DIR"
  fi
  if [[ ! -d "$GOG_DATA_DIR/StreamingAssets/Assets" && ! -d "$GOG_DATA_DIR/Managed" ]]; then
    die "GOG data directory does not look like Bomb Rush Cyberfunk: $GOG_DATA_DIR"
  fi
fi

UNITY_BIN="$(detect_unity)" || exit 1
if [[ -z "$EXPORT_DIR" ]]; then
  RIPPER_BIN="$(detect_ripper)" || exit 1
  if ! command -v python3 >/dev/null 2>&1; then
    die "python3 is required for the AssetRipper export step"
  fi
fi
if ! command -v git >/dev/null 2>&1; then
  die "git is required to apply the Track B patches"
fi

WORK_DIR="$(ensure_abs_dir "$WORK_DIR")" || exit 1
OUT_DIR="$(ensure_abs_dir "$OUT_DIR")" || exit 1
UNITY_PROJECT="$WORK_DIR/unity-project"
LOGS_DIR="$WORK_DIR/logs"
mkdir -p "$LOGS_DIR" || die "cannot create logs directory: $LOGS_DIR"

# Optional OpenSSL 1.1 compat libs (some Linux hosts need them for Unity's Bee
# build frontend; harmless when absent).
if [[ -d "$SCRIPT_ROOT/tools/compat-lib" ]]; then
  export LD_LIBRARY_PATH="$SCRIPT_ROOT/tools/compat-lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi

printf 'Bomb Rush Cyberfunk — Android ARM64 build from GOG\n'
printf '  repo root    : %s\n' "$REPO_ROOT"
printf '  work dir     : %s\n' "$WORK_DIR"
printf '  out dir      : %s\n' "$OUT_DIR"
printf '  unity        : %s\n' "$UNITY_BIN"
printf '  lane         : %s\n' "$LANE"
if [[ -n "$EXPORT_DIR" ]]; then
  printf '  export dir   : %s\n' "$EXPORT_SRC"
else
  printf '  gog data     : %s\n' "$GOG_DATA_DIR"
  printf '  assetripper  : %s\n' "$RIPPER_BIN"
fi

# ===========================================================================
# Step 1 — AssetRipper export (or reuse --export-dir)
# ===========================================================================
if [[ -n "$EXPORT_DIR" ]]; then
  step_begin "1/8" "Prepare Unity project from --export-dir"
  if [[ "$EXPORT_SRC" == "$UNITY_PROJECT" ]]; then
    log_line "using existing export in place: $UNITY_PROJECT"
  else
    rm -rf "$UNITY_PROJECT"
    cp -a "$EXPORT_SRC" "$UNITY_PROJECT" || die "failed to copy export to $UNITY_PROJECT"
    log_line "copied export -> $UNITY_PROJECT"
  fi
  step_done
else
  step_begin "1/8" "Headless AssetRipper 2.0.0 export"
  log_line "GOG data : $GOG_DATA_DIR"
  log_line "ripper   : $RIPPER_BIN"
  log_line "log      : $LOGS_DIR/assetripper.log"
  run_assetripper_export
  step_done
fi

if [[ ! -d "$UNITY_PROJECT/Assets" || ! -d "$UNITY_PROJECT/ProjectSettings" ]]; then
  die "Unity project is incomplete after export (expected Assets/ + ProjectSettings/): $UNITY_PROJECT"
fi

# ===========================================================================
# Step 2 — Overlay clean-room unity/ tree
# ===========================================================================
step_begin "2/8" "Overlay clean-room unity/ tree"
overlay_clean_room_tree
prune_windows_streaming_assets
step_done

# ===========================================================================
# Step 3 — Apply Track B patches
# ===========================================================================
step_begin "3/8" "Apply Track B patches"
apply_track_b_patches
step_done

# ===========================================================================
# Step 4 — Unity compile gate
# ===========================================================================
step_begin "4/8" "Unity Android batchmode compile gate"
run_unity_method "Fix Windows-only plugin exclusions" \
  "FixWindowsOnlyPlugins.Apply" \
  "fix-windows-only-plugins.log" \
  "[BRC/Android][plugins] Done."
step_done

if [[ $COMPILE_ONLY -eq 1 ]]; then
  print_compile_only_summary
  exit 0
fi

# ===========================================================================
# Step 5 — Asset/shader pipeline + 86 AssetBundles (unless --skip-bundles)
# ===========================================================================
step_begin "5/8" "Asset/shader pipeline and 86 AssetBundle build"
if [[ $SKIP_BUNDLES -eq 1 ]]; then
  log_line "SKIP: --skip-bundles (asset/shader pipeline and bundle rebuild not run)"
  if [[ ! -d "$WORK_DIR/builds/AndroidAssetBundles" && -d "$OUT_DIR/AndroidAssetBundles" ]]; then
    mkdir -p "$WORK_DIR/builds"
    cp -a "$OUT_DIR/AndroidAssetBundles" "$WORK_DIR/builds/AndroidAssetBundles" \
      || die "failed to seed $WORK_DIR/builds/AndroidAssetBundles from $OUT_DIR/AndroidAssetBundles"
    log_line "seeded existing bundles from $OUT_DIR/AndroidAssetBundles"
  fi
  if [[ -d "$WORK_DIR/builds/AndroidAssetBundles" ]]; then
    BUNDLES_OUT="$WORK_DIR/builds/AndroidAssetBundles"
  elif [[ -d "$OUT_DIR/AndroidAssetBundles" ]]; then
    BUNDLES_OUT="$OUT_DIR/AndroidAssetBundles"
  fi
else
  run_unity_method "Deduplicate and verify bundle shaders" \
    "DeduplicateBundleShaders.DeduplicateAndVerify" \
    "deduplicate-bundle-shaders.log"
  run_unity_method "Migrate engine shaders" \
    "RepointEngineShaders.Migrate" \
    "repoint-engine-shaders.log"
  run_unity_method "Sync _BRC_EMISSION keywords" \
    "SyncEmissionKeywords.SyncAll" \
    "sync-emission-keywords.log"
  run_unity_method "Apply Android texture overrides" \
    "AndroidTextureOverrides.ApplyAll" \
    "android-texture-overrides.log"
  run_unity_method "Compress shadowmasks to ASTC" \
    "CompressShadowmasksAndroid.CompressAll" \
    "compress-shadowmasks.log"
  run_unity_method "Apply Android audio overrides" \
    "AndroidAudioOverrides.ApplyAll" \
    "android-audio-overrides.log"
  run_unity_method "Restore EasyDecal mesh readability" \
    "EasyDecalMeshReadability.Restore" \
    "easydecal-mesh-readability.log"
  run_unity_method "Optimize meshes" \
    "AndroidMeshOptimizer.Apply" \
    "android-mesh-optimizer.log"
  run_unity_method "Generate stage shader variants" \
    "GenerateStageShaderVariants.Generate" \
    "generate-stage-shader-variants.log"
  run_unity_method "Rebuild all 86 Android AssetBundles" \
    "BuildAndroidAssetBundles.RebuildAll" \
    "rebuild-android-assetbundles.log" \
    "VERIFIED: exact 86/86 match"

  BUNDLES_DIR="$WORK_DIR/builds/AndroidAssetBundles"
  [[ -d "$BUNDLES_DIR" ]] || die "bundle rebuild finished but $BUNDLES_DIR is missing (log: $LOGS_DIR/rebuild-android-assetbundles.log)"
  WORK_BUILDS_CANON="$(cd "$WORK_DIR/builds" && pwd -P)"
  OUT_CANON="$(cd "$OUT_DIR" && pwd -P)"
  if [[ "$WORK_BUILDS_CANON" != "$OUT_CANON" ]]; then
    rm -rf "$OUT_DIR/AndroidAssetBundles"
    cp -a "$BUNDLES_DIR" "$OUT_DIR/AndroidAssetBundles" \
      || die "failed to copy $BUNDLES_DIR to $OUT_DIR/AndroidAssetBundles"
    log_line "copied AndroidAssetBundles -> $OUT_DIR/AndroidAssetBundles"
  else
    log_line "AndroidAssetBundles already in out dir: $BUNDLES_DIR"
  fi
  BUNDLES_OUT="$OUT_DIR/AndroidAssetBundles"
fi
step_done

# ===========================================================================
# Step 6 — Optional donor pack export
# ===========================================================================
if [[ $EXPORT_DONOR_PACK -eq 1 ]]; then
  step_begin "6/8" "Export clean-room donor pack"
  run_donor_pack_export
  step_done
else
  step_skip "6/8" "donor pack export (pass --export-donor-pack to enable)"
fi

# ===========================================================================
# Step 7 — Build APK lane + copy outputs + apksigner verification
# ===========================================================================
step_begin "7/8" "Build $LANE APK and verify signature"

# The thin APK embeds common_game_shaders from <work-dir>/builds/AndroidAssetBundles.
if [[ -n "${BRC_SHADERS_BUNDLE:-}" ]]; then
  [[ -f "$BRC_SHADERS_BUNDLE" ]] || die "BRC_SHADERS_BUNDLE is set but not a file: $BRC_SHADERS_BUNDLE"
  log_line "shader bundle override (BRC_SHADERS_BUNDLE): $BRC_SHADERS_BUNDLE"
else
  if [[ ! -f "$WORK_DIR/builds/AndroidAssetBundles/common_game_shaders" ]]; then
    die "APK build needs $WORK_DIR/builds/AndroidAssetBundles/common_game_shaders (run without --skip-bundles, or stage existing bundles in <work-dir>/builds/AndroidAssetBundles or $OUT_DIR/AndroidAssetBundles)"
  fi
fi

if [[ "$LANE" == "release" ]]; then
  if [[ -z "${BRC_KEYSTORE_PATH:-}" && -z "${BRC_KEYSTORE_PASS:-}" && -z "${BRC_KEY_ALIAS:-}" && -z "${BRC_KEY_PASS:-}" ]]; then
    warn "release lane: BRC_KEYSTORE_* env vars are all unset — BuildReleaseApk will fall back to a debug-signed APK (loud warning in the build log)"
  else
    log_line "release lane: BRC_KEYSTORE_* environment will be used by BuildReleaseApk"
  fi
fi

case "$LANE" in
  release)
    APK_METHOD="BuildAndroidApk.BuildReleaseApk"
    APK_NAME="brc-release.apk"
    ;;
  playtest)
    APK_METHOD="BuildAndroidApk.BuildPlaytestApk"
    APK_NAME="brc-playtest.apk"
    ;;
  dev)
    APK_METHOD="BuildAndroidApk.BuildDevelopmentApk"
    APK_NAME="brc-dev.apk"
    ;;
esac

run_unity_method "Build $LANE APK" \
  "$APK_METHOD" \
  "build-apk-$LANE.log" \
  "APK OK:"

SRC_APK="$WORK_DIR/builds/$APK_NAME"
[[ -s "$SRC_APK" ]] || die "APK build reported success but output is missing/empty: $SRC_APK (log: $LOGS_DIR/build-apk-$LANE.log)"

WORK_BUILDS_CANON="$(cd "$WORK_DIR/builds" && pwd -P)"
OUT_CANON="$(cd "$OUT_DIR" && pwd -P)"
if [[ "$WORK_BUILDS_CANON" != "$OUT_CANON" ]]; then
  cp -f "$SRC_APK" "$OUT_DIR/$APK_NAME" || die "failed to copy APK to $OUT_DIR/$APK_NAME"
fi
FINAL_APK="$OUT_DIR/$APK_NAME"
[[ -s "$FINAL_APK" ]] || die "final APK missing or empty: $FINAL_APK"
log_line "APK: $FINAL_APK"

verify_apk_signature "$FINAL_APK"
step_done

# ===========================================================================
# Step 8 — Package the ready-to-import Android data (Assets/ + Languages/)
# ===========================================================================
step_begin "8/8" "Package ready-to-import Android data (folder + ZIP)"
package_android_data
step_done

print_build_summary "$FINAL_APK"
