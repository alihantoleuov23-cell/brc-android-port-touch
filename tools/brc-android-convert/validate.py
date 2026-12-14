"""D2-01 -- GOG install validator + incremental work cache.

Accepts *both* supported GOG builds as first-class citizens:

======  ==================  ==============================
Build   Engine              Notes
======  ==================  ==============================
1.0.19975  2021.3.27f1     matches the shipped Android player exactly
1.0.20385  2021.3.20f1     same bundle layout / CAB names / shader set
======  ==================  ==============================

The validator never mutates the GOG install.  It answers three questions:

1. are all 86 canonical AssetBundle files present?
2. are all 9 ``.fods`` localisation documents present?
3. which GOG build / Unity engine version is this, and is it supported?
"""

from __future__ import annotations

import dataclasses
import hashlib
import json
import os
import struct
import sys
from typing import Dict, List, Optional, Tuple

# ---------------------------------------------------------------------------
# Canonical data (embedded so the converter is fully self-contained)
# ---------------------------------------------------------------------------

#: The 86 AssetBundle names the Android player asks for at runtime.  Order is
#: irrelevant; the set must match ``Assets/Resources/AndroidPort/
#: assetbundle_manifest.txt``.
CANONICAL_BUNDLES: Tuple[str, ...] = (
    "character_animation",
    "characters",
    "city_assets",
    "common_assets",
    "common_game_shaders",
    "core",
    "coreassets",
    "credits",
    "credits_movie",
    "downhill",
    "downhill_assets",
    "downhill_buildable_assets",
    "downhill_combined_meshes",
    "downhill_sequences",
    "downhill_skybox",
    "enemies",
    "enemy_animation",
    "finalboss_animation",
    "finalboss_assets",
    "graffiti",
    "hideout",
    "hideout_assets",
    "hideout_buildable_assets",
    "hideout_combined_meshes",
    "hideout_pyramid_skybox",
    "hideout_sequences",
    "in_game_assets",
    "intro",
    "intro_assets",
    "japanese_fonts",
    "mainmenu",
    "mall",
    "mall_assets",
    "mall_buildable_assets",
    "mall_combined_meshes",
    "mall_sequences",
    "minimap",
    "mocap_animation",
    "mocap_animation_two",
    "music",
    "newsfx",
    "osaka",
    "osaka_assets",
    "osaka_buildable_assets",
    "osaka_combined_meshes",
    "osaka_sequences",
    "osaka_skybox",
    "playeranimation",
    "prelude",
    "prelude_assets",
    "prelude_buildable_assets",
    "prelude_combined_meshes",
    "prelude_sequences",
    "pyramid",
    "pyramid_assets",
    "pyramid_buildable_assets",
    "pyramid_combined_meshes",
    "pyramid_sequences",
    "pyramid_skybox",
    "sfx",
    "sfx_ambience",
    "sfx_ambience_story",
    "sfx_story",
    "square",
    "square_assets",
    "square_buildable_assets",
    "square_combined_meshes",
    "square_sequences",
    "square_skybox",
    "stable_fonts",
    "stable_fonts_extended",
    "storyanimation",
    "tower",
    "tower_assets",
    "tower_buildable_assets",
    "tower_combined_meshes",
    "tower_sequences",
    "tower_skyboxes",
    "user_interface",
    "voices_dialogue",
    "voices_group1_tryce_devil_shine_chief",
    "voices_group2_futurism_irene_flesh_coil",
    "voices_group3_bel_shine_rave_mesh",
    "voices_group4_red_felix_faux_dj",
    "voices_group5_vinyl_solace_franks_medusa",
    "voices_group6_dotexe_dotexeboss",
)

#: Localisation documents shipped in ``StreamingAssets/Languages``.
CANONICAL_LANGUAGES: Tuple[str, ...] = (
    "Dutch",
    "English",
    "French",
    "German",
    "Italian",
    "Japanese",
    "Portuguese",
    "Russian",
    "Spanish",
)

#: GOG build -> (engine version, human label).  Both are supported.
SUPPORTED_BUILDS: Dict[str, Dict[str, str]] = {
    "1.0.19975": {
        "engine": "2021.3.27f1",
        "label": "GOG 1.0.19975 (matches the Android player engine)",
    },
    "1.0.20385": {
        "engine": "2021.3.20f1",
        "label": "GOG 1.0.20385 (newer patch, same bundle ABI)",
    },
}

