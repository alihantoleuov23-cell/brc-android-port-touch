#!/usr/bin/env python3
"""Build a standalone (frozen) ``brc-android-convert`` executable.

The converter is a pure-CLI Python program whose runtime is five compiled
wheels plus PyInstaller.  This script creates a throw-away virtualenv, installs
the pinned build requirements, and produces:

* an **onedir** artifact (recommended: fast start, low antivirus noise), and/or
* a **onefile** artifact (single executable, extracts to a temp dir at start).

Both artifacts are staged in a release folder next to the compact clean-room
donor pack, the project licence and a QUICKSTART, then compressed into a zip.
The donor pack is *not* embedded into the executable: it is a separate 5.3 MB
release asset so it can be updated without rebuilding the binary.

Usage (from the repository root)::

    python tools/brc-android-convert/packaging/build.py --onedir
    python tools/brc-android-convert/packaging/build.py --both --gog "."
    python tools/brc-android-convert/packaging/build.py --both --smoke-convert --gog "."

The script is deliberately cross-platform (Windows / macOS / Linux).  Run it on
the operating system you want to target; PyInstaller does not cross-compile.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import platform
import shutil
import struct
import subprocess
import sys
import time
from pathlib import Path
from typing import Iterable, List, Optional

PACKAGING_DIR = Path(__file__).resolve().parent
PKG_DIR = PACKAGING_DIR.parent
REPO_ROOT = PKG_DIR.parents[1]
ENTRYPOINT = PACKAGING_DIR / "entrypoint.py"
REQUIREMENTS = PACKAGING_DIR / "requirements-build.txt"
DONOR_PACK_NAME = "brc-android-donor-pack.zip"
EXE_NAME = "brc-android-convert"


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------


def log(message: str) -> None:
    print(f"[build] {message}", flush=True)


def run(command: List[str], **kwargs) -> None:
    log("$ " + " ".join(str(part) for part in command))
    subprocess.run([str(part) for part in command], check=True, **kwargs)


def platform_tag() -> str:
    if sys.platform.startswith("win"):
        bits = 64 if struct.calcsize("P") == 8 else 32
        return f"win{bits}"
    if sys.platform == "darwin":
        machine = platform.machine().lower()
        return "macos-arm64" if machine in {"arm64", "aarch64"} else "macos-x86_64"
    machine = platform.machine().lower()
    if machine in {"x86_64", "amd64"}:
        return "linux-x86_64"
    if machine in {"aarch64", "arm64"}:
        return "linux-arm64"
    return f"linux-{machine}"


def package_version() -> str:
    pyproject = (PKG_DIR / "pyproject.toml").read_text(encoding="utf-8")
    for line in pyproject.splitlines():
        stripped = line.strip()
        if stripped.startswith("version") and "=" in stripped:
            value = stripped.split("=", 1)[1].strip().strip('"').strip("'")
            if value and value[0].isdigit():
                return value
    raise SystemExit("could not read the converter version from pyproject.toml")


def find_donor_pack(explicit: Optional[str]) -> Optional[Path]:
    candidates: List[Path] = []
    if explicit:
        requested = Path(explicit).expanduser()
        if not requested.is_file():
            raise SystemExit(f"donor pack not found: {requested}")
        return requested.resolve()
    candidates.extend(
        [
            REPO_ROOT / "release" / "github-release" / DONOR_PACK_NAME,
            REPO_ROOT / DONOR_PACK_NAME,
            PKG_DIR / "donor" / DONOR_PACK_NAME,
        ]
    )
    for candidate in candidates:
        if candidate.is_file():
            return candidate.resolve()
    return None


def find_license() -> Optional[Path]:
    for candidate in (
        REPO_ROOT / "LICENSE",
        REPO_ROOT / "release" / "github-repo" / "LICENSE",
    ):
        if candidate.is_file():
            return candidate
    return None


def venv_python(venv_dir: Path) -> Path:
    if os.name == "nt":
        return venv_dir / "Scripts" / "python.exe"
    return venv_dir / "bin" / "python"


def create_build_venv(venv_dir: Path, python: str, clean: bool) -> Path:
    if clean and venv_dir.exists():
        log(f"removing old build venv: {venv_dir}")
        shutil.rmtree(venv_dir)
    python_path = venv_python(venv_dir)
    if not python_path.is_file():
        log(f"creating build venv: {venv_dir}")
        run([python, "-m", "venv", str(venv_dir)])
    # Some minimal Linux images ship a venv without pip.
    subprocess.run(
        [str(python_path), "-m", "ensurepip", "--upgrade"],
        check=False,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    run(
        [
            python_path,
            "-m",
            "pip",
            "install",
            "--disable-pip-version-check",
            "--upgrade",
            "pip",
            "setuptools",
            "wheel",
        ]
    )
    # Runtime + build requirements.  `--prefer-binary` keeps pip on the
    # published wheels for the five compiled runtime packages while still
    # allowing pure-Python source distributions (tpk_ar ships no wheel).
    run(
        [
            python_path,
            "-m",
            "pip",
            "install",
            "--disable-pip-version-check",
            "--prefer-binary",
            "-r",
            str(REQUIREMENTS),
        ]
    )
    # The converter itself, without re-resolving its dependencies.
    run(
        [
            python_path,
            "-m",
            "pip",
            "install",
            "--disable-pip-version-check",
            "--no-deps",
            "--no-build-isolation",
            str(PKG_DIR),
        ]
    )
    return python_path


def site_packages(python_path: Path) -> Path:
    """Return the build venv's site-packages directory across Linux, macOS, and Windows.

    Note: ``site.getsitepackages()[0]`` on Windows returns the venv *root*
    (``...\\venv``) rather than ``...\\venv\\Lib\\site-packages``; ``sysconfig``
    returns the actual ``site-packages`` path on every platform.
    """
    output = subprocess.check_output(
        [
            str(python_path),
            "-c",
            "import sysconfig; print(sysconfig.get_path('purelib'))",
        ],
        text=True,
    ).strip()
    return Path(output)


def find_archspec_cpu_dir(python_path: Path) -> Path:
    """Locate archspec's ``json/cpu`` data directory inside the build venv."""
    output = subprocess.check_output(
        [
            str(python_path),
            "-c",
            "import archspec, pathlib; print(pathlib.Path(archspec.__file__).resolve().parent / 'json' / 'cpu')",
        ],
        text=True,
    ).strip()
    return Path(output)


