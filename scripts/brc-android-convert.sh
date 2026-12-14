#!/usr/bin/env bash
# Launch the Unity-free GOG -> Android AssetBundle converter.
#
#   scripts/brc-android-convert.sh --check-only --gog "/games/Bomb Rush Cyberfunk"
#   scripts/brc-android-convert.sh --gog ... --out builds/converted --verify
#   scripts/brc-android-convert.sh --export-donor-pack brc-android-donor-pack.zip \
#       --android-donor-dir builds/AndroidAssetBundles
#
# The converter needs Python 3.11+ and five pinned packages (UnityPy, Pillow,
# astc-encoder-py, lz4, texture2ddecoder). Install them into your environment
# with:
#   python3 -m pip install -r tools/brc-android-convert/requirements.txt
# or use run-converter.sh from the Release zip, which creates its own .venv.
# No Unity Editor is required.
#
# Environment:
#   BRC_PYTHON             interpreter to use (overrides the workspace venv / python3)
#   BRC_DONOR_PACK         compact donor pack .zip (≈5.5 MB); forwarded as
#                          --donor-pack unless one is already on the command line
#   BRC_ANDROID_DONOR_DIR  local Unity dev rig (builds/AndroidAssetBundles);
#                          forwarded as --android-donor-dir
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PKG_NAME="brc-android-convert"
PKG_DIR="$REPO_ROOT/tools/$PKG_NAME"

# 1. Prefer an explicitly provided interpreter, then the workspace venv, then
#    whatever python3 is on PATH.
if [[ -n "${BRC_PYTHON:-}" ]]; then
  PY="$BRC_PYTHON"
elif [[ -x "$REPO_ROOT/tools/shader-venv/bin/python" ]]; then
  PY="$REPO_ROOT/tools/shader-venv/bin/python"
elif command -v python3 >/dev/null 2>&1; then
  PY="$(command -v python3)"
else
  echo "error: no python interpreter found (set BRC_PYTHON)" >&2
  exit 2
fi

if [[ ! -f "$PKG_DIR/__main__.py" ]]; then
  echo "error: converter package not found at $PKG_DIR" >&2
  exit 2
fi

# 2. Fail fast with an actionable hint instead of a ModuleNotFoundError: the
#    converter imports UnityPy/Pillow/astc-encoder/lz4/texture2ddecoder at boot.
if ! "$PY" -c 'import sys; sys.exit(0 if sys.version_info >= (3, 11) else 1)' >/dev/null 2>&1; then
  echo "error: Python 3.11+ is required (set BRC_PYTHON to a python3.11+ interpreter)." >&2
  exit 2
fi
if ! "$PY" -c 'import importlib.util as u, sys; sys.exit(0 if all(u.find_spec(m) for m in ("UnityPy", "PIL", "astc_encoder", "lz4", "texture2ddecoder")) else 1)' >/dev/null 2>&1; then
  echo "error: missing converter dependencies (UnityPy, Pillow, astc-encoder-py, lz4, texture2ddecoder)." >&2
  echo "       install them with:  $PY -m pip install -r \"$PKG_DIR/requirements.txt\"" >&2
  echo "       or use run-converter.sh from the brc-android-convert Release zip (creates its own .venv)." >&2
  exit 2
fi

# 3. Make the hyphenated package importable: module names are arbitrary strings
#    to the import system, so `-m "brc-android-convert"` works with tools/ on
#    PYTHONPATH.
export PYTHONPATH="$REPO_ROOT/tools${PYTHONPATH:+:$PYTHONPATH}"
export PYTHONUNBUFFERED=1

# 4. Forward the workspace environment variables as CLI defaults (an explicit
#    flag on the command line always wins).
ARGS=("$@")
has_flag() {
  local needle="$1" arg
  for arg in "${ARGS[@]}"; do
    case "$arg" in
      "$needle"|"$needle"=*) return 0 ;;
    esac
  done
  return 1
}
if [[ -n "${BRC_DONOR_PACK:-}" ]] \
   && ! has_flag --donor-pack && ! has_flag --export-donor-pack && ! has_flag --check-only; then
  ARGS+=(--donor-pack "$BRC_DONOR_PACK")
fi
if [[ -n "${BRC_ANDROID_DONOR_DIR:-}" ]] \
   && ! has_flag --android-donor-dir && ! has_flag --shaders-bundle && ! has_flag --check-only; then
  ARGS+=(--android-donor-dir "$BRC_ANDROID_DONOR_DIR")
fi

exec "$PY" -m "$PKG_NAME" "${ARGS[@]}"