#: ``goggame-*.info`` ``buildId`` -> GOG build.  Corroborating signal only: the
#: Unity engine version is the authoritative discriminator for this title.
KNOWN_BUILD_IDS: Dict[str, str] = {
    "57009696585002193": "1.0.19975",
    "57209940578100207": "1.0.20385",
}

#: Engine versions we have verified to produce a byte-compatible layout.
SUPPORTED_ENGINES: Tuple[str, ...] = ("2021.3.27f1", "2021.3.20f1")

CACHE_FILENAME = ".brc_convert_cache.json"
_BUNDLE_SUFFIXES = (".manifest", ".meta", ".unity3d")

#: Engine version of the Android player we target.  Bundles are re-stamped with
#: this so the shipped 2021.3.27f1 player does not log a cross-version warning.
TARGET_ENGINE_VERSION = "2021.3.27f1"


# ---------------------------------------------------------------------------
# Path resolution
# ---------------------------------------------------------------------------


def resolve_data_dir(gog: str) -> str:
    """Return the ``*_Data`` directory for either a game root or a data dir."""
    gog = os.path.abspath(gog)
    if os.path.isdir(os.path.join(gog, "StreamingAssets")):
        return gog
    candidate = os.path.join(gog, "Bomb Rush Cyberfunk_Data")
    if os.path.isdir(os.path.join(candidate, "StreamingAssets")):
        return candidate
    # last resort: any single *_Data sibling that has StreamingAssets
    if os.path.isdir(gog):
        for entry in sorted(os.listdir(gog)):
            sub = os.path.join(gog, entry)
            if entry.endswith("_Data") and os.path.isdir(os.path.join(sub, "StreamingAssets")):
                return sub
    raise FileNotFoundError(
        f"could not locate 'Bomb Rush Cyberfunk_Data/StreamingAssets' under {gog!r}"
    )


def resolve_paths(gog: str) -> Dict[str, str]:
    data_dir = resolve_data_dir(gog)
    streaming = os.path.join(data_dir, "StreamingAssets")
    return {
        "game_root": os.path.dirname(data_dir),
        "data_dir": data_dir,
        "streaming": streaming,
        "assets_dir": os.path.join(streaming, "Assets"),
        "languages_dir": os.path.join(streaming, "Languages"),
        "ggm": os.path.join(data_dir, "globalgamemanagers"),
    }


# ---------------------------------------------------------------------------
# Build / engine detection
# ---------------------------------------------------------------------------


def _read_cstring(buf: bytes, offset: int, limit: int = 256) -> str:
    end = buf.find(b"\x00", offset, offset + limit)
    if end < 0:
        end = offset + limit
    return buf[offset:end].decode("utf-8", "replace")


def detect_engine_version(paths: Dict[str, str]) -> Tuple[Optional[str], Optional[str]]:
    """Parse ``globalgamemanagers`` and return ``(engine_version, unity_revision)``.

    Unity writes a standard ``SerializedFile`` header:
    ``signature(4) version(4) data_offset(4) file_size(4) ... unity_version\\0``.
    """
    ggm = paths.get("ggm")
    if not ggm or not os.path.isfile(ggm):
        return None, None
    try:
        with open(ggm, "rb") as fh:
            head = fh.read(4096)
    except OSError:
        return None, None
    if len(head) < 48:
        return None, None
    version = struct.unpack(">i", head[8:12])[0]
    # endianness flag only exists for header version >= 9
    if version >= 9:
        endian = ">" if head[16] else "<"
    else:
        endian = ">"
    try:
        if version >= 22:
            offset = 48
        elif version >= 9:
            offset = 20
        else:
            offset = 16
        text = _read_cstring(head, offset, 64)
    except Exception:  # pragma: no cover - defensive
        return None, None
    del endian
    if not text or not text[0].isdigit():
        return None, None
    return text, None


