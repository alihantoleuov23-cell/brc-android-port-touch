"""D2-03 -- ASTC texture / cubemap transcoder for Android (GLES3 + Vulkan).

Mirrors the texture rules proven in the Pass 6 / Pass 8 / Pass 9 Android builds:

==============  ==================================================================
class           result
==============  ==================================================================
LUT             ``RGBA32``, 1 mip, aniso 0 (``ldr_lll1``, ``areatex``, ``searchtex``,
                ``palet*``, ``ramp*``, <=256x16 strips)
UI / 2D         ``ASTC_4x4``, 1 mip, aniso 0 (``sactx-*``, sprite atlases, dance
                wheel, minimap, fonts / SDF atlases, ``graffitiTargetRing``)
normal maps     ``ASTC_4x4``, full mip chain, linear profile
graffiti        ``ASTC_4x4``, full mip chain
shadowmask      ``ASTC_6x6``, authored mip count, linear profile, aniso 0
skybox          ``ASTC_6x6``, authored mip count, aniso 0
world / prop    ``ASTC_6x6``, full mip chain, aniso capped at 8
==============  ==================================================================

Every payload is written into the bundle's ``.resS`` (Unity's own layout) with
``m_StreamData`` pointing at ``archive:/CAB-x/CAB-x.resS``; bundles that had no
``.resS`` keep their textures inline.  ``m_CompleteImageSize`` / ``m_MipCount`` /
``m_TextureFormat`` / ``m_IsReadable`` are always recomputed, so the result is a
100% valid Unity ``2021.3.27f1`` Android texture.
"""

from __future__ import annotations

import dataclasses
import re
import threading
from typing import Dict, Iterable, List, Optional, Tuple

import astc_encoder
from PIL import Image
from UnityPy.enums import BuildTarget, TextureFormat
from UnityPy.export.Texture2DConverter import parse_image_data

# ---------------------------------------------------------------------------
# Constants
# ---------------------------------------------------------------------------

ASTC_4X4 = 48  # Unity TextureFormat.ASTC_RGB_4x4 -- what the shipping build uses
ASTC_6X6 = 50  # Unity TextureFormat.ASTC_RGB_6x6 -- ditto
RGBA32 = 4

#: Source formats we know how to decode (everything a Windows bundle can hold).
DESKTOP_FORMATS = {
    TextureFormat.DXT1,
    TextureFormat.DXT5,
    TextureFormat.BC4,
    TextureFormat.BC5,
    TextureFormat.BC6H,
    TextureFormat.BC7,
    TextureFormat.ARGB4444,
    TextureFormat.RGB565,
    TextureFormat.RGBA4444,
    TextureFormat.Alpha8,
    TextureFormat.RGB24,
    TextureFormat.RGBA32,
    TextureFormat.ARGB32,
    TextureFormat.BGRA32,
    TextureFormat.RGBAHalf,
    TextureFormat.RGHalf,
    TextureFormat.RHalf,
    TextureFormat.RFloat,
    TextureFormat.RGFloat,
    TextureFormat.RGBAFloat,
    TextureFormat.R8,
}

#: Formats that are already Android-native and can be left untouched.
ANDROID_NATIVE_FORMATS = {
    TextureFormat.ETC_RGB4,
    TextureFormat.ETC2_RGB,
    TextureFormat.ETC2_RGBA8,
    TextureFormat.ETC2_RGBA1,
    TextureFormat.EAC_R,
    TextureFormat.EAC_RG,
    TextureFormat.ETC2_RGB,
}

LUT_NAME_PATTERNS = (
    re.compile(r"ldr_lll1", re.I),
    re.compile(r"areatex", re.I),
    re.compile(r"searchtex", re.I),
    re.compile(r"palet", re.I),
    re.compile(r"ramp", re.I),
)

UI_NAME_PATTERNS = (
    re.compile(r"^sactx-", re.I),
    re.compile(r"spriteatlas", re.I),
    re.compile(r"dancewheel", re.I),
    re.compile(r"graffititargetring", re.I),
    re.compile(r"sdf[ _]?atlas", re.I),
    re.compile(r"font[ _]?texture", re.I),
    re.compile(r"glyph", re.I),
)

