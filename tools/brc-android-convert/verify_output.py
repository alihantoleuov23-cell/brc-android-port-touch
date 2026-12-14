"""Strict self-verification gate for a converted ``brc-android-convert`` output.

Checks (all read-only):

1. no desktop-only texture format survives (DXT1/3/5, BC4/5/6H/7, ARGB4444,
   RGB565, ...) in any ``Texture2D`` / ``Cubemap``;
2. no DXBC-only ``Shader`` survives -- every remaining shader must carry GLES3
   (9) and/or Vulkan (18), and no ``ComputeShader`` variant may hold a ``DXBC``
   blob;
3. no broken ``Material.m_Shader`` PPtr -- every ``m_FileID`` must be inside
   ``len(externals)`` and every reference into ``common_game_shaders`` must hit a
   real shader ``path_id``;
3c. every ``Material`` whose shader resolves to a local ``Shader`` object or to
   a canonical ``common_game_shaders`` shader must have its
   ``m_ValidKeywords`` covered by at least one **compiled variant combination**
   of that shader (v1.1.1: catches the variant-starved built-in repoint that
   rendered jetpack-flame ``ParticleSparkMat`` as black quads), and no material
   may point into ``common_game_shaders`` for one of the 7 auto-embedded
   (non-``m_Container``) helper shaders;
4. ``voices_*`` clips are all ``CompressedInMemory`` (1) and ``music`` stayed
   ``Streaming`` (2);
5. 100% of ``Decal Mesh*`` meshes keep ``m_IsReadable == True``;
5b. every ``*_combined_meshes`` bundle carries 0 readable meshes (Phase D2.5);
3b. (also per bundle) every ``Reptile/Ambient*`` family material keeps
   ``_BRC_EMISSION`` in ``m_ValidKeywords`` exactly when its ``_Emission``
   slot is bound (Phase D2.5 P0);
6. every bundle is a valid UnityFS LZ4 archive that reloads in ``UnityPy`` with
   ``target_platform == 13`` (Android);
7. in full mode: 86 bundles + 9 ``.fods`` + a valid ``brc_asset_version.json``;
8. every on-disk bundle's ``size`` / ``md5`` / ``sha256`` matches its
   ``brc_asset_version.json`` entry (a stale/wrong ``sha256`` FAILs);
9. ``common_game_shaders`` is a real Android shader donor (>= 40 ``Shader``
   objects, hash-identical to its version entry and -- when the donor bundle
   is locatable -- to the Android donor), so a stripped 8-shader shell can
   never pass.

v1.2.0 adds the **thin-APK output mode**: 85 data bundles on disk plus
``common_game_shaders`` inside the APK (``commonGameShadersBundledInApk:
true``).  In that mode checks 3/3c run against the compact
``brc-android-donor-pack.zip`` catalogue (``--donor-pack`` / auto-discovered)
instead of the missing bundle binary, and check 7 requires
``bundleCount == 86`` + ``bundles.common_game_shaders.bundledInApk == true``.
"""

from __future__ import annotations

import argparse
import dataclasses
import json
import os
import time
import struct
import sys
from typing import Dict, List, Optional, Tuple

# Allow ``python verify_output.py`` in addition to the package entrypoint.
_PKG_DIR = os.path.dirname(os.path.abspath(__file__))
if _PKG_DIR not in sys.path:
    sys.path.insert(0, _PKG_DIR)

import UnityPy  # noqa: E402
from UnityPy.enums import BuildTarget, TextureFormat  # noqa: E402

try:  # installed package (``pip install ./tools/brc-android-convert``)
    from . import donor_pack as donor_pack_mod  # noqa: E402
    from . import shader_map as shader_map_mod  # noqa: E402
    from . import validate as validate_mod  # noqa: E402
except ImportError:  # flat layout: ``python -m "brc-android-convert"`` / scripts
    import donor_pack as donor_pack_mod  # noqa: E402
    import shader_map as shader_map_mod  # noqa: E402
    import validate as validate_mod  # noqa: E402

DESKTOP_TEXTURE_FORMATS = {
    int(TextureFormat.DXT1),
    int(TextureFormat.DXT1Crunched),
    int(TextureFormat.DXT3),
    int(TextureFormat.DXT5),
    int(TextureFormat.DXT5Crunched),
    int(TextureFormat.BC4),
    int(TextureFormat.BC5),
    int(TextureFormat.BC6H),
    int(TextureFormat.BC7),
    int(TextureFormat.ARGB4444),
    int(TextureFormat.RGB565),
    int(TextureFormat.RGBA4444),
    int(TextureFormat.RGBAHalf),
    int(TextureFormat.RHalf),
    int(TextureFormat.RGHalf),
    int(TextureFormat.RFloat),
    int(TextureFormat.RGFloat),
    int(TextureFormat.RGBAFloat),
}

DESKTOP_FORMAT_NAMES = {
    int(TextureFormat.DXT1): "DXT1",
    int(TextureFormat.DXT3): "DXT3",
    int(TextureFormat.DXT5): "DXT5",
    int(TextureFormat.BC4): "BC4",
    int(TextureFormat.BC5): "BC5",
    int(TextureFormat.BC6H): "BC6H",
    int(TextureFormat.BC7): "BC7",
    int(TextureFormat.ARGB4444): "ARGB4444",
    int(TextureFormat.RGB565): "RGB565",
    int(TextureFormat.RGBA4444): "RGBA4444",
}

ANDROID_SHADER_PLATFORMS = {9, 18}
CGS_BUNDLE = "common_game_shaders"
VERSION_FILENAME = "brc_asset_version.json"

#: Minimum ``Shader`` objects expected in a real Android ``common_game_shaders``
#: donor (48 gameplay shaders + helpers; the shipped donor carries 55).  A
#: stripped shell (GOG copy run through the DXBC stripper) keeps only ~8
#: built-in shaders and must never pass.
MIN_CGS_SHADERS = 40

LOAD_TYPE_NAMES = {0: "DecompressOnLoad", 1: "CompressedInMemory", 2: "Streaming"}

#: Phase D2.5 P0 -- must match ``SyncEmissionKeywords`` /
#: ``shader_map.EMISSION_SHADER_FAMILY`` exactly.
EMISSION_KEYWORD = "_BRC_EMISSION"
EMISSION_SHADER_FAMILY = frozenset(
    {
        "Reptile/Ambient Environment",
        "Reptile/Ambient Environment Cutout",
        "Reptile/Ambient Environment No Lightmap",
        "Reptile/Ambient Environment Cutout No Lightmap",
        "Reptile/Ambient Character",
        "Reptile/Ambient Environment Glass",
        "Reptile/Ambient Environment Transparent",
        "Reptile/Ambient UV Move",
    }
)