def read_goggame_info(game_root: str) -> Dict[str, str]:
    """Best-effort parse of ``goggame-*.info`` (brand/build id, never the game version).

    The ``version`` field of that document is the *GOG info schema* version (1),
    not the game version, so it is deliberately ignored.
    """
    out: Dict[str, str] = {}
    try:
        names = [n for n in os.listdir(game_root) if n.startswith("goggame-") and n.endswith(".info")]
    except OSError:
        return out
    for name in names:
        path = os.path.join(game_root, name)
        try:
            with open(path, "r", encoding="utf-8", errors="replace") as fh:
                raw = fh.read(200000)
        except OSError:
            continue
        try:
            data = json.loads(raw)
        except Exception:
            continue
        if isinstance(data, dict):
            for key in ("buildId", "gameId", "name"):
                if key in data and isinstance(data[key], (str, int)):
                    out[key] = str(data[key])
    return out


def detect_build(paths: Dict[str, str], engine: Optional[str]) -> Tuple[str, str]:
    """Return ``(game_version, confidence)``; ``game_version`` may be ``unknown``."""
    info = read_goggame_info(paths["game_root"])
    build_id = info.get("buildId", "")
    if build_id in KNOWN_BUILD_IDS:
        return KNOWN_BUILD_IDS[build_id], "gog buildId"
    # The engine version is build-unique for this title and is the primary key.
    if engine:
        for build, meta in SUPPORTED_BUILDS.items():
            if meta["engine"] == engine:
                return build, "engine version"
        if engine.startswith("2021.3."):
            # Unknown patch inside a known-good minor -> still convertible, warn.
            return "unknown", "engine version"
    return "unknown", "unknown"


# ---------------------------------------------------------------------------
# Validation report
# ---------------------------------------------------------------------------


@dataclasses.dataclass
class ValidationReport:
    gog: str
    data_dir: str
    assets_dir: str
    languages_dir: str
    game_version: str
    game_version_confidence: str
    engine_version: Optional[str]
    build_label: str
    bundles_found: List[str]
    bundles_missing: List[str]
    bundles_extra: List[str]
    languages_found: List[str]
    languages_missing: List[str]
    errors: List[str]
    warnings: List[str]

    @property
    def ok(self) -> bool:
        return not self.errors

    # -- rendering ---------------------------------------------------------

    def render(self) -> str:
        lines: List[str] = []
        lines.append("BRC Android converter -- D2-01 GOG validation")
        lines.append("=" * 68)
        lines.append(f"  Game root      : {self.gog}")
        lines.append(f"  Data dir       : {self.data_dir}")
        lines.append(f"  Assets dir     : {self.assets_dir}")
        lines.append(f"  Languages dir  : {self.languages_dir}")
        lines.append(f"  GOG build      : {self.game_version}  ({self.game_version_confidence})")
        lines.append(f"  Engine version : {self.engine_version or 'unknown'}")
        lines.append(f"  Build label    : {self.build_label}")
        lines.append("")
        lines.append(
            f"  Bundles        : {len(self.bundles_found)}/{len(CANONICAL_BUNDLES)} present"
            + (f", {len(self.bundles_missing)} MISSING" if self.bundles_missing else "")
        )
        lines.append(
            f"  Languages      : {len(self.languages_found)}/{len(CANONICAL_LANGUAGES)} present"
            + (f", {len(self.languages_missing)} MISSING" if self.languages_missing else "")
        )
        if self.bundles_extra:
            lines.append(
                f"  Extra bundles  : {', '.join(self.bundles_extra)} (ignored, they are not part of the 86)"
            )
        for warn in self.warnings:
            lines.append(f"  WARN  {warn}")
        for err in self.errors:
            lines.append(f"  ERROR {err}")
        lines.append("")
        lines.append("  RESULT: " + ("OK -- source is convertible" if self.ok else "FAILED"))
        return "\n".join(lines)


def _looks_like_bundle(path: str) -> bool:
    if not os.path.isfile(path):
        return False
    for suffix in _BUNDLE_SUFFIXES:
        if path.endswith(suffix):
            return False
    try:
        with open(path, "rb") as fh:
            return fh.read(8) in (b"UnityFS\x00", b"UnityWeb", b"UnityRaw")
    except OSError:
        return False