NORMAL_NAME_PATTERNS = (
    re.compile(r"normal", re.I),
    re.compile(r"[_\-.]nrm\b", re.I),
    re.compile(r"[_\-.]bump", re.I),
    re.compile(r"_n\.(png|tga)$", re.I),
)

UI_BUNDLES = {
    "user_interface",
    "in_game_assets",
    "minimap",
    "stable_fonts",
    "stable_fonts_extended",
    "japanese_fonts",
}

SKYBOX_BUNDLES = {
    "downhill_skybox",
    "hideout_pyramid_skybox",
    "osaka_skybox",
    "pyramid_skybox",
    "square_skybox",
    "tower_skyboxes",
}

#: Never downscale these -- they carry baked lighting / projection data where a
#: resize would visibly change the shipped look.
NEVER_DOWNSCALE = (
    re.compile(r"shadowmask", re.I),
    re.compile(r"lightmap", re.I),
    re.compile(r"skybox|cyberfunk_", re.I),
    re.compile(r"^sactx-", re.I),
    re.compile(r"sdf[ _]?atlas", re.I),
)

#: Trivial sizes below which a mip chain is pointless.
MIN_MIP_SIZE = 32


class TextureTranscodeError(RuntimeError):
    pass


# ---------------------------------------------------------------------------
# Format helpers
# ---------------------------------------------------------------------------

_UNCOMPRESSED_BPP = {
    TextureFormat.Alpha8: 1,
    TextureFormat.R8: 1,
    TextureFormat.ARGB4444: 2,
    TextureFormat.RGB565: 2,
    TextureFormat.RGBA4444: 2,
    TextureFormat.RGBAHalf: 8,
    TextureFormat.RGB24: 3,
    TextureFormat.RGBA32: 4,
    TextureFormat.ARGB32: 4,
    TextureFormat.BGRA32: 4,
    TextureFormat.RFloat: 4,
    TextureFormat.RGBAFloat: 16,
}

_BLOCK_BYTES = {
    TextureFormat.DXT1: (4, 4, 8),
    TextureFormat.DXT5: (4, 4, 16),
    TextureFormat.BC4: (4, 4, 8),
    TextureFormat.BC5: (4, 4, 16),
    TextureFormat.BC6H: (4, 4, 16),
    TextureFormat.BC7: (4, 4, 16),
}