def write_quickstart(path: Path, version: str, tag: str, onefile: bool) -> None:
    del onefile  # identical text: both styles keep the pack next to the binary
    if tag.startswith("win"):
        exe = f"{EXE_NAME}.exe"
        gog = r"C:\Games\Bomb Rush Cyberfunk"
        quick = f"""{exe} ^
  --gog "{gog}" ^
  --out converted ^
  --donor-pack {DONOR_PACK_NAME} ^
  --zip converted\\brc-android-assets.zip ^
  --verify"""
        check = f'{exe} --check-only --gog "{gog}"'
        result = r"converted\brc-android-assets.zip"
    else:
        exe = f"./{EXE_NAME}"
        gog = "/games/Bomb Rush Cyberfunk"
        quick = f"""{exe} \\
  --gog "{gog}" \\
  --out converted \\
  --donor-pack {DONOR_PACK_NAME} \\
  --zip converted/brc-android-assets.zip \\
  --verify"""
        check = f'{exe} --check-only --gog "{gog}"'
        result = "converted/brc-android-assets.zip"
    path.write_text(
        f"""Bomb Rush Cyberfunk -- Android AssetBundle converter {version} ({tag})
====================================================================

No Python installation is required.  This executable is a frozen build of the
same open-source converter that normally runs with `python -m "brc-android-convert"`.

Requirements
------------
  * a legally acquired DRM-free GOG Windows copy of Bomb Rush Cyberfunk
    (1.0.19975 or 1.0.20385)
  * the Android port APK installed on an arm64 Android device (gamepad
    recommended)

Quick start
-----------
  1. Keep this folder together with `{DONOR_PACK_NAME}`.

  2. Check your GOG install:
       {check}

  3. Convert the assets:
       {quick}

  4. Import `{result}` on the device with the in-game first-run importer
     (no storage permission, no adb), or push it with adb.

Notes
-----
  * `--out` is a working directory; `--zip` is the file you actually copy.
  * The converter never writes into the GOG install.
  * A full 86-bundle run takes a few minutes and roughly 1.5 GiB of disk.
  * Run `{exe} --help` for every option.
""",
        encoding="utf-8",
    )


def write_windows_wrapper(path: Path) -> None:
    path.write_text(
        "@echo off\r\n"
        "setlocal\r\n"
        f"\"%~dp0{EXE_NAME}.exe\" %*\r\n"
        "echo.\r\n"
        "echo Exit code: %ERRORLEVEL%\r\n"
        "pause\r\n",
        encoding="utf-8",
        newline="",
    )


