#!/usr/bin/env bash
# -----------------------------------------------------------------------------
# D4-01: generate the permanent release signing keystore for the BRC Android
# port.
#
# The keystore is created OUTSIDE the repository (default:
# ~/.brc-android/brc-android-release.jks), chmod 600, and must be backed up in
# at least two secure offline locations. Losing it permanently prevents
# in-place upgrades for every existing install (Android refuses an APK signed
# by a different key).
#
# Usage:
#   ./scripts/generate-release-keystore.sh
#   ./scripts/generate-release-keystore.sh --keystore /secure/brc-release.jks
#
# Passwords:
#   Interactive prompts by default. For unattended use, export
#   BRC_KEYSTORE_PASS and BRC_KEY_PASS (the same variables BuildReleaseApk
#   reads). Note that Java 8's keytool has no -storepass:env support, so the
#   passwords are passed as process arguments for the duration of the keytool
#   run; run this on a trusted single-user machine.
#
# Unity's bundled OpenJDK (Java 8) is auto-detected when keytool is not on
# PATH. Override with KEYTOOL=/path/to/keytool or JAVA_HOME=...
# -----------------------------------------------------------------------------
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd -P)"

DEFAULT_KEYSTORE="$HOME/.brc-android/brc-android-release.jks"
KEYSTORE="$DEFAULT_KEYSTORE"
ALIAS="brc-android"
DNAME="CN=BRC Android Release, O=Bomb Rush Cyberfunk Android Port, C=US"
KEYSIZE=4096
VALIDITY=10000

die()  { echo "ERROR: $*" >&2; exit 1; }
note() { echo "  $*"; }

usage() {
  sed -n '2,25p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --keystore) KEYSTORE="${2:?--keystore needs a path}"; shift 2 ;;
    --alias)    ALIAS="${2:?--alias needs a value}";      shift 2 ;;
    --dn)       DNAME="${2:?--dn needs a value}";         shift 2 ;;
    --keysize)  KEYSIZE="${2:?--keysize needs a value}";  shift 2 ;;
    --validity) VALIDITY="${2:?--validity needs a value}"; shift 2 ;;
    -h|--help)  usage; exit 0 ;;
    *) die "unknown argument: $1 (try --help)" ;;
  esac
done

[[ "$KEYSIZE" =~ ^[0-9]+$ ]] || die "--keysize must be numeric"
[[ "$VALIDITY" =~ ^[0-9]+$ ]] || die "--validity must be numeric"
(( KEYSIZE >= 2048 )) || die "--keysize must be >= 2048 (4096 recommended)"
(( VALIDITY >= 1 )) || die "--validity must be >= 1 day"

