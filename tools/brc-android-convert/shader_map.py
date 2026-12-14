"""D2-02 -- Shader catalogue, DXBC stripping and PPtr repointing.

Two shader families exist inside a Bomb Rush Cyberfunk bundle:

``CGS`` shaders
    The **48 canonical gameplay shaders** re-authored for GLES3/Vulkan, i.e.
    exactly the ``Shader`` assets listed in the Android ``common_game_shaders``
    bundle's ``AssetBundle.m_Container``.  In a Windows bundle every
    stage/asset bundle carries its own *DXBC* copy of these; we strip the copy
    and repoint every reference at the Android ``common_game_shaders`` bundle,
    exactly like the shipping Android build does.

    The bundle additionally contains **7 auto-embedded helper shaders** that
    Unity pulled in as dependencies (``Standard``, ``Particles/Standard
    Unlit``, four ``Legacy Shaders/Transparent/*`` and
    ``Hidden/BRC-ScreenSpaceShadows``).  They are *not* canonical CGS shaders
    and are compiled with only a minimal default variant set (v1.1.1 fix:
    ``Particles/Standard Unlit`` has 8 combos and **no** ``_ALPHATEST_ON`` /
    ``_EMISSION``; the full ``common_assets`` copy has 36).  They are therefore
    excluded from :class:`ShaderCatalog` and handled by the per-bundle
    :class:`DonorProvider` transplant path like every other engine shader.

``engine`` / ``UPM`` shaders
    ``Hidden/PostProcessing/*`` (Post Processing Stack v2), ``TextMeshPro/*``,
    ``Standard``, ``Unlit/*``, ``Skybox/*``, ``Nature/Terrain/*``,
    ``Hidden/TerrainEngine/*``, ``Particles/*``, ``Legacy Shaders/*``,
    ``Mobile/Particles/*``.  The Android reference build embeds these *per
    bundle* with ``platforms == [9, 18]`` (GLES3 + Vulkan) - they are **not**
    served from ``Resources/unity_builtin_extra``.  We therefore transplant the
    compiled Android object (same ``path_id``, so no PPtr surgery is needed).

After a conversion no ``Shader`` object in any output bundle may carry a
non-Android platform id, and no ``ComputeShader`` variant may carry a ``DXBC``
blob.
"""

from __future__ import annotations

import dataclasses
import hashlib
import os
import struct
import threading
from typing import Dict, FrozenSet, List, Optional, Set, Tuple

import UnityPy

#: GLES3 + Vulkan -- the only two compiler platforms the Android player can use.
ANDROID_SHADER_PLATFORMS = (9, 18)

#: ``Shader->platforms`` entries that mean "desktop only" in Unity 2021.3.
DESKTOP_SHADER_PLATFORMS = (0, 1, 2, 3, 4, 5, 8, 10, 11, 12, 13, 14, 15, 16, 17, 19, 20)

#: Bundle that hosts the Android-compiled gameplay shaders.
CGS_BUNDLE = "common_game_shaders"

#: Unity's built-in fallback shader.  It exists inside ``common_game_shaders``
#: only as an auto-embedded helper (never in ``m_Container``) and is used
#: solely as a last-resort target for a local shader with no donor at all.
STANDARD_SHADER_NAME = "Standard"

#: Local shader keyword gating the ``_Emission`` texture fetch.  Exact match to
#: ``SyncEmissionKeywords.Keyword`` in
#: ``unity-project/Assets/Editor/AndroidPort/SyncEmissionKeywords.cs`` -- the
#: 8 Ambient shaders below declare
#: ``#pragma multi_compile_local _ _BRC_EMISSION`` and only fetch
#: ``_Emission`` under ``#ifdef _BRC_EMISSION``.
EMISSION_KEYWORD = "_BRC_EMISSION"

#: Exact set of shaders that declare ``_Emission`` + the keyword.  Verbatim
#: copy of ``SyncEmissionKeywords.EmissionShaders`` (Decal and Water have no
#: ``_Emission`` property and must NOT appear here).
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

#: Shaders whose Pass 9 R2 GPU-instancing variants the converter may enable.
#: Only these two Ambient shaders are ever touched; every other shader keeps
#: its GOG-authored ``m_EnableInstancingVariants`` verbatim.
INSTANCING_SHADER_FAMILY = frozenset(
    {
        "Reptile/Ambient Environment",
        "Reptile/Ambient Environment Cutout",
    }
)

#: Verified Pass 9 R2 instanced material set: every ``(bundle, material)``
#: with ``m_EnableInstancingVariants == True`` on one of the two shaders
#: above in the Unity-built ``builds/AndroidAssetBundles/`` (25 entries;
#: GOG 1.0.19975 already carries the identical 38-material / 25-here set, so
#: this is a preserve-and-ensure-ON list, never an OFF switch).
INSTANCING_ALLOWLIST = frozenset(
    {
        ("city_assets", "Arcade_CaliberMat"),
        ("city_assets", "Arcade_InfernoJumpersMat"),
        ("city_assets", "Arcade_NinjaGirlMat"),
        ("city_assets", "BasketballBoardMat"),
        ("city_assets", "BillboardAtlasMat"),
        ("city_assets", "BillboardEmissionMat"),
        ("city_assets", "CityProps01_AtlasMat"),
        ("city_assets", "Mascot_InfernoBlueMat"),
        ("city_assets", "Mascot_SDAFMat"),
        ("city_assets", "speedPathMallMat"),
        ("city_assets", "speedPathMat"),
        ("city_assets", "speedPathOsakaMat"),
        ("city_assets", "speedPathPyramidMat"),
        ("common_assets", "Car_AtlasMat"),
        ("common_assets", "Hideout_PropsAtlasMat"),
        ("common_assets", "TowerProps01_Atlas"),
        ("common_assets", "bicycleHighSaddleGrayMat"),
        ("common_assets", "bicycleWithBasketBlueMat"),
        ("common_assets", "comboMascotEntranceYellowMat"),
        ("common_assets", "comboMascotYellowMat"),
        ("enemies", "CoffinCover"),
        ("enemies", "PoliceTube"),
        ("mall_assets", "Mall_Buildings02AtlasMat"),
        ("tower_assets", "SplashMat"),
        ("tower_assets", "Tower_CartAtlas"),
    }
)