def validate(gog: str, check_headers: bool = True) -> ValidationReport:
    """Validate a GOG install and return a report (never raises for bad data)."""
    errors: List[str] = []
    warnings: List[str] = []
    try:
        paths = resolve_paths(gog)
    except FileNotFoundError as exc:
        return ValidationReport(
            gog=os.path.abspath(gog),
            data_dir="",
            assets_dir="",
            languages_dir="",
            game_version="unknown",
            game_version_confidence="none",
            engine_version=None,
            build_label="unsupported",
            bundles_found=[],
            bundles_missing=list(CANONICAL_BUNDLES),
            bundles_extra=[],
            languages_found=[],
            languages_missing=list(CANONICAL_LANGUAGES),
            errors=[str(exc)],
            warnings=[],
        )

    assets_dir = paths["assets_dir"]
    languages_dir = paths["languages_dir"]
    if not os.path.isdir(assets_dir):
        errors.append(f"missing directory: {assets_dir}")

    present: List[str] = []
    missing: List[str] = []
    for name in CANONICAL_BUNDLES:
        path = os.path.join(assets_dir, name)
        if os.path.isfile(path):
            present.append(name)
            if check_headers and os.path.getsize(path) < 64:
                warnings.append(f"bundle {name!r} is suspiciously small ({os.path.getsize(path)} B)")
        else:
            missing.append(name)
    if missing:
        errors.append(
            f"{len(missing)} canonical AssetBundle(s) missing from StreamingAssets/Assets: "
            + ", ".join(missing[:8])
            + (" ..." if len(missing) > 8 else "")
        )

    extra: List[str] = []
    if os.path.isdir(assets_dir):
        for entry in sorted(os.listdir(assets_dir)):
            path = os.path.join(assets_dir, entry)
            if not os.path.isfile(path) or entry in CANONICAL_BUNDLES:
                continue
            if entry.endswith(_BUNDLE_SUFFIXES):
                continue
            if entry.startswith("."):
                continue
            extra.append(entry)

    lang_found: List[str] = []
    lang_missing: List[str] = []
    for lang in CANONICAL_LANGUAGES:
        path = os.path.join(languages_dir, f"{lang}.fods")
        if os.path.isfile(path) and os.path.getsize(path) > 0:
            lang_found.append(lang)
        else:
            lang_missing.append(lang)
    if lang_missing:
        errors.append(
            f"{len(lang_missing)} localisation document(s) missing from StreamingAssets/Languages: "
            + ", ".join(f"{x}.fods" for x in lang_missing)
        )

    engine, _revision = detect_engine_version(paths)
    game_version, confidence = detect_build(paths, engine)
    if game_version in SUPPORTED_BUILDS:
        build_label = SUPPORTED_BUILDS[game_version]["label"]
    elif engine in SUPPORTED_ENGINES:
        build_label = f"unlisted GOG patch on supported engine {engine}"
        warnings.append(
            f"GOG build not positively identified (engine {engine}); proceeding as a supported source"
        )
    else:
        build_label = f"unsupported (engine {engine or 'unknown'})"
        errors.append(
            f"unsupported Unity engine version {engine or 'unknown'!r}; "
            f"expected one of {', '.join(SUPPORTED_ENGINES)}"
        )

    return ValidationReport(
        gog=paths["game_root"],
        data_dir=paths["data_dir"],
        assets_dir=assets_dir,
        languages_dir=languages_dir,
        game_version=game_version,
        game_version_confidence=confidence,
        engine_version=engine,
        build_label=build_label,
        bundles_found=present,
        bundles_missing=missing,
        bundles_extra=extra,
        languages_found=lang_found,
        languages_missing=lang_missing,
        errors=errors,
        warnings=warnings,
    )


# ---------------------------------------------------------------------------
# Incremental cache (.brc_convert_cache.json inside the output directory)
# ---------------------------------------------------------------------------


def sha256_file(path: str, chunk: int = 4 << 20) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as fh:
        while True:
            block = fh.read(chunk)
            if not block:
                break
            digest.update(block)
    return digest.hexdigest()


def md5_file(path: str, chunk: int = 4 << 20) -> str:
    digest = hashlib.md5()
    with open(path, "rb") as fh:
        while True:
            block = fh.read(chunk)
            if not block:
                break
            digest.update(block)
    return digest.hexdigest()


def cache_path(out_dir: str) -> str:
    return os.path.join(out_dir, CACHE_FILENAME)


