import os
import re
import struct
import sys
import zipfile

GATE_RET = bytes.fromhex("c0035fd6")
GATE_RET_FALSE = bytes.fromhex("00008052c0035fd6")  # mov w0, #0; ret
GATE_RET_TWO = bytes.fromhex("40008052c0035fd6")    # mov w0, #2; ret (AndroidTouchControlMode.Off)

PATCH_TARGETS = [
    ("Reptile", "GameInput", "ApplyAndroidTouchCameraGate", GATE_RET),
    ("Reptile.AndroidPort", "AndroidSafeArea", "AttachTo", GATE_RET),
    ("Reptile.AndroidPort", "AndroidSafeArea", "Apply", GATE_RET),
    ("Reptile.AndroidPort", "AndroidSafeArea", "ApplyInternal", GATE_RET),
    # Permanently disable cyberhead-dev v1.1.0 built-in touch overlay & settings UI
    ("Reptile.AndroidPort", "AndroidTouchOverlay", "Install", GATE_RET),
    ("Reptile.AndroidPort", "AndroidTouchOverlay", "Awake", GATE_RET),
    ("Reptile.AndroidPort", "AndroidTouchOverlay", "OnEnable", GATE_RET),
    ("Reptile.AndroidPort", "AndroidTouchOverlay", "Update", GATE_RET),
    ("Reptile.AndroidPort", "AndroidTouchOverlay", "EnsureUiBuilt", GATE_RET),
    ("Reptile.AndroidPort", "AndroidTouchOverlay", "BuildUi", GATE_RET),
    ("Reptile.AndroidPort", "AndroidTouchOverlay", "TickCameraFrame", GATE_RET),
    ("Reptile.AndroidPort", "AndroidTouchOverlay", "get_IsTouchCameraOrbitActive", GATE_RET_FALSE),
    ("Reptile.AndroidPort", "AndroidTouchOptionsUi", "Install", GATE_RET),
    ("Reptile.AndroidPort", "AndroidTouchOptionsUi", "Awake", GATE_RET),
    ("Reptile.AndroidPort", "AndroidTouchOptionsUi", "Update", GATE_RET),
    ("Reptile.AndroidPort", "AndroidTouchOptionsUi", "OpenModal", GATE_RET),
    ("Reptile.AndroidPort", "AndroidTouchOptionsUi", "OpenModalFromMenu", GATE_RET),
    ("Reptile.AndroidPort", "AndroidTouchOptionsUi", "get_IsModalOpen", GATE_RET_FALSE),
    ("Reptile.AndroidPort", "AndroidTouchOptionsUi", "get_ConsumedInputThisFrame", GATE_RET_FALSE),
    ("Reptile.AndroidPort", "AndroidTouchSettings", "get_Mode", GATE_RET_TWO),
    ("Reptile.AndroidPort", "AndroidTouchSettings", "set_Mode", GATE_RET),
    ("Reptile.AndroidPort", "AndroidSaveBackupUi", "OnTouchControlsClicked", GATE_RET),
]

FORCE_STORED = {
    "resources.arsc",
    "assets/Assets/common_game_shaders",
    "assets/bin/Data/sharedassets0.resource",
    "assets/bin/Data/unity_app_guid",
}