class ShaderConversionError(RuntimeError):
    pass


# ---------------------------------------------------------------------------
# Small helpers shared with converter.py
# ---------------------------------------------------------------------------


def load_bundle(path: str):
    """Load a UnityFS bundle and return ``(environment, bundle_file, serialized_file)``."""
    env = UnityPy.load(path)
    bundle_file = env.file
    if not hasattr(bundle_file, "files"):
        raise ShaderConversionError(f"{path!r} is not a UnityFS bundle")
    serialized = serialized_files(bundle_file)
    if not serialized:
        raise ShaderConversionError(f"{path!r} contains no SerializedFile")
    return env, bundle_file, serialized[0]


def serialized_files(bundle_file) -> list:
    """Every SerializedFile inside a bundle.

    A streamed-scene bundle holds **two**: ``BuildPlayer-<Scene>.sharedAssets``
    and ``BuildPlayer-<Scene>``.  Both need the full conversion pass.
    """
    return [f for f in bundle_file.files.values() if hasattr(f, "objects")]


def cab_name(bundle_file) -> str:
    for name in bundle_file.files:
        if not name.endswith(".resS"):
            return os.path.basename(name)
    return os.path.basename(next(iter(bundle_file.files)))


def shader_name_of(typetree: dict) -> str:
    parsed = typetree.get("m_ParsedForm") or {}
    return parsed.get("m_Name") or typetree.get("m_Name") or ""


# ---------------------------------------------------------------------------
# Compiled shader variant extraction (used by the donor ranking + verifier)
# ---------------------------------------------------------------------------


def shader_keyword_names(typetree: dict) -> List[str]:
    """The shader-level keyword list variants are compiled against."""
    parsed = typetree.get("m_ParsedForm") or {}
    names = parsed.get("m_KeywordNames")
    if names is None:
        names = typetree.get("m_KeywordNames")
    return list(names or [])


def _iter_program_subprograms(program: dict):
    """Yield every serialized sub-program of one ``SerializedProgram``.

    Unity 2021.3 stores the per-platform sub-programs in
    ``m_PlayerSubPrograms`` (a ``List[List[SerializedPlayerSubProgram]]``);
    older serializations use the flat ``m_SubPrograms``.  Both are visited so
    the extracted variant set is complete on any engine version.
    """
    if not isinstance(program, dict):
        return
    for sub in program.get("m_SubPrograms") or []:
        if isinstance(sub, dict):
            yield sub
    for outer in program.get("m_PlayerSubPrograms") or []:
        for sub in outer or []:
            if isinstance(sub, dict):
                yield sub


def shader_variant_combos(typetree: dict) -> Set[FrozenSet[str]]:
    """Every compiled keyword combination of a ``Shader`` typetree.

    One combo = the keyword set one compiled sub-program was built for.  The
    sub-program ``m_KeywordIndices`` list indexes straight into the shader-level
    ``m_ParsedForm.m_KeywordNames`` -- verified on the Unity 2021.3 Android
    bundles: ``Reptile/Ambient Environment`` yields exactly the expected
    ``LOD_FADE_CROSSFADE`` / ``_BRC_EMISSION`` / ``LIGHTMAP_ON`` /
    ``SHADOWS_SHADOWMASK`` combinations.  Combos are deduplicated across passes
    and GPU program stages, so the cardinality is the shader's compiled
    variant-combination count: **8** for the variant-starved
    ``Particles/Standard Unlit`` auto-embedded in ``common_game_shaders`` vs
    **36** for the full ``common_assets`` copy (``Standard``: 96 vs 433).
    """
    parsed = typetree.get("m_ParsedForm") or {}
    names = shader_keyword_names(typetree)
    combos: Set[FrozenSet[str]] = set()
    for subshader in parsed.get("m_SubShaders") or []:
        for shader_pass in subshader.get("m_Passes") or []:
            for program_key in (
                "progVertex",
                "progFragment",
                "progGeometry",
                "progHull",
                "progDomain",
            ):
                for sub in _iter_program_subprograms(shader_pass.get(program_key) or {}):
                    indices = sub.get("m_KeywordIndices") or []
                    combos.add(
                        frozenset(
                            names[index]
                            for index in indices
                            if isinstance(index, int) and 0 <= index < len(names)
                        )
                    )
    return combos


def shader_variant_count(typetree: dict) -> int:
    """Number of distinct compiled keyword combinations (see above)."""
    return len(shader_variant_combos(typetree))


def file_sha256_prefix(path: str, hexchars: int = 16) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as fh:
        while True:
            block = fh.read(4 << 20)
            if not block:
                break
            digest.update(block)
    return digest.hexdigest()[:hexchars]


def _pptr_pattern(path_id: int) -> bytes:
    """Little-endian ``m_FileID == 0`` + ``m_PathID`` byte pattern."""
    return b"\x00\x00\x00\x00" + struct.pack("<q", path_id)


def _walk_pptrs(value, callback) -> bool:
    """Recursively visit every PPtr-like dict; return True if anything changed."""
    changed = False
    if isinstance(value, dict):
        if "m_FileID" in value and "m_PathID" in value:
            new = callback(value["m_FileID"], value["m_PathID"])
            if new is not None:
                value["m_FileID"], value["m_PathID"] = new
                return True
        for item in value.values():
            changed |= _walk_pptrs(item, callback)
    elif isinstance(value, list):
        for item in value:
            changed |= _walk_pptrs(item, callback)
    elif isinstance(value, tuple):
        for item in value:
            changed |= _walk_pptrs(item, callback)
    return changed


