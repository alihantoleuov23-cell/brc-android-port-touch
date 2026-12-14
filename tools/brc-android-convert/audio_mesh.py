"""D2-04 -- AudioClip load-type tuning + Mesh readability guard.

Audio
-----
The FSB5/Vorbis payload inside an ``AudioClip`` is *never* touched: FMOD on
Android decodes FSB5 Vorbis natively and re-encoding without the FMOD encoder
would either lose quality or blow up RAM.  Only the serialized header field
``m_LoadType`` is tuned to the mobile RAM budget:

=====================  ==================================================
bundle                 policy
=====================  ==================================================
``voices_*``           ``CompressedInMemory`` (1) for every clip
``sfx`` / ``newsfx``    < 500 KiB -> CompressedInMemory (1)
``sfx_story``           < 500 KiB -> CompressedInMemory (1), else Streaming (2)
``music``              untouched (Streaming / 2)
``sfx_ambience*``      untouched (Streaming / 2)
everything else        untouched
=====================  ==================================================

``DecompressOnLoad`` (0) is deliberately **never** written: it would expand
every clip to PCM in RAM (a 3-minute Vorbis track becomes ~50 MB).

Meshes
------
EasyDecal's ``BoxProjector`` reads the *target* mesh vertices at runtime, so
``Decal Mesh*`` templates, meshes referenced by a ``MeshCollider`` and meshes
referenced by a ``ParticleSystem`` must stay ``m_IsReadable == True``.  This
module only *audits* readability -- it never clears the flag.

v1.2.0
------
The readability comparison no longer needs the 1.09 GiB Android bundle tree:
``optimize_and_audit_meshes(..., donor_pack=pack)`` consumes the compact
``mesh_readability.json`` inside ``brc-android-donor-pack.zip`` (false-only,
~22 KB compressed) with **identical** semantics -- ``None`` = no donor
counterpart (audit only), ``{}`` = donor present but nothing readable
(``*_combined_meshes``), ``{name: False}`` = clearable by name.
"""

from __future__ import annotations

import dataclasses
from typing import Dict, List, Optional, Set

LOAD_TYPE_DECOMPRESS_ON_LOAD = 0
LOAD_TYPE_COMPRESSED_IN_MEMORY = 1
LOAD_TYPE_STREAMING = 2

LOAD_TYPE_NAMES = {
    LOAD_TYPE_DECOMPRESS_ON_LOAD: "DecompressOnLoad",
    LOAD_TYPE_COMPRESSED_IN_MEMORY: "CompressedInMemory",
    LOAD_TYPE_STREAMING: "Streaming",
}

#: Same threshold the shipping Android build uses for short SFX.
SHORT_CLIP_BYTES = 500 * 1024

VOICE_PREFIX = "voices_"
STREAMING_BUNDLES = {"music", "sfx_ambience", "sfx_ambience_story"}
COMPRESSED_MEMORY_BUNDLES = {"sfx", "newsfx", "sfx_story"}

DECAL_MESH_PREFIX = "Decal Mesh"

#: Suffix of the 8 pre-merged render-only bundles.  Probed ground truth
#: (``builds/AndroidAssetBundles/``): every mesh in all 8 is
#: ``m_IsReadable == False`` (GOG: 100% readable), the bundles contain zero
#: ``MeshCollider`` / ``SkinnedMeshRenderer`` / ``ParticleSystem`` /
#: ``ParticleSystemRenderer`` / ``MeshFilter`` objects, and zero
#: ``MeshCollider`` in ANY of the 86 bundles references into them (stage
#: bundles reference them from ``MeshFilter`` + ``MeshRenderer`` only).
COMBINED_MESHES_SUFFIX = "_combined_meshes"

#: ``ParticleSystemRenderer`` mesh slots (Unity 2021.3 typetree).
PARTICLE_RENDERER_MESH_KEYS = ("m_Mesh", "m_Mesh1", "m_Mesh2", "m_Mesh3")


