#!/usr/bin/env bash
# Decompile the managed game assemblies with ilspycmd into a read-only C#
# reference under decompiled/, and emit docs/inventory.txt.
#
# Usage:
#   ./scripts/decompile-managed.sh [GOG install root or Bomb Rush Cyberfunk_Data]
#
# The path defaults to ./Bomb Rush Cyberfunk_Data (this repo's own GOG export
# location). The GOG install is only ever read, never modified.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

GOG_ARG="${1:-}"
if [[ -z "$GOG_ARG" ]]; then
  GOG_DATA_DIR="$ROOT_DIR/Bomb Rush Cyberfunk_Data"
elif [[ "$(basename "$GOG_ARG")" == "Bomb Rush Cyberfunk_Data" ]]; then
  GOG_DATA_DIR="$GOG_ARG"
elif [[ -d "$GOG_ARG/Bomb Rush Cyberfunk_Data" ]]; then
  GOG_DATA_DIR="$GOG_ARG/Bomb Rush Cyberfunk_Data"
else
  GOG_DATA_DIR="$GOG_ARG"
fi

MANAGED_DIR="$GOG_DATA_DIR/Managed"
BUNDLES_DIR="$GOG_DATA_DIR/StreamingAssets/Assets"
OUT_DIR="$ROOT_DIR/decompiled"
DOCS_DIR="$ROOT_DIR/docs"

export DOTNET_ROOT="$HOME/.dotnet"
export PATH="$HOME/.dotnet:$HOME/.dotnet/tools:$PATH"

if ! command -v ilspycmd >/dev/null 2>&1; then
  echo "ERROR: ilspycmd not found. Expected at $HOME/.dotnet/tools/ilspycmd" >&2
  exit 1
fi

if [[ ! -d "$MANAGED_DIR" ]]; then
  echo "ERROR: Managed directory not found: $MANAGED_DIR" >&2
  exit 1
fi

mkdir -p "$OUT_DIR" "$DOCS_DIR"

decompile_dll() {
  local dll_name="$1"
  local target_name="${dll_name%.dll}"
  local dll_path="$MANAGED_DIR/$dll_name"
  local dest="$OUT_DIR/$target_name"

  if [[ ! -f "$dll_path" ]]; then
    echo "Skipping missing assembly: $dll_name"
    return
  fi

  echo "==> Decompiling $dll_name -> decompiled/$target_name/"
  rm -rf "$dest"
  mkdir -p "$dest"
  ilspycmd -p -r "$MANAGED_DIR" -o "$dest" "$dll_path"
}

# Core game assemblies (clean C# ground-truth reference)
decompile_dll "Assembly-CSharp.dll"
decompile_dll "Assembly-CSharp-firstpass.dll"

# Generate inventory of Managed DLLs, Plugins, and all 86 AssetBundles
INVENTORY="$DOCS_DIR/inventory.txt"
{
  echo "# Bomb Rush Cyberfunk — Local Build Inventory"
  echo "Generated: $(date -Is)"
  echo "Unity Version: $(strings -n 6 "$GOG_DATA_DIR/globalgamemanagers" | head -n 1)"
  echo ""
  echo "## Native Plugins ($GOG_DATA_DIR/Plugins/x86_64)"
  ls -lh "$GOG_DATA_DIR/Plugins/x86_64" || true
  echo ""
  echo "## Managed Assemblies ($GOG_DATA_DIR/Managed)"
  ls -lh "$MANAGED_DIR"
  echo ""
  echo "## AssetBundles ($GOG_DATA_DIR/StreamingAssets/Assets)"
  echo "Total files: $(ls -1 "$BUNDLES_DIR" | grep -v '\.manifest$' | grep -v '^StandaloneWindows64$' | wc -l)"
  ls -lh "$BUNDLES_DIR"
  echo ""
  echo "## Languages ($GOG_DATA_DIR/StreamingAssets/Languages)"
  find "$GOG_DATA_DIR/StreamingAssets/Languages" -maxdepth 3 -ls || true
} > "$INVENTORY"

echo ""
echo "Done!"
echo "  Decompiled C# reference: $OUT_DIR/"
echo "  Build inventory report:  $INVENTORY"
echo ""
echo "Next step: export the Unity project with AssetRipper (scripts/run-assetripper.sh),"
echo "or run scripts/build-from-gog.sh for the full headless build chain."