def find_method_offsets(
    so_data: bytes,
    meta_data: bytes,
    targets: list[tuple[str, str, str]],
) -> dict[tuple[str, str, str], tuple[int, int, int]]:
    hdr = struct.unpack_from("<64I", meta_data, 0)
    if hdr[0] != 0xFAB11BAF or hdr[1] != 29:
        raise RuntimeError(f"Unsupported global-metadata: magic=0x{hdr[0]:x} ver={hdr[1]}")

    str_off, str_sz = hdr[6], hdr[7]
    meth_off, meth_sz = hdr[12], hdr[13]
    type_off, type_sz = hdr[40], hdr[41]
    img_off, img_sz = hdr[42], hdr[43]

    if meth_sz % 32 != 0 or type_sz % 88 != 0 or img_sz % 40 != 0:
        raise RuntimeError("Unexpected global-metadata v29 section sizes")

    def get_str(idx: int) -> str:
        s = str_off + idx
        e = meta_data.find(b"\x00", s)
        return meta_data[s:e].decode("utf-8", errors="replace")

    img_count = img_sz // 40
    type_start = type_count = None
    for i in range(img_count):
        name_idx, _, ts, tc = struct.unpack_from("<4i", meta_data, img_off + i * 40)
        if get_str(name_idx) == "Assembly-CSharp.dll":
            type_start, type_count = ts, tc
            break
    if type_start is None:
        raise RuntimeError("Assembly-CSharp.dll image not found in global-metadata.dat")

    wanted_types = {(ns, cls) for ns, cls, _ in targets}
    type_map: dict[tuple[str, str], int] = {}
    for t in range(type_start, type_start + type_count):
        name_idx, ns_idx = struct.unpack_from("<2I", meta_data, type_off + t * 88)
        key = (get_str(ns_idx), get_str(name_idx))
        if key in wanted_types:
            type_map[key] = t
            if len(type_map) == len(wanted_types):
                break
    for ns, cls in wanted_types:
        if (ns, cls) not in type_map:
            raise RuntimeError(f"{ns}.{cls} type not found in global-metadata.dat")

    by_decl: dict[int, list[tuple[str, str, str]]] = {}
    for ns, cls, meth in targets:
        by_decl.setdefault(type_map[(ns, cls)], []).append((ns, cls, meth))

    tokens: dict[tuple[str, str, str], int] = {}
    meth_count = meth_sz // 32
    for m in range(meth_count):
        off = meth_off + m * 32
        decl = struct.unpack_from("<i", meta_data, off + 4)[0]
        if decl in by_decl:
            name_idx = struct.unpack_from("<I", meta_data, off)[0]
            mname = get_str(name_idx)
            for key in by_decl[decl]:
                if key[2] == mname:
                    token = struct.unpack_from("<I", meta_data, off + 20)[0]
                    if (token >> 24) != 0x06:
                        raise RuntimeError(f"{key[0]}.{key[1]}::{key[2]} method token invalid: {token}")
                    tokens[key] = token
    for ns, cls, meth in targets:
        if (ns, cls, meth) not in tokens:
            raise RuntimeError(f"{ns}.{cls}::{meth} method not found in global-metadata.dat")

    if so_data[:4] != b"\x7fELF" or so_data[4] != 2:
        raise RuntimeError("libil2cpp.so is not ELF64")

    e_phoff, e_shoff = struct.unpack_from("<QQ", so_data, 32)
    e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<5H", so_data, 54)

    loads = []
    for i in range(e_phnum):
        p_type, p_flags, p_offset, p_vaddr, _, p_filesz, p_memsz, _ = struct.unpack_from(
            "<2I6Q", so_data, e_phoff + i * e_phentsize
        )
        if p_type == 1:
            loads.append((p_offset, p_vaddr, p_filesz, p_memsz, p_flags))

    def va_to_fo(va: int) -> int:
        for p_off, p_va, p_fsz, _, _ in loads:
            if p_va <= va < p_va + p_fsz:
                return p_off + (va - p_va)
        raise RuntimeError(f"VA 0x{va:x} not mapped to file")

    def fo_to_va(fo: int) -> int | None:
        for p_off, p_va, p_fsz, _, _ in loads:
            if p_off <= fo < p_off + p_fsz:
                return p_va + (fo - p_off)
        return None

    def is_exec_va(va: int) -> bool:
        for _, p_va, p_fsz, _, p_flags in loads:
            if p_va <= va < p_va + p_fsz:
                return (p_flags & 1) != 0
        return False

    shstr_off, shstr_sz = struct.unpack_from("<QQ", so_data, e_shoff + e_shstrndx * e_shentsize + 24)
    shstr = so_data[shstr_off:shstr_off + shstr_sz]
    sections = {}
    for i in range(e_shnum):
        sh_name, sh_type, sh_flags, sh_addr, sh_off, sh_size = struct.unpack_from(
            "<2I4Q", so_data, e_shoff + i * e_shentsize
        )
        end = shstr.find(b"\x00", sh_name)
        name = shstr[sh_name:end].decode("ascii", errors="replace")
        sections[name] = (sh_type, sh_flags, sh_addr, sh_off, sh_size)

    if ".rela.dyn" not in sections:
        raise RuntimeError("Missing .rela.dyn in libil2cpp.so")

    _, _, _, rela_off, rela_sz = sections[".rela.dyn"]
    exec_secs = [
        (name, va, sz)
        for name, (_, fl, va, _, sz) in sections.items()
        if (fl & 4) != 0 and va > 0 and sz > 0
    ]
    if not exec_secs:
        raise RuntimeError("No executable sections in libil2cpp.so")

    relocs = {}
    for r_offset, r_info, r_addend in struct.iter_unpack("<QQq", so_data[rela_off:rela_off + rela_sz]):
        if (r_info & 0xFFFFFFFF) == 1027:
            relocs[r_offset] = r_addend

    str_vas = set()
    pos = 0
    needle = b"Assembly-CSharp.dll\x00"
    while True:
        hit = so_data.find(needle, pos)
        if hit < 0:
            break
        va = fo_to_va(hit)
        if va is not None:
            str_vas.add(va)
        pos = hit + 1

    cgm_method_count = None
    mp_va = None
    for r_offset, r_addend in relocs.items():
        if r_addend in str_vas:
            fo = va_to_fo(r_offset)
            mc = struct.unpack_from("<I", so_data, fo + 8)[0]
            mp = relocs.get(r_offset + 16)
            if mp is None:
                mp = struct.unpack_from("<Q", so_data, fo + 16)[0]
            if 1000 < mc < 100000 and mp:
                cgm_method_count = mc
                mp_va = mp
                break

    if mp_va is None:
        raise RuntimeError("Assembly-CSharp CodeGenModule not found in libil2cpp.so")

    results: dict[tuple[str, str, str], tuple[int, int, int]] = {}
    for key, token in tokens.items():
        rid_idx = (token & 0x00FFFFFF) - 1
        if not (0 <= rid_idx < cgm_method_count):
            raise RuntimeError(f"Method RID index {rid_idx} out of range (0..{cgm_method_count})")

        slot_va = mp_va + rid_idx * 8
        func_va = relocs.get(slot_va)
        if func_va is None:
            func_va = struct.unpack_from("<Q", so_data, va_to_fo(slot_va))[0]

        if not is_exec_va(func_va) or not any(va <= func_va < va + sz for _, va, sz in exec_secs):
            raise RuntimeError(f"Resolved VA 0x{func_va:x} is outside executable ELF sections")

        func_fo = va_to_fo(func_va)
        results[key] = (token, func_va, func_fo)
    return results