# --- keytool discovery -------------------------------------------------------
find_keytool() {
  if [[ -n "${KEYTOOL:-}" ]]; then
    [[ -x "$KEYTOOL" ]] || die "KEYTOOL is set but not executable: $KEYTOOL"
    printf '%s\n' "$KEYTOOL"; return 0
  fi
  if [[ -n "${JAVA_HOME:-}" && -x "$JAVA_HOME/bin/keytool" ]]; then
    printf '%s\n' "$JAVA_HOME/bin/keytool"; return 0
  fi
  if command -v keytool >/dev/null 2>&1; then
    command -v keytool; return 0
  fi
  local candidate
  while IFS= read -r candidate; do
    if [[ -x "$candidate" ]]; then
      printf '%s\n' "$candidate"; return 0
    fi
  done < <(ls -1d "$HOME"/Unity/Hub/Editor/*/Editor/Data/PlaybackEngines/AndroidPlayer/OpenJDK/bin/keytool 2>/dev/null | sort -V -r)
  return 1
}

KT="$(find_keytool)" || die "keytool not found. Install a JDK or set KEYTOOL=/path/to/keytool (Unity's bundled OpenJDK is auto-detected)."

# --- path safety -------------------------------------------------------------
canonicalize() {
  local p="$1"
  if command -v realpath >/dev/null 2>&1; then
    realpath -m -- "$p"
  else
    local dir base
    dir="$(dirname "$p")"
    base="$(basename "$p")"
    mkdir -p "$dir"
    (cd "$dir" && printf '%s/%s\n' "$(pwd -P)" "$base")
  fi
}

KS_ABS="$(canonicalize "$KEYSTORE")"

case "$KS_ABS" in
  "$REPO_ROOT"|"$REPO_ROOT"/*)
    die "refusing to create the keystore inside the repository: $KS_ABS
Move it outside the workspace (default: $DEFAULT_KEYSTORE)." ;;
esac

if [[ -e "$KS_ABS" ]]; then
  die "keystore already exists: $KS_ABS
Refusing to overwrite a release signing key. Move/delete it manually only if
you are certain every existing install may become unupgradable."
fi

KS_DIR="$(dirname "$KS_ABS")"
mkdir -p "$KS_DIR"
chmod 700 "$KS_DIR" 2>/dev/null || true

# --- passwords ---------------------------------------------------------------
KS_PASS="${BRC_KEYSTORE_PASS:-}"
KEY_PASS="${BRC_KEY_PASS:-}"
if [[ -n "$KS_PASS" && -z "$KEY_PASS" ]]; then
  KEY_PASS="$KS_PASS"
fi

if [[ -n "$KS_PASS" && -n "$KEY_PASS" ]]; then
  echo "Using BRC_KEYSTORE_PASS / BRC_KEY_PASS from the environment."
else
  [[ -t 0 ]] || die "no TTY for password prompts; export BRC_KEYSTORE_PASS and BRC_KEY_PASS"
  read -r -s -p "New keystore password: " KS_PASS; echo
  read -r -s -p "Confirm keystore password: " KS_PASS_CONFIRM; echo
  [[ "$KS_PASS" == "$KS_PASS_CONFIRM" ]] || die "passwords do not match"
  read -r -s -p "Key password for '$ALIAS' (Enter = same as keystore): " KEY_PASS; echo
  [[ -n "$KEY_PASS" ]] || KEY_PASS="$KS_PASS"
fi

(( ${#KS_PASS} >= 6 ))  || die "keystore password must be at least 6 characters (keytool requirement)"
(( ${#KEY_PASS} >= 6 )) || die "key password must be at least 6 characters (keytool requirement)"
[[ "$KS_PASS" != "$KEY_PASS" || -n "$KS_PASS" ]] || die "empty password"

# JKS keeps the keystore and key passwords independent (PKCS12 forces them to
# be equal). Unity 2021.3 and apksigner both accept JKS.
umask 077
echo "Generating release keystore:"
note "keytool:  $KT"
note "keystore: $KS_ABS"
note "alias:    $ALIAS"
note "key:      RSA $KEYSIZE bits, validity $VALIDITY days"
note "DN:       $DNAME"

if ! "$KT" -genkeypair -v \
      -keystore "$KS_ABS" \
      -storetype JKS \
      -alias "$ALIAS" \
      -keyalg RSA \
      -keysize "$KEYSIZE" \
      -validity "$VALIDITY" \
      -dname "$DNAME" \
      -storepass "$KS_PASS" \
      -keypass "$KEY_PASS"; then
  die "keytool failed; no keystore was created (or it is incomplete — delete it before retrying)"
fi

chmod 600 "$KS_ABS"

# --- verification ------------------------------------------------------------
FP="$("$KT" -list -v -keystore "$KS_ABS" -storepass "$KS_PASS" 2>/dev/null \
      | awk -F': ' '/SHA256:/{print $2; exit}')"
OWNER="$("$KT" -list -v -keystore "$KS_ABS" -storepass "$KS_PASS" 2>/dev/null \
      | awk -F': ' '/^Owner:/{print $2; exit}')"

cat <<EOF

Release keystore created and verified:
  path:    $KS_ABS
  alias:   $ALIAS
  owner:   ${OWNER:-unknown}
  SHA-256: ${FP:-unknown}

NEXT STEPS
----------
1. Back up the keystore AND both passwords in at least two secure offline
   locations. Losing this key permanently prevents in-place upgrades.

2. Build a release-signed APK (do not echo the passwords into shell history):

     export BRC_KEYSTORE_PATH="$KS_ABS"
     export BRC_KEY_ALIAS="$ALIAS"
     read -r -s -p "Keystore password: " BRC_KEYSTORE_PASS; export BRC_KEYSTORE_PASS
     read -r -s -p "Key password: "      BRC_KEY_PASS;      export BRC_KEY_PASS

     UNITY_EDITOR="\$HOME/Unity/Hub/Editor/2021.3.27f1/Editor/Unity"
     "\$UNITY_EDITOR" -batchmode -nographics -quit \\
       -projectPath unity-project -buildTarget Android \\
       -executeMethod BuildAndroidApk.BuildReleaseApk \\
       -logFile logs/unity-release-build.log

   Output: builds/brc-release.apk

3. Verify the signature (Java lives inside Unity's Android module):

     export JAVA_HOME="\$(dirname "\$(dirname "$KT")")"
     "\$(find ~/Unity/Hub/Editor/2021.3.27f1/Editor/Data/PlaybackEngines/AndroidPlayer/SDK/build-tools \\
        -name apksigner | sort -V | tail -1)" \\
       verify --print-certs builds/brc-release.apk

   The signer DN must match the owner above and must NOT be "CN=Android Debug".

4. First release-signed install over a debug-signed build requires a full
   uninstall (Android rejects a signature change). Back up SaveData/ first and
   re-import the ~1 GB Assets/ folder via the in-app SAF importer (D4-02).
   Every same-key release after that upgrades in place.
EOF