# ---------------------------------------------------------------------------
# Catalogue of the Android shader donor bundle
# ---------------------------------------------------------------------------


class ShaderCatalog:
    """Name -> path_id table of the *canonical* Android CGS shaders.

    Only the shader assets explicitly exported by ``common_game_shaders``'s
    ``AssetBundle.m_Container`` are catalogued (48 in the shipped donor).  The
    7 auto-embedded helper shaders Unity added as dependencies (``Standard``,
    ``Particles/Standard Unlit``, four ``Legacy Shaders/Transparent/*`` and
    ``Hidden/BRC-ScreenSpaceShadows``) are deliberately **excluded**: their
    copies are compiled with only a minimal default variant set, so using them
    as repoint targets strips ``_ALPHATEST_ON`` / ``_EMISSION`` etc. from
    materials whose per-bundle copy carries the full variant set (the v1.1.0
    jetpack-flame black-quad regression).  A bundle that owns such a shader
    keeps it and has it transplanted by :class:`DonorProvider` instead.
    """

    def __init__(self, bundle_path: str, donor_dir: Optional[str] = None):
        self.bundle_path = os.path.abspath(bundle_path)
        if not os.path.isfile(self.bundle_path):
            raise FileNotFoundError(
                f"Android shader donor bundle not found: {self.bundle_path}\n"
                "Pass --shaders-bundle with a Unity-built Android "
                "'common_game_shaders' bundle."
            )
        _env, bundle_file, serialized = load_bundle(self.bundle_path)
        self.cab_name = cab_name(bundle_file)
        self.external_path = f"archive:/{self.cab_name}/{self.cab_name}"
        self.shaders: Dict[str, int] = {}
        self.compute_shaders: Dict[str, int] = {}
        #: path_ids explicitly listed in ``AssetBundle.m_Container``.
        self.container_shader_path_ids: FrozenSet[int] = frozenset()
        #: names of auto-embedded helpers that are NOT canonical CGS shaders.
        self.embedded_shader_names: Tuple[str, ...] = ()
        #: ``"Standard"`` path_id anywhere in CGS (last-resort missing-donor
        #: fallback only -- never a ``self.shaders`` entry).
        self.fallback_standard_path_id: Optional[int] = None
        #: ``{shader name: compiled variant combinations}`` -- filled for a
        #: pack-backed catalogue so the verifier can run check ``3c`` without
        #: the ``common_game_shaders`` binary.
        self.shader_keywords: Dict[str, List[str]] = {}
        self.shader_variant_combos: Dict[str, List[FrozenSet[str]]] = {}

        all_shaders: Dict[int, str] = {}
        for path_id, obj in serialized.objects.items():
            if obj.type.name == "Shader":
                tree = obj.read_typetree()
                name = shader_name_of(tree)
                all_shaders[path_id] = name
                if name == STANDARD_SHADER_NAME:
                    self.fallback_standard_path_id = path_id
                platforms = set(tree.get("platforms") or [])
                if not platforms & set(ANDROID_SHADER_PLATFORMS):
                    raise ShaderConversionError(
                        f"donor shader {name!r} has no GLES3/Vulkan platform "
                        f"(platforms={sorted(platforms)}) -- wrong donor bundle?"
                    )
            elif obj.type.name == "ComputeShader":
                self.compute_shaders[obj.read_typetree().get("m_Name", "")] = path_id
        if not all_shaders:
            raise ShaderConversionError(f"no Shader objects in {self.bundle_path!r}")

        # Restrict the catalogue to the shaders the bundle actually *exports*.
        container: Set[int] = set()
        for _path_id, obj in serialized.objects.items():
            if obj.type.name != "AssetBundle":
                continue
            tree = obj.read_typetree()
            for _key, info in tree.get("m_Container") or []:
                asset = (info or {}).get("asset") or {}
                if int(asset.get("m_FileID") or 0) != 0:
                    continue
                container.add(int(asset.get("m_PathID") or 0))
        for path_id, name in all_shaders.items():
            if path_id in container:
                self.shaders[name] = path_id
        if not self.shaders:
            raise ShaderConversionError(
                f"no canonical Shader objects in {self.bundle_path!r} "
                "AssetBundle.m_Container -- wrong donor bundle?"
            )
        self.container_shader_path_ids = frozenset(self.shaders.values())
        self.embedded_shader_names = tuple(
            sorted(set(all_shaders.values()) - set(self.shaders))
        )
        self.sha256 = hashlib.sha256()
        with open(self.bundle_path, "rb") as fh:
            while True:
                block = fh.read(4 << 20)
                if not block:
                    break
                self.sha256.update(block)
        self.sha256_hex = self.sha256.hexdigest()
        self.bundle_size = os.path.getsize(self.bundle_path)
        self.abi = self.sha256_hex[:16]
        self.donor_dir = os.path.abspath(donor_dir or os.path.dirname(self.bundle_path))

    # -- alternative backends (v1.2.0) -------------------------------------

    @classmethod
    def from_donor_pack(cls, pack) -> "ShaderCatalog":
        """Build a catalogue from a :class:`donor_pack.DonorPack` (no bundle).

        The compact donor pack carries the ``common_game_shaders`` *catalogue*
        (cab name, external path, ABI hash, the 48 canonical
        ``{name -> path_id}`` entries and -- for the verifier -- every shader's
        keyword names + compiled variant combinations) but never the 1.27 MB
        bundle itself, which already ships inside the thin APK.
        """
        info = pack.cgs_info
        if not info or not info.get("shaders"):
            raise ShaderConversionError(
                "donor pack carries no common_game_shaders catalogue -- "
                "regenerate it with --export-donor-pack"
            )
        self = cls.__new__(cls)
        self.bundle_path = None  # type: ignore[assignment]
        self.cab_name = str(info["cab_name"])
        self.external_path = str(info.get("external_path") or f"archive:/{self.cab_name}/{self.cab_name}")
        self.shaders = {str(name): int(path_id) for name, path_id in info["shaders"].items()}
        self.compute_shaders = {}
        self.container_shader_path_ids = frozenset(
            int(x) for x in info.get("container_shader_path_ids") or []
        )
        self.embedded_shader_names = tuple(info.get("embedded_shader_names") or ())
        fallback = info.get("fallback_standard_path_id")
        self.fallback_standard_path_id = int(fallback) if fallback is not None else None
        self.sha256_hex = str(info.get("sha256") or "")
        self.sha256 = self.sha256_hex  # type: ignore[assignment]
        self.bundle_size = int(info.get("bundle_size") or 0)
        self.abi = str(info.get("abi") or self.sha256_hex[:16])
        self.donor_dir = ""
        self.shader_keywords = {
            str(name): list(keywords)
            for name, keywords in (info.get("shader_keywords") or {}).items()
        }
        self.shader_variant_combos = {
            str(name): [frozenset(combo) for combo in combos]
            for name, combos in (info.get("shader_variant_combos") or {}).items()
        }
        if not self.shader_variant_combos:
            raise ShaderConversionError(
                "donor pack carries no compiled CGS variant data -- regenerate it "
                "with --export-donor-pack (v1.2.0+)"
            )
        return self

    @classmethod
    def from_apk(
        cls,
        apk_path: str,
        extract_to_dir: str,
        donor_dir: Optional[str] = None,
    ) -> "ShaderCatalog":
        """Extract ``assets/Assets/common_game_shaders`` from an APK and load it.

        Needed for custom / rebuilt APKs and whenever an external copy of the
        shader bundle must be staged next to the converted data bundles.  The
        extracted bundle is written with a ``.tmp`` -> ``os.replace`` pair so a
        crashed run can never leave a truncated donor behind.
        """
        import zipfile

        apk_path = os.path.abspath(apk_path)
        if not os.path.isfile(apk_path):
            raise FileNotFoundError(f"APK not found: {apk_path}")
        entry_name = f"assets/Assets/{CGS_BUNDLE}"
        try:
            with zipfile.ZipFile(apk_path, "r") as archive:
                data = archive.read(entry_name)
        except KeyError as exc:
            raise ShaderConversionError(
                f"{apk_path!r} does not embed {entry_name!r} -- pass a thin APK "
                "built with the bundled shader bundle, or use --shaders-bundle"
            ) from exc
        except zipfile.BadZipFile as exc:
            raise ShaderConversionError(f"{apk_path!r} is not a zip archive: {exc}") from exc
        if not data:
            raise ShaderConversionError(f"{apk_path!r} carries an empty {entry_name!r}")
        extract_to_dir = os.path.abspath(extract_to_dir)
        os.makedirs(extract_to_dir, exist_ok=True)
        target = os.path.join(extract_to_dir, CGS_BUNDLE)
        tmp = target + ".tmp"
        with open(tmp, "wb") as fh:
            fh.write(data)
        os.replace(tmp, target)
        return cls(target, donor_dir)

    # -- reporting ---------------------------------------------------------

    def summary(self) -> str:
        embedded = (
            f" (+{len(self.embedded_shader_names)} auto-embedded helper(s) "
            f"excluded: {', '.join(self.embedded_shader_names)})"
            if self.embedded_shader_names
            else ""
        )
        source = os.path.basename(self.bundle_path) if self.bundle_path else "donor pack catalogue"
        return (
            f"{len(self.shaders)} canonical Android shaders{embedded} in "
            f"{source} (CAB {self.cab_name}, abi {self.abi})"
        )


