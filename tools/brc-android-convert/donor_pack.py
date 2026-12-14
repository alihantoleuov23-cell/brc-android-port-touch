"""D2.6 (v1.2.0) -- compact, clean-room Android donor pack.

The v1.1.x converter needed a full Unity-built ``builds/AndroidAssetBundles/``
directory (1.09 GiB) just to borrow a handful of *Android-compiled* engine
shaders.  That is unacceptable for an end user who owns the GOG build and a
thin APK: the APK already carries ``assets/Assets/common_game_shaders``
(1.27 MB) and the 85 data bundles are converted from the GOG install.

``brc-android-donor-pack.zip`` replaces the 1.09 GiB directory with a ~5.5 MB
archive that contains **no Team Reptile asset at all**:

========================  =====================================================
``manifest.json``         CGS catalogue (cab name, external path, ABI hash, the
                          48 canonical ``{name -> path_id}`` entries, keyword
                          names + compiled variant combinations for every CGS
                          shader) + 51 Unity built-in / UPM ``Shader`` typetrees
                          (compiled ``compressedBlob`` stripped into
                          ``shaders/<id>.bin``) + 12 PPv2 ``ComputeShader``
                          typetrees.
``mesh_readability.json`` ``*_combined_meshes`` + per-bundle unreadable mesh
                          names (false-only, ~22 KB compressed).
``shaders/<id>.bin``      raw ``compressedBlob`` payloads (GLES3 + Vulkan).
``overrides/<id>.bin``    bundle-local shader copies whose compiled variant set
                          is *not* a subset of the global richest copy (e.g. the
                          36-combo ``Particles/Standard Unlit`` in
                          ``common_assets`` carrying ``_ALPHATEST_ON`` combos
                          that ``enemies``'s 40-combo copy lacks).  Deduplicated
                          by content hash, ~23 KB total.
========================  =====================================================

Deliberately **no** ``pickle``: the archive is a plain ``zipfile`` with UTF-8
JSON plus raw ``.bin`` blobs, so loading it can never execute code.

Usage (end user, thin APK)::

    brc-android-convert --gog ... --out ... --donor-pack brc-android-donor-pack.zip

Usage (maintainer, regenerate from a Unity-built donor directory)::

    brc-android-convert --export-donor-pack brc-android-donor-pack.zip \
        --android-donor-dir builds/AndroidAssetBundles
"""

from __future__ import annotations

import base64
import copy
import hashlib
import json
import os
import sys
import threading
import time
import zipfile
from typing import Dict, List, Optional, Sequence, Tuple

try:  # installed package (``pip install ./tools/brc-android-convert``)
    from . import shader_map
except ImportError:  # flat layout: ``python -m "brc-android-convert"`` / scripts
    import shader_map

#: Bump when the on-disk layout changes in a non-additive way.
FORMAT_VERSION = 1

#: Default archive name (also used by the auto-discovery search).
PACK_FILENAME = "brc-android-donor-pack.zip"

MANIFEST_ENTRY = "manifest.json"
MESH_ENTRY = "mesh_readability.json"
SHADER_DIR = "shaders"
OVERRIDE_DIR = "overrides"

#: JSON tags for the value kinds a UnityPy typetree cannot express natively.
_TAG = "__brc_type__"
_TAG_BYTES = "bytes"
_TAG_TUPLE = "tuple"

#: Fields stripped out of the JSON typetree and stored as raw ``.bin`` blobs.
BINARY_TREE_FIELDS = ("compressedBlob",)


class DonorPackError(RuntimeError):
    pass


def frozen_roots() -> List[str]:
    """Directories to search when running from a frozen (PyInstaller) build.

    Returns an empty list for a normal Python install, so desktop behaviour is
    unchanged.  For a frozen executable the interesting locations are

    * the directory that holds ``brc-android-convert(.exe)`` -- lets users drop
      an updated ``brc-android-donor-pack.zip`` next to the binary, and
    * PyInstaller's ``sys._MEIPASS`` extraction directory (one-file builds),
      where ``--add-data`` payloads live.

    The order is preserved and duplicates are removed.
    """
    if not getattr(sys, "frozen", False):
        return []
    roots: List[str] = [os.path.dirname(os.path.abspath(sys.executable))]
    meipass = getattr(sys, "_MEIPASS", None)
    if meipass:
        roots.append(os.path.abspath(meipass))
    unique: List[str] = []
    seen = set()
    for root in roots:
        if root not in seen:
            seen.add(root)
            unique.append(root)
    return unique