def write_posix_wrapper(path: Path) -> None:
    path.write_text(
        "#!/usr/bin/env bash\n"
        "set -euo pipefail\n"
        "exec \"$(cd \"$(dirname \"${BASH_SOURCE[0]}\")\" && pwd)/"
        f"{EXE_NAME}\" \"$@\"\n",
        encoding="utf-8",
    )
    path.chmod(0o755)


def stage_extras(artifact_dir: Path, donor_pack: Optional[Path], version: str, tag: str,
                 onefile: bool) -> None:
    if donor_pack is not None:
        shutil.copy2(donor_pack, artifact_dir / DONOR_PACK_NAME)
    license_path = find_license()
    if license_path is not None:
        shutil.copy2(license_path, artifact_dir / "LICENSE")
    write_quickstart(artifact_dir / "QUICKSTART.txt", version, tag, onefile)
    if os.name == "nt":
        write_windows_wrapper(artifact_dir / "RUN-CONVERTER.bat")
    else:
        write_posix_wrapper(artifact_dir / "run-converter.sh")


def zip_artifact(artifact_dir: Path) -> Path:
    archive_base = artifact_dir.parent / artifact_dir.name
    archive = Path(
        shutil.make_archive(
            str(archive_base),
            "zip",
            root_dir=str(artifact_dir.parent),
            base_dir=artifact_dir.name,
        )
    )
    return archive


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def smoke_test(executable: Path, gog: Optional[str], donor_pack: Optional[Path],
               run_conversion: bool, work_dir: Path) -> None:
    log(f"smoke test: {executable} --version")
    subprocess.run([str(executable), "--version"], check=True)
    subprocess.run([str(executable), "--help"], check=True, stdout=subprocess.DEVNULL)
    if not gog:
        return
    log(f"smoke test: {executable} --check-only --gog {gog}")
    subprocess.run([str(executable), "--check-only", "--gog", gog], check=True)
    if not run_conversion:
        return
    if donor_pack is None:
        log("smoke conversion skipped: no donor pack found")
        return
    output = work_dir / f"smoke-{executable.name}-{int(time.time())}"
    log(f"smoke test: convert 'minimap' -> {output}")
    subprocess.run(
        [
            str(executable),
            "--gog",
            gog,
            "--out",
            str(output),
            "--bundles",
            "minimap",
            "--donor-pack",
            str(donor_pack),
            "--verify",
        ],
        check=True,
    )
    shutil.rmtree(output, ignore_errors=True)


def build_one(python_path: Path, mode: str, work_root: Path) -> Path:
    """Run PyInstaller for ``mode`` ('onedir' or 'onefile') and return the dist path."""
    dist_dir = work_root / f"dist-{mode}"
    work_dir = work_root / f"work-{mode}"
    for directory in (dist_dir, work_dir):
        if directory.exists():
            shutil.rmtree(directory)
        directory.mkdir(parents=True)
    archspec_cpu = find_archspec_cpu_dir(python_path)
    if not archspec_cpu.is_dir():
        raise SystemExit(f"archspec data missing in the build venv: {archspec_cpu}")
    # archspec resolves its JSON through `cpu/../json/cpu`.  PyInstaller puts
    # pure-Python modules in the archive, so the `archspec/cpu` directory would
    # not exist on disk and open() fails.  A single placeholder keeps it real.
    archspec_stub = work_root / "archspec-stub" / "cpu"
    archspec_stub.mkdir(parents=True, exist_ok=True)
    (archspec_stub / ".keep").write_text("", encoding="utf-8")

    command = [
        str(python_path),
        "-m",
        "PyInstaller",
        "--noconfirm",
        "--clean",
        "--console",
        "--name",
        EXE_NAME,
        "--distpath",
        str(dist_dir),
        "--workpath",
        str(work_dir),
        "--specpath",
        str(work_dir),
        "--collect-all",
        "UnityPy",
        "--collect-all",
        "astc_encoder",
        "--collect-all",
        "texture2ddecoder",
        "--collect-all",
        "fmod_toolkit",
        "--add-data",
        f"{archspec_cpu}{os.pathsep}archspec/json/cpu",
        "--add-data",
        f"{archspec_stub / '.keep'}{os.pathsep}archspec/cpu",
        "--onefile" if mode == "onefile" else "--onedir",
        str(ENTRYPOINT),
    ]
    run(command, cwd=str(work_dir))
    return dist_dir / EXE_NAME


def stage_onedir(dist_path: Path, out_root: Path, tag: str, version: str,
                 donor_pack: Optional[Path]) -> Path:
    artifact_name = f"{EXE_NAME}-{version}-{tag}"
    artifact_dir = out_root / artifact_name
    if artifact_dir.exists():
        shutil.rmtree(artifact_dir)
    shutil.move(str(dist_path), str(artifact_dir))
    stage_extras(artifact_dir, donor_pack, version, tag, onefile=False)
    return artifact_dir