# ---------------------------------------------------------------------------
# Donor object provider (for engine / UPM shaders)
# ---------------------------------------------------------------------------


def remap_pptrs(tree: dict, externals: List[str], target_sf) -> int:
    """Re-point a donor typetree's PPtrs at ``target_sf``'s externals.

    ``"LOCAL"`` (a reference into the *donor* serialized file) becomes
    ``m_FileID = 0`` and every external path is resolved with
    :func:`ensure_external`, so ``m_Dependencies`` refers to the right file ids
    in the bundle the shader is transplanted into.

    Verified case: the Android ``common_assets`` copy of ``Standard`` keeps
    ``m_Dependencies = [(18, 6)]`` (``Resources/unity_builtin_extra`` is
    external **#18** there) while the GOG ``common_assets`` bundle stores the
    same external at index **16** -- transplanting the tree verbatim (v1.1.x)
    pointed the compiled shader at an unrelated CAB.
    """
    changed = 0
    cache: Dict[str, int] = {}

    def _callback(file_id: int, path_id: int):
        nonlocal changed
        if 1 <= file_id <= len(externals):
            path = str(externals[file_id - 1])
        else:
            path = "LOCAL"
        if path == "LOCAL":
            changed += 1
            return (0, path_id)
        if path not in cache:
            cache[path] = ensure_external(target_sf, path)[0]
        changed += 1
        return (cache[path], path_id)

    _walk_pptrs(tree, _callback)
    return changed