def find_donor_pack(explicit: Optional[str] = None) -> Optional[str]:
    """Locate ``brc-android-donor-pack.zip`` (explicit first, then discovery).

    Order (v1.2.0):

    1. ``--donor-pack`` (must exist),
    2. ``$BRC_DONOR_PACK`` (ignored when the file does not exist),
    3. ``<exe dir>/brc-android-donor-pack.zip`` and ``<exe dir>/donor/…``
       (frozen builds; see :func:`frozen_roots`),
    4. ``<package>/donor/brc-android-donor-pack.zip`` (pip-installed wheel or
       an embedded pack),
    5. ``<cwd>/brc-android-donor-pack.zip``,
    6. ``<repo>/release/github-release/brc-android-donor-pack.zip``.

    Returns ``None`` when no pack is available (legacy donor-dir workflow).
    """
    if explicit:
        path = os.path.abspath(explicit)
        if not os.path.isfile(path):
            raise SystemExit(f"donor pack not found: {path}")
        return path
    here = os.path.dirname(os.path.abspath(__file__))
    candidates: List[str] = []
    env_pack = os.environ.get("BRC_DONOR_PACK")
    if env_pack:
        candidates.append(env_pack)
    for root in frozen_roots():
        candidates.append(os.path.join(root, PACK_FILENAME))
        candidates.append(os.path.join(root, "donor", PACK_FILENAME))
    candidates.append(os.path.join(here, "donor", PACK_FILENAME))
    candidates.extend(
        [
            os.path.join(os.getcwd(), PACK_FILENAME),
            os.path.abspath(
                os.path.join(here, "..", "..", "release", "github-release", PACK_FILENAME)
            ),
        ]
    )
    for candidate in candidates:
        if os.path.isfile(candidate):
            return os.path.abspath(candidate)
    return None


# ---------------------------------------------------------------------------
# Lossless JSON encoding for UnityPy typetrees
# ---------------------------------------------------------------------------


def _encode_value(value):
    """Recursively convert a typetree into JSON-safe data (lossless)."""
    if isinstance(value, dict):
        return {key: _encode_value(item) for key, item in value.items()}
    if isinstance(value, (bytes, bytearray, memoryview)):
        return {_TAG: _TAG_BYTES, "data": base64.b64encode(bytes(value)).decode("ascii")}
    if isinstance(value, tuple):
        return {_TAG: _TAG_TUPLE, "data": [_encode_value(item) for item in value]}
    if isinstance(value, list):
        return [_encode_value(item) for item in value]
    return value


def _decode_value(value):
    """Inverse of :func:`_encode_value` (tuples and bytes restored exactly)."""
    if isinstance(value, dict):
        tag = value.get(_TAG)
        if tag == _TAG_BYTES and len(value) == 2:
            return base64.b64decode(value["data"].encode("ascii"))
        if tag == _TAG_TUPLE and len(value) == 2:
            return tuple(_decode_value(item) for item in value["data"])
        return {key: _decode_value(item) for key, item in value.items()}
    if isinstance(value, list):
        return [_decode_value(item) for item in value]
    return value


def _strip_binary_fields(tree: dict) -> Tuple[dict, Dict[str, bytes]]:
    """Split ``compressedBlob``-style byte payloads out of a typetree."""
    stripped = dict(tree)
    blobs: Dict[str, bytes] = {}
    for field in BINARY_TREE_FIELDS:
        value = stripped.pop(field, None)
        if value:
            blobs[field] = bytes(value)
    return stripped, blobs


def pptr_paths(tree, externals: Sequence[str]) -> List[List[object]]:
    """Every PPtr of a typetree as ``[external_path_or_"LOCAL", path_id]``."""
    found: List[List[object]] = []
    seen = set()

    def _visit(value):
        if isinstance(value, dict):
            if "m_FileID" in value and "m_PathID" in value:
                path_id = int(value.get("m_PathID") or 0)
                file_id = int(value.get("m_FileID") or 0)
                if path_id:
                    path = str(externals[file_id - 1]) if 1 <= file_id <= len(externals) else "LOCAL"
                    key = (path, path_id)
                    if key not in seen:
                        seen.add(key)
                        found.append([path, path_id])
                return
            for item in value.values():
                _visit(item)
        elif isinstance(value, (list, tuple)):
            for item in value:
                _visit(item)

    _visit(tree)
    return found


