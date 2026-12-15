import os
import sys
import zipfile

GATE_OFF = 0x1615094
GATE_ORIG = bytes.fromhex("fd7bbfa9")
GATE_RET = bytes.fromhex("c0035fd6")

FORCE_STORED = {
    "resources.arsc",
    "assets/Assets/common_game_shaders",
    "assets/bin/Data/sharedassets0.resource",
    "assets/bin/Data/unity_app_guid",
}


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
    with open(so_path, "r+b") as f:
        f.seek(GATE_OFF)
        cur = f.read(4)
        if cur != GATE_ORIG:
            raise RuntimeError(f"Unexpected bytes at 0x{GATE_OFF:x}: {cur.hex()} (expected {GATE_ORIG.hex()})")
        f.seek(GATE_OFF)
        f.write(GATE_RET)
    print(f"Patched libil2cpp.so @ 0x{GATE_OFF:x}: {GATE_ORIG.hex()} -> {GATE_RET.hex()}")


def cmd_finalize(rebuilt_apk: str, classes2_dex: str, orig_apk: str, out_apk: str) -> None:
    stored_names = set(FORCE_STORED)
    with zipfile.ZipFile(orig_apk, "r") as zorig:
        for info in zorig.infolist():
            if info.compress_type == zipfile.ZIP_STORED:
                stored_names.add(info.filename)

    tmp_apk = out_apk + ".tmp"
    with zipfile.ZipFile(rebuilt_apk, "r") as zin, zipfile.ZipFile(tmp_apk, "w") as zout:
        for info in zin.infolist():
            if info.filename.startswith("META-INF/") or info.filename == "classes2.dex":
                continue
            data = zin.read(info.filename)
            zi = zipfile.ZipInfo(info.filename, date_time=(1980, 1, 1, 0, 0, 0))
            zi.compress_type = zipfile.ZIP_STORED if info.filename in stored_names else zipfile.ZIP_DEFLATED
            zout.writestr(zi, data)

        with open(classes2_dex, "rb") as f:
            dex_data = f.read()
        zi = zipfile.ZipInfo("classes2.dex", date_time=(1980, 1, 1, 0, 0, 0))
        zi.compress_type = zipfile.ZIP_DEFLATED
        zout.writestr(zi, dex_data)

    os.replace(tmp_apk, out_apk)
    print(f"Finalized {out_apk} (added classes2.dex, preserved ZIP_STORED entries)")


def cmd_verify(apk_path: str) -> None:
    with zipfile.ZipFile(apk_path, "r") as z:
        names = set(z.namelist())
        for req in ("classes.dex", "classes2.dex", "AndroidManifest.xml", "lib/arm64-v8a/libil2cpp.so"):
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
        actual = so_data[GATE_OFF:GATE_OFF + 4]
        if actual != GATE_RET:
            raise RuntimeError(f"libil2cpp.so @ 0x{GATE_OFF:x} = {actual.hex()}, expected {GATE_RET.hex()}")

        for stored in FORCE_STORED:
            if stored in names:
                info = z.getinfo(stored)
                if info.compress_type != zipfile.ZIP_STORED:
                    raise RuntimeError(f"{stored} must be ZIP_STORED (got {info.compress_type})")

    print("VERIFY PASS:", apk_path)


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