class DonorProvider:
    """Supplies Android-compiled ``Shader`` / ``ComputeShader`` typetrees.

    Lookups are *bundle local first*: a GOG ``common_assets`` bundle resolves its
    ``Hidden/PostProcessing/Uber`` from the Android ``common_assets`` donor, so
    the transplanted object is byte-identical to the one the shipping build
    uses in that very bundle.  Anything not found locally falls back to a single
    global sweep over the donor directory (cached).

    Two interchangeable backends exist:

    * ``donor_dir`` + ``shaders_bundle`` -- the v1.1.x workflow (a full
      Unity-built ``builds/AndroidAssetBundles/`` directory),
    * ``donor_pack`` -- a :class:`donor_pack.DonorPack` (5.5 MB zip, v1.2.0).

    Both are thread-safe: :class:`converter` converts bundles in a
    ``ThreadPoolExecutor`` and every cache/zip access is lock-guarded, while
    pack lookups return deep copies so no two workers share a mutable tree.
    """

    def __init__(
        self,
        donor_dir: Optional[str] = None,
        shaders_bundle: Optional[str] = None,
        donor_pack=None,
    ):
        self.donor_pack = donor_pack
        self.donor_dir = os.path.abspath(donor_dir) if donor_dir else ""
        self._shaders_bundle = os.path.abspath(shaders_bundle) if shaders_bundle else ""
        self._lock = threading.RLock()
        self._per_bundle: Dict[str, Dict[str, dict]] = {}
        self._per_bundle_compute: Dict[str, Dict[str, dict]] = {}
        self._global: Optional[Dict[str, dict]] = None
        self._global_compute: Optional[Dict[str, dict]] = None
        self._gog_extra_roots: List[str] = []

    # -- internals ---------------------------------------------------------

    @property
    def pack_backed(self) -> bool:
        return self.donor_pack is not None

    def _donor_path(self, bundle_name: str) -> Optional[str]:
        if not self.donor_dir:
            return None
        path = os.path.join(self.donor_dir, bundle_name)
        if os.path.isfile(path) and os.path.abspath(path) != self._shaders_bundle:
            return path
        return None

    def _load_bundle_shaders(self, bundle_name: str) -> Tuple[Dict[str, dict], Dict[str, dict]]:
        with self._lock:
            if bundle_name in self._per_bundle:
                return self._per_bundle[bundle_name], self._per_bundle_compute[bundle_name]
            shaders: Dict[str, dict] = {}
            computes: Dict[str, dict] = {}
            path = self._donor_path(bundle_name)
            if path:
                try:
                    _env, bundle_file, _first = load_bundle(path)
                except Exception:
                    bundle_file = None
                if bundle_file is not None:
                    # Scene bundles hold two serialized files; index both.
                    for sf in serialized_files(bundle_file):
                        for _path_id, obj in sf.objects.items():
                            if obj.type.name == "Shader":
                                tree = obj.read_typetree()
                                shaders.setdefault(shader_name_of(tree), tree)
                            elif obj.type.name == "ComputeShader":
                                tree = obj.read_typetree()
                                computes.setdefault(tree.get("m_Name", ""), tree)
            self._per_bundle[bundle_name] = shaders
            self._per_bundle_compute[bundle_name] = computes
            return shaders, computes

    def _build_global(self) -> None:
        shaders: Dict[str, dict] = {}
        computes: Dict[str, dict] = {}
        scores: Dict[str, Tuple[int, int]] = {}
        with self._lock:
            if self._global is not None:
                return
            if os.path.isdir(self.donor_dir):
                for entry in sorted(os.listdir(self.donor_dir)):
                    path = os.path.join(self.donor_dir, entry)
                    if not os.path.isfile(path) or entry.endswith(".manifest"):
                        continue
                    # Never source a *global* fallback from the shader donor
                    # bundle itself: its auto-embedded built-ins (``Standard``,
                    # ``Particles/Standard Unlit``, ...) are compiled with only
                    # a minimal default variant set, so picking them would
                    # recreate the variant-starved repoint this class avoids.
                    if os.path.abspath(path) == self._shaders_bundle:
                        continue
                    try:
                        with open(path, "rb") as fh:
                            if fh.read(8) not in (b"UnityFS\x00", b"UnityWeb", b"UnityRaw"):
                                continue
                    except OSError:
                        continue
                    try:
                        _env, bundle_file, _first = load_bundle(path)
                    except Exception:
                        bundle_file = None
                    if bundle_file is not None:
                        # Scene bundles hold two serialized files; index both.
                        for sf in serialized_files(bundle_file):
                            for _path_id, obj in sf.objects.items():
                                if obj.type.name == "Shader":
                                    tree = obj.read_typetree()
                                    name = shader_name_of(tree)
                                    # Prefer the richest copy when several
                                    # bundles carry the same engine/built-in
                                    # shader: highest compiled variant count,
                                    # tie-broken on the largest blob (e.g.
                                    # ``Standard``: 433 combos in
                                    # ``common_assets`` vs 96 in CGS).
                                    score = (
                                        shader_variant_count(tree),
                                        len(tree.get("compressedBlob") or b""),
                                    )
                                    if name not in shaders or score > scores[name]:
                                        shaders[name] = tree
                                        scores[name] = score
                                elif obj.type.name == "ComputeShader":
                                    tree = obj.read_typetree()
                                    computes.setdefault(tree.get("m_Name", ""), tree)
            self._global = shaders
            self._global_compute = computes

    # -- public API --------------------------------------------------------

    def shader(self, bundle_name: str, name: str, target_sf=None) -> Optional[dict]:
        """Return an Android-compiled ``Shader`` typetree (or ``None``).

        When ``target_sf`` is given and the provider is pack-backed, every
        PPtr of the returned (fresh, deep-copied) tree is re-pointed at
        ``target_sf``'s externals so ``m_Dependencies`` stays valid.
        """
        if self.donor_pack is not None:
            entry = self.donor_pack.shader_entry(bundle_name, name)
            if entry is None:
                return None
            tree = entry["tree"]
            if target_sf is not None:
                remap_pptrs(tree, entry["externals"], target_sf)
            return tree
        local, _ = self._load_bundle_shaders(bundle_name)
        tree = local.get(name)
        if tree is not None:
            return tree
        if self._global is None:
            self._build_global()
        return (self._global or {}).get(name)

    def compute_shader(self, bundle_name: str, name: str, target_sf=None) -> Optional[dict]:
        if self.donor_pack is not None:
            tree = self.donor_pack.compute_shader(bundle_name, name)
            if tree is not None and target_sf is not None:
                remap_pptrs(tree, self.donor_pack.compute_shader_externals(name), target_sf)
            return tree
        _, local = self._load_bundle_shaders(bundle_name)
        tree = local.get(name)
        if tree is not None:
            return tree
        if self._global_compute is None:
            self._build_global()
        return (self._global_compute or {}).get(name)