#: Phase D2.5 P1 -- the 8 pre-merged render-only bundles.
COMBINED_MESHES_SUFFIX = "_combined_meshes"

#: Unity's engine-owned default materials.  Their serialized ``m_ValidKeywords``
#: is not authored content: the Windows build ships ``Default-Material`` with
#: ``_EMISSION`` while Unity's own Android build re-serializes the same object
#: with an empty keyword list (the placeholder is only used by objects with no
#: material assigned).  The variant-coverage check skips them -- the
#: non-container CGS reference check still applies to them.
UNITY_DEFAULT_MATERIALS = frozenset(
    {
        "Default-Material",
        "Default-Diffuse",
        "Default-Line",
        "Default-Particle",
        "Default-ParticleSystem",
        "Default-Skybox",
        "Default-Terrain",
        "Default-Terrain-Standard",
        "Sprites-Default",
    }
)


def _resolve_material_shader_name(sf, tree, local_shaders, cgs_shaders) -> Optional[str]:
    """Resolved shader name for a Material typetree (None = null shader)."""
    shader = tree.get("m_Shader") or {}
    file_id = int(shader.get("m_FileID") or 0)
    path_id = int(shader.get("m_PathID") or 0)
    if path_id == 0:
        return None
    if file_id == 0:
        return local_shaders.get(path_id)
    try:
        externals = list(sf.externals)
    except Exception:  # noqa: BLE001
        return None
    if 1 <= file_id <= len(externals):
        external_path = externals[file_id - 1].path or ""
        if CGS_BUNDLE in external_path or "CAB-" in external_path:
            return cgs_shaders.get(path_id)
    return None


def _emission_texture_bound(tree: dict) -> Optional[bool]:
    """True/False for the ``_Emission`` slot; None when the slot is missing."""
    tex_envs = (tree.get("m_SavedProperties") or {}).get("m_TexEnvs") or []
    for entry in tex_envs:
        if isinstance(entry, (list, tuple)) and len(entry) == 2:
            key, value = entry[0], entry[1]
        elif isinstance(entry, dict):
            key = value = None
            for alias in ("name", "m_Name", "key", "first"):
                if alias in entry:
                    key = entry[alias]
                    break
            for alias in ("texture", "value", "second"):
                if alias in entry:
                    value = entry[alias]
                    break
            if key is None:
                continue
        else:
            continue
        if key != "_Emission":
            continue
        texture = (value or {}).get("m_Texture") or {}
        return int(texture.get("m_PathID") or 0) != 0
    return None


def find_android_donor_bundle() -> Optional[str]:
    """Locate the Android ``common_game_shaders`` donor, if available.

    Mirrors ``converter._default_shaders_bundle()`` search order but returns
    ``None`` instead of raising -- verification must still pass on a machine
    without the donor (the shader-count + version-hash checks already catch a
    stripped shell).  When the donor IS available, ``check_cgs_integrity``
    additionally requires byte-level sha256 equality with it.
    """
    candidates: List[str] = []
    env_dir = os.environ.get("BRC_ANDROID_DONOR_DIR")
    if env_dir:
        candidates.append(os.path.join(env_dir, CGS_BUNDLE))
    here = _PKG_DIR
    candidates.extend(
        [
            os.path.join(here, "donor", CGS_BUNDLE),
            os.path.join(here, "android", CGS_BUNDLE),
            os.path.abspath(
                os.path.join(here, "..", "..", "builds", "AndroidAssetBundles", CGS_BUNDLE)
            ),
            os.path.abspath(
                os.path.join(os.getcwd(), "builds", "AndroidAssetBundles", CGS_BUNDLE)
            ),
        ]
    )
    for candidate in candidates:
        if os.path.isfile(candidate):
            return candidate
    return None


def shader_map_serialized_files(bundle_file) -> List[object]:
    """Every SerializedFile in a bundle (scene bundles hold two)."""
    return [f for f in bundle_file.files.values() if hasattr(f, "objects")]


def bundle_header(path: str) -> Tuple[int, int]:
    """Return ``(format_version, flags)`` from a UnityFS header (big-endian ints)."""
    with open(path, "rb") as fh:
        blob = fh.read(512)
    signature_end = blob.index(b"\x00")
    position = signature_end + 1
    version = struct.unpack(">I", blob[position:position + 4])[0]
    position += 4
    for _ in range(2):  # version_player, version_engine
        position = blob.index(b"\x00", position) + 1
    position += 8 + 4 + 4  # bundle size (i64) + compressed/uncompressed block-info sizes
    flags = struct.unpack(">I", blob[position:position + 4])[0]
    return version, flags