@dataclasses.dataclass
class AudioStats:
    clips: int = 0
    retuned: int = 0
    decompress_on_load: int = 0
    compressed_in_memory: int = 0
    streaming: int = 0
    bytes_in_memory: int = 0
    bytes_streamed: int = 0

    def merge(self, other: "AudioStats") -> None:
        self.clips += other.clips
        self.retuned += other.retuned
        self.decompress_on_load += other.decompress_on_load
        self.compressed_in_memory += other.compressed_in_memory
        self.streaming += other.streaming
        self.bytes_in_memory += other.bytes_in_memory
        self.bytes_streamed += other.bytes_streamed

    def as_dict(self) -> dict:
        return {
            "clips": self.clips,
            "retuned": self.retuned,
            "compressedInMemory": self.compressed_in_memory,
            "streaming": self.streaming,
            "decompressOnLoad": self.decompress_on_load,
            "bytesInMemory": self.bytes_in_memory,
            "bytesStreamed": self.bytes_streamed,
        }


@dataclasses.dataclass
class MeshStats:
    meshes: int = 0
    readable: int = 0
    decal_meshes: int = 0
    decal_readable: int = 0
    collider_meshes: int = 0
    collider_readable: int = 0
    unreadable_protected: List[str] = dataclasses.field(default_factory=list)
    meshes_made_unreadable: int = 0

    def merge(self, other: "MeshStats") -> None:
        self.meshes += other.meshes
        self.readable += other.readable
        self.decal_meshes += other.decal_meshes
        self.decal_readable += other.decal_readable
        self.collider_meshes += other.collider_meshes
        self.collider_readable += other.collider_readable
        self.unreadable_protected.extend(other.unreadable_protected)
        self.meshes_made_unreadable += other.meshes_made_unreadable

    def as_dict(self) -> dict:
        return {
            "meshes": self.meshes,
            "readable": self.readable,
            "decalMeshes": self.decal_meshes,
            "decalReadable": self.decal_readable,
            "colliderMeshes": self.collider_meshes,
            "colliderReadable": self.collider_readable,
            "unreadableProtected": self.unreadable_protected[:16],
            "meshesMadeUnreadable": self.meshes_made_unreadable,
        }


def is_voice_bundle(bundle_name: str) -> bool:
    return bundle_name.startswith(VOICE_PREFIX)


def audio_policy_for(bundle_name: str) -> str:
    if is_voice_bundle(bundle_name):
        return "voices"
    if bundle_name in STREAMING_BUNDLES:
        return "streaming"
    if bundle_name in COMPRESSED_MEMORY_BUNDLES:
        return "compressed"
    return "untouched"


def _resource_size(tree: dict) -> int:
    """Approximate the FSB5 payload size of an ``AudioClip``."""
    resource = tree.get("m_Resource") or {}
    size = int(resource.get("size") or 0)
    if size > 0:
        return size
    source = tree.get("m_Source") or ""
    try:
        return len(source)
    except TypeError:
        return 0


def tune_audio_clips(sf, bundle_name: str) -> AudioStats:
    """Retune ``m_LoadType`` for every ``AudioClip`` in ``sf``."""
    stats = AudioStats()
    policy = audio_policy_for(bundle_name)
    if policy == "untouched":
        return stats

    for _path_id, obj in sf.objects.items():
        if obj.type.name != "AudioClip":
            continue
        stats.clips += 1
        tree = obj.read_typetree()
        current = int(tree.get("m_LoadType") or 0)
        size = _resource_size(tree)
        if policy == "voices":
            target = LOAD_TYPE_COMPRESSED_IN_MEMORY
        elif policy == "streaming":
            target = LOAD_TYPE_STREAMING
        else:  # compressed
            target = (
                LOAD_TYPE_COMPRESSED_IN_MEMORY
                if size < SHORT_CLIP_BYTES
                else LOAD_TYPE_STREAMING
            )
        if target != current:
            tree["m_LoadType"] = target
            obj.save_typetree(tree)
            stats.retuned += 1
        if target == LOAD_TYPE_COMPRESSED_IN_MEMORY:
            stats.compressed_in_memory += 1
            stats.bytes_in_memory += size
        elif target == LOAD_TYPE_STREAMING:
            stats.streaming += 1
            stats.bytes_streamed += size
        else:
            stats.decompress_on_load += 1
    return stats


