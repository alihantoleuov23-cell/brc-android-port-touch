#!/usr/bin/env python3
"""Zero-PC converter for Bomb Rush Cyberfunk skin/character mods (.cbb / .zip / .bundle / .png)
into Android-ready skin packs (PNG textures + BuildTarget.Android AssetBundle + skin_manifest.json).
"""
import argparse
import json
import os
import re
import shutil
import sys
import zipfile
from pathlib import Path

import UnityPy
from UnityPy.enums import BuildTarget


def safe_name(s: str) -> str:
    return re.sub(r"[^a-zA-Z0-9._-]+", "_", s).strip("_") or "skin"


def convert_input(input_path: Path, out_dir: Path, mod_name: str) -> Path:
    work = out_dir / "_work"
    stage = out_dir / safe_name(mod_name)
    if work.exists():
        shutil.rmtree(work)
    if stage.exists():
        shutil.rmtree(stage)
    work.mkdir(parents=True, exist_ok=True)
    stage.mkdir(parents=True, exist_ok=True)

    # Collect raw files (unpack zip if needed)
    raw_files = []
    if input_path.is_dir():
        raw_files = [p for p in input_path.rglob("*") if p.is_file()]
    elif input_path.suffix.lower() == ".zip":
        with zipfile.ZipFile(input_path, "r") as z:
            z.extractall(work)
        raw_files = [p for p in work.rglob("*") if p.is_file()]
    else:
        raw_files = [input_path]

    meshes = []
    textures = []
    bundles_out = []

    # Copy direct PNG/JPG files
    for p in raw_files:
        suf = p.suffix.lower()
        if suf in (".png", ".jpg", ".jpeg"):
            dst = stage / p.name
            shutil.copy2(p, dst)
            textures.append(p.name)

    # Convert .cbb / UnityFS AssetBundles
    for p in raw_files:
        if p.name.startswith(".") or "__MACOSX" in str(p):
            continue
        try:
            with open(p, "rb") as f:
                magic = f.read(7)
            if magic != b"UnityFS":
                continue
        except OSError:
            continue

        env = UnityPy.load(str(p))
        for obj in env.objects:
            tname = obj.type.name
            try:
                data = obj.read()
                if tname == "Texture2D":
                    img = data.image
                    t_base = safe_name(getattr(data, "m_Name", "") or f"tex_{obj.path_id}")
                    png_name = f"{t_base}.png"
                    img.save(stage / png_name)
                    if png_name not in textures:
                        textures.append(png_name)
                    # Convert texture inside bundle to RGBA32 (32-bit uncompressed, safe on all Android GPUs)
                    try:
                        data.set_image(img, target_format=UnityPy.enums.TextureFormat.RGBA32)
                        data.save()
                    except Exception:
                        pass
                elif tname == "Mesh":
                    m_base = getattr(data, "m_Name", "")
                    if m_base and m_base not in meshes:
                        meshes.append(m_base)
            except Exception as e:
                print(f"[warn] skipping object {tname}: {e}")

        # Retarget serialized files in bundle to Android
        for sf in env.files.values():
            if hasattr(sf, "target_platform"):
                sf.target_platform = BuildTarget.Android
            if hasattr(sf, "unity_version"):
                sf.unity_version = "2021.3.27f1"

        out_bundle = stage / f"{safe_name(p.stem)}.bundle"
        with open(out_bundle, "wb") as bf:
            bf.write(env.file.save(packer="lz4"))
        bundles_out.append(out_bundle.name)

    manifest = {
        "name": mod_name,
        "target": "Android",
        "unityVersion": "2021.3.27f1",
        "bundles": bundles_out,
        "textures": textures,
        "meshes": meshes,
        "primaryMesh": meshes[0] if meshes else "",
        "primaryTexture": os.path.splitext(textures[0])[0] if textures else "",
    }
    with open(stage / "skin_manifest.json", "w", encoding="utf-8") as mf:
        json.dump(manifest, mf, indent=2, ensure_ascii=False)

    out_zip = out_dir / f"brc-android-skin-{safe_name(mod_name)}.zip"
    with zipfile.ZipFile(out_zip, "w", zipfile.ZIP_DEFLATED) as zout:
        for fp in stage.rglob("*"):
            if fp.is_file():
                zout.write(fp, fp.relative_to(stage).as_posix())
    shutil.rmtree(work, ignore_errors=True)
    print(f"Created Android skin pack: {out_zip} (textures={len(textures)}, meshes={len(meshes)}, bundles={len(bundles_out)})")
    return out_zip


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--input", required=True, help="Path to .cbb, .zip, .bundle, .png or directory")
    ap.add_argument("--out", required=True, help="Output directory")
    ap.add_argument("--name", default="custom_skin", help="Skin pack name")
    args = ap.parse_args()
    convert_input(Path(args.input), Path(args.out), args.name)


if __name__ == "__main__":
    main()