def _mip_chain_size(width: int, height: int, mips: int, block: int, bpp: int) -> int:
    total = 0
    for level in range(mips):
        w = max(1, width >> level)
        h = max(1, height >> level)
        if block:
            total += ((w + block - 1) // block) * ((h + block - 1) // block) * 16
        else:
            total += w * h * bpp
    return total


def _expected_payload(tree: dict, fmt: int, width: int, height: int) -> Optional[int]:
    """Expected byte size of the full mip chain, or ``None`` when unsupported."""
    mips = max(1, int(tree.get("m_MipCount") or 1))
    faces = int(tree.get("m_ImageCount") or 1)
    if int(tree.get("m_TextureDimension") or 2) == 3:
        return None  # 3D textures use a different block layout
    if fmt == 48:
        return _mip_chain_size(width, height, mips, 4, 0) * faces
    if fmt == 50:
        return _mip_chain_size(width, height, mips, 6, 0) * faces
    if fmt == 4:
        return _mip_chain_size(width, height, mips, 0, 4) * faces
    return None


@dataclasses.dataclass
class CheckResult:
    name: str
    ok: bool
    detail: str = ""

    def line(self) -> str:
        status = "PASS" if self.ok else "FAIL"
        return f"  [{status}] {self.name}" + (f" -- {self.detail}" if self.detail else "")


class Verifier:
    def __init__(
        self,
        out: str,
        verbose: bool = False,
        donor_pack: Optional[str] = None,
        progress: bool = False,
    ):
        self.out = os.path.abspath(out)
        self.assets = os.path.join(self.out, "Assets")
        self.languages = os.path.join(self.out, "Languages")
        self.verbose = verbose
        self.progress = progress
        self.checks: List[CheckResult] = []
        self.bundles: List[str] = []
        self._cgs_shaders: Optional[Dict[int, str]] = None
        self._cgs_trees: Dict[int, dict] = {}
        self._cgs_container_path_ids: set = set()
        self._cgs_cab: str = ""
        #: pack-provided CGS variant data (thin-APK mode, v1.2.0).
        self._cgs_pack_keywords: Dict[str, List[str]] = {}
        self._cgs_pack_combos: Dict[str, List[frozenset]] = {}
        self._cgs_pack_entry: Optional[dict] = None
        #: ``(scope, bundle/path) -> (keyword names, compiled combos)`` cache.
        self._variant_cache: Dict[tuple, Tuple[set, set]] = {}
        self._version_bundles: Dict[str, dict] = {}
        self._version_doc: Dict[str, object] = {}
        #: True when the version document says CGS ships inside the APK.
        self._bundled_in_apk = False
        self._pack_path = donor_pack_mod.find_donor_pack(donor_pack)
        self._pack: Optional[donor_pack_mod.DonorPack] = None
        if self._pack_path:
            try:
                self._pack = donor_pack_mod.DonorPack(self._pack_path)
            except Exception as exc:  # noqa: BLE001 - a broken pack must not abort
                self._pack = None
                self._pack_error = f"{type(exc).__name__}: {exc}"
            else:
                self._pack_error = ""

    # -- helpers -----------------------------------------------------------

    def add(self, name: str, ok: bool, detail: str = "") -> bool:
        self.checks.append(CheckResult(name, ok, detail))
        return ok

    def fail(self, name: str, detail: str) -> bool:
        return self.add(name, False, detail)

    def bundle_names(self) -> List[str]:
        names: List[str] = []
        if not os.path.isdir(self.assets):
            return names
        for entry in sorted(os.listdir(self.assets)):
            path = os.path.join(self.assets, entry)
            if not os.path.isfile(path) or entry == VERSION_FILENAME:
                continue
            if entry.endswith((".manifest", ".json", ".meta", ".tmp")):
                continue
            try:
                with open(path, "rb") as fh:
                    if fh.read(8) != b"UnityFS\x00":
                        continue
            except OSError:
                continue
            names.append(entry)
        return names

    def load_cgs_shaders(self) -> Dict[int, str]:
        """Load the output ``common_game_shaders`` shader trees + export set.

        Besides the ``path_id -> name`` map used by the PPtr checks this fills
        ``self._cgs_trees`` (full typetrees for variant probing),
        ``self._cgs_container_path_ids`` (the canonical, explicitly exported
        shaders from ``AssetBundle.m_Container``) and ``self._cgs_cab`` (the
        bundle's internal CAB name, needed to recognise external references).

        v1.2.0 thin-APK mode: when the bundle is not on disk (it lives inside
        the APK) the same metadata comes from the compact donor pack, which
        additionally carries every canonical shader's keyword names and
        compiled variant combinations so check ``3c`` still runs in full.
        """
        if self._cgs_shaders is not None:
            return self._cgs_shaders
        self._cgs_shaders = {}
        path = os.path.join(self.assets, CGS_BUNDLE)
        if not os.path.isfile(path):
            if self._pack is not None:
                info = self._pack.cgs_info
                self._cgs_shaders = {
                    int(path_id): str(name) for name, path_id in (info.get("shaders") or {}).items()
                }
                self._cgs_container_path_ids = {
                    int(x) for x in info.get("container_shader_path_ids") or []
                }
                self._cgs_cab = str(info.get("cab_name") or "")
                self._cgs_pack_keywords = {
                    str(name): list(keywords)
                    for name, keywords in (info.get("shader_keywords") or {}).items()
                }
                self._cgs_pack_combos = {
                    str(name): [frozenset(combo) for combo in combos]
                    for name, combos in (info.get("shader_variant_combos") or {}).items()
                }
                self._cgs_pack_entry = {
                    "abi": info.get("abi"),
                    "sha256": info.get("sha256"),
                    "size": info.get("bundle_size"),
                }
            return self._cgs_shaders
        env = UnityPy.load(path)
        for name in getattr(env.file, "files", {}):
            if not name.endswith(".resS"):
                self._cgs_cab = os.path.basename(name)
                break
        for serialized in shader_map_serialized_files(env.file):
            for path_id, obj in serialized.objects.items():
                if obj.type.name == "Shader":
                    tree = obj.read_typetree()
                    self._cgs_shaders[path_id] = (tree.get("m_ParsedForm") or {}).get(
                        "m_Name", ""
                    )
                    self._cgs_trees[path_id] = tree
                elif obj.type.name == "AssetBundle":
                    tree = obj.read_typetree()
                    for _key, info in tree.get("m_Container") or []:
                        asset = (info or {}).get("asset") or {}
                        if int(asset.get("m_FileID") or 0) != 0:
                            continue
                        self._cgs_container_path_ids.add(
                            int(asset.get("m_PathID") or 0)
                        )
        return self._cgs_shaders

    # -- individual checks -------------------------------------------------

    def check_bundle(self, name: str) -> None:
        path = os.path.join(self.assets, name)
        try:
            env = UnityPy.load(path)
            bundle_file = env.file
            sfs = shader_map_serialized_files(bundle_file)
            if not sfs:
                self.fail(f"{name}: serialized file", "bundle contains no SerializedFile")
                return
        except Exception as exc:  # noqa: BLE001
            self.fail(f"{name}: reload", f"{type(exc).__name__}: {exc}")
            return

        # (6) target platform -- every serialized file in the bundle
        platforms = [int(getattr(sf, "_m_target_platform", -1)) for sf in sfs]
        self.add(
            f"{name}: target platform",
            all(platform == int(BuildTarget.Android) for platform in platforms),
            f"{platforms} (expected {int(BuildTarget.Android)} x{len(sfs)} file(s))",
        )
        engine_version = str(getattr(bundle_file, "version_engine", "") or "")
        if engine_version:
            self.add(
                f"{name}: bundle engine version",
                engine_version == validate_mod.TARGET_ENGINE_VERSION,
                f"{engine_version} (expected {validate_mod.TARGET_ENGINE_VERSION})",
            )
        # UnityFS compression must be LZ4 (or LZ4HC) -- that is what
        # ChunkBasedCompression produces and what the player is tuned for.
        try:
            format_version, flags = bundle_header(path)
            compression = flags & 0x3F
            self.add(
                f"{name}: lz4 container",
                compression in (2, 3),
                f"UnityFS v{format_version}, flags 0x{flags:08x}, compression "
                f"{'LZ4' if compression == 2 else 'LZ4HC' if compression == 3 else compression}",
            )
        except Exception as exc:  # noqa: BLE001
            self.fail(f"{name}: lz4 container", f"unreadable header: {exc}")

        # (1) texture formats
        bad_textures: List[str] = []
        bad_payloads: List[str] = []
        astc_4x4 = astc_6x6 = rgba32 = other = 0
        texture_count = 0
        for sf in sfs:
            for _path_id, obj in sf.objects.items():
                if obj.type.name not in ("Texture2D", "Cubemap"):
                    continue
                texture_count += 1
                tree = obj.read_typetree()
                fmt = int(tree.get("m_TextureFormat") or 0)
                width = int(tree.get("m_Width") or 0)
                height = int(tree.get("m_Height") or 0)
                if fmt in DESKTOP_TEXTURE_FORMATS:
                    bad_textures.append(
                        f"{tree.get('m_Name', '?')}={DESKTOP_FORMAT_NAMES.get(fmt, fmt)}"
                    )
                elif fmt == 48:
                    astc_4x4 += 1
                elif fmt == 50:
                    astc_6x6 += 1
                elif fmt == 4:
                    rgba32 += 1
                else:
                    other += 1
                if width <= 0 or height <= 0:
                    continue  # runtime-created empty texture (e.g. 'Font Texture')
                expected = _expected_payload(tree, fmt, width, height)
                if expected is None:
                    continue
                try:
                    actual = len(obj.read().get_image_data())
                except Exception as exc:  # noqa: BLE001
                    bad_payloads.append(f"{tree.get('m_Name', '?')}: unreadable ({exc})")
                    continue
                if actual != expected:
                    bad_payloads.append(
                        f"{tree.get('m_Name', '?')}: {actual} B != expected {expected} B"
                    )
        self.add(
            f"{name}: texture formats",
            not bad_textures,
            f"{texture_count} textures, ASTC4x4={astc_4x4}, ASTC6x6={astc_6x6}, "
            f"RGBA32={rgba32}, other={other}"
            + (f", DESKTOP={bad_textures[:6]}" if bad_textures else ""),
        )
        self.add(
            f"{name}: texture payload integrity",
            not bad_payloads,
            "every mip chain matches m_CompleteImageSize"
            + (f", BAD={bad_payloads[:4]}" if bad_payloads else ""),
        )

        # (2) shader platforms + compute shader DXBC
        bad_shaders: List[str] = []
        shader_count = 0
        bad_compute: List[str] = []
        for sf in sfs:
            for _path_id, obj in sf.objects.items():
                if obj.type.name == "Shader":
                    tree = obj.read_typetree()
                    platforms_set = set(tree.get("platforms") or [])
                    if not platforms_set & ANDROID_SHADER_PLATFORMS:
                        bad_shaders.append(
                            f"{(tree.get('m_ParsedForm') or {}).get('m_Name', '?')}"
                            f"={sorted(platforms_set)}"
                        )
                    shader_count += 1
                elif obj.type.name == "ComputeShader":
                    tree = obj.read_typetree()
                    for variant in tree.get("variants") or []:
                        for kernel in variant.get("kernels") or []:
                            for _key, payload in kernel.get("variantMap") or []:
                                code = payload.get("code") or []
                                if len(code) >= 4 and bytes(code[:4]) == b"DXBC":
                                    bad_compute.append(tree.get("m_Name", "?"))
        self.add(
            f"{name}: shader platforms",
            not bad_shaders,
            f"{shader_count} embedded shader(s)"
            + (f", NON-ANDROID={bad_shaders[:6]}" if bad_shaders else ""),
        )
        self.add(
            f"{name}: compute shaders",
            not bad_compute,
            "no DXBC compute blobs" if not bad_compute else f"DXBC in {sorted(set(bad_compute))}",
        )

        # (2b) donor-pack coverage: every engine shader the compact pack expects
        # THIS bundle to carry must be present under its own name.  This is the
        # check that catches a wrong-tree transplant (e.g. a cache-key
        # collision writing ``Hidden/Nature/Terrain/Utilities`` over
        # ``Particles/Standard Unlit`` while every other gate still passes).
        if self._pack is not None:
            local_names = {
                (tree.get("m_ParsedForm") or {}).get("m_Name", "")
                for sf in sfs
                for _path_id, obj in sf.objects.items()
                if obj.type.name == "Shader"
                for tree in (obj.read_typetree(),)
            }
            expected = set(
                (self._pack.manifest.get("shaderBundleOverrides") or {}).get(name, {})
            )
            for shader_name, entry in (self._pack.manifest.get("shaders") or {}).items():
                if entry.get("bundle") == name:
                    expected.add(shader_name)
            missing_shaders = sorted(expected - local_names)
            if expected:
                self.add(
                    f"{name}: donor pack shader coverage",
                    not missing_shaders,
                    f"{len(expected)} engine shader(s) present under their own name"
                    if not missing_shaders
                    else f"MISSING={missing_shaders[:6]}",
                )

        # (3) material -> shader PPtr integrity + preload/container integrity
        cgs_shaders = self.load_cgs_shaders()
        broken: List[str] = []
        null_shaders: List[str] = []
        dangling: List[str] = []
        material_count = 0
        preload_total = container_total = 0
        external_count = 0
        for sf in sfs:
            externals = list(sf.externals)
            external_count += len(externals)
            cgs_index = None
            for index, external in enumerate(externals):
                external_path = external.path or ""
                if (self._cgs_cab and self._cgs_cab in external_path) or CGS_BUNDLE in external_path:
                    cgs_index = index + 1
                    break
            for _path_id, obj in sf.objects.items():
                if obj.type.name == "Material":
                    material_count += 1
                    tree = obj.read_typetree()
                    shader = tree.get("m_Shader") or {}
                    file_id = int(shader.get("m_FileID") or 0)
                    shader_path_id = int(shader.get("m_PathID") or 0)
                    if file_id < 0 or file_id > len(externals):
                        broken.append(
                            f"{tree.get('m_Name', '?')}: fileID {file_id} > {len(externals)}"
                        )
                        continue
                    if shader_path_id == 0:
                        # Authored "no shader" material (identical in the GOG
                        # source and in the Android reference build).
                        null_shaders.append(tree.get("m_Name", "?"))
                        continue
                    if file_id == 0:
                        if shader_path_id not in sf.objects:
                            broken.append(
                                f"{tree.get('m_Name', '?')}: dangling local pathID {shader_path_id}"
                            )
                    elif file_id == cgs_index and cgs_shaders and shader_path_id not in cgs_shaders:
                        broken.append(
                            f"{tree.get('m_Name', '?')}: missing CGS pathID {shader_path_id}"
                        )
                elif obj.type.name == "AssetBundle":
                    tree = obj.read_typetree()
                    for entry in tree.get("m_PreloadTable") or []:
                        preload_total += 1
                        file_id = int(entry.get("m_FileID") or 0)
                        path_id = int(entry.get("m_PathID") or 0)
                        if path_id == 0:
                            continue
                        if file_id < 0 or file_id > len(externals):
                            dangling.append(f"preload fileID {file_id} > {len(externals)}")
                        elif file_id == 0 and path_id not in sf.objects:
                            dangling.append(f"preload pathID {path_id} not in bundle")
                        elif file_id == cgs_index and cgs_shaders and path_id not in cgs_shaders:
                            dangling.append(f"preload CGS pathID {path_id} missing")
                    for _path, info in tree.get("m_Container") or []:
                        container_total += 1
                        asset = (info or {}).get("asset") or {}
                        file_id = int(asset.get("m_FileID") or 0)
                        path_id = int(asset.get("m_PathID") or 0)
                        if path_id == 0:
                            continue
                        if file_id < 0 or file_id > len(externals):
                            dangling.append(f"container fileID {file_id} > {len(externals)}")
                        elif file_id == 0 and path_id not in sf.objects:
                            dangling.append(f"container pathID {path_id} not in bundle")
        self.add(
            f"{name}: material shader PPtrs",
            not broken,
            f"{material_count} material(s), {external_count} external ref(s)"
            + (f", {len(null_shaders)} authored null-shader material(s)" if null_shaders else "")
            + (f", BROKEN={broken[:4]}" if broken else ""),
        )
        self.add(
            f"{name}: assetbundle preload/container",
            not dangling,
            f"{preload_total} preload + {container_total} container entries"
            + (f", DANGLING={dangling[:4]}" if dangling else ""),
        )

        # (3b) P0 emission keyword consistency (Phase D2.5)
        local_shader_names: Dict[int, str] = {}
        local_shader_trees: Dict[int, dict] = {}
        for sf in sfs:
            for _path_id, obj in sf.objects.items():
                if obj.type.name == "Shader":
                    tree = obj.read_typetree()
                    local_shader_names[_path_id] = (
                        (tree.get("m_ParsedForm") or {}).get("m_Name", "")
                    )
                    local_shader_trees[_path_id] = tree
        emission_family = emission_on = emission_off = 0
        emission_bad: List[str] = []
        for sf in sfs:
            for _path_id, obj in sf.objects.items():
                if obj.type.name != "Material":
                    continue
                tree = obj.read_typetree()
                shader_name = _resolve_material_shader_name(
                    sf, tree, local_shader_names, cgs_shaders
                )
                if shader_name not in EMISSION_SHADER_FAMILY:
                    continue
                emission_family += 1
                bound = _emission_texture_bound(tree)
                want = bool(bound)
                valid = list(tree.get("m_ValidKeywords") or [])
                has = EMISSION_KEYWORD in valid
                if want:
                    emission_on += 1
                else:
                    emission_off += 1
                if want != has:
                    emission_bad.append(
                        f"{tree.get('m_Name', '?')} (bound={want}, keyword={has})"
                    )
        if emission_family:
            self.add(
                f"{name}: emission keywords",
                not emission_bad,
                f"{emission_family} family material(s), ON={emission_on}, OFF={emission_off}"
                + (f", INCONSISTENT={emission_bad[:4]}" if emission_bad else ""),
            )

        # (3c) material keyword coverage by compiled shader variants (v1.1.1).
        # Every Material whose shader resolves locally or to a canonical CGS
        # shader must have all of its shader-known m_ValidKeywords satisfied by
        # *one* compiled variant combination.  A material repointed at a
        # variant-starved shader copy (e.g. the 8-combo auto-embedded
        # 'Particles/Standard Unlit' instead of the 36-combo per-bundle copy)
        # fails here -- that is the jetpack-flame black-quad regression.
        variant_checked = 0
        variant_skipped_defaults = 0
        variant_missing: List[str] = []
        non_container_refs: List[str] = []
        for sf in sfs:
            externals = list(sf.externals)
            cgs_index = None
            for index, external in enumerate(externals):
                external_path = external.path or ""
                if (self._cgs_cab and self._cgs_cab in external_path) or CGS_BUNDLE in external_path:
                    cgs_index = index + 1
                    break
            for _path_id, obj in sf.objects.items():
                if obj.type.name != "Material":
                    continue
                tree = obj.read_typetree()
                shader = tree.get("m_Shader") or {}
                file_id = int(shader.get("m_FileID") or 0)
                shader_path_id = int(shader.get("m_PathID") or 0)
                if shader_path_id == 0:
                    continue
                if file_id == 0:
                    shader_tree = local_shader_trees.get(shader_path_id)
                    cache_key = ("local", name, shader_path_id)
                    if shader_tree is None:
                        continue
                    shader_label = shader_map_mod.shader_name_of(shader_tree)
                elif file_id == cgs_index and shader_path_id in self._cgs_shaders:
                    if shader_path_id not in self._cgs_container_path_ids:
                        non_container_refs.append(
                            f"{tree.get('m_Name', '?')}->"
                            f"{self._cgs_shaders.get(shader_path_id, '?')}"
                        )
                        continue
                    shader_tree = self._cgs_trees.get(shader_path_id)
                    shader_label = self._cgs_shaders.get(shader_path_id, "?")
                    cache_key = ("cgs", shader_path_id)
                else:
                    continue
                variant_checked += 1
                if tree.get("m_Name") in UNITY_DEFAULT_MATERIALS:
                    variant_skipped_defaults += 1
                    continue
                cached = self._variant_cache.get(cache_key)
                if cached is None:
                    if shader_tree is not None:
                        cached = (
                            set(shader_map_mod.shader_keyword_names(shader_tree)),
                            shader_map_mod.shader_variant_combos(shader_tree),
                        )
                    else:
                        # Thin-APK mode: the compact donor pack stores the CGS
                        # keyword names + compiled combos instead of the tree.
                        cached = (
                            set(self._cgs_pack_keywords.get(shader_label) or ()),
                            set(self._cgs_pack_combos.get(shader_label) or ()),
                        )
                    self._variant_cache[cache_key] = cached
                keyword_names, combos = cached
                required = frozenset(
                    keyword
                    for keyword in (tree.get("m_ValidKeywords") or [])
                    if keyword in keyword_names
                )
                if not required:
                    continue
                if not any(required <= combo for combo in combos):
                    variant_missing.append(
                        f"{tree.get('m_Name', '?')}: {sorted(required)} not in "
                        f"{shader_label} ({len(combos)} combos)"
                    )
        if variant_checked or non_container_refs:
            shown_non_container = (
                non_container_refs if self.verbose else non_container_refs[:6]
            )
            shown_missing = variant_missing if self.verbose else variant_missing[:4]
            self.add(
                f"{name}: material shader variants",
                not variant_missing and not non_container_refs,
                f"{variant_checked} material(s) covered by compiled variants"
                + (
                    f" ({variant_skipped_defaults} engine default(s) skipped)"
                    if variant_skipped_defaults
                    else ""
                )
                + (
                    f", {len(non_container_refs)} CGS non-container ref(s) "
                    f"{shown_non_container}"
                    if non_container_refs
                    else ""
                )
                + (f", MISSING={shown_missing}" if variant_missing else ""),
            )

        # (4) audio load types
        if name.startswith("voices_") or name == "music":
            wrong: List[str] = []
            clip_count = 0
            expected = 1 if name.startswith("voices_") else 2
            for sf in sfs:
                for _path_id, obj in sf.objects.items():
                    if obj.type.name != "AudioClip":
                        continue
                    clip_count += 1
                    tree = obj.read_typetree()
                    load_type = int(tree.get("m_LoadType") or 0)
                    if load_type != expected:
                        wrong.append(
                            f"{tree.get('m_Name', '?')}={LOAD_TYPE_NAMES.get(load_type, load_type)}"
                        )
            self.add(
                f"{name}: audio load type",
                not wrong,
                f"{clip_count} clip(s), expected "
                f"{LOAD_TYPE_NAMES[expected]}" + (f", WRONG={wrong[:4]}" if wrong else ""),
            )

        # (5) decal mesh readability
        decal_total = decal_readable = 0
        unreadable: List[str] = []
        for sf in sfs:
            for _path_id, obj in sf.objects.items():
                if obj.type.name != "Mesh":
                    continue
                try:
                    mesh_name = obj.peek_name() or ""
                except Exception:  # noqa: BLE001
                    mesh_name = ""
                if not mesh_name.startswith("Decal Mesh"):
                    continue
                decal_total += 1
                tree = obj.read_typetree()
                if tree.get("m_IsReadable"):
                    decal_readable += 1
                else:
                    unreadable.append(mesh_name)
        if decal_total:
            self.add(
                f"{name}: decal mesh readability",
                decal_readable == decal_total,
                f"{decal_readable}/{decal_total} readable"
                + (f", UNREADABLE={unreadable[:3]}" if unreadable else ""),
            )

        # (5b) P1 combined-mesh readability (Phase D2.5): every
        # ``*_combined_meshes`` bundle must carry 0 readable meshes (pure
        # render-only; colliders/skinned/particles never reference into them).
        if name.endswith(COMBINED_MESHES_SUFFIX):
            combined_total = combined_readable = 0
            for sf in sfs:
                for _path_id, obj in sf.objects.items():
                    if obj.type.name != "Mesh":
                        continue
                    combined_total += 1
                    tree = obj.read_typetree()
                    if tree.get("m_IsReadable"):
                        combined_readable += 1
            self.add(
                f"{name}: combined mesh readability",
                combined_total > 0 and combined_readable == 0,
                f"{combined_readable}/{combined_total} readable (expected 0/{combined_total})",
            )

        if os.path.getsize(path) == 0:
            self.fail(f"{name}: non-empty", "0-byte bundle")

    def check_languages(self, full: bool) -> None:
        found = []
        if os.path.isdir(self.languages):
            for lang in validate_mod.CANONICAL_LANGUAGES:
                path = os.path.join(self.languages, f"{lang}.fods")
                if os.path.isfile(path) and os.path.getsize(path) > 0:
                    found.append(lang)
        if full:
            self.add(
                "languages: 9 .fods",
                len(found) == len(validate_mod.CANONICAL_LANGUAGES),
                f"{len(found)}/{len(validate_mod.CANONICAL_LANGUAGES)} present",
            )
        else:
            self.add("languages: subset mode", True, f"{len(found)} present")

    def check_version_document(self, full: bool) -> None:
        path = os.path.join(self.assets, VERSION_FILENAME)
        self._version_bundles = {}
        if not os.path.isfile(path):
            self.fail("version document", "missing brc_asset_version.json")
            return
        try:
            with open(path, "r", encoding="utf-8") as fh:
                doc = json.load(fh)
        except (OSError, ValueError) as exc:
            self.fail("version document", f"unreadable: {exc}")
            return
        required = (
            "converterVersion",
            "shaderAbiVersion",
            "sourceGameVersion",
            "sourceEngineVersion",
            "bundleCount",
            "bundles",
            "languages",
        )
        missing = [key for key in required if key not in doc]
        if missing:
            self.fail("version document", f"missing keys: {missing}")
            return
        bundles = doc.get("bundles") or {}
        self._version_bundles = bundles if isinstance(bundles, dict) else {}
        self._version_doc = doc
        self._bundled_in_apk = bool(doc.get("commonGameShadersBundledInApk"))
        listed = set(self._version_bundles)
        on_disk = set(self.bundles)
        missing_entries = sorted(on_disk - listed)
        self.add(
            "version document",
            True,
            f"converter {doc['converterVersion']}, shader abi {doc['shaderAbiVersion']}, "
            f"{len(bundles)} bundle entries, "
            f"{'thin-APK (CGS bundled)' if self._bundled_in_apk else 'external CGS'}",
        )
        self.add(
            "version document: bundle coverage",
            not missing_entries,
            "every bundle has a hash entry"
            if not missing_entries
            else f"missing hash entries for {missing_entries[:6]}",
        )
        if full:
            self.add(
                "version document: bundleCount",
                int(doc.get("bundleCount") or 0) == len(validate_mod.CANONICAL_BUNDLES),
                f"{doc.get('bundleCount')} (expected {len(validate_mod.CANONICAL_BUNDLES)})",
            )
        if self._bundled_in_apk:
            entry = self._version_bundles.get(CGS_BUNDLE)
            problems: List[str] = []
            if not isinstance(entry, dict):
                problems.append("bundles.common_game_shaders missing")
            else:
                if entry.get("bundledInApk") is not True:
                    problems.append("bundledInApk is not true")
                if int(entry.get("size") or 0) <= 0:
                    problems.append(f"size {entry.get('size')!r}")
                if not str(entry.get("sha256") or ""):
                    problems.append("sha256 missing")
                if not str(entry.get("abi") or ""):
                    problems.append("abi missing")
            shader_abi = str(doc.get("shaderAbiVersion") or "")
            if not shader_abi:
                problems.append("shaderAbiVersion empty")
            if isinstance(entry, dict) and str(entry.get("abi") or "") not in ("", shader_abi):
                problems.append(
                    f"CGS abi {entry.get('abi')} != shaderAbiVersion {shader_abi}"
                )
            self.add(
                "version document: APK-bundled shaders",
                not problems,
                "bundleCount 86, CGS marked bundledInApk with size/sha256/abi"
                if not problems
                else "; ".join(problems),
            )
            if self._pack is not None and isinstance(entry, dict):
                pack_sha = str(self._pack.cgs_info.get("sha256") or "")
                found_sha = str(entry.get("sha256") or "")
                self.add(
                    "version document: CGS sha256 vs donor pack",
                    bool(pack_sha) and pack_sha == found_sha,
                    f"sha256 {'==' if pack_sha == found_sha else '!='} donor pack "
                    f"({pack_sha[:16]}…)"
                    if pack_sha
                    else "donor pack carries no CGS sha256",
                )

    def check_version_hashes(self) -> None:
        """Every on-disk bundle must match its version-document entry.

        Compares the actual on-disk ``size`` / ``md5`` / ``sha256`` against
        ``brc_asset_version.json``.  A cache-skip bug that writes the GOG
        *source* sha256 (instead of the converted target's) FAILs here, as
        does any stale or hand-edited manifest.
        """
        if not self._version_bundles:
            return
        total = len(self.bundles)
        if self.progress and total:
            print(f"  [verify] hashing {total} bundle(s) against {VERSION_FILENAME}...", flush=True)
        for idx, name in enumerate(self.bundles, 1):
            t0 = time.monotonic()
            before = len(self.checks)
            entry = self._version_bundles.get(name)
            if not isinstance(entry, dict):
                # Already reported by "version document: bundle coverage".
                self.fail(f"{name}: version hash", "no brc_asset_version.json entry")
                if self.progress:
                    print(f"  [hash {idx:>{len(str(total))}}/{total}] {name:<34s} FAIL", flush=True)
                continue
            path = os.path.join(self.assets, name)
            try:
                actual_size = os.path.getsize(path)
                actual_md5 = validate_mod.md5_file(path)
                actual_sha256 = validate_mod.sha256_file(path)
            except OSError as exc:  # noqa: BLE001
                self.fail(f"{name}: version hash", f"unreadable: {exc}")
                if self.progress:
                    print(f"  [hash {idx:>{len(str(total))}}/{total}] {name:<34s} FAIL", flush=True)
                continue
            problems: List[str] = []
            if int(entry.get("size") or -1) != actual_size:
                problems.append(f"size {entry.get('size')} != on-disk {actual_size}")
            if str(entry.get("md5") or "") != actual_md5:
                problems.append(f"md5 {entry.get('md5')} != on-disk {actual_md5}")
            if "sha256" not in entry:
                problems.append("version entry missing sha256")
            elif str(entry.get("sha256") or "") != actual_sha256:
                problems.append(
                    f"sha256 {str(entry.get('sha256'))[:16]}… "
                    f"!= on-disk {actual_sha256[:16]}…"
                )
            self.add(
                f"{name}: version hash",
                not problems,
                "size/md5/sha256 match brc_asset_version.json"
                if not problems
                else "; ".join(problems),
            )
            if self.progress:
                status = "OK" if not problems else "FAIL"
                dt = time.monotonic() - t0
                print(
                    f"  [hash {idx:>{len(str(total))}}/{total}] {name:<34s} {status} ({dt:.2f}s)",
                    flush=True,
                )

    def check_cgs_integrity(self, full: bool) -> None:
        """``common_game_shaders`` must be the real Android donor, not a shell.

        A GOG copy run through ``convert_bundle_shaders`` loses its own
        shaders (only ~8 built-ins survive) -- the shader-count gate catches
        that even when the version document was written from the same broken
        file.  The version-hash gate catches a swapped/edited file, and the
        donor gate (when the donor is locatable) requires byte-level equality
        with the Android reference bundle.

        v1.2.0 thin-APK mode: the bundle legitimately lives inside the APK, so
        the same guarantees come from the version entry (``bundledInApk`` +
        ``size`` + ``sha256`` + ``abi``) cross-checked against the donor pack.
        """
        path = os.path.join(self.assets, CGS_BUNDLE)
        if not os.path.isfile(path):
            entry = self._version_bundles.get(CGS_BUNDLE)
            bundled = bool(self._version_doc.get("commonGameShadersBundledInApk"))
            if bundled:
                problems: List[str] = []
                if not isinstance(entry, dict) or entry.get("bundledInApk") is not True:
                    problems.append("brc_asset_version.json has no bundledInApk entry")
                if self._pack is None:
                    problems.append(
                        "donor pack unavailable -- cannot cross-check the APK catalogue"
                    )
                else:
                    info = self._pack.cgs_info
                    if int(entry.get("size") or 0) != int(info.get("bundle_size") or -1):
                        problems.append(
                            f"size {entry.get('size')} != donor pack {info.get('bundle_size')}"
                        )
                    if str(entry.get("sha256") or "") != str(info.get("sha256") or ""):
                        problems.append("sha256 != donor pack common_game_shaders")
                self.add(
                    f"{CGS_BUNDLE}: bundled in APK",
                    not problems,
                    "APK-bundled CGS matches the donor pack catalogue"
                    if not problems
                    else "; ".join(problems),
                )
                return
            if full or CGS_BUNDLE in self._version_bundles:
                self.fail(f"{CGS_BUNDLE}: present", "missing common_game_shaders")
            return
        try:
            cgs_names = self.load_cgs_shaders()
            count = len(cgs_names)
            canonical = len(set(self._cgs_container_path_ids) & set(cgs_names))
            embedded = count - canonical
        except Exception as exc:  # noqa: BLE001
            self.fail(f"{CGS_BUNDLE}: shader count", f"unreadable: {type(exc).__name__}: {exc}")
            return
        self.add(
            f"{CGS_BUNDLE}: shader count",
            count >= MIN_CGS_SHADERS,
            f"{count} Shader object(s) (expected >= {MIN_CGS_SHADERS} Android donor shaders)",
        )
        self.add(
            f"{CGS_BUNDLE}: canonical shaders",
            canonical >= MIN_CGS_SHADERS,
            f"{canonical} in AssetBundle.m_Container, {embedded} auto-embedded helper(s) "
            f"(expected 48 canonical + 7 helpers)",
        )
        entry = self._version_bundles.get(CGS_BUNDLE)
        if not isinstance(entry, dict):
            self.fail(f"{CGS_BUNDLE}: version entry", "missing from brc_asset_version.json")
        else:
            try:
                actual_size = os.path.getsize(path)
                actual_md5 = validate_mod.md5_file(path)
                actual_sha256 = validate_mod.sha256_file(path)
            except OSError as exc:  # noqa: BLE001
                self.fail(f"{CGS_BUNDLE}: version entry", f"unreadable: {exc}")
                actual_size = actual_md5 = actual_sha256 = None  # type: ignore[assignment]
            if actual_size is not None:
                problems: List[str] = []
                if int(entry.get("size") or -1) != actual_size:
                    problems.append(f"size {entry.get('size')} != on-disk {actual_size}")
                if str(entry.get("md5") or "") != actual_md5:
                    problems.append("md5 mismatch vs brc_asset_version.json")
                if "sha256" not in entry:
                    problems.append("version entry missing sha256")
                elif str(entry.get("sha256") or "") != actual_sha256:
                    problems.append("sha256 mismatch vs brc_asset_version.json")
                self.add(
                    f"{CGS_BUNDLE}: version entry",
                    not problems,
                    "size/md5/sha256 match brc_asset_version.json"
                    if not problems
                    else "; ".join(problems),
                )
        donor = find_android_donor_bundle()
        if donor is None:
            self.add(f"{CGS_BUNDLE}: donor match", True, "donor not available -- skipped")
            return
        try:
            donor_sha = validate_mod.sha256_file(donor)
            actual_sha = validate_mod.sha256_file(path)
        except OSError as exc:  # noqa: BLE001
            self.fail(f"{CGS_BUNDLE}: donor match", f"unreadable: {exc}")
            return
        self.add(
            f"{CGS_BUNDLE}: donor match",
            donor_sha == actual_sha,
            f"sha256 {'==' if donor_sha == actual_sha else '!='} Android donor "
            f"({donor_sha[:16]}…)",
        )

    # -- driver ------------------------------------------------------------

    def run(self) -> Tuple[bool, List[CheckResult]]:
        self.bundles = self.bundle_names()
        # Mode detection needs the version document before the per-bundle
        # checks (a thin-APK set is 85 files + 1 bundled).
        self._bundled_in_apk = self._peek_bundled_in_apk()
        expected = len(validate_mod.CANONICAL_BUNDLES) - (1 if self._bundled_in_apk else 0)
        full = len(self.bundles) == expected
        mode = "thin-APK" if self._bundled_in_apk else "external CGS"
        self.add(
            "output layout",
            bool(self.bundles),
            f"{len(self.bundles)} bundle(s) in {self.assets} "
            f"({'full' if full else 'subset'} mode, {mode})",
        )
        if self._pack is not None:
            self.add(
                "donor pack",
                True,
                f"{self._pack.summary()}"
                + (
                    " (CGS shaders validated from the pack)"
                    if not os.path.isfile(os.path.join(self.assets, CGS_BUNDLE))
                    else ""
                ),
            )
        elif self._pack_path:
            self.add(
                "donor pack",
                False,
                f"unreadable {self._pack_path}: {self._pack_error}",
            )
        if full:
            missing = [
                name
                for name in validate_mod.CANONICAL_BUNDLES
                if name not in set(self.bundles) and not (name == CGS_BUNDLE and self._bundled_in_apk)
            ]
            label = (
                f"{len(validate_mod.CANONICAL_BUNDLES) - 1} external bundles + "
                f"{CGS_BUNDLE} in APK"
                if self._bundled_in_apk
                else f"{len(validate_mod.CANONICAL_BUNDLES)} canonical bundles"
            )
            self.add(label, not missing, f"missing: {missing[:6]}" if missing else "all present")
        total = len(self.bundles)
        if self.progress:
            print(
                f"\nVerifying output ({total} bundle(s), {'full' if full else 'subset'} mode, {mode})...",
                flush=True,
            )
        width = len(str(max(total, 1)))
        for idx, name in enumerate(self.bundles, 1):
            t0 = time.monotonic()
            before = len(self.checks)
            self.check_bundle(name)
            if self.progress:
                added = self.checks[before:]
                fails = sum(1 for c in added if not c.ok)
                dt = time.monotonic() - t0
                status = f"OK ({len(added)} checks, {dt:.2f}s)" if fails == 0 else f"FAIL ({fails}/{len(added)} failed, {dt:.2f}s)"
                print(f"  [verify {idx:>{width}}/{total}] {name:<34s} {status}", flush=True)
        if self.progress:
            print("  [verify] checking languages, manifest, and shader bundle integrity...", flush=True)
        self.check_languages(full)
        self.check_version_document(full)
        self.check_version_hashes()
        self.check_cgs_integrity(full)
        ok = all(check.ok for check in self.checks)
        return ok, self.checks

    def _peek_bundled_in_apk(self) -> bool:
        """Read ``commonGameShadersBundledInApk`` before the full doc check."""
        path = os.path.join(self.assets, VERSION_FILENAME)
        if not os.path.isfile(path):
            return False
        try:
            with open(path, "r", encoding="utf-8") as fh:
                doc = json.load(fh)
        except (OSError, ValueError):
            return False
        if not isinstance(doc, dict):
            return False
        if bool(doc.get("commonGameShadersBundledInApk")):
            return True
        entry = (doc.get("bundles") or {}).get(CGS_BUNDLE)
        return bool(
            isinstance(entry, dict)
            and entry.get("bundledInApk") is True
            and not os.path.isfile(os.path.join(self.assets, CGS_BUNDLE))
        )

    @staticmethod
    def report(checks: List[CheckResult]) -> str:
        lines = ["", "brc-android-convert -- output verification", "=" * 68]
        for check in checks:
            lines.append(check.line())
        passed = sum(1 for check in checks if check.ok)
        failed = len(checks) - passed
        lines.append("-" * 68)
        lines.append(f"Summary: {passed} PASS, {failed} FAIL")
        return "\n".join(lines)


def verify(
    out: str,
    verbose: bool = False,
    donor_pack: Optional[str] = None,
    progress: bool = False,
) -> Tuple[bool, List[CheckResult]]:
    return Verifier(out, verbose=verbose, donor_pack=donor_pack, progress=progress).run()


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        prog="verify_output",
        description="Strict verification of a brc-android-convert output directory",
    )
    parser.add_argument("--out", required=True, help="converter output directory")
    parser.add_argument(
        "--donor-pack",
        help="compact donor pack (.zip) used for thin-APK outputs and CGS checks "
        "(default: auto-discovered)",
    )
    parser.add_argument("-v", "--verbose", action="store_true")
    parser.add_argument(
        "--quiet",
        action="store_true",
        help="only print PASS/FAIL lines for failures",
    )
    args = parser.parse_args(argv)

    verifier = Verifier(
        args.out,
        verbose=args.verbose,
        donor_pack=args.donor_pack,
        progress=not args.quiet,
    )
    ok, checks = verifier.run()
    if args.quiet:
        failures = [check for check in checks if not check.ok]
        if failures:
            print("\n".join(check.line() for check in failures))
        print(f"Summary: {len(checks) - len(failures)} PASS, {len(failures)} FAIL")
    else:
        print(verifier.report(checks))
    return 0 if ok else 1


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