def remap_pptrs(tree: dict, externals: Sequence[str], target_sf) -> int:
    """Re-point a donor typetree's PPtrs at ``target_sf``'s externals.

    Thin re-export of :func:`shader_map.remap_pptrs` (kept here so callers of
    the donor pack do not have to import ``shader_map`` as well).
    """
    return shader_map.remap_pptrs(tree, list(externals), target_sf)


# ---------------------------------------------------------------------------
# Export
# ---------------------------------------------------------------------------


def _bundle_files(android_donor_dir: str, skip: Sequence[str]) -> List[str]:
    names: List[str] = []
    skip_set = set(skip)
    for entry in sorted(os.listdir(android_donor_dir)):
        if entry in skip_set or entry.endswith((".manifest", ".meta", ".tmp")):
            continue
        path = os.path.join(android_donor_dir, entry)
        if not os.path.isfile(path):
            continue
        try:
            with open(path, "rb") as fh:
                if fh.read(8) != b"UnityFS\x00":
                    continue
        except OSError:
            continue
        names.append(entry)
    return names


def _scan_bundle(path: str) -> Tuple[List[dict], List[dict], List[dict]]:
    """Return ``(shaders, compute_shaders, meshes)`` for one donor bundle."""
    shaders: List[dict] = []
    computes: List[dict] = []
    meshes: List[dict] = []
    env, bundle_file, _first = shader_map.load_bundle(path)
    for sf in shader_map.serialized_files(bundle_file):
        externals = [str(getattr(item, "path", "") or "") for item in sf.externals]
        for path_id, obj in sf.objects.items():
            type_name = obj.type.name
            if type_name == "Shader":
                tree = obj.read_typetree()
                shaders.append(
                    {
                        "name": shader_map.shader_name_of(tree),
                        "path_id": int(path_id),
                        "tree": tree,
                        "externals": externals,
                        "combos": shader_map.shader_variant_combos(tree),
                    }
                )
            elif type_name == "ComputeShader":
                tree = obj.read_typetree()
                computes.append(
                    {
                        "name": tree.get("m_Name", ""),
                        "path_id": int(path_id),
                        "tree": tree,
                        "externals": externals,
                    }
                )
            elif type_name == "Mesh":
                try:
                    name = obj.peek_name() or ""
                except Exception:  # noqa: BLE001 - a broken name must not abort
                    name = ""
                try:
                    tree = obj.read_typetree()
                except Exception:  # noqa: BLE001
                    continue
                meshes.append({"name": name, "readable": bool(tree.get("m_IsReadable"))})
    return shaders, computes, meshes


def _read_shader(path: str, name: str) -> Optional[dict]:
    """Re-read one named ``Shader`` from a donor bundle (override second pass)."""
    try:
        env, bundle_file, _first = shader_map.load_bundle(path)
    except Exception:  # noqa: BLE001 - a broken bundle must not abort the export
        return None
    for sf in shader_map.serialized_files(bundle_file):
        externals = [str(getattr(item, "path", "") or "") for item in sf.externals]
        for path_id, obj in sf.objects.items():
            if obj.type.name != "Shader":
                continue
            tree = obj.read_typetree()
            if shader_map.shader_name_of(tree) != name:
                continue
            return {
                "name": name,
                "path_id": int(path_id),
                "tree": tree,
                "externals": externals,
                "combos": shader_map.shader_variant_combos(tree),
            }
    return None


class _ContentStore:
    """Content-addressed store for deduplicated override shader copies."""

    def __init__(self) -> None:
        self._by_hash: Dict[str, str] = {}
        self.entries: Dict[str, dict] = {}
        self._counter = 0

    def add(self, name: str, bundle: str, shader: dict) -> str:
        stripped, blobs = _strip_binary_fields(shader["tree"])
        digest = hashlib.sha256()
        digest.update(json.dumps(_encode_value(stripped), sort_keys=True).encode("utf-8"))
        for field in BINARY_TREE_FIELDS:
            digest.update(blobs.get(field) or b"")
        key = digest.hexdigest()
        existing = self._by_hash.get(key)
        if existing is not None:
            return existing
        self._counter += 1
        entry_id = f"{self._counter:04d}"
        blob_entries = {
            field: f"{OVERRIDE_DIR}/{entry_id}-{field}.bin" for field in blobs if blobs[field]
        }
        self.entries[entry_id] = {
            "id": entry_id,
            "name": name,
            "bundle": bundle,
            "tree": stripped,
            "blobs": blobs,
            "blob_entries": blob_entries,
            "externals": list(shader["externals"]),
            "dep_paths": pptr_paths(stripped, shader["externals"]),
            "combos": shader["combos"],
        }
        self._by_hash[key] = entry_id
        return entry_id