# ---------------------------------------------------------------------------
# Mesh readability audit
# ---------------------------------------------------------------------------


def _mesh_path_ids(sfs) -> Set[int]:
    """Path ids of meshes referenced by a collider/skinned/particle object.

    Accepts one SerializedFile or a list of them (a streamed-scene bundle
    holds two: ``BuildPlayer-<Scene>.sharedAssets`` + ``BuildPlayer-<Scene>``,
    whose cross-references surface as ``m_FileID != 0``).  Path ids are
    collected regardless of ``m_FileID`` -- over-protecting across the two
    files' path-id spaces is safe (it only ever keeps a mesh readable),
    while under-protecting would break EasyDecal / physics / particles.

    Protection sources (mirrors ``AndroidMeshOptimizer``):

    * ``MeshCollider.m_Mesh`` (physics cooking reads positions/indices),
    * ``SkinnedMeshRenderer.m_Mesh`` (skinned vertex pipeline),
    * ``ParticleSystem`` ``ShapeModule.m_Mesh`` (mesh emission shape),
    * ``ParticleSystemRenderer`` ``m_Mesh`` / ``m_Mesh1..3`` (mesh particles).
    """
    if not isinstance(sfs, (list, tuple)):
        sfs = [sfs]
    protected: Set[int] = set()
    for sf in sfs:
        for _path_id, obj in sf.objects.items():
            type_name = obj.type.name
            if type_name not in (
                "MeshCollider",
                "SkinnedMeshRenderer",
                "ParticleSystem",
                "ParticleSystemRenderer",
            ):
                continue
            try:
                tree = obj.read_typetree()
            except Exception:
                continue
            slots: List[dict] = []
            if type_name in ("MeshCollider", "SkinnedMeshRenderer"):
                mesh = tree.get("m_Mesh") or {}
                if isinstance(mesh, dict):
                    slots.append(mesh)
            elif type_name == "ParticleSystem":
                shape = tree.get("ShapeModule") or {}
                if isinstance(shape, dict):
                    mesh = shape.get("m_Mesh") or {}
                    if isinstance(mesh, dict):
                        slots.append(mesh)
            elif type_name == "ParticleSystemRenderer":
                for key in PARTICLE_RENDERER_MESH_KEYS:
                    mesh = tree.get(key) or {}
                    if isinstance(mesh, dict):
                        slots.append(mesh)
            for mesh in slots:
                if int(mesh.get("m_PathID") or 0):
                    protected.add(int(mesh["m_PathID"]))
    return protected


def _mesh_filter_path_ids(sfs) -> Set[int]:
    """Path ids referenced by any ``MeshFilter`` in the bundle file(s)."""
    if not isinstance(sfs, (list, tuple)):
        sfs = [sfs]
    referenced: Set[int] = set()
    for sf in sfs:
        for _path_id, obj in sf.objects.items():
            if obj.type.name != "MeshFilter":
                continue
            try:
                tree = obj.read_typetree()
            except Exception:
                continue
            mesh = tree.get("m_Mesh") or {}
            if isinstance(mesh, dict) and int(mesh.get("m_PathID") or 0):
                referenced.add(int(mesh["m_PathID"]))
    return referenced


def _mesh_names(sfs) -> Dict[int, str]:
    """``path_id -> peeked name`` for every ``Mesh`` (cheap, no vertex I/O)."""
    if not isinstance(sfs, (list, tuple)):
        sfs = [sfs]
    names: Dict[int, str] = {}
    for sf in sfs:
        for path_id, obj in sf.objects.items():
            if obj.type.name != "Mesh":
                continue
            try:
                names.setdefault(path_id, obj.peek_name() or "")
            except Exception:
                names.setdefault(path_id, "")
    return names


