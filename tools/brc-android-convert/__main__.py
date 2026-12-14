"""CLI entrypoint: ``python -m "brc-android-convert"`` (see scripts/brc-android-convert.sh).

Typical use::

    # 1. sanity check a GOG install
    scripts/brc-android-convert.sh --check-only --gog "/games/Bomb Rush Cyberfunk"

    # 2. convert everything (end user: thin APK + compact donor pack)
    scripts/brc-android-convert.sh \
        --gog "/games/Bomb Rush Cyberfunk" \
        --out  builds/converted \
        --donor-pack brc-android-donor-pack.zip \
        --zip  builds/converted/brc-android-assets.zip \
        --verify

    # 3. fast iteration on a couple of bundles
    scripts/brc-android-convert.sh --gog ... --out ... \
        --bundles common_assets,tower,graffiti --verify

    # 4. maintainer: regenerate the compact donor pack from a Unity donor dir
    scripts/brc-android-convert.sh --export-donor-pack brc-android-donor-pack.zip \
        --android-donor-dir builds/AndroidAssetBundles
"""

from __future__ import annotations

import argparse
import os
import sys

_PKG_DIR = os.path.dirname(os.path.abspath(__file__))
if _PKG_DIR not in sys.path:
    sys.path.insert(0, _PKG_DIR)

try:  # installed package (``pip install ./tools/brc-android-convert``)
    from . import converter as converter_mod  # noqa: E402
    from . import validate as validate_mod  # noqa: E402
    from . import verify_output as verify_mod  # noqa: E402
except ImportError:  # flat layout: ``python -m "brc-android-convert"``
    import converter as converter_mod  # noqa: E402
    import validate as validate_mod  # noqa: E402
    import verify_output as verify_mod  # noqa: E402


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="brc-android-convert",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        description=(
            "Unity-free GOG -> Android (ARM64, GLES3/Vulkan) AssetBundle converter for\n"
            "Bomb Rush Cyberfunk.  Accepts GOG 1.0.19975 (Unity 2021.3.27f1) and\n"
            "1.0.20385 (Unity 2021.3.20f1)."
        ),
        epilog=__doc__,
    )
    parser.add_argument(
        "--version",
        action="version",
        version=f"%(prog)s {converter_mod.CONVERTER_VERSION}",
    )
    parser.add_argument(
        "--gog",
        help="GOG install root ('Bomb Rush Cyberfunk/') or its 'Bomb Rush Cyberfunk_Data/' directory",
    )
    parser.add_argument("--out", help="output directory (required unless --check-only)")
    parser.add_argument(
        "--donor-pack",
        help="compact clean-room donor pack (.zip: engine shaders + CGS catalogue + "
        "mesh map); default: $BRC_DONOR_PACK, <exe dir>/ (frozen builds), "
        "<package>/donor/, ./brc-android-donor-pack.zip, or release/github-release/",
    )
    parser.add_argument(
        "--apk",
        help="thin APK to extract assets/Assets/common_game_shaders from "
        "(custom/rebuilt APKs); implies staging an external shader bundle",
    )
    parser.add_argument(
        "--export-donor-pack",
        dest="export_donor_pack",
        help="write a compact donor pack from --android-donor-dir / --shaders-bundle "
        "and exit",
    )
    parser.add_argument(
        "--shaders-bundle",
        help="Android 'common_game_shaders' donor bundle (local Unity dev rig; "
        "default: builds/AndroidAssetBundles/common_game_shaders)",
    )
    parser.add_argument(
        "--android-donor-dir",
        help="directory holding the Android reference bundles (local Unity dev rig; "
        "default: the directory of --shaders-bundle)",
    )
    parser.add_argument(
        "--check-only",
        action="store_true",
        help="validate the GOG install and exit (no conversion)",
    )
    parser.add_argument(
        "--bundles",
        help="comma separated bundle names to convert (default: all 86)",
    )
    parser.add_argument(
        "--workers",
        type=int,
        default=None,
        help="parallel bundle workers (default: min(cpu_count, 16))",
    )
    parser.add_argument(
        "--quality",
        choices=("fast", "medium", "thorough"),
        default="medium",
        help="ASTC encoder effort (default: medium)",
    )
    parser.add_argument(
        "--force",
        action="store_true",
        help="ignore the incremental cache and reconvert everything",
    )
    parser.add_argument(
        "--zip",
        dest="make_zip",
        help="write <path> (or <path>/brc-android-assets.zip) containing Assets/ + Languages/",
    )
    parser.add_argument(
        "--adb-push",
        action="store_true",
        help="push the converted Assets/ and Languages/ to a connected device",
    )
    parser.add_argument(
        "--adb-serial",
        help="adb device serial to target (only with --adb-push)",
    )
    parser.add_argument(
        "--verify",
        action="store_true",
        help="run the strict output verifier at the end",
    )
    parser.add_argument(
        "--max-texture-size",
        type=int,
        default=2048,
        help="downscale cap for non-protected world textures (default: 2048)",
    )
    parser.add_argument("-v", "--verbose", action="store_true", help="per-bundle detail")
    return parser