def _json_bytes(payload) -> bytes:
    return json.dumps(payload, ensure_ascii=False, sort_keys=True).encode("utf-8")


def _converter_version() -> str:
    for module_name in (
        "converter",
        "brc-android-convert.converter",
        "brc_android_convert.converter",
    ):
        module = sys.modules.get(module_name)
        if module is None:
            continue
        version = getattr(module, "CONVERTER_VERSION", None) or getattr(
            module, "__version__", None
        )
        if version:
            return str(version)
    return "unknown"


def export_donor_pack(
    android_donor_dir: str,
    shaders_bundle: str,
    out_zip_path: str,
    *,
    verbose: bool = False,
    log=print,
) -> dict:
    """Build ``brc-android-donor-pack.zip`` from a Unity-built donor directory.

    ``android_donor_dir`` must hold the 85 non-CGS Android bundles (the same
    directory ``--android-donor-dir`` expects); ``shaders_bundle`` is the
    Android ``common_game_shaders`` bundle.  ``common_game_shaders`` itself is
    **never** embedded -- only its catalogue metadata (it already ships inside
    the thin APK at ``assets/Assets/common_game_shaders``).
    """
    started = time.time()
    android_donor_dir = os.path.abspath(android_donor_dir)
    shaders_bundle = os.path.abspath(shaders_bundle)
    out_zip_path = os.path.abspath(out_zip_path)
    if not os.path.isdir(android_donor_dir):
        raise DonorPackError(f"Android donor directory not found: {android_donor_dir}")
    if not os.path.isfile(shaders_bundle):
        raise DonorPackError(f"Android common_game_shaders bundle not found: {shaders_bundle}")

    catalog = shader_map.ShaderCatalog(shaders_bundle)
    log(f"Donor pack export: {catalog.summary()}")

    cgs_info = {
        "cab_name": catalog.cab_name,
        "external_path": catalog.external_path,
        "abi": catalog.abi,
        "sha256": catalog.sha256_hex,
        "bundle_size": catalog.bundle_size,
        "shaders": {name: int(path_id) for name, path_id in sorted(catalog.shaders.items())},
        "container_shader_path_ids": sorted(int(x) for x in catalog.container_shader_path_ids),
        "embedded_shader_names": sorted(catalog.embedded_shader_names),
        "fallback_standard_path_id": catalog.fallback_standard_path_id,
        "shader_keywords": {},
        "shader_variant_combos": {},
    }

    # The CGS keyword names / compiled combos are required by the verifier's
    # check 3c so it can validate a thin-APK output without the CGS binary.
    _env, bundle_file, _first = shader_map.load_bundle(shaders_bundle)
    for sf in shader_map.serialized_files(bundle_file):
        for _path_id, obj in sf.objects.items():
            if obj.type.name != "Shader":
                continue
            tree = obj.read_typetree()
            name = shader_map.shader_name_of(tree)
            if name not in catalog.shaders:
                continue
            cgs_info["shader_keywords"][name] = list(shader_map.shader_keyword_names(tree))
            cgs_info["shader_variant_combos"][name] = sorted(
                sorted(combo) for combo in shader_map.shader_variant_combos(tree)
            )
    missing_combos = sorted(set(catalog.shaders) - set(cgs_info["shader_variant_combos"]))
    if missing_combos:
        raise DonorPackError(
            "canonical CGS shaders without compiled variant data: " + ", ".join(missing_combos)
        )

    bundles = _bundle_files(android_donor_dir, skip=(shader_map.CGS_BUNDLE,))
    if not bundles:
        raise DonorPackError(f"no UnityFS bundles found in {android_donor_dir}")
    log(f"Scanning {len(bundles)} donor bundle(s) for engine shaders + mesh readability ...")

    #: name -> {"shader", "score", "bundle"}
    global_shaders: Dict[str, dict] = {}
    store = _ContentStore()
    shader_overrides: Dict[str, Dict[str, str]] = {}
    compute_shaders: Dict[str, dict] = {}
    mesh_readable: Dict[str, Dict[str, bool]] = {}
    scanned: List[str] = []
    #: name -> [(bundle, combos)] copies that were a subset of the *then*
    #: current winner.  Re-checked against the final winner below: a later,
    #: richer winner may drop combos they need (the ``_ALPHATEST_ON`` case).
    deferred: Dict[str, List[Tuple[str, frozenset]]] = {}

    for index, bundle_name in enumerate(bundles, start=1):
        path = os.path.join(android_donor_dir, bundle_name)
        shaders, computes, meshes = _scan_bundle(path)
        scanned.append(bundle_name)
        if verbose:
            log(
                f"  [{index:>2}/{len(bundles)}] {bundle_name}: {len(shaders)} shader(s), "
                f"{len(computes)} compute, {len(meshes)} mesh(es)"
            )

        for shader in shaders:
            name = shader["name"]
            if name in catalog.shaders:
                raise DonorPackError(
                    f"canonical CGS shader {name!r} present in {bundle_name!r}; the donor "
                    "pack must contain Unity built-in / UPM shaders only"
                )
            if name.startswith("Reptile/"):
                raise DonorPackError(
                    f"Team Reptile shader {name!r} present in {bundle_name!r}; the donor "
                    "pack must contain Unity built-in / UPM shaders only"
                )
            blob = shader["tree"].get("compressedBlob") or b""
            score = (len(shader["combos"]), len(blob))
            current = global_shaders.get(name)
            if current is None:
                global_shaders[name] = {"shader": shader, "score": score, "bundle": bundle_name}
                continue
            if score > current["score"]:
                # The previous winner becomes a per-bundle override so that
                # bundle keeps the exact variant set Unity compiled for it.
                prev = current["shader"]
                if not prev["combos"] <= shader["combos"]:
                    entry_id = store.add(name, current["bundle"], prev)
                    shader_overrides.setdefault(current["bundle"], {})[name] = entry_id
                global_shaders[name] = {"shader": shader, "score": score, "bundle": bundle_name}
                continue
            if not shader["combos"] <= current["shader"]["combos"]:
                entry_id = store.add(name, bundle_name, shader)
                shader_overrides.setdefault(bundle_name, {})[name] = entry_id
            else:
                deferred.setdefault(name, []).append((bundle_name, shader["combos"]))

        for compute in computes:
            if compute["name"] and compute["name"] not in compute_shaders:
                compute_shaders[compute["name"]] = {
                    "bundle": bundle_name,
                    "name": compute["name"],
                    "path_id": compute["path_id"],
                    "tree": compute["tree"],
                    "externals": compute["externals"],
                }

        votes: Dict[str, List[bool]] = {}
        for mesh in meshes:
            votes.setdefault(mesh["name"], []).append(mesh["readable"])
        mesh_readable[bundle_name] = {name: any(flags) for name, flags in votes.items()}

    # --- second chance for copies the final winner does not cover ---------
    # A bundle scanned before the winning copy may need its own shader copy
    # even though it was a subset of the *then* winner (concrete case: the
    # 36-combo ``Particles/Standard Unlit`` of ``downhill`` lacks
    # ``_ALPHATEST_ON`` in the 40-combo ``enemies`` copy).  Only those bundles
    # are re-read, so the extra cost is one bundle load per affected file.
    final_combos = {name: info["shader"]["combos"] for name, info in global_shaders.items()}
    for name, entries in deferred.items():
        wanted = [bundle for bundle, combos in entries if not combos <= final_combos[name]]
        for bundle_name in wanted:
            if name in shader_overrides.get(bundle_name, {}):
                continue
            shader = _read_shader(os.path.join(android_donor_dir, bundle_name), name)
            if shader is None:
                log(f"  WARN: could not re-read {name!r} from {bundle_name!r}")
                continue
            entry_id = store.add(name, bundle_name, shader)
            shader_overrides.setdefault(bundle_name, {})[name] = entry_id

    # --- mesh readability map (false-only) --------------------------------
    combined_all_unreadable: List[str] = []
    unreadable_by_bundle: Dict[str, List[str]] = {}
    for bundle_name, votes in sorted(mesh_readable.items()):
        names = sorted(name for name, readable in votes.items() if not readable)
        if bundle_name.endswith("_combined_meshes") and not any(votes.values()):
            combined_all_unreadable.append(bundle_name)
        if names:
            unreadable_by_bundle[bundle_name] = names
    mesh_document = {
        "combined_all_unreadable": sorted(combined_all_unreadable),
        "unreadable_by_bundle": unreadable_by_bundle,
        # ``scannedBundles`` lets the loader distinguish "donor bundle present,
        # nothing unreadable" ({}) from "no donor counterpart" (None) exactly
        # like ``audio_mesh._android_readability_map`` does.
        "scannedBundles": sorted(scanned),
    }

    # --- prune overrides that the final global copy already covers ---------
    pruned = 0
    for bundle_name in list(shader_overrides):
        for name in list(shader_overrides[bundle_name]):
            entry_id = shader_overrides[bundle_name][name]
            entry = store.entries.get(entry_id)
            if entry is not None and entry["combos"] <= final_combos.get(name, frozenset()):
                del shader_overrides[bundle_name][name]
                pruned += 1
        if not shader_overrides[bundle_name]:
            del shader_overrides[bundle_name]
    used_overrides = {eid for per in shader_overrides.values() for eid in per.values()}
    for entry_id in list(store.entries):
        if entry_id not in used_overrides:
            del store.entries[entry_id]

    # --- final manifest ---------------------------------------------------
    shader_entries: Dict[str, dict] = {}
    shader_blobs: Dict[str, Dict[str, bytes]] = {}
    for index, name in enumerate(sorted(global_shaders), start=1):
        win = global_shaders[name]
        shader = win["shader"]
        stripped, blobs = _strip_binary_fields(shader["tree"])
        entry_id = f"{index:04d}"
        blob_entries = {
            field: f"{SHADER_DIR}/{entry_id}-{field}.bin" for field in blobs if blobs[field]
        }
        shader_entries[name] = {
            "id": entry_id,
            "name": name,
            "bundle": win["bundle"],
            "path_id": shader["path_id"],
            "variantCount": win["score"][0],
            "blobSize": win["score"][1],
            "tree": stripped,
            "blobEntries": blob_entries,
            "externals": list(shader["externals"]),
            "depPaths": pptr_paths(stripped, shader["externals"]),
        }
        shader_blobs[entry_id] = blobs

    manifest = {
        "formatVersion": FORMAT_VERSION,
        "converterVersion": _converter_version(),
        "createdAt": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "kind": "brc-android-donor-pack",
        "notes": (
            "Clean-room donor pack: Unity built-in/UPM shaders + ComputeShaders "
            "compiled for Android (GLES3/Vulkan) plus the common_game_shaders "
            "catalogue. No Team Reptile asset is included."
        ),
        "source": {
            "androidDonorDir": os.path.basename(android_donor_dir),
            "bundleCount": len(scanned),
        },
        "cgs": cgs_info,
        "shaders": shader_entries,
        "shaderOverrides": {
            entry_id: {
                "id": entry["id"],
                "name": entry["name"],
                "bundle": entry["bundle"],
                "tree": entry["tree"],
                "blobEntries": entry["blob_entries"],
                "externals": entry["externals"],
                "depPaths": entry["dep_paths"],
            }
            for entry_id, entry in sorted(store.entries.items())
        },
        "shaderBundleOverrides": {
            bundle: dict(sorted(per_bundle.items()))
            for bundle, per_bundle in sorted(shader_overrides.items())
        },
        "computeShaders": {
            name: {
                "id": f"{index:04d}",
                "name": name,
                "bundle": entry["bundle"],
                "tree": entry["tree"],
                "externals": list(entry["externals"]),
            }
            for index, (name, entry) in enumerate(sorted(compute_shaders.items()), start=1)
        },
        "stats": {
            "shaderNames": len(shader_entries),
            "shaderOverrideCopies": len(store.entries),
            "shaderOverrideBindings": sum(len(v) for v in shader_overrides.values()),
            "shaderOverridesPruned": pruned,
            "computeShaderNames": len(compute_shaders),
            "scannedBundles": len(scanned),
            "cgsShaders": len(catalog.shaders),
            "unreadableMeshNames": sum(len(v) for v in unreadable_by_bundle.values()),
            "combinedAllUnreadable": len(combined_all_unreadable),
        },
    }

    os.makedirs(os.path.dirname(out_zip_path) or ".", exist_ok=True)
    tmp_path = out_zip_path + ".tmp"
    with zipfile.ZipFile(tmp_path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        archive.writestr(MANIFEST_ENTRY, _json_bytes(_encode_value(manifest)))
        archive.writestr(MESH_ENTRY, _json_bytes(mesh_document))
        for entry in shader_entries.values():
            for field, entry_name in entry["blobEntries"].items():
                archive.writestr(entry_name, shader_blobs[entry["id"]][field])
        for entry in store.entries.values():
            for field, entry_name in entry["blob_entries"].items():
                archive.writestr(entry_name, entry["blobs"][field])
    os.replace(tmp_path, out_zip_path)

    stats = dict(manifest["stats"])
    stats["zipBytes"] = os.path.getsize(out_zip_path)
    stats["seconds"] = round(time.time() - started, 1)
    stats["path"] = out_zip_path
    stats["cgsAbi"] = catalog.abi
    stats["cgsSha256"] = catalog.sha256_hex
    log(
        f"Wrote {out_zip_path} ({stats['zipBytes']} B = "
        f"{stats['zipBytes'] / (1024 * 1024):.2f} MiB) in {stats['seconds']}s"
    )
    log(
        f"  {stats['shaderNames']} engine shader(s) + {stats['computeShaderNames']} "
        f"ComputeShader(s) + {stats['shaderOverrideCopies']} override copy(ies) / "
        f"{stats['shaderOverrideBindings']} binding(s); mesh map: "
        f"{stats['combinedAllUnreadable']} combined bundle(s), "
        f"{stats['unreadableMeshNames']} unreadable mesh name(s)"
    )
    return stats


# ---------------------------------------------------------------------------
# Loader
# ---------------------------------------------------------------------------


class DonorPack:
    """Read-only view of ``brc-android-donor-pack.zip`` (thread-safe)."""

    def __init__(self, zip_path: str):
        self.path = os.path.abspath(zip_path)
        if not os.path.isfile(self.path):
            raise FileNotFoundError(f"donor pack not found: {self.path}")
        self._lock = threading.RLock()
        try:
            self._zip = zipfile.ZipFile(self.path, "r")
        except (zipfile.BadZipFile, OSError) as exc:
            raise DonorPackError(
                f"{self.path!r} is not a readable donor pack: {exc}"
            ) from exc
        try:
            self._manifest = _decode_value(json.loads(self._zip.read(MANIFEST_ENTRY)))
            self._mesh = json.loads(self._zip.read(MESH_ENTRY))
        except KeyError as exc:  # pragma: no cover - corrupt archive
            self._zip.close()
            raise DonorPackError(f"{self.path!r} is not a donor pack (missing {exc})") from exc
        except Exception:
            self._zip.close()
            raise
        self._cached_shaders: Dict[str, dict] = {}
        self._cached_compute: Dict[str, dict] = {}
        format_version = int(self._manifest.get("formatVersion") or 0)
        if format_version != FORMAT_VERSION:
            self._zip.close()
            raise DonorPackError(
                f"unsupported donor pack format {format_version} "
                f"(this converter understands {FORMAT_VERSION})"
            )

    # -- metadata ----------------------------------------------------------

    @property
    def manifest(self) -> dict:
        return self._manifest

    @property
    def cgs_info(self) -> dict:
        return self._manifest.get("cgs") or {}

    @property
    def stats(self) -> dict:
        return self._manifest.get("stats") or {}

    @property
    def abi(self) -> str:
        return str(self.cgs_info.get("abi") or "")

    def summary(self) -> str:
        stats = self.stats
        return (
            f"donor pack {os.path.basename(self.path)} "
            f"({os.path.getsize(self.path) / (1024 * 1024):.2f} MiB): "
            f"{stats.get('shaderNames', 0)} engine shader(s), "
            f"{stats.get('computeShaderNames', 0)} ComputeShader(s), "
            f"{len(self.cgs_info.get('shaders') or {})} canonical CGS shaders "
            f"(abi {self.abi})"
        )

    # -- raw access --------------------------------------------------------

    def _read(self, entry_name: str) -> bytes:
        with self._lock:
            return self._zip.read(entry_name)

    def _materialise(self, raw: dict, kind: str) -> dict:
        # Global entries and override copies both number from "0001", so the
        # cache key must be namespaced (a collision would silently transplant
        # ``Hidden/Nature/Terrain/Utilities`` into every ``Particles/Standard
        # Unlit`` slot -- caught by the v1.2.0 smoke test).
        cache_key = f"{kind}:{raw.get('id')}"
        cached = self._cached_shaders.get(cache_key)
        if cached is not None:
            return cached
        tree = _decode_value(raw["tree"])
        for field, entry_name in (raw.get("blobEntries") or {}).items():
            # ``compressedBlob`` is a ``vector<UInt8>``; ``bytes`` round-trips
            # bit-identically through ``save_typetree`` (probed) and costs 1 MB
            # instead of the ~8 MB a Python ``list[int]`` would.
            tree[field] = self._read(entry_name)
        decoded = {
            "id": raw.get("id", ""),
            "kind": kind,
            "name": raw.get("name", ""),
            "bundle": raw.get("bundle", ""),
            "tree": tree,
            "externals": list(raw.get("externals") or []),
            "depPaths": [list(pair) for pair in raw.get("depPaths") or []],
        }
        self._cached_shaders[cache_key] = decoded
        return decoded

    def _lookup(self, bundle_name: str, name: str) -> Optional[dict]:
        override_id = (
            (self._manifest.get("shaderBundleOverrides") or {})
            .get(bundle_name, {})
            .get(name)
        )
        if override_id:
            raw = (self._manifest.get("shaderOverrides") or {}).get(str(override_id))
            if raw is None:
                raise DonorPackError(f"donor pack override {override_id!r} missing")
            return self._materialise(raw, "override")
        raw = (self._manifest.get("shaders") or {}).get(name)
        if raw is None:
            return None
        return self._materialise(raw, "global")

    # -- public API --------------------------------------------------------

    def shader(self, bundle_name: str, name: str) -> Optional[Tuple[dict, List[List[object]]]]:
        """Return ``(typetree, dep_paths)`` or ``None``.

        The typetree is a fresh deep copy (its compiled blob is shared
        read-only), so a caller may mutate it without affecting other threads.
        """
        entry = self.shader_entry(bundle_name, name)
        if entry is None:
            return None
        return entry["tree"], entry["dep_paths"]

    def shader_entry(self, bundle_name: str, name: str) -> Optional[dict]:
        """Like :meth:`shader` but also returns ``externals``/``id``/``bundle``."""
        with self._lock:
            raw = self._lookup(bundle_name, name)
            if raw is None:
                return None
            tree = raw["tree"]
            blob = tree.get("compressedBlob")
            memo = {id(blob): blob} if blob is not None else {}
            return {
                "id": raw["id"],
                "name": raw["name"] or name,
                "bundle": raw["bundle"] or bundle_name,
                "tree": copy.deepcopy(tree, memo),
                "externals": list(raw["externals"]),
                "dep_paths": [list(pair) for pair in raw["depPaths"]],
            }

    def compute_shader(self, bundle_name: str, name: str) -> Optional[dict]:
        """Return a fresh deep copy of the named ``ComputeShader`` typetree."""
        with self._lock:
            cached = self._cached_compute.get(name)
            if cached is None:
                raw = (self._manifest.get("computeShaders") or {}).get(name)
                if raw is None:
                    return None
                cached = {
                    "id": raw.get("id", ""),
                    "name": name,
                    "bundle": raw.get("bundle", ""),
                    "tree": _decode_value(raw["tree"]),
                    "externals": list(raw.get("externals") or []),
                }
                self._cached_compute[name] = cached
            return copy.deepcopy(cached["tree"])

    def compute_shader_externals(self, name: str) -> List[str]:
        raw = (self._manifest.get("computeShaders") or {}).get(name) or {}
        return list(raw.get("externals") or [])

    def combined_all_unreadable(self, bundle_name: str) -> bool:
        """True when the donor's ``*_combined_meshes`` bundle has 0 readable meshes."""
        return bundle_name in set(self._mesh.get("combined_all_unreadable") or [])

    def mesh_readability_for(self, bundle_name: str) -> Optional[Dict[str, bool]]:
        """``mesh name -> readable`` exactly like ``audio_mesh``'s donor probe.

        ``None`` means "no donor counterpart for this bundle" (audit only);
        ``{}`` means "donor counterpart present, nothing readable", which is
        what makes ``*_combined_meshes`` fully clearable; ``{name: False}``
        lists the names every donor copy keeps unreadable.  Only ``False``
        entries are stored, so the JSON stays ~22 KB compressed.
        """
        if bundle_name not in set(self._mesh.get("scannedBundles") or []):
            return None
        if bundle_name in set(self._mesh.get("combined_all_unreadable") or []):
            return {}
        names = (self._mesh.get("unreadable_by_bundle") or {}).get(bundle_name) or []
        return {name: False for name in names}

    # -- lifecycle ---------------------------------------------------------

    def close(self) -> None:
        with self._lock:
            try:
                self._zip.close()
            finally:
                self._cached_shaders.clear()
                self._cached_compute.clear()

    def __enter__(self) -> "DonorPack":
        return self

    def __exit__(self, *exc_info) -> None:
        self.close()

    def __del__(self):  # pragma: no cover - defensive
        try:
            self._zip.close()
        except Exception:
            pass


__all__ = [
    "FORMAT_VERSION",
    "PACK_FILENAME",
    "MANIFEST_ENTRY",
    "MESH_ENTRY",
    "DonorPack",
    "DonorPackError",
    "export_donor_pack",
    "find_donor_pack",
    "remap_pptrs",
    "pptr_paths",
]