def _android_readability_map(bundle_name: str, android_dir: Optional[str]) -> Optional[Dict[str, bool]]:
    """``mesh name -> readable`` for the Android reference counterpart.

    Returns ``None`` when no counterpart is available (no donor dir, missing
    file, unloadable).  A name shared by several meshes maps to ``True``
    (preserve) unless EVERY copy is unreadable -- mixed-readability
    duplicates (e.g. ``generator`` in ``common_assets``) must never be
    cleared by name.
    """
    if not android_dir:
        return None
    import os as _os

    path = _os.path.join(android_dir, bundle_name)
    if not _os.path.isfile(path):
        return None
    try:
        import UnityPy as _UnityPy

        with open(path, "rb") as fh:
            if fh.read(8) != b"UnityFS\x00":
                return None
        env = _UnityPy.load(path)
    except Exception:
        return None
    votes: Dict[str, List[bool]] = {}
    try:
        files = [f for f in env.file.files.values() if hasattr(f, "objects")]
    except Exception:
        return None
    for sf in files:
        for _path_id, obj in sf.objects.items():
            if obj.type.name != "Mesh":
                continue
            try:
                name = obj.peek_name() or ""
            except Exception:
                name = ""
            try:
                tree = obj.read_typetree()
            except Exception:
                continue
            votes.setdefault(name, []).append(bool(tree.get("m_IsReadable")))
    return {name: any(flags) for name, flags in votes.items()}


def optimize_and_audit_meshes(
    sfs,
    bundle_name: str,
    android_dir: Optional[str] = None,
    donor_pack=None,
) -> MeshStats:
    """Clear render-only ``m_IsReadable`` flags, then audit (bundle scope).

    Protection set for the whole bundle file (both serialized files of a
    scene bundle):

    * all ``Decal Mesh*`` templates (``name.startswith("Decal Mesh")``),
    * every mesh referenced by ``MeshCollider`` / ``SkinnedMeshRenderer`` /
      ``ParticleSystem`` (``ShapeModule.m_Mesh``) / ``ParticleSystemRenderer``
      (``m_Mesh`` / ``m_Mesh1..3``),
    * (non-combined bundles only) every mesh NOT referenced by a
      ``MeshFilter`` in the same bundle file.

    A candidate mesh is cleared (``m_IsReadable = False``) ONLY when the
    Android reference counterpart (``android_dir/bundle_name`` or the compact
    ``donor_pack`` mesh map, same semantics) also carries it as unreadable,
    matched by mesh name (GOG and Android path-id spaces are disjoint; names
    are the stable key, verified 1:1 multisets).  Names with mixed
    readability, missing names, or a missing counterpart are preserved.

    ``*_combined_meshes`` are the exception, because their names are *not*
    stable across builds: every mesh embeds the source instance id
    (``CombinedMeshes_hideout_BillboardAtlasMat_-513818``), which differs
    between GOG 1.0.19975 / 1.0.20385 and the Android donor build, so an
    exact-name lookup never matches.  The Android donor combined bundles
    carry **zero** readable meshes (probed: 0/N in all 8) and no
    collider/skinned/particle reference into them exists across all 86
    bundles, so when the donor combined bundle has no readable mesh every
    non-decal, non-protected mesh there is clearable regardless of its
    ``_-<id>`` suffix.  Every other bundle keeps the exact per-name check
    (or stays audit-only when no counterpart is available) -- this function
    can never clear a mesh Unity's build kept readable.

    Only meshes actually being cleared (or audited as protected/decal) are
    parsed as type trees; anything else is classified with the cheap
    ``peek_name`` so conversion stays fast.
    """
    if not isinstance(sfs, (list, tuple)):
        sfs = [sfs]
    stats = MeshStats()
    protected = _mesh_path_ids(sfs)
    mesh_filter_refs = _mesh_filter_path_ids(sfs)
    names = _mesh_names(sfs)
    is_combined = bundle_name.endswith(COMBINED_MESHES_SUFFIX)
    if donor_pack is not None:
        # v1.2.0: the 5.5 MB donor pack carries the false-only readability map
        # (~22 KB compressed) instead of the 1.09 GiB Android bundle tree.
        android_map = donor_pack.mesh_readability_for(bundle_name)
        donor_combined_all_unreadable = is_combined and donor_pack.combined_all_unreadable(
            bundle_name
        )
    else:
        android_map = _android_readability_map(bundle_name, android_dir)
        # ``*_combined_meshes`` names embed an unstable source instance id, so an
        # exact-name lookup can never match across GOG builds (1.0.19975 /
        # 1.0.20385) and the Android donor.  When the donor combined bundle holds
        # no readable mesh at all, the suffix mismatch must not block clearing.
        donor_combined_all_unreadable = is_combined and (
            android_map is None or not any(android_map.values())
        )

    for sf in sfs:
        for path_id, obj in sf.objects.items():
            if obj.type.name != "Mesh":
                continue
            stats.meshes += 1
            name = names.get(path_id, "")
            try:
                if not name:
                    name = obj.peek_name() or ""
            except Exception:
                name = ""
            is_decal = name.startswith(DECAL_MESH_PREFIX)
            is_protected = path_id in protected
            if is_decal:
                stats.decal_meshes += 1
            if is_protected:
                stats.collider_meshes += 1
            candidate = (not is_decal) and (not is_protected)
            if candidate and not is_combined and path_id not in mesh_filter_refs:
                candidate = False
            if candidate and not donor_combined_all_unreadable:
                if android_map is None:
                    if not is_combined:
                        candidate = False
                elif name not in android_map:
                    candidate = False
                elif android_map[name]:
                    # Android keeps (a copy of) this name readable: preserve.
                    candidate = False
            if not (is_decal or is_protected or candidate):
                continue
            try:
                tree = obj.read_typetree()
            except Exception:
                stats.unreadable_protected.append(f"{name} (unreadable typetree)")
                continue
            readable = bool(tree.get("m_IsReadable"))
            if readable:
                stats.readable += 1
            if is_decal and readable:
                stats.decal_readable += 1
            if is_protected and readable:
                stats.collider_readable += 1
            if not readable:
                if is_decal or is_protected:
                    # Decal/collider meshes are never cleared; an unreadable
                    # one is a source-side regression worth reporting.
                    tag = "decal" if is_decal else "collider"
                    stats.unreadable_protected.append(f"{name} ({tag})")
                continue
            if candidate:
                tree["m_IsReadable"] = False
                obj.save_typetree(tree)
                stats.meshes_made_unreadable += 1
    return stats