def stage_onefile(dist_path: Path, out_root: Path, tag: str, version: str,
                  donor_pack: Optional[Path]) -> Path:
    artifact_name = f"{EXE_NAME}-{version}-{tag}-onefile"
    artifact_dir = out_root / artifact_name
    if artifact_dir.exists():
        shutil.rmtree(artifact_dir)
    artifact_dir.mkdir(parents=True)
    shutil.copy2(dist_path, artifact_dir / dist_path.name)
    stage_extras(artifact_dir, donor_pack, version, tag, onefile=True)
    return artifact_dir


def main(argv: Optional[Iterable[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--onedir", action="store_true", help="build the onedir artifact (default)")
    mode.add_argument("--onefile", action="store_true", help="build the onefile artifact")
    mode.add_argument("--both", action="store_true", help="build both artifact styles")
    parser.add_argument("--python", default=sys.executable,
                        help="interpreter used to create the build venv (default: this one)")
    parser.add_argument("--outdir", default=str(REPO_ROOT / "builds" / "converter-binaries"),
                        help="artifact output directory (default: builds/converter-binaries)")
    parser.add_argument("--donor-pack", help=f"path to {DONOR_PACK_NAME}")
    parser.add_argument("--gog", help="optional GOG install root for a --check-only smoke test")
    parser.add_argument("--smoke-convert", action="store_true",
                        help="with --gog: also convert the 'minimap' bundle and verify it")
    parser.add_argument("--tag", help="platform tag override (default: auto)")
    parser.add_argument("--clean", action="store_true", help="recreate the build venv from scratch")
    parser.add_argument("--no-venv", action="store_true",
                        help="use the current interpreter instead of a throw-away venv")
    parser.add_argument("--keep-work", action="store_true", help="keep PyInstaller work directories")
    args = parser.parse_args(list(argv) if argv is not None else None)

    if args.both:
        modes = ["onedir", "onefile"]
    elif args.onefile:
        modes = ["onefile"]
    else:
        modes = ["onedir"]

    version = package_version()
    host_tag = platform_tag()
    tag = args.tag or host_tag
    if args.tag and args.tag != host_tag:
        log(f"warning: --tag {args.tag} does not match this host ({host_tag})")
    donor_pack = find_donor_pack(args.donor_pack)
    out_root = Path(args.outdir).expanduser().resolve()
    out_root.mkdir(parents=True, exist_ok=True)
    work_root = out_root / ".build"
    work_root.mkdir(parents=True, exist_ok=True)

    log(f"converter {version} / {tag} / modes={modes}")
    log(f"output: {out_root}")
    if donor_pack:
        log(f"donor pack: {donor_pack}")
    else:
        log("donor pack: NOT FOUND (the artifact will need --donor-pack at runtime)")

    if args.no_venv:
        python_path = Path(sys.executable)
    else:
        python_path = create_build_venv(work_root / "venv", args.python, args.clean)

    archives: List[Path] = []
    for mode in modes:
        log(f"--- PyInstaller: {mode} ---")
        dist_path = build_one(python_path, mode, work_root)
        if mode == "onedir":
            artifact_dir = stage_onedir(dist_path, out_root, tag, version, donor_pack)
            executable = artifact_dir / (EXE_NAME + (".exe" if os.name == "nt" else ""))
        else:
            artifact_dir = stage_onefile(dist_path, out_root, tag, version, donor_pack)
            executable = artifact_dir / dist_path.name
        smoke_test(executable, args.gog, donor_pack, args.smoke_convert, work_root)
        archive = zip_artifact(artifact_dir)
        archives.append(archive)
        log(f"artifact: {artifact_dir}")
        log(f"archive : {archive} ({archive.stat().st_size} B)")

    if not args.keep_work:
        shutil.rmtree(work_root / "dist-onedir", ignore_errors=True)
        shutil.rmtree(work_root / "dist-onefile", ignore_errors=True)
        shutil.rmtree(work_root / "work-onedir", ignore_errors=True)
        shutil.rmtree(work_root / "work-onefile", ignore_errors=True)
        shutil.rmtree(work_root / "archspec-stub", ignore_errors=True)

    print("\n=== artifacts ===")
    for archive in archives:
        print(f"{archive.name}  {archive.stat().st_size:>12} B  sha256 {sha256_file(archive)}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except subprocess.CalledProcessError as exc:
        print(f"\n[build] command failed with exit code {exc.returncode}", file=sys.stderr)
        raise