# ---------------------------------------------------------------------------
# Conversion statistics
# ---------------------------------------------------------------------------


@dataclasses.dataclass
class ShaderStats:
    stripped: int = 0
    transplanted: int = 0
    compute_transplanted: int = 0
    repointed_objects: int = 0
    cgs_file_id: Optional[int] = None
    cgs_external_added: bool = False
    missing_donors: Tuple[str, ...] = ()
    emission_enabled: int = 0
    emission_disabled: int = 0
    instancing_enabled: int = 0

    def merge(self, other: "ShaderStats") -> None:
        self.stripped += other.stripped
        self.transplanted += other.transplanted
        self.compute_transplanted += other.compute_transplanted
        self.repointed_objects += other.repointed_objects
        self.missing_donors = tuple(sorted(set(self.missing_donors) | set(other.missing_donors)))
        self.emission_enabled += other.emission_enabled
        self.emission_disabled += other.emission_disabled
        self.instancing_enabled += other.instancing_enabled

    def as_dict(self) -> dict:
        return {
            "stripped": self.stripped,
            "transplanted": self.transplanted,
            "computeTransplanted": self.compute_transplanted,
            "repointedObjects": self.repointed_objects,
            "cgsFileId": self.cgs_file_id,
            "cgsExternalAdded": self.cgs_external_added,
            "missingDonors": list(self.missing_donors),
            "emissionEnabled": self.emission_enabled,
            "emissionDisabled": self.emission_disabled,
            "instancingEnabled": self.instancing_enabled,
        }


# ---------------------------------------------------------------------------
# External reference plumbing
# ---------------------------------------------------------------------------


def ensure_external(sf, path: str, guid: bytes = b"\x00" * 16) -> Tuple[int, bool]:
    """Return the 1-based PPtr ``m_FileID`` for ``path``, appending if missing."""
    for index, external in enumerate(sf.externals):
        if external.path == path:
            return index + 1, False
    from UnityPy.files.SerializedFile import FileIdentifier

    identifier = FileIdentifier.__new__(FileIdentifier)
    identifier.temp_empty = ""
    identifier.guid = guid
    identifier.type = 0
    identifier.path = path
    sf.externals.append(identifier)
    return len(sf.externals), True


def ensure_assetbundle_dependency(sf, dependency: str) -> bool:
    """Add ``dependency`` to ``AssetBundle.m_Dependencies`` (metadata only).

    .. warning::
       ``UnityPy``'s ``read_typetree`` always re-parses the *original* bytes, so
       an object may only be read-modify-written **once**.  Use
       :func:`repoint_references` (which takes a ``dependency``) when the same
       bundle also needs PPtr surgery, otherwise this call would revert it.
    """
    changed = False
    for _path_id, obj in sf.objects.items():
        if obj.type.name != "AssetBundle":
            continue
        tree = obj.read_typetree()
        deps = list(tree.get("m_Dependencies") or [])
        if dependency not in deps:
            deps.append(dependency)
            tree["m_Dependencies"] = deps
            obj.save_typetree(tree)
            changed = True
    return changed


def repoint_references(
    sf,
    mapping: Dict[int, Tuple[int, int]],
    dependency: Optional[str] = None,
    skip_type_names: Optional[frozenset] = None,
) -> int:
    """Rewrite every local PPtr ``(0, old)`` to ``(new_file_id, new_path_id)``.

    A fast raw-byte pre-filter keeps this cheap on scene bundles with >150k
    objects: only objects whose serialized bytes contain one of the 12-byte
    ``(0, path_id)`` patterns are parsed as type trees.

    ``AssetBundle`` objects are always processed exactly once (even when no PPtr
    matched) so that ``dependency`` can be recorded in the *same* write -- two
    read-modify-write passes over one object would silently revert the first.

    ``skip_type_names`` excludes whole object types from the second phase.
    ``convert_bundle_shaders`` passes ``{"Material"}``: Materials are
    repointed inside :func:`sync_materials` (same single write as the
    ``_BRC_EMISSION`` / instancing sync), because UnityPy's
    ``read_typetree()`` always re-parses the *original* bytes and a second
    write would revert the first.
    """
    if not mapping and not dependency:
        return 0
    patterns = {_pptr_pattern(old): old for old in mapping} if mapping else {}
    rewritten = 0
    handled = set()
    skip = skip_type_names or frozenset()

    def _swap(file_id: int, path_id: int):
        if file_id != 0:
            return None
        return mapping.get(path_id) if mapping else None

    # 1. AssetBundle metadata: single read/modify/write for dependency + PPtrs.
    for path_id, obj in list(sf.objects.items()):
        if obj.type.name != "AssetBundle":
            continue
        handled.add(path_id)
        tree = obj.read_typetree()
        changed = False
        if dependency:
            deps = list(tree.get("m_Dependencies") or [])
            if dependency not in deps:
                deps.append(dependency)
                tree["m_Dependencies"] = deps
                changed = True
        if mapping and _walk_pptrs(tree, _swap):
            changed = True
        if changed:
            obj.save_typetree(tree)
            rewritten += 1

    # 2. Everything else: raw-byte pre-filter, then a precise PPtr walk.
    if mapping:
        for path_id, obj in list(sf.objects.items()):
            if path_id in handled:
                continue
            if obj.type.name in skip:
                continue
            try:
                raw = obj.get_raw_data()
            except Exception:
                continue
            if len(raw) < 12:
                continue
            if not any(pattern in raw for pattern in patterns):
                continue
            tree = obj.read_typetree()
            if _walk_pptrs(tree, _swap):
                obj.save_typetree(tree)
                rewritten += 1
    return rewritten