def mip0_size(fmt: int, width: int, height: int) -> int:
    """Byte size of mip 0 (one face) for ``fmt``."""
    tf = TextureFormat(fmt)
    if tf in _UNCOMPRESSED_BPP:
        return width * height * _UNCOMPRESSED_BPP[tf]
    if tf in _BLOCK_BYTES:
        bx, by, nbytes = _BLOCK_BYTES[tf]
        return ((width + bx - 1) // bx) * ((height + by - 1) // by) * nbytes
    raise TextureTranscodeError(f"unsupported texture format for size calc: {tf.name}")


def mip_count_for(width: int, height: int) -> int:
    count = 1
    while width > 1 or height > 1:
        width = max(1, width // 2)
        height = max(1, height // 2)
        count += 1
    return count


# ---------------------------------------------------------------------------
# ASTC encoding (thread-local contexts)
# ---------------------------------------------------------------------------


class AstcEncoder:
    """Thin wrapper around ``astc_encoder`` with per-thread context caching."""

    QUALITY = {
        "fast": astc_encoder.ASTCQualityPreset.FAST,
        "medium": astc_encoder.ASTCQualityPreset.MEDIUM,
        "thorough": astc_encoder.ASTCQualityPreset.THOROUGH,
    }

    def __init__(self, quality: str = "medium", max_threads: int = 1):
        try:
            self.quality = self.QUALITY[quality]
        except KeyError:
            raise TextureTranscodeError(f"unknown quality {quality!r}")
        self.max_threads = max(1, int(max_threads))
        self._local = threading.local()

    def _context(self, block: int, profile: astc_encoder.ASTCProfile, threads: int):
        cache = getattr(self._local, "cache", None)
        if cache is None:
            cache = self._local.cache = {}
        key = (block, int(profile), threads)
        context = cache.get(key)
        if context is None:
            config = astc_encoder.ASTCConfig(
                profile,
                block,
                block,
                block_z=1,
                quality=self.quality,
                flags=astc_encoder.ASTCConfigFlags.USE_DECODE_UNORM8,
            )
            context = astc_encoder.ASTCContext(config, threads=threads)
            cache[key] = context
        return context

    def compress(self, image: Image.Image, block: int, profile: astc_encoder.ASTCProfile,
                 threads: int = 1) -> bytes:
        if image.mode != "RGBA":
            image = image.convert("RGBA")
        threads = max(1, min(threads, self.max_threads))
        context = self._context(block, profile, threads)
        astc_image = astc_encoder.ASTCImage(
            astc_encoder.ASTCType.U8, image.width, image.height, 1, image.tobytes()
        )
        return context.compress(astc_image, astc_encoder.ASTCSwizzle())


# ---------------------------------------------------------------------------
# Classification
# ---------------------------------------------------------------------------


@dataclasses.dataclass
class TexturePlan:
    path_id: int
    name: str
    kind: str
    src_format: int
    dst_format: int
    block: int
    profile: astc_encoder.ASTCProfile
    width: int
    height: int
    faces: int
    src_mips: int
    dst_mips: int
    aniso: int
    keep_inline: bool = False
    readable: bool = False

    @property
    def pixels(self) -> int:
        return self.width * self.height * self.faces

    def as_dict(self) -> dict:
        return {
            "name": self.name,
            "kind": self.kind,
            "srcFormat": self.src_format,
            "dstFormat": self.dst_format,
            "size": [self.width, self.height],
            "faces": self.faces,
            "mips": self.dst_mips,
            "aniso": self.aniso,
        }


def _matches(patterns: Iterable[re.Pattern], text: str) -> bool:
    return any(p.search(text) for p in patterns)


def classify_texture(bundle_name: str, name: str, is_cubemap: bool) -> str:
    lowered = (name or "").lower()
    if _matches(LUT_NAME_PATTERNS, name or ""):
        return "lut"
    if "shadowmask" in lowered:
        return "shadowmask"
    if is_cubemap or bundle_name in SKYBOX_BUNDLES or "skybox" in lowered:
        return "skybox"
    if bundle_name in UI_BUNDLES or _matches(UI_NAME_PATTERNS, name or ""):
        return "ui"
    if _matches(NORMAL_NAME_PATTERNS, name or ""):
        return "normal"
    if bundle_name == "graffiti" or "/graffiti/" in lowered:
        return "graffiti"
    return "world"


def plan_texture(
    path_id: int,
    tree: dict,
    bundle_name: str,
    is_cubemap: bool,
) -> Optional[TexturePlan]:
    """Build a :class:`TexturePlan`, or ``None`` when the texture has no pixels."""
    width = int(tree.get("m_Width") or 0)
    height = int(tree.get("m_Height") or 0)
    if width <= 0 or height <= 0:
        return None
    src_format = int(tree.get("m_TextureFormat") or RGBA32)
    if src_format not in {int(f) for f in DESKTOP_FORMATS}:
        return None  # already Android-native / unknown -> leave alone
    name = tree.get("m_Name") or ""
    kind = classify_texture(bundle_name, name, is_cubemap)
    colorspace = tree.get("m_ColorSpace")
    faces = int(tree.get("m_ImageCount") or 1) if is_cubemap else 1
    src_mips = max(1, int(tree.get("m_MipCount") or 1))
    settings = tree.get("m_TextureSettings") or {}
    src_aniso = int(settings.get("m_Aniso") or 0)

    profile = astc_encoder.ASTCProfile.LDR_SRGB if colorspace else astc_encoder.ASTCProfile.LDR

    if kind == "lut":
        dst_format, block, aniso, dst_mips = RGBA32, 0, 0, 1
        profile = astc_encoder.ASTCProfile.LDR
    elif kind == "ui":
        dst_format, block, aniso = ASTC_4X4, 4, 0
        dst_mips = 1
    elif kind == "normal":
        dst_format, block, aniso = ASTC_4X4, 4, min(src_aniso, 8)
        dst_mips = mip_count_for(width, height)
        profile = astc_encoder.ASTCProfile.LDR
    elif kind == "graffiti":
        dst_format, block, aniso = ASTC_4X4, 4, min(src_aniso, 8)
        dst_mips = mip_count_for(width, height)
    elif kind in ("shadowmask", "skybox"):
        dst_format, block, aniso = ASTC_6X6, 6, 0
        dst_mips = src_mips
        if kind == "shadowmask":
            profile = astc_encoder.ASTCProfile.LDR
    else:  # world / prop / character
        dst_format, block, aniso = ASTC_6X6, 6, min(src_aniso, 8)
        if src_mips > 1 or min(width, height) >= 128:
            dst_mips = mip_count_for(width, height)
        else:
            dst_mips = 1

    if dst_mips > 1 and min(width, height) < MIN_MIP_SIZE:
        dst_mips = mip_count_for(width, height)

    return TexturePlan(
        path_id=path_id,
        name=name,
        kind=kind,
        src_format=src_format,
        dst_format=dst_format,
        block=block,
        profile=profile,
        width=width,
        height=height,
        faces=faces,
        src_mips=src_mips,
        dst_mips=max(1, dst_mips),
        aniso=aniso,
    )


# ---------------------------------------------------------------------------
# Pixel work
# ---------------------------------------------------------------------------


def _decode_face(data: bytes, width: int, height: int, fmt: int) -> Image.Image:
    """Decode mip 0 of one face, keeping Unity's bottom-up row order."""
    size = mip0_size(fmt, width, height)
    chunk = data[:size]
    if len(chunk) < size:
        chunk = chunk + bytes(size - len(chunk))
    image = parse_image_data(
        chunk,
        width,
        height,
        TextureFormat(fmt),
        (2021, 3, 27, 0),
        BuildTarget.StandaloneWindows64,
        None,
        False,  # keep Unity's native bottom-up orientation
    )
    return image.convert("RGBA")


def _resize_max(image: Image.Image, max_size: int) -> Image.Image:
    longest = max(image.width, image.height)
    if longest <= max_size:
        return image
    scale = max_size / float(longest)
    size = (max(1, int(round(image.width * scale))), max(1, int(round(image.height * scale))))
    return image.resize(size, Image.Resampling.LANCZOS)


def _mip_chain(image: Image.Image, mip_count: int) -> List[Image.Image]:
    chain = [image]
    current = image
    for _ in range(mip_count - 1):
        width = max(1, current.width // 2)
        height = max(1, current.height // 2)
        if width == current.width and height == current.height:
            break
        current = current.resize((width, height), Image.Resampling.LANCZOS)
        chain.append(current)
    return chain


def transcode_texture(
    data: bytes,
    plan: TexturePlan,
    encoder: AstcEncoder,
    max_size: int = 2048,
    astc_threads: int = 1,
) -> Tuple[bytes, int, int, int]:
    """Return ``(payload, width, height, mip_count)`` for one texture."""
    face_size = mip0_size(plan.src_format, plan.width, plan.height)
    payload = bytearray()
    out_width, out_height, out_mips = plan.width, plan.height, plan.dst_mips

    for face in range(plan.faces):
        chunk = data[face * face_size:(face + 1) * face_size]
        image = _decode_face(chunk, plan.width, plan.height, plan.src_format)
        if plan.kind != "lut":
            # Baked lighting, projected skyboxes, packed atlases and fonts are
            # never downscaled: they are already authored at their final size.
            if plan.kind in ("shadowmask", "skybox", "ui") or _matches(
                NEVER_DOWNSCALE, plan.name or ""
            ):
                cap = max(plan.width, plan.height)
            else:
                cap = max_size
            image = _resize_max(image, cap)
        chain = _mip_chain(image, plan.dst_mips)

        if plan.dst_format == RGBA32:
            if plan.src_format == int(TextureFormat.Alpha8):
                # Alpha8 -> RGBA32: replicate luminance so both '.rgb' and '.a'
                # consumers keep working.
                r, g, b, a = image.split()
                image = Image.merge("RGBA", (a, a, a, a))
                chain = [image]
            for level in chain:
                payload += level.tobytes()
        else:
            for level in chain:
                payload += encoder.compress(level, plan.block, plan.profile, astc_threads)

        out_width, out_height = image.width, image.height
        out_mips = len(chain)

    return bytes(payload), out_width, out_height, out_mips


# ---------------------------------------------------------------------------
# Resource (.resS) rebuild
# ---------------------------------------------------------------------------


def _walk_streaming(value, callback) -> bool:
    changed = False
    if isinstance(value, dict):
        if {"offset", "size", "path"} <= set(value.keys()) and isinstance(value.get("path"), str):
            changed |= callback(value)
            return changed
        for item in value.values():
            changed |= _walk_streaming(item, callback)
    elif isinstance(value, (list, tuple)):
        for item in value:
            changed |= _walk_streaming(item, callback)
    return changed


@dataclasses.dataclass
class TextureStats:
    converted: int = 0
    skipped: int = 0
    astc4x4: int = 0
    astc6x6: int = 0
    rgba32: int = 0
    downscaled: int = 0
    res_entries: int = 0
    res_size: int = 0
    kinds: Dict[str, int] = dataclasses.field(default_factory=dict)

    def merge(self, other: "TextureStats") -> None:
        self.converted += other.converted
        self.skipped += other.skipped
        self.astc4x4 += other.astc4x4
        self.astc6x6 += other.astc6x6
        self.rgba32 += other.rgba32
        self.downscaled += other.downscaled
        self.res_entries += other.res_entries
        self.res_size += other.res_size
        for key, value in other.kinds.items():
            self.kinds[key] = self.kinds.get(key, 0) + value

    def as_dict(self) -> dict:
        return {
            "converted": self.converted,
            "skipped": self.skipped,
            "astc4x4": self.astc4x4,
            "astc6x6": self.astc6x6,
            "rgba32": self.rgba32,
            "downscaled": self.downscaled,
            "resEntries": self.res_entries,
            "resSize": self.res_size,
            "kinds": dict(sorted(self.kinds.items())),
        }


def transcode_bundle(
    sfs,
    bundle_file,
    bundle_name: str,
    encoder: AstcEncoder,
    max_size: int = 2048,
    astc_threads: int = 1,
    log=None,
) -> TextureStats:
    """Transcode every convertible texture in **all** serialized files of a bundle.

    A streamed-scene bundle carries two SerializedFiles
    (``BuildPlayer-<Scene>.sharedAssets`` + ``BuildPlayer-<Scene>``); both are
    processed and each ``.resS`` resource stream is rebuilt independently.
    """
    if not isinstance(sfs, (list, tuple)):
        sfs = [sfs]
    stats = TextureStats()

    # ---- locate every .resS node and the StreamingInfo path that maps to it --
    res_nodes = {name: reader for name, reader in bundle_file.files.items() if name.endswith(".resS")}
    old_bytes: Dict[str, bytes] = {}
    old_flags: Dict[str, int] = {}
    for name, reader in res_nodes.items():
        old_bytes[name] = bytes(reader.bytes)
        old_flags[name] = getattr(reader, "flags", 0)

    def _res_name_from_path(path: str) -> Optional[str]:
        if not path:
            return None
        name = path.rsplit("/", 1)[-1]
        return name if name in res_nodes else None

    # ---- collect plans ---------------------------------------------------
    plans: List[TexturePlan] = []
    owners: Dict[int, Tuple[object, object]] = {}  # id(plan) -> (obj, tree)
    for sf in sfs:
        for path_id, obj in list(sf.objects.items()):
            if obj.type.name not in ("Texture2D", "Cubemap"):
                continue
            tree = obj.read_typetree()
            plan = plan_texture(path_id, tree, bundle_name, obj.type.name == "Cubemap")
            if plan is None:
                stats.skipped += 1
                continue
            owners[id(plan)] = (obj, tree)
            plans.append(plan)

    # ---- rebuild each .resS, preserving non-texture streaming payloads ----
    buffers: Dict[str, bytearray] = {name: bytearray() for name in res_nodes}
    referenced: Dict[str, bool] = {name: False for name in res_nodes}
    needle_cache = {name: f"archive:/{name.rsplit('.', 1)[0]}/{name}".encode() for name in res_nodes}
    for sf in sfs:
        for path_id, obj in list(sf.objects.items()):
            if obj.type.name in ("Texture2D", "Cubemap"):
                continue
            try:
                raw = obj.get_raw_data()
            except Exception:
                continue
            hit = None
            for name, needle in needle_cache.items():
                if needle in raw:
                    hit = name
                    break
            if hit is None:
                continue
            referenced[hit] = True
            tree = obj.read_typetree()

            def _copy(info, _buf=buffers[hit], _old=old_bytes[hit], _name=hit):
                offset = int(info.get("offset") or 0)
                size = int(info.get("size") or 0)
                if _res_name_from_path(info.get("path") or "") != _name or size <= 0:
                    return False
                chunk = _old[offset:offset + size]
                info["offset"] = len(_buf)
                info["size"] = len(chunk)
                _buf += chunk
                stats.res_entries += 1
                return True

            if _walk_streaming(tree, _copy):
                obj.save_typetree(tree)

    # A .resS that no texture of *this* bundle references is left untouched.
    active_res = set()
    for plan in plans:
        _obj, tree = owners[id(plan)]
        name = _res_name_from_path((tree.get("m_StreamData") or {}).get("path") or "")
        if name:
            active_res.add(name)
    for name in active_res:
        referenced[name] = True

    # ---- transcode (largest first to shorten the critical path) ----------
    for plan in sorted(plans, key=lambda p: -p.pixels):
        obj, tree = owners[id(plan)]
        res_name = _res_name_from_path((tree.get("m_StreamData") or {}).get("path") or "")
        try:
            raw = obj.read().get_image_data()
        except Exception:
            stats.skipped += 1
            continue
        payload, width, height, mips = transcode_texture(
            raw, plan, encoder, max_size=max_size, astc_threads=astc_threads
        )
        if (width, height) != (plan.width, plan.height):
            stats.downscaled += 1

        tree["m_Width"] = width
        tree["m_Height"] = height
        tree["m_TextureFormat"] = plan.dst_format
        tree["m_MipCount"] = mips
        tree["m_CompleteImageSize"] = len(payload)
        tree["m_IsReadable"] = False
        if "m_MipsStripped" in tree:
            tree["m_MipsStripped"] = 0
        settings = tree.get("m_TextureSettings") or {}
        settings["m_Aniso"] = plan.aniso
        tree["m_TextureSettings"] = settings

        if res_name:
            buffer = buffers[res_name]
            offset = len(buffer)
            buffer += payload
            tree["image data"] = b""
            tree["m_StreamData"] = {
                "offset": offset,
                "size": len(payload),
                "path": f"archive:/{res_name.rsplit('.', 1)[0]}/{res_name}",
            }
        else:
            tree["image data"] = payload
            tree["m_StreamData"] = {"offset": 0, "size": 0, "path": ""}

        obj.save_typetree(tree)
        stats.converted += 1
        stats.kinds[plan.kind] = stats.kinds.get(plan.kind, 0) + 1
        if plan.dst_format == ASTC_4X4:
            stats.astc4x4 += 1
        elif plan.dst_format == ASTC_6X6:
            stats.astc6x6 += 1
        else:
            stats.rgba32 += 1

    # ---- swap the rebuilt .resS nodes ------------------------------------
    from UnityPy.streams import EndianBinaryWriter

    for name in res_nodes:
        if not referenced[name]:
            continue
        buffer = buffers[name]
        bundle_file.files.pop(name, None)
        if buffer:
            writer = EndianBinaryWriter(bytes(buffer))
            writer.name = name
            writer.flags = old_flags[name]
            bundle_file.files[name] = writer
            stats.res_size += len(buffer)

    if log and (stats.converted or stats.skipped):
        log(
            f"    textures: {stats.converted} converted "
            f"(4x4={stats.astc4x4}, 6x6={stats.astc6x6}, rgba32={stats.rgba32}), "
            f"{stats.skipped} skipped, resS={stats.res_size / 1e6:.1f} MB"
        )
    return stats


__all__ = [
    "ASTC_4X4",
    "ASTC_6X6",
    "RGBA32",
    "DESKTOP_FORMATS",
    "ANDROID_NATIVE_FORMATS",
    "AstcEncoder",
    "TexturePlan",
    "TextureStats",
    "TextureTranscodeError",
    "classify_texture",
    "plan_texture",
    "transcode_texture",
    "transcode_bundle",
    "mip0_size",
    "mip_count_for",
]