def find_custom_icon() -> str | None:
    here = os.path.dirname(os.path.abspath(__file__))
    for name in ("app_icon.png", "app_icon.jpg", "app_icon.jpeg", "app_icon.webp"):
        p = os.path.join(here, name)
        if os.path.isfile(p):
            return p
    for name in sorted(os.listdir(here)):
        if name.lower().endswith((".png", ".jpg", ".jpeg", ".webp")):
            p = os.path.join(here, name)
            if os.path.isfile(p):
                return p
    return None


def patch_icons(decoded_dir: str) -> None:
    icon_path = find_custom_icon()
    if not icon_path:
        print("No custom app_icon found in tools/brc-overlay/; keeping original icon")
        return

    from PIL import Image, ImageDraw, ImageFilter

    resample = getattr(Image, "Resampling", Image).LANCZOS
    src = Image.open(icon_path).convert("RGBA")
    sw, sh = src.size
    side = min(sw, sh)
    src = src.crop(((sw - side) // 2, (sh - side) // 2, (sw + side) // 2, (sh + side) // 2))

    corners = [
        src.getpixel((0, 0)),
        src.getpixel((side - 1, 0)),
        src.getpixel((0, side - 1)),
        src.getpixel((side - 1, side - 1)),
    ]
    if any(r > 230 and g > 230 and b > 230 and a > 200 for (r, g, b, a) in corners):
        m = max(1, int(round(side * 0.038)))
        src = src.crop((m, m, side - m, side - m))

    res_dir = os.path.join(decoded_dir, "res")
    if not os.path.isdir(res_dir):
        return

    replaced = 0
    for d in sorted(os.listdir(res_dir)):
        if not d.startswith("mipmap-") or "anydpi" in d:
            continue
        mdir = os.path.join(res_dir, d)
        if not os.path.isdir(mdir):
            continue
        for fname in os.listdir(mdir):
            if fname not in (
                "app_icon.png",
                "app_icon_round.png",
                "ic_launcher_background.png",
                "ic_launcher_foreground.png",
            ):
                continue
            fpath = os.path.join(mdir, fname)
            with Image.open(fpath) as orig:
                w, h = orig.size
            if fname == "ic_launcher_background.png":
                out = src.resize((w, h), resample).filter(
                    ImageFilter.GaussianBlur(radius=max(2, w // 24))
                )
            elif fname == "ic_launcher_foreground.png":
                fw = max(1, int(round(w * 0.78)))
                fh = max(1, int(round(h * 0.78)))
                fg = src.resize((fw, fh), resample)
                out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
                out.paste(fg, ((w - fw) // 2, (h - fh) // 2), fg)
            elif fname == "app_icon_round.png":
                im = src.resize((w, h), resample)
                mask = Image.new("L", (w, h), 0)
                ImageDraw.Draw(mask).ellipse((0, 0, w - 1, h - 1), fill=255)
                out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
                out.paste(im, (0, 0), mask)
            else:
                out = src.resize((w, h), resample)
            out.save(fpath, "PNG")
            replaced += 1
    print(f"Patched {replaced} icon PNGs from {os.path.basename(icon_path)}")


def patch_version_info(decoded_dir: str) -> None:
    vc_abs_str = os.environ.get("BRC_VERSION_CODE", "").strip()
    vc_bump_str = os.environ.get("BRC_VC_BUMP", "0").strip()
    new_vname = os.environ.get("BRC_VERSION_NAME", "").strip()
    try:
        vc_abs = int(vc_abs_str) if vc_abs_str else 0
    except ValueError:
        vc_abs = 0
    try:
        vc_bump = int(vc_bump_str)
    except ValueError:
        vc_bump = 0
    if vc_bump <= 0 and not new_vname:
        return
    yml_path = os.path.join(decoded_dir, "apktool.yml")
    if not os.path.isfile(yml_path):
        print("apktool.yml not found; skipping versionInfo patch")
        return
    with open(yml_path, "r", encoding="utf-8") as f:
        yml = f.read()
    orig_yml = yml
    if vc_abs > 0 or vc_bump > 0:
        def _bump(m):
            old_vc = int(m.group(2))
            new_vc = vc_abs if vc_abs > 0 else (old_vc + vc_bump)
            print(f"Patched apktool.yml versionCode: {old_vc} -> {new_vc}")
            return f"{m.group(1)}{new_vc}{m.group(3)}"
        yml, n_vc = re.subn(r"(versionCode:\s*['\"]?)(\d+)(['\"]?)", _bump, yml, count=1)
        if n_vc != 1:
            print("Warning: versionCode not found in apktool.yml")
    if new_vname:
        def _vname(m):
            print(f"Patched apktool.yml versionName: {m.group(2)} -> {new_vname}")
            return f"{m.group(1)}{new_vname}{m.group(3)}"
        yml, n_vn = re.subn(r"(versionName:\s*['\"]?)([^'\"\r\n]+)(['\"]?)", _vname, yml, count=1)
        if n_vn != 1:
            print("Warning: versionName not found in apktool.yml")
    if yml != orig_yml:
        with open(yml_path, "w", encoding="utf-8") as f:
            f.write(yml)


def cmd_prepare(decoded_dir: str) -> None:
    manifest_path = os.path.join(decoded_dir, "AndroidManifest.xml")
    with open(manifest_path, "r", encoding="utf-8") as f:
        manifest = f.read()

    old = 'android:name="com.unity3d.player.UnityPlayerActivity"'
    new = 'android:name="red.cyberhead.brc.BrcTouchActivity"'
    if old not in manifest:
        raise RuntimeError(f"Expected {old} in AndroidManifest.xml")
    manifest = manifest.replace(old, new, 1)
    with open(manifest_path, "w", encoding="utf-8") as f:
        f.write(manifest)
    print("Patched AndroidManifest.xml -> red.cyberhead.brc.BrcTouchActivity")

    so_path = os.path.join(decoded_dir, "lib", "arm64-v8a", "libil2cpp.so")
    meta_path = os.path.join(decoded_dir, "assets", "bin", "Data", "Managed", "Metadata", "global-metadata.dat")
    with open(so_path, "rb") as f:
        so_data = bytearray(f.read())
    with open(meta_path, "rb") as f:
        meta_data = f.read()

    target_keys = [(ns, cls, meth) for ns, cls, meth, _ in PATCH_TARGETS]
    target_bytes = {(ns, cls, meth): pb for ns, cls, meth, pb in PATCH_TARGETS}
    offsets = find_method_offsets(bytes(so_data), meta_data, target_keys)
    for (ns, cls, meth), (token, func_va, func_fo) in offsets.items():
        pb = target_bytes[(ns, cls, meth)]
        orig = bytes(so_data[func_fo:func_fo + len(pb)])
        if orig == pb:
            raise RuntimeError(f"{ns}.{cls}::{meth} at fo=0x{func_fo:x} is already patched")
        so_data[func_fo:func_fo + len(pb)] = pb
        print(
            f"Patched {ns}.{cls}::{meth} token=0x{token:08x} "
            f"va=0x{func_va:x} fo=0x{func_fo:x}: {orig.hex()} -> {pb.hex()}"
        )
    with open(so_path, "wb") as f:
        f.write(so_data)
    patch_version_info(decoded_dir)
    patch_icons(decoded_dir)


def cmd_finalize(rebuilt_apk: str, classes2_dex: str, orig_apk: str, out_apk: str) -> None:
    stored_names = set(FORCE_STORED)
    store_all_so = False
    with zipfile.ZipFile(orig_apk, "r") as zorig:
        for info in zorig.infolist():
            if info.compress_type == zipfile.ZIP_STORED:
                stored_names.add(info.filename)
                if info.filename.endswith(".so"):
                    store_all_so = True

    tmp_apk = out_apk + ".tmp"
    with zipfile.ZipFile(rebuilt_apk, "r") as zin, zipfile.ZipFile(tmp_apk, "w") as zout:
        for info in zin.infolist():
            if info.filename.startswith("META-INF/") or info.filename == "classes2.dex":
                continue
            data = zin.read(info.filename)
            zi = zipfile.ZipInfo(info.filename, date_time=(1980, 1, 1, 0, 0, 0))
            is_stored = (info.filename in stored_names) or (store_all_so and info.filename.endswith(".so"))
            zi.compress_type = zipfile.ZIP_STORED if is_stored else zipfile.ZIP_DEFLATED
            zout.writestr(zi, data)

        with open(classes2_dex, "rb") as f:
            dex_data = f.read()
        zi = zipfile.ZipInfo("classes2.dex", date_time=(1980, 1, 1, 0, 0, 0))
        zi.compress_type = zipfile.ZIP_DEFLATED
        zout.writestr(zi, dex_data)

    os.replace(tmp_apk, out_apk)
    print(f"Finalized {out_apk} (added classes2.dex, store_all_so={store_all_so})")


def cmd_verify(apk_path: str) -> None:
    with zipfile.ZipFile(apk_path, "r") as z:
        names = set(z.namelist())
        for req in (
            "classes.dex",
            "classes2.dex",
            "AndroidManifest.xml",
            "lib/arm64-v8a/libil2cpp.so",
            "lib/arm64-v8a/libbrcoverlay.so",
            "assets/bin/Data/Managed/Metadata/global-metadata.dat",
        ):
            if req not in names:
                raise RuntimeError(f"Missing {req} in {apk_path}")

        dex2 = z.read("classes2.dex")
        for sym in (b"Lred/cyberhead/brc/BrcTouchActivity;", b"Lred/cyberhead/brc/TouchControlsView;"):
            if sym not in dex2:
                raise RuntimeError(f"Missing {sym!r} in classes2.dex")

        manifest = z.read("AndroidManifest.xml")
        needle = "red.cyberhead.brc.BrcTouchActivity"
        if needle.encode("utf-16le") not in manifest and needle.encode("utf-8") not in manifest:
            raise RuntimeError("BrcTouchActivity not found in binary AndroidManifest.xml")

        so_data = z.read("lib/arm64-v8a/libil2cpp.so")
        meta_data = z.read("assets/bin/Data/Managed/Metadata/global-metadata.dat")
        target_keys = [(ns, cls, meth) for ns, cls, meth, _ in PATCH_TARGETS]
        target_bytes = {(ns, cls, meth): pb for ns, cls, meth, pb in PATCH_TARGETS}
        offsets = find_method_offsets(so_data, meta_data, target_keys)
        for (ns, cls, meth), (token, func_va, func_fo) in offsets.items():
            pb = target_bytes[(ns, cls, meth)]
            actual = so_data[func_fo:func_fo + len(pb)]
            if actual != pb:
                raise RuntimeError(
                    f"libil2cpp.so {ns}.{cls}::{meth} token=0x{token:08x} @ fo=0x{func_fo:x} = {actual.hex()}, expected {pb.hex()}"
                )

        for stored in FORCE_STORED:
            if stored in names:
                info = z.getinfo(stored)
                if info.compress_type != zipfile.ZIP_STORED:
                    raise RuntimeError(f"{stored} must be ZIP_STORED (got {info.compress_type})")

    summary = ", ".join(
        f"{cls}.{meth}@0x{fo:x}"
        for (_, cls, meth), (_, _, fo) in offsets.items()
    )
    print(f"VERIFY PASS: {apk_path} ({summary}, libbrcoverlay.so ok)")


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "prepare":
        cmd_prepare(sys.argv[2])
    elif cmd == "finalize":
        cmd_finalize(sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5])
    elif cmd == "verify":
        cmd_verify(sys.argv[2])
    else:
        raise SystemExit(f"Unknown command: {cmd}")