# ---------------------------------------------------------------------------
# P0/P1 -- single-pass Material sync (_BRC_EMISSION + instancing + repoint)
# ---------------------------------------------------------------------------


def _emission_texture_bound(tree: dict) -> Optional[bool]:
    """``True``/``False`` when the material has an ``_Emission`` TexEnv slot.

    Returns ``None`` when the material has no ``_Emission`` entry at all
    (then the keyword must be OFF, same as unbound).  Handles both UnityPy
    serializations of the TexEnv vector (sequence pairs and dict pairs).
    """
    tex_envs = (tree.get("m_SavedProperties") or {}).get("m_TexEnvs") or []
    for entry in tex_envs:
        key = value = None
        if isinstance(entry, (list, tuple)) and len(entry) == 2:
            key, value = entry[0], entry[1]
        elif isinstance(entry, dict):
            # Defensive: accept {'name': ..., 'texture': ...}-style pairs.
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


def _set_emission_keyword(tree: dict, enable: bool) -> bool:
    """Sync ``_BRC_EMISSION`` with the binding; return True when changed."""
    valid = tree.get("m_ValidKeywords")
    if not isinstance(valid, list):
        valid = list(valid) if valid else []
        tree["m_ValidKeywords"] = valid
    has = EMISSION_KEYWORD in valid
    if enable and not has:
        valid.append(EMISSION_KEYWORD)
    elif not enable and has:
        valid[:] = [keyword for keyword in valid if keyword != EMISSION_KEYWORD]
    else:
        return False
    # Unity 2021.3 Material typetrees carry no ``m_ShaderKeywords`` field
    # (verified: the shipped Android build stores only ``m_ValidKeywords`` +
    # ``m_InvalidKeywords``), but keep this in sync if it ever appears.
    legacy = tree.get("m_ShaderKeywords")
    if isinstance(legacy, str):
        tokens = legacy.split()
        if enable and EMISSION_KEYWORD not in tokens:
            tokens.append(EMISSION_KEYWORD)
            tree["m_ShaderKeywords"] = " ".join(tokens)
        elif not enable and EMISSION_KEYWORD in tokens:
            tree["m_ShaderKeywords"] = " ".join(
                token for token in tokens if token != EMISSION_KEYWORD
            )
    return True


def sync_materials(
    sf,
    bundle_name: str,
    mapping: Dict[int, Tuple[int, int]],
    catalog: ShaderCatalog,
    local_shaders: Dict[int, str],
) -> ShaderStats:
    """Repoint + P0/P1-sync every ``Material`` in ``sf`` in ONE write each.

    For every Material this does a single ``read_typetree()`` -> modify ->
    ``save_typetree()`` pass that:

    1. rewrites the ``m_Shader`` PPtr exactly like :func:`repoint_references`
       (local CGS ``path_id`` -> ``(cgs_file_id, cgs_path_id)``),
    2. (P0) syncs ``_BRC_EMISSION`` in ``m_ValidKeywords`` with the actual
       ``_Emission`` texture binding for materials whose *resolved* shader
       (after repointing) is in :data:`EMISSION_SHADER_FAMILY`,
    3. (P1) ensures ``m_EnableInstancingVariants == True`` for materials
       whose resolved shader is in :data:`INSTANCING_SHADER_FAMILY` and that
       are either already ON in GOG or members of
       :data:`INSTANCING_ALLOWLIST` (never turns instancing OFF, never
       enables it outside the family/allowlist).

    Materials whose shader resolves elsewhere are repointed only.
    """
    stats = ShaderStats()
    cgs_reverse = {path_id: name for name, path_id in catalog.shaders.items()}
    try:
        externals = list(sf.externals)
    except Exception:
        externals = []

    def _resolve(current_name: Optional[str], file_id: int, path_id: int) -> str:
        if path_id == 0:
            return "(null)"
        if file_id != 0:
            if 1 <= file_id <= len(externals):
                external_path = externals[file_id - 1].path or ""
                if "common_game_shaders" in external_path or "CAB-" in external_path:
                    return cgs_reverse.get(path_id, f"(cgs?{path_id})")
            # Re-mapped below: a local CGS shader becomes a CGS external.
            if path_id in mapping:
                return cgs_reverse.get(mapping[path_id][1], f"(cgs?{path_id})")
            return f"(ext:{file_id}:{path_id})"
        if path_id in mapping:
            target = mapping[path_id][1]
            return cgs_reverse.get(target, current_name or f"(cgs?{target})")
        return current_name or local_shaders.get(path_id, f"(local?{path_id})")

    for path_id, obj in list(sf.objects.items()):
        if obj.type.name != "Material":
            continue
        tree = obj.read_typetree()
        shader = tree.get("m_Shader") or {}
        file_id = int(shader.get("m_FileID") or 0)
        shader_path = int(shader.get("m_PathID") or 0)
        local_name = local_shaders.get(shader_path) if file_id == 0 else None
        resolved = _resolve(local_name, file_id, shader_path)

        changed = False
        if file_id == 0 and shader_path in mapping:
            # Same rewrite rule as repoint_references: local CGS path_id ->
            # (cgs_file_id, cgs_path_id).  Walk the whole tree (not just
            # m_Shader) so the Material pass is exactly equivalent to the
            # generic pass it replaces -- in practice only m_Shader matches,
            # because every object owns a unique path_id.
            def _swap(fid: int, pid: int):
                if fid != 0:
                    return None
                return mapping.get(pid)

            if _walk_pptrs(tree, _swap):
                changed = True

        material_name = tree.get("m_Name") or ""
        if resolved in EMISSION_SHADER_FAMILY:
            bound = _emission_texture_bound(tree)
            want = bool(bound)
            if _set_emission_keyword(tree, want):
                changed = True
            if want:
                stats.emission_enabled += 1
            else:
                stats.emission_disabled += 1
        if resolved in INSTANCING_SHADER_FAMILY:
            instancing = int(tree.get("m_EnableInstancingVariants") or 0)
            if instancing:
                stats.instancing_enabled += 1
            elif (bundle_name, material_name) in INSTANCING_ALLOWLIST:
                tree["m_EnableInstancingVariants"] = True
                stats.instancing_enabled += 1
                changed = True
        if changed:
            obj.save_typetree(tree)
            stats.repointed_objects += 1
    return stats