def code_fingerprint() -> str:
    """sha256[:16] over the converter's own sources.

    Mixed into every cache entry so that editing the converter invalidates old
    output even when ``CONVERTER_VERSION`` was not bumped (a stale cache entry
    silently keeps a bundle produced by different rules).

    Frozen builds have no ``.py`` files on disk (the code lives inside the
    PyInstaller archive), so the fingerprint hashes the executable's size and
    nanosecond mtime instead.  That changes on every rebuilt binary.
    """
    if getattr(sys, "frozen", False):
        executable = os.path.abspath(sys.executable)
        try:
            stat = os.stat(executable)
            seed = (
                f"frozen:{os.path.basename(executable)}:"
                f"{stat.st_size}:{stat.st_mtime_ns}"
            )
        except OSError:
            seed = "frozen:unknown"
        return hashlib.sha256(seed.encode("utf-8")).hexdigest()[:16]

    here = os.path.dirname(os.path.abspath(__file__))
    digest = hashlib.sha256()
    try:
        names = sorted(n for n in os.listdir(here) if n.endswith(".py"))
    except OSError:
        return "unknown"
    for name in names:
        digest.update(name.encode("utf-8"))
        try:
            with open(os.path.join(here, name), "rb") as fh:
                digest.update(fh.read())
        except OSError:
            continue
    return digest.hexdigest()[:16]


def load_cache(out_dir: str) -> Dict[str, object]:
    path = cache_path(out_dir)
    if not os.path.isfile(path):
        return {}
    try:
        with open(path, "r", encoding="utf-8") as fh:
            data = json.load(fh)
    except (OSError, ValueError):
        return {}
    return data if isinstance(data, dict) else {}


def save_cache(out_dir: str, data: Dict[str, object]) -> None:
    os.makedirs(out_dir, exist_ok=True)
    path = cache_path(out_dir)
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as fh:
        json.dump(data, fh, indent=1, sort_keys=True)
    os.replace(tmp, path)


def bundle_is_fresh(
    cache: Dict[str, object],
    bundle: str,
    source_sha256: str,
    converter_version: str,
    shader_abi: str,
    output_path: str,
) -> bool:
    """True when ``output_path`` was produced from exactly this source + config.

    Cache entry schema (see :func:`record_bundle`):

    * ``sha256`` -- SHA-256 of the **source (GOG)** bundle (freshness key);
    * ``md5`` -- MD5 of the **converted target** bundle (audit trail);
    * ``targetSha256`` -- SHA-256 of the **converted target** bundle (audit
      trail; older caches may lack it -- it is never a freshness key);
    * ``size`` -- byte size of the **converted target** bundle;
    * ``converterVersion`` / ``shaderAbiVersion`` / ``codeFingerprint``.
    """
    if not os.path.isfile(output_path):
        return False
    entries = cache.get("bundles")
    if not isinstance(entries, dict):
        return False
    entry = entries.get(bundle)
    if not isinstance(entry, dict):
        return False
    return (
        entry.get("sha256") == source_sha256
        and entry.get("converterVersion") == converter_version
        and entry.get("shaderAbiVersion") == shader_abi
        and entry.get("codeFingerprint") == code_fingerprint()
        and entry.get("size") == os.path.getsize(output_path)
    )


def record_bundle(
    cache: Dict[str, object],
    bundle: str,
    source_sha256: str,
    converter_version: str,
    shader_abi: str,
    output_path: str,
) -> None:
    """Record a successful conversion (see :func:`bundle_is_fresh` for schema).

    ``sha256`` stores the **source** hash (the freshness key); the converted
    target's own hashes are stored as ``md5`` + ``targetSha256`` alongside the
    target ``size``.  Callers must never confuse the source ``sha256`` with
    the target hash written into ``brc_asset_version.json``.
    """
    entries = cache.setdefault("bundles", {})
    assert isinstance(entries, dict)
    entries[bundle] = {
        "sha256": source_sha256,
        "converterVersion": converter_version,
        "shaderAbiVersion": shader_abi,
        "codeFingerprint": code_fingerprint(),
        "size": os.path.getsize(output_path),
        "md5": md5_file(output_path),
        "targetSha256": sha256_file(output_path),
    }


__all__ = [
    "CANONICAL_BUNDLES",
    "CANONICAL_LANGUAGES",
    "SUPPORTED_BUILDS",
    "SUPPORTED_ENGINES",
    "TARGET_ENGINE_VERSION",
    "ValidationReport",
    "resolve_data_dir",
    "resolve_paths",
    "detect_engine_version",
    "detect_build",
    "read_goggame_info",
    "validate",
    "sha256_file",
    "code_fingerprint",
    "md5_file",
    "load_cache",
    "save_cache",
    "bundle_is_fresh",
    "record_bundle",
]
