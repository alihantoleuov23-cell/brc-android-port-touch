#!/usr/bin/env bash
# Launch the AssetRipper 2.0.0 Web UI to export a pristine Unity project from
# your own legally owned, DRM-free GOG Windows copy of Bomb Rush Cyberfunk.
#
# Usage:
#   ./scripts/run-assetripper.sh                            # port 5050
#   ./scripts/run-assetripper.sh --gog "/path/to/Bomb Rush Cyberfunk"
#   ./scripts/run-assetripper.sh --port 6060
#
# The binary is auto-detected from $BRC_ASSETRIPPER, then
# $ROOT_DIR/tools/assetripper/AssetRipper.GUI.Free, then PATH. Download
# AssetRipper 2.0.0 from https://github.com/AssetRipper/AssetRipper/releases.
#
# For a fully headless export (AssetRipper HTTP API -> clean-room overlay ->
# patches -> Unity Android build -> apksigner) use scripts/build-from-gog.sh.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PORT=5050
GOG_DIR=""

usage() {
  sed -n '2,15p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --gog)    GOG_DIR="${2:?--gog needs a path}"; shift 2 ;;
    --gog=*)  GOG_DIR="${1#--gog=}"; shift ;;
    --port)   PORT="${2:?--port needs a number}"; shift 2 ;;
    --port=*) PORT="${1#--port=}"; shift ;;
    -h|--help) usage; exit 0 ;;
    *)
      if [[ "$1" =~ ^[0-9]+$ ]]; then
        PORT="$1"; shift
      else
        echo "error: unknown argument '$1' (try --help)" >&2
        exit 2
      fi
      ;;
  esac
done

# --- locate AssetRipper ------------------------------------------------------
find_ripper() {
  if [[ -n "${BRC_ASSETRIPPER:-}" ]]; then
    if [[ -x "$BRC_ASSETRIPPER" ]]; then
      printf '%s\n' "$BRC_ASSETRIPPER"
      return 0
    fi
    echo "ERROR: BRC_ASSETRIPPER is set but not executable: $BRC_ASSETRIPPER" >&2
    return 1
  fi
  local candidate="$ROOT_DIR/tools/assetripper/AssetRipper.GUI.Free"
  if [[ -x "$candidate" ]]; then
    printf '%s\n' "$candidate"
    return 0
  fi
  if command -v AssetRipper.GUI.Free >/dev/null 2>&1; then
    command -v AssetRipper.GUI.Free
    return 0
  fi
  return 1
}

if ! RIPPER_BIN="$(find_ripper)"; then
  cat >&2 <<EOF
ERROR: AssetRipper.GUI.Free was not found.

  Set BRC_ASSETRIPPER=/path/to/AssetRipper.GUI.Free, place the binary at
  $ROOT_DIR/tools/assetripper/AssetRipper.GUI.Free,
  or add AssetRipper.GUI.Free to PATH.

  AssetRipper 2.0.0: https://github.com/AssetRipper/AssetRipper/releases
EOF
  exit 1
fi

# --- resolve the GOG data directory (only used for the printed hint) --------
if [[ -n "$GOG_DIR" ]]; then
  if [[ "$(basename "$GOG_DIR")" == "Bomb Rush Cyberfunk_Data" ]]; then
    GOG_DATA_HINT="$GOG_DIR"
  elif [[ -d "$GOG_DIR/Bomb Rush Cyberfunk_Data" ]]; then
    GOG_DATA_HINT="$GOG_DIR/Bomb Rush Cyberfunk_Data"
  else
    GOG_DATA_HINT="$GOG_DIR"
  fi
else
  GOG_DATA_HINT="<path-to-GOG>/Bomb Rush Cyberfunk_Data"
fi

mkdir -p "$ROOT_DIR/logs" "$ROOT_DIR/exports/assetripper-out"

cat <<EOF
========================================================================
Starting AssetRipper 2.0.0 Web UI on http://127.0.0.1:${PORT}
Binary:   $RIPPER_BIN
Log file: $ROOT_DIR/logs/assetripper.log
========================================================================

Full Unity Project Export:
  1. Settings / Configuration:
     - Script Content Level:      Level 2 (Full decompiled scripts)
     - C# Language Version:       C# 9.0 (Unity 2021.3.27f1)
     - Bundled Assets Export:     GroupByBundleName (CRITICAL for 86 bundles)
     - Texture Export Format:     PNG
     - Audio Export Format:       Default
     - Shader Export Mode:        Dummy Shader (Free 2.0.0)

  2. File -> Open Folder:
     Select: $GOG_DATA_HINT
     (Verify StreamingAssets/Assets shows all 86 bundles in the loaded tree;
      if not, click File -> Reset and open the parent game folder instead.)

  3. Export -> Export All Files (Export Unity Project):
     Destination: $ROOT_DIR/exports/assetripper-out

AFTER CLOSING ASSETRIPPER (Ctrl+C here), flatten ExportedProject into unity-project/:
  rm -rf "$ROOT_DIR/unity-project"
  mv "$ROOT_DIR/exports/assetripper-out/ExportedProject" "$ROOT_DIR/unity-project"

Headless alternative: scripts/build-from-gog.sh runs the AssetRipper export,
the clean-room overlay, the Track B patches and the Unity Android build (plus
an optional apksigner check) in one command — see docs/BUILDING.md.
EOF

exec "$RIPPER_BIN" --port "$PORT" --log-path "$ROOT_DIR/logs/assetripper.log"