# ---------------------------------------------------------------------------
# Main entry point
# ---------------------------------------------------------------------------


def convert_bundle_shaders(
    sf,
    bundle_name: str,
    catalog: ShaderCatalog,
    donors: DonorProvider,
) -> ShaderStats:
    """Strip DXBC shaders out of ``sf`` and make every shader Android-native."""
    stats = ShaderStats()
    local_shaders: Dict[int, str] = {}
    local_computes: Dict[int, str] = {}
    for path_id, obj in sf.objects.items():
        if obj.type.name == "Shader":
            tree = obj.read_typetree()
            local_shaders[path_id] = shader_name_of(tree)
        elif obj.type.name == "ComputeShader":
            local_computes[path_id] = obj.read_typetree().get("m_Name", "")

    # --- 1. engine / UPM shaders -> transplant the Android-compiled object ---
    missing: List[str] = []
    for path_id, name in local_shaders.items():
        if name in catalog.shaders:
            continue
        donor_tree = donors.shader(bundle_name, name, target_sf=sf)
        if donor_tree is None:
            missing.append(name)
            continue
        try:
            sf.objects[path_id].save_typetree(donor_tree)
            stats.transplanted += 1
        except (KeyError, TypeError, ValueError):
            missing.append(name)
    stats.missing_donors = tuple(sorted(set(missing)))

    for path_id, name in local_computes.items():
        donor_tree = donors.compute_shader(bundle_name, name, target_sf=sf)
        if donor_tree is None:
            continue
        try:
            sf.objects[path_id].save_typetree(donor_tree)
            stats.compute_transplanted += 1
        except (KeyError, TypeError, ValueError):
            pass

    # --- 2. CGS shaders -> strip + repoint ---------------------------------
    strip = {path_id: name for path_id, name in local_shaders.items() if name in catalog.shaders}
    # Shaders with no donor at all cannot stay (DXBC); fall back to the CGS
    # 'Standard' so the bundle still renders instead of exploding.  'Standard'
    # is NOT a canonical CGS shader (it is one of the auto-embedded helpers
    # excluded from ``catalog.shaders``), hence the dedicated path_id.
    for name in set(missing):
        if catalog.fallback_standard_path_id is None:
            continue
        for path_id, shader_name in local_shaders.items():
            if shader_name == name:
                strip[path_id] = STANDARD_SHADER_NAME
    if strip:
        file_id, added = ensure_external(sf, catalog.external_path)
        stats.cgs_file_id = file_id
        stats.cgs_external_added = added
        stats.stripped = len(strip)
        mapping = {}
        for path_id, name in strip.items():
            target = catalog.shaders.get(name)
            if target is None and name == STANDARD_SHADER_NAME:
                target = catalog.fallback_standard_path_id
            if target is None:
                continue
            mapping[path_id] = (file_id, target)
    else:
        mapping = {}

    # Repoint + dependency in ONE write per object (UnityPy re-reads the
    # original bytes, so a second read-modify-write would revert the first).
    # Materials are handled by sync_materials (same single write additionally
    # carries the P0 _BRC_EMISSION + P1 instancing sync) and are therefore
    # skipped in the generic pass below.
    stats.merge(sync_materials(sf, bundle_name, mapping, catalog, local_shaders))
    stats.repointed_objects += repoint_references(
        sf, mapping, dependency=CGS_BUNDLE, skip_type_names=frozenset({"Material"})
    )
    for path_id in strip:
        sf.objects.pop(path_id, None)
    return stats


def audit_shader_platforms(sf) -> Dict[str, List[int]]:
    """Return ``{shader_name: platforms}`` for every remaining Shader object."""
    out: Dict[str, List[int]] = {}
    for _path_id, obj in sf.objects.items():
        if obj.type.name == "Shader":
            tree = obj.read_typetree()
            out[shader_name_of(tree)] = sorted(set(tree.get("platforms") or []))
    return out


def dxbc_compute_shaders(sf) -> List[str]:
    """Names of ``ComputeShader`` objects that still carry a DXBC blob."""
    bad: List[str] = []
    for _path_id, obj in sf.objects.items():
        if obj.type.name != "ComputeShader":
            continue
        tree = obj.read_typetree()
        for variant in tree.get("variants") or []:
            for kernel in variant.get("kernels") or []:
                for _key, payload in kernel.get("variantMap") or []:
                    code = payload.get("code") or []
                    if len(code) >= 4 and bytes(code[:4]) == b"DXBC":
                        bad.append(tree.get("m_Name", "?"))
                        break
    return sorted(set(bad))


__all__ = [
    "ANDROID_SHADER_PLATFORMS",
    "DESKTOP_SHADER_PLATFORMS",
    "CGS_BUNDLE",
    "STANDARD_SHADER_NAME",
    "EMISSION_KEYWORD",
    "EMISSION_SHADER_FAMILY",
    "INSTANCING_SHADER_FAMILY",
    "INSTANCING_ALLOWLIST",
    "ShaderCatalog",
    "DonorProvider",
    "ShaderStats",
    "ShaderConversionError",
    "convert_bundle_shaders",
    "sync_materials",
    "repoint_references",
    "remap_pptrs",
    "ensure_external",
    "ensure_assetbundle_dependency",
    "audit_shader_platforms",
    "dxbc_compute_shaders",
    "load_bundle",
    "serialized_files",
    "cab_name",
    "shader_name_of",
    "shader_keyword_names",
    "shader_variant_combos",
    "shader_variant_count",
    "file_sha256_prefix",
]