def _export_donor_pack(args: argparse.Namespace) -> int:
    try:  # installed / frozen package
        from . import donor_pack as donor_pack_mod
    except ImportError:  # flat layout
        import donor_pack as donor_pack_mod

    donor_dir = args.android_donor_dir
    shaders_bundle = args.shaders_bundle
    if not donor_dir and not shaders_bundle:
        print(
            "error: --export-donor-pack needs --android-donor-dir "
            "(and/or --shaders-bundle)",
            file=sys.stderr,
        )
        return 2
    if donor_dir and not shaders_bundle:
        shaders_bundle = os.path.join(donor_dir, converter_mod.CGS_BUNDLE)
    if not donor_dir:
        donor_dir = os.path.dirname(os.path.abspath(shaders_bundle))
    try:
        stats = donor_pack_mod.export_donor_pack(
            android_donor_dir=donor_dir,
            shaders_bundle=shaders_bundle,
            out_zip_path=args.export_donor_pack,
            verbose=args.verbose,
        )
    except donor_pack_mod.DonorPackError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    print(
        f"Donor pack OK: {stats['zipBytes']} B, {stats['shaderNames']} shader(s), "
        f"{stats['computeShaderNames']} compute shader(s), "
        f"{stats['shaderOverrideCopies']} override copy(ies), "
        f"CGS abi {stats['cgsAbi']}"
    )
    return 0


def main(argv=None) -> int:
    args = build_parser().parse_args(argv)

    if args.export_donor_pack:
        return _export_donor_pack(args)

    if not args.gog:
        print("error: --gog is required (unless --check-only / --export-donor-pack)",
              file=sys.stderr)
        return 2

    if args.check_only:
        report = validate_mod.validate(args.gog)
        print(report.render())
        return 0 if report.ok else 1

    if not args.out:
        print("error: --out is required (unless --check-only)", file=sys.stderr)
        return 2

    bundles = None
    if args.bundles:
        bundles = [part.strip() for part in args.bundles.split(",") if part.strip()]

    summary = converter_mod.convert(
        gog=args.gog,
        out=args.out,
        shaders_bundle=args.shaders_bundle,
        android_donor_dir=args.android_donor_dir,
        bundles=bundles,
        workers=args.workers,
        quality=args.quality,
        force=args.force,
        make_zip=args.make_zip,
        adb_push=args.adb_push,
        adb_serial=args.adb_serial,
        verbose=args.verbose,
        max_texture_size=args.max_texture_size,
        donor_pack=args.donor_pack,
        apk=args.apk,
    )

    exit_code = 0 if not summary.failures else 1

    if args.verify:
        ok, checks = verify_mod.verify(
            args.out,
            verbose=args.verbose,
            donor_pack=args.donor_pack,
            progress=True,
        )
        print(verify_mod.Verifier.report(checks), flush=True)
        if not ok:
            exit_code = 1

    return exit_code


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