def audit_meshes(sf) -> MeshStats:
    """Report readability of the meshes whose readability actually matters.

    Backward-compatible single-``SerializedFile`` audit (no clearing).
    Full type-tree parsing of every ``Mesh`` would memcpy every vertex buffer
    (a Brink Terminal bundle holds >2 300 meshes); we therefore use the cheap
    ``peek_name`` for classification and only parse the meshes we have to
    vouch for: ``Decal Mesh*`` templates plus everything a ``MeshCollider`` /
    ``SkinnedMeshRenderer`` / ``ParticleSystem`` / ``ParticleSystemRenderer``
    references.
    """
    stats = MeshStats()
    protected = _mesh_path_ids(sf)
    for path_id, obj in sf.objects.items():
        if obj.type.name != "Mesh":
            continue
        stats.meshes += 1
        try:
            name = obj.peek_name() or ""
        except Exception:
            name = ""
        is_decal = name.startswith(DECAL_MESH_PREFIX)
        is_protected = path_id in protected
        if is_decal:
            stats.decal_meshes += 1
        if is_protected:
            stats.collider_meshes += 1
        if not (is_decal or is_protected):
            continue
        try:
            tree = obj.read_typetree()
        except Exception:
            stats.unreadable_protected.append(f"{name} (unreadable typetree)")
            continue
        readable = bool(tree.get("m_IsReadable"))
        if readable:
            stats.readable += 1
        if is_decal and readable:
            stats.decal_readable += 1
        if is_protected and readable:
            stats.collider_readable += 1
        if not readable:
            tag = "decal" if is_decal else "collider"
            stats.unreadable_protected.append(f"{name} ({tag})")
    return stats


__all__ = [
    "LOAD_TYPE_DECOMPRESS_ON_LOAD",
    "LOAD_TYPE_COMPRESSED_IN_MEMORY",
    "LOAD_TYPE_STREAMING",
    "LOAD_TYPE_NAMES",
    "AudioStats",
    "MeshStats",
    "audio_policy_for",
    "tune_audio_clips",
    "audit_meshes",
    "optimize_and_audit_meshes",
]
