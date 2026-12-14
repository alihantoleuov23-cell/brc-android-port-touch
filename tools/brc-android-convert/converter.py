"""D2-06 -- parallel bundle pipeline, packaging and deployment.

The pipeline converts one GOG ``StreamingAssets/Assets`` tree into an Android
``<out>/Assets`` tree that the shipped ARM64 IL2CPP player can load:

1. resolve the Android shader donor (v1.2.0: compact donor pack, thin APK,
   explicit ``--shaders-bundle`` or a legacy ``builds/AndroidAssetBundles``),
2. for every one of the 85 data bundles: strip/repoint shaders, transcode
   textures, tune audio headers, audit mesh readability, re-stamp the
   serialized file as Android ``2021.3.27f1`` and re-pack it as LZ4,
3. copy the 9 localisation ``.fods`` documents,
4. stage ``common_game_shaders`` **only** when the APK does not already carry
   it (thin-APK mode leaves it inside ``assets/Assets/common_game_shaders``),
5. write ``Assets/brc_asset_version.json`` (hash manifest used by the loader and
   by the on-device updater),
6. optionally zip everything or push it to a connected device atomically.
"""

from __future__ import annotations

import concurrent.futures
import dataclasses
import json
import os
import shutil
import subprocess
import sys
import threading
import time
import zipfile
from typing import Dict, List, Optional, Sequence

import UnityPy
from UnityPy.enums import BuildTarget

try:  # installed package (``pip install ./tools/brc-android-convert``)
    from . import audio_mesh
    from . import donor_pack as donor_pack_mod
    from . import shader_map
    from . import texture_transcode
    from . import validate as validate_mod
except ImportError:  # flat layout: ``python -m "brc-android-convert"`` / scripts
    import audio_mesh
    import donor_pack as donor_pack_mod
    import shader_map
    import texture_transcode
    import validate as validate_mod

CONVERTER_VERSION = "1.2.0"
CGS_BUNDLE = "common_game_shaders"
VERSION_FILENAME = "brc_asset_version.json"
APK_PACKAGE = "red.cyberhead.brc"

#: APK-internal location of the shader bundle the thin APK already ships.
APK_CGS_ENTRY = f"assets/Assets/{CGS_BUNDLE}"

_PRINT_LOCK = threading.Lock()


def _log(message: str) -> None:
    with _PRINT_LOCK:
        sys.stdout.write(message + "\n")
        sys.stdout.flush()


def _human_bytes(size: float) -> str:
    for unit in ("B", "KiB", "MiB", "GiB"):
        if size < 1024 or unit == "GiB":
            return f"{size:.1f} {unit}" if unit != "B" else f"{int(size)} B"
        size /= 1024.0
    return f"{size:.1f} GiB"


# ---------------------------------------------------------------------------
# Result containers
# ---------------------------------------------------------------------------


@dataclasses.dataclass
class BundleResult:
    name: str
    ok: bool
    size: int = 0
    md5: str = ""
    sha256: str = ""
    seconds: float = 0.0
    textures: Optional[texture_transcode.TextureStats] = None
    shaders: Optional[shader_map.ShaderStats] = None
    audio: Optional[audio_mesh.AudioStats] = None
    meshes: Optional[audio_mesh.MeshStats] = None
    skipped: bool = False
    error: str = ""

    def as_dict(self) -> dict:
        out = {
            "name": self.name,
            "ok": self.ok,
            "size": self.size,
            "md5": self.md5,
            "sha256": self.sha256,
            "seconds": round(self.seconds, 3),
        }
        if self.textures:
            out["textures"] = self.textures.as_dict()
        if self.shaders:
            out["shaders"] = self.shaders.as_dict()
        if self.audio:
            out["audio"] = self.audio.as_dict()
        if self.meshes:
            out["meshes"] = self.meshes.as_dict()
        if self.error:
            out["error"] = self.error
        if self.skipped:
            out["skipped"] = True
        return out


@dataclasses.dataclass
class ConversionSummary:
    results: List[BundleResult] = dataclasses.field(default_factory=list)
    shader_abi: str = ""
    source_game_version: str = "unknown"
    source_engine_version: str = ""
    elapsed: float = 0.0

    @property
    def failures(self) -> List[BundleResult]:
        return [r for r in self.results if not r.ok]

    def totals(self) -> Dict[str, int]:
        totals = {
            "bundles": 0,
            "skipped": 0,
            "textures": 0,
            "astc4x4": 0,
            "astc6x6": 0,
            "rgba32": 0,
            "shadersTransplanted": 0,
            "shadersStripped": 0,
            "emissionEnabled": 0,
            "emissionDisabled": 0,
            "instancingEnabled": 0,
            "audioRetuned": 0,
            "decalMeshes": 0,
            "decalReadable": 0,
            "meshesMadeUnreadable": 0,
            "bytes": 0,
        }
        for result in self.results:
            if not result.ok:
                continue
            totals["bundles"] += 1
            if result.skipped:
                totals["skipped"] += 1
            totals["bytes"] += result.size
            if result.textures:
                totals["textures"] += result.textures.converted
                totals["astc4x4"] += result.textures.astc4x4
                totals["astc6x6"] += result.textures.astc6x6
                totals["rgba32"] += result.textures.rgba32
            if result.shaders:
                totals["shadersTransplanted"] += result.shaders.transplanted
                totals["shadersStripped"] += result.shaders.stripped
                totals["emissionEnabled"] += result.shaders.emission_enabled
                totals["emissionDisabled"] += result.shaders.emission_disabled
                totals["instancingEnabled"] += result.shaders.instancing_enabled
            if result.audio:
                totals["audioRetuned"] += result.audio.retuned
            if result.meshes:
                totals["decalMeshes"] += result.meshes.decal_meshes
                totals["decalReadable"] += result.meshes.decal_readable
                totals["meshesMadeUnreadable"] += result.meshes.meshes_made_unreadable
        return totals


# ---------------------------------------------------------------------------
# Single bundle conversion
# ---------------------------------------------------------------------------


def convert_bundle(
    source_path: str,
    target_path: str,
    bundle_name: str,
    catalog: shader_map.ShaderCatalog,
    donors: shader_map.DonorProvider,
    encoder: texture_transcode.AstcEncoder,
    max_texture_size: int = 2048,
    astc_threads: int = 1,
    verbose: bool = False,
    donor_pack=None,
) -> BundleResult:
    # Defensive guard: the Android ``common_game_shaders`` donor is staged
    # verbatim by ``stage_shader_bundle()`` and must never be overwritten by a
    # GOG->Android conversion (``shader_map.convert_bundle_shaders`` would
    # strip its own shaders, producing a broken ~48 KB shell with only the
    # built-in shaders left).  Raise loudly so any future caller that routes
    # CGS here fails instead of silently corrupting the donor.
    if bundle_name == CGS_BUNDLE:
        raise ValueError(
            f"refusing to convert {CGS_BUNDLE!r}: it is staged verbatim from "
            "the Android donor by stage_shader_bundle() (or ships inside the thin APK)"
        )
    started = time.time()
    result = BundleResult(name=bundle_name, ok=False)
    tmp_path = target_path + ".tmp"
    try:
        env = UnityPy.load(source_path)
        bundle_file = env.file
        sfs = shader_map.serialized_files(bundle_file)
        if not sfs:
            raise RuntimeError("bundle has no SerializedFile")

        shader_stats = shader_map.ShaderStats()
        for sf in sfs:
            shader_stats.merge(shader_map.convert_bundle_shaders(sf, bundle_name, catalog, donors))
        texture_stats = texture_transcode.transcode_bundle(
            sfs,
            bundle_file,
            bundle_name,
            encoder,
            max_size=max_texture_size,
            astc_threads=astc_threads,
            log=_log if verbose else None,
        )
        audio_stats = audio_mesh.AudioStats()
        mesh_stats = audio_mesh.MeshStats()
        for sf in sfs:
            audio_stats.merge(audio_mesh.tune_audio_clips(sf, bundle_name))
        # P1 mesh pass is bundle-scoped (protection spans both serialized
        # files of a scene bundle; parity is checked against the Android
        # reference -- the compact donor pack map, or the legacy donor dir).
        # One read-modify-write per cleared Mesh; everything else is
        # peek-classified.
        mesh_stats.merge(
            audio_mesh.optimize_and_audit_meshes(
                sfs,
                bundle_name,
                donors.donor_dir or None,
                donor_pack=donor_pack or donors.donor_pack,
            )
        )

        for sf in sfs:
            sf.target_platform = BuildTarget.Android
            sf._m_target_platform = int(BuildTarget.Android)
            sf.set_version(validate_mod.TARGET_ENGINE_VERSION)
        # The bundle *header* carries its own engine version; the player logs a
        # cross-version warning if it does not match.
        try:
            bundle_file.version_engine = validate_mod.TARGET_ENGINE_VERSION
        except AttributeError:
            pass

        blob = bundle_file.save(packer="lz4")
        os.makedirs(os.path.dirname(target_path), exist_ok=True)
        with open(tmp_path, "wb") as fh:
            fh.write(blob)
        os.replace(tmp_path, target_path)

        result.ok = True
        result.size = os.path.getsize(target_path)
        result.md5 = validate_mod.md5_file(target_path)
        result.sha256 = validate_mod.sha256_file(target_path)
        result.shaders = shader_stats
        result.textures = texture_stats
        result.audio = audio_stats
        result.meshes = mesh_stats
    except Exception as exc:  # noqa: BLE001 - report, never abort the run
        result.error = f"{type(exc).__name__}: {exc}"
        for path in (tmp_path,):
            try:
                if os.path.exists(path):
                    os.remove(path)
            except OSError:
                pass
    finally:
        result.seconds = time.time() - started
    return result


# ---------------------------------------------------------------------------
# Localisation + shader donor staging
# ---------------------------------------------------------------------------


def copy_languages(languages_dir: str, out_languages: str) -> Dict[str, Dict[str, object]]:
    os.makedirs(out_languages, exist_ok=True)
    manifest: Dict[str, Dict[str, object]] = {}
    for name in validate_mod.CANONICAL_LANGUAGES:
        source = os.path.join(languages_dir, f"{name}.fods")
        if not os.path.isfile(source):
            continue
        target = os.path.join(out_languages, f"{name}.fods")
        shutil.copyfile(source, target)
        manifest[name] = {
            "size": os.path.getsize(target),
            "md5": validate_mod.md5_file(target),
        }
    return manifest


def stage_shader_bundle(catalog: shader_map.ShaderCatalog, out_assets: str) -> Dict[str, object]:
    os.makedirs(out_assets, exist_ok=True)
    target = os.path.join(out_assets, CGS_BUNDLE)
    if not catalog.bundle_path:
        raise SystemExit(
            "this catalogue is pack-backed (no common_game_shaders binary): "
            "pass --apk or --shaders-bundle to stage an external copy"
        )
    shutil.copyfile(catalog.bundle_path, target)
    return {
        "size": os.path.getsize(target),
        "md5": validate_mod.md5_file(target),
        "sha256": validate_mod.sha256_file(target),
    }


# ---------------------------------------------------------------------------
# Donor resolution (v1.2.0)
# ---------------------------------------------------------------------------


def find_donor_pack(explicit: Optional[str] = None) -> Optional[str]:
    """Locate ``brc-android-donor-pack.zip`` (delegates to :mod:`donor_pack`)."""
    return donor_pack_mod.find_donor_pack(explicit)


# ---------------------------------------------------------------------------
# Top level
# ---------------------------------------------------------------------------


def convert(
    gog: str,
    out: str,
    shaders_bundle: Optional[str] = None,
    android_donor_dir: Optional[str] = None,
    bundles: Optional[Sequence[str]] = None,
    workers: Optional[int] = None,
    quality: str = "medium",
    force: bool = False,
    make_zip: Optional[str] = None,
    adb_push: bool = False,
    adb_serial: Optional[str] = None,
    verbose: bool = False,
    max_texture_size: int = 2048,
    donor_pack: Optional[str] = None,
    apk: Optional[str] = None,
) -> ConversionSummary:
    started = time.time()
    report = validate_mod.validate(gog, check_headers=False)
    _log(report.render())
    if not report.ok:
        raise SystemExit("source validation failed -- refusing to convert")

    out = os.path.abspath(out)
    out_assets = os.path.join(out, "Assets")
    out_languages = os.path.join(out, "Languages")
    os.makedirs(out_assets, exist_ok=True)

    # --- donor resolution (v1.2.0) ---------------------------------------
    # A local Unity dev rig (--android-donor-dir / --shaders-bundle) always
    # wins so the legacy workflow stays byte-identical.  Otherwise the compact
    # donor pack is used, which means the thin APK's bundled
    # ``assets/Assets/common_game_shaders`` is authoritative and no external
    # CGS copy is written.
    legacy = bool(shaders_bundle or android_donor_dir)
    pack_path = None if legacy else find_donor_pack(donor_pack)
    pack_obj: Optional[donor_pack_mod.DonorPack] = None
    extracted_cgs_dir: Optional[str] = None
    if legacy and donor_pack:
        _log(
            "Note: --shaders-bundle/--android-donor-dir given, so the local Unity "
            "donor is used and --donor-pack is ignored."
        )

    try:
        if shaders_bundle is None and not legacy:
            if not pack_path:
                shaders_bundle = _default_shaders_bundle()
                legacy = True
                pack_path = None
        if pack_path:
            pack_obj = donor_pack_mod.DonorPack(pack_path)
            _log(f"Donor pack   : {pack_obj.summary()}")

        if apk:
            # Extract the APK's own ``assets/Assets/common_game_shaders`` so it
            # can be staged next to the converted bundles (custom/rebuilt APKs,
            # or a deliberate external copy).
            import tempfile

            extracted_cgs_dir = tempfile.mkdtemp(prefix="brc-cgs-apk-")
            catalog = shader_map.ShaderCatalog.from_apk(apk, extracted_cgs_dir)
            _log(
                f"APK shaders  : {os.path.basename(os.path.abspath(apk))} -> "
                f"sha256 {catalog.sha256_hex[:16]}… ({_human_bytes(catalog.bundle_size)})"
            )
        elif pack_obj is not None and not legacy:
            catalog = shader_map.ShaderCatalog.from_donor_pack(pack_obj)
        else:
            if shaders_bundle is None:
                shaders_bundle = _default_shaders_bundle()
            catalog = shader_map.ShaderCatalog(shaders_bundle, android_donor_dir)

        bundled_in_apk = (
            pack_obj is not None and not legacy and not apk and not shaders_bundle
        )

        if pack_obj is not None:
            donors = shader_map.DonorProvider(donor_pack=pack_obj)
        else:
            # Legacy donor directory.  With --apk the CGS source is the APK while
            # engine shaders still come from the local Android donor dir (or the
            # default builds/AndroidAssetBundles search).
            provider_bundle = catalog.bundle_path
            provider_dir = catalog.donor_dir or android_donor_dir
            if apk and not android_donor_dir and not shaders_bundle:
                try:
                    provider_bundle = _default_shaders_bundle()
                    provider_dir = os.path.dirname(provider_bundle)
                except SystemExit:
                    _log(
                        "WARN: --apk was given without a donor pack or Android donor "
                        "dir; engine shaders fall back to the CGS 'Standard' shader."
                    )
                    provider_bundle = None
                    provider_dir = None
            donors = shader_map.DonorProvider(provider_dir, provider_bundle)

        _log("")
        _log(f"Shader donor : {catalog.summary()}")
        if donors.donor_dir:
            _log(f"Donor dir    : {donors.donor_dir}")
        if bundled_in_apk:
            _log(
                f"Mode         : thin APK -- {CGS_BUNDLE} stays bundled in the APK "
                f"(assets/Assets/{CGS_BUNDLE}, sha256 {catalog.sha256_hex[:16]}…)"
            )

        if bundles:
            wanted = [b.strip() for b in bundles if b.strip()]
            unknown = [b for b in wanted if b not in validate_mod.CANONICAL_BUNDLES]
            if unknown:
                raise SystemExit(f"unknown bundle name(s): {', '.join(unknown)}")
        else:
            # Never convert the GOG ``common_game_shaders`` over the Android
            # one (convert_bundle_shaders would strip its own shaders).
            wanted = [b for b in validate_mod.CANONICAL_BUNDLES if b != CGS_BUNDLE]

        workers = max(1, int(workers or min(os.cpu_count() or 4, 16)))
        cpu = os.cpu_count() or workers
        astc_threads = max(1, cpu // workers)

        summary = ConversionSummary()
        summary.shader_abi = catalog.abi
        summary.source_game_version = report.game_version
        summary.source_engine_version = report.engine_version or ""

        cache = {} if force else validate_mod.load_cache(out)
        if bundled_in_apk:
            stale = os.path.join(out_assets, CGS_BUNDLE)
            if os.path.isfile(stale):
                os.remove(stale)
                _log(f"Removed stale external {CGS_BUNDLE} (it is bundled in the APK)")
            staged: Dict[str, object] = {
                "bundledInApk": True,
                "size": catalog.bundle_size,
                "sha256": catalog.sha256_hex,
                "abi": catalog.abi,
                "md5": "",
            }
            _log(
                f"{CGS_BUNDLE} is provided by the thin APK "
                f"({_human_bytes(catalog.bundle_size)}, sha256 {catalog.sha256_hex[:16]}…)"
            )
        else:
            staged = stage_shader_bundle(catalog, out_assets)
            _log(
                f"Staged Android {CGS_BUNDLE} ({_human_bytes(staged['size'])}, "
                f"md5 {staged['md5']})"
            )
        languages = copy_languages(report.languages_dir, out_languages)
        _log(f"Copied {len(languages)}/{len(validate_mod.CANONICAL_LANGUAGES)} localisation documents")

        # A full run always converts every bundle; a subset run keeps the
        # previously converted ones on disk.
        encoder = texture_transcode.AstcEncoder(
            quality=quality, max_threads=max(1, astc_threads * 2)
        )

        _log("")
        _log(
            f"Converting {len(wanted)} bundle(s) with {workers} worker(s), "
            f"ASTC '{quality}', {astc_threads} ASTC thread(s)/bundle"
        )
        _log("-" * 68)

        indexed = list(enumerate(wanted, start=1))
        total = len(indexed)
        large_limit = threading.Semaphore(4)
        done_count = 0
        done_lock = threading.Lock()
        run_started = time.time()

        def _job(index: int, name: str) -> BundleResult:
            # Explicit ``--bundles common_game_shaders`` (or any caller that
            # lists it) must never reach ``convert_bundle()``: record the
            # already-staged donor (or the APK-bundled copy) verbatim instead.
            if name == CGS_BUNDLE:
                return BundleResult(
                    name=name,
                    ok=True,
                    size=int(staged["size"]),
                    md5=str(staged.get("md5") or ""),
                    sha256=str(staged["sha256"]),
                    skipped=True,
                )
            source = os.path.join(report.assets_dir, name)
            target = os.path.join(out_assets, name)
            source_sha = validate_mod.sha256_file(source)
            if not force and validate_mod.bundle_is_fresh(
                cache, name, source_sha, CONVERTER_VERSION, catalog.abi, target
            ):
                result = BundleResult(name=name, ok=True, skipped=True)
                result.size = os.path.getsize(target)
                result.md5 = validate_mod.md5_file(target)
                # NOTE: this MUST be the converted target's hash, not the GOG
                # source's (a previous revision stored ``source_sha`` here,
                # which poisoned ``brc_asset_version.json`` with source hashes
                # on every cached re-run).  Hashing the target is simple, fast
                # and 100% ground-truth; the cache entry's ``sha256`` remains
                # the *source* hash (see validate.record_bundle).
                result.sha256 = validate_mod.sha256_file(target)
                return result
            # Scene bundles decompress to hundreds of thousands of Python
            # objects; only a few of those may be in flight at once.
            is_large = os.path.getsize(source) > 32 << 20
            if is_large:
                large_limit.acquire()
            try:
                return convert_bundle(
                    source,
                    target,
                    name,
                    catalog,
                    donors,
                    encoder,
                    max_texture_size=max_texture_size,
                    astc_threads=astc_threads,
                    verbose=verbose,
                    donor_pack=pack_obj,
                )
            finally:
                if is_large:
                    large_limit.release()

        with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
            futures = {pool.submit(_job, index, name): (index, name) for index, name in indexed}
            for future in concurrent.futures.as_completed(futures):
                index, name = futures[future]
                try:
                    result = future.result()
                except Exception as exc:  # noqa: BLE001
                    result = BundleResult(name=name, ok=False, error=f"{type(exc).__name__}: {exc}")
                summary.results.append(result)
                with done_lock:
                    done_count += 1
                    position = done_count
                elapsed = time.time() - run_started
                eta = (elapsed / position) * (total - position) if position else 0.0
                if result.ok and result.skipped:
                    _log(f"[{position:>2}/{total}] {name:<32} cached  {_human_bytes(result.size)}")
                elif result.ok:
                    textures = result.textures.converted if result.textures else 0
                    stripped = result.shaders.stripped if result.shaders else 0
                    transplanted = result.shaders.transplanted if result.shaders else 0
                    _log(
                        f"[{position:>2}/{total}] {name:<32} {_human_bytes(result.size):>10}  "
                        f"{result.seconds:5.1f}s  tex {textures:>3}  shader -{stripped}/+{transplanted}"
                        f"  eta {eta:4.0f}s"
                    )
                else:
                    _log(f"[{position:>2}/{total}] {name:<32} FAILED: {result.error}")
    finally:
        if extracted_cgs_dir:
            shutil.rmtree(extracted_cgs_dir, ignore_errors=True)

    summary.results.sort(key=lambda r: wanted.index(r.name) if r.name in wanted else 0)
    failures = summary.failures
    if failures:
        _log("")
        _log(f"{len(failures)} bundle(s) FAILED:")
        for failure in failures:
            _log(f"  - {failure.name}: {failure.error}")

    # Refresh the incremental cache for everything that succeeded.
    _log("\nFinalizing cache and writing version manifest...")
    for result in summary.results:
        if result.ok and not result.skipped:
            source = os.path.join(report.assets_dir, result.name)
            validate_mod.record_bundle(
                cache,
                result.name,
                validate_mod.sha256_file(source),
                CONVERTER_VERSION,
                catalog.abi,
                os.path.join(out_assets, result.name),
            )
    cache["converterVersion"] = CONVERTER_VERSION
    cache["shaderAbiVersion"] = catalog.abi
    validate_mod.save_cache(out, cache)

    version_doc = _write_version_document(
        summary, catalog, staged, languages, out_assets, bundled_in_apk=bundled_in_apk
    )
    _log("")
    _log(f"Wrote {os.path.join(out_assets, VERSION_FILENAME)}")
    _log(json.dumps({k: version_doc[k] for k in ("converterVersion", "shaderAbiVersion",
                                                "sourceGameVersion", "sourceEngineVersion",
                                                "bundleCount")}, indent=1))

    summary.elapsed = time.time() - started
    totals = summary.totals()
    _log("")
    _log("=" * 68)
    # ``wanted`` excludes ``common_game_shaders`` on full runs, while
    # ``brc_asset_version.json`` always counts it (bundleCount 86).  Report
    # both so ``85/85 converted`` is never misread as a missing bundle.
    if CGS_BUNDLE in wanted:
        _log(
            f"Done: {totals['bundles']}/{len(wanted)} bundles, "
            f"{_human_bytes(totals['bytes'])} in {summary.elapsed:.1f}s"
            + (f" ({totals['skipped']} cached)" if totals["skipped"] else "")
        )
    elif bundled_in_apk:
        _log(
            f"Done: {totals['bundles']}/{len(wanted)} converted "
            f"(+ {CGS_BUNDLE} bundled in the thin APK, "
            f"{_human_bytes(int(staged['size']))}), "
            f"{_human_bytes(totals['bytes'])} converted in {summary.elapsed:.1f}s"
            + (f" ({totals['skipped']} cached)" if totals["skipped"] else "")
        )
    else:
        _log(
            f"Done: {totals['bundles']}/{len(wanted)} converted "
            f"(+ staged {CGS_BUNDLE} {_human_bytes(int(staged['size']))}), "
            f"{_human_bytes(totals['bytes'])} converted in {summary.elapsed:.1f}s"
            + (f" ({totals['skipped']} cached)" if totals["skipped"] else "")
        )
    _log(
        f"Textures: {totals['textures']} converted "
        f"(ASTC 4x4 {totals['astc4x4']}, ASTC 6x6 {totals['astc6x6']}, RGBA32 {totals['rgba32']})"
    )
    _log(
        f"Shaders : {totals['shadersTransplanted']} transplanted, "
        f"{totals['shadersStripped']} repointed to {CGS_BUNDLE}; "
        f"emission ON {totals['emissionEnabled']}/OFF {totals['emissionDisabled']}; "
        f"instancing ensured ON {totals['instancingEnabled']}; "
        f"audio headers retuned: {totals['audioRetuned']}"
    )
    _log(
        f"Meshes  : {totals['decalReadable']}/{totals['decalMeshes']} 'Decal Mesh*' still readable; "
        f"{totals['meshesMadeUnreadable']} render-only meshes cleared"
    )
    if failures:
        _log(f"RESULT: {len(failures)} FAILED bundle(s)")
    else:
        _log("RESULT: OK")

    if make_zip:
        zip_path = _make_zip(out, make_zip)
        _log(f"Wrote archive {zip_path} ({_human_bytes(os.path.getsize(zip_path))})")

    if adb_push:
        _push_via_adb(
            out_assets,
            out_languages,
            adb_serial=adb_serial,
            verbose=verbose,
            skip_bundled_shaders=bundled_in_apk,
        )

    if pack_obj is not None:
        pack_obj.close()

    return summary


def _default_shaders_bundle() -> str:
    """Locate the Android ``common_game_shaders`` donor bundle.

    Search order:

    1. ``$BRC_ANDROID_DONOR_DIR/common_game_shaders``
    2. ``<package>/donor/common_game_shaders`` (a packaged copy)
    3. ``<package>/android/common_game_shaders`` (ditto)
    4. ``<exe dir>/common_game_shaders`` (frozen builds, optional sidecar)
    5. ``<repo>/builds/AndroidAssetBundles/common_game_shaders``
    6. ``<cwd>/builds/AndroidAssetBundles/common_game_shaders``
    """
    here = os.path.dirname(os.path.abspath(__file__))
    candidates = []
    env_dir = os.environ.get("BRC_ANDROID_DONOR_DIR")
    if env_dir:
        candidates.append(os.path.join(env_dir, CGS_BUNDLE))
    candidates.extend(
        [
            os.path.join(here, "donor", CGS_BUNDLE),
            os.path.join(here, "android", CGS_BUNDLE),
        ]
    )
    for root in donor_pack_mod.frozen_roots():
        candidates.append(os.path.join(root, CGS_BUNDLE))
        candidates.append(os.path.join(root, "donor", CGS_BUNDLE))
    candidates.extend(
        [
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
    raise SystemExit(
        "could not find the Android 'common_game_shaders' donor bundle.\n"
        "Pass --shaders-bundle <path-to-builds/AndroidAssetBundles/common_game_shaders> "
        "or set BRC_ANDROID_DONOR_DIR."
    )


def _write_version_document(
    summary: ConversionSummary,
    catalog: shader_map.ShaderCatalog,
    staged: Dict[str, object],
    languages: Dict[str, Dict[str, object]],
    out_assets: str,
    bundled_in_apk: bool = False,
) -> dict:
    """Describe the *whole* output directory, not just this run's bundles.

    A subset run into an existing directory must not drop the hash entries of
    bundles converted earlier, otherwise the loader/verifier sees an incomplete
    manifest.

    v1.2.0 thin-APK mode writes ``bundleCount: 86`` (85 external bundles +
    ``common_game_shaders`` bundled inside the APK) because
    ``AndroidContent.CheckExternalAssetsStatus`` hard-compares
    ``header.bundleCount != ExpectedBundleCount`` (86) before letting the game
    boot -- so the already-shipped thin APK boots with zero APK rebuild.
    """
    external: Dict[str, Dict[str, object]] = {}
    for result in summary.results:
        if not result.ok:
            continue
        if result.name == CGS_BUNDLE and bundled_in_apk:
            continue
        external[result.name] = {
            "size": result.size,
            "md5": result.md5,
            "sha256": result.sha256,
        }
    # Hash anything that is on disk but was not produced by this run.
    if os.path.isdir(out_assets):
        for entry in sorted(os.listdir(out_assets)):
            if entry in external or entry == VERSION_FILENAME:
                continue
            if entry == CGS_BUNDLE:
                # ``common_game_shaders`` always gets its own dedicated entry
                # below (staged size/md5/sha256, or ``bundledInApk``) and never
                # counts as an "external data bundle".
                continue
            path = os.path.join(out_assets, entry)
            if not os.path.isfile(path) or entry.endswith((".json", ".manifest", ".tmp")):
                continue
            try:
                with open(path, "rb") as fh:
                    if fh.read(8) != b"UnityFS\x00":
                        continue
            except OSError:
                continue
            external[entry] = {
                "size": os.path.getsize(path),
                "md5": validate_mod.md5_file(path),
                "sha256": validate_mod.sha256_file(path),
            }
    bundles: Dict[str, Dict[str, object]] = dict(external)
    if bundled_in_apk:
        bundles[CGS_BUNDLE] = {
            "bundledInApk": True,
            "size": int(staged["size"]),
            "sha256": str(staged["sha256"]),
            "abi": str(staged["abi"]),
        }
    else:
        bundles[CGS_BUNDLE] = {
            "bundledInApk": False,
            "size": staged["size"],
            "md5": staged["md5"],
            "sha256": staged["sha256"],
        }
    document = {
        "converterVersion": CONVERTER_VERSION,
        "shaderAbiVersion": catalog.abi,
        "sourceGameVersion": summary.source_game_version,
        "sourceEngineVersion": summary.source_engine_version,
        # Thin-APK mode always advertises the canonical 86 (85 external files +
        # ``common_game_shaders`` inside the APK): ``AndroidContent`` hard-fails
        # the boot gate on ``bundleCount != 86``, and a subset run is a
        # developer smoke path whose missing files are caught by the count of
        # real files on disk anyway.
        "bundleCount": (
            len(validate_mod.CANONICAL_BUNDLES) if bundled_in_apk else len(bundles)
        ),
        "externalBundleCount": len(external),
        "commonGameShadersBundledInApk": bool(bundled_in_apk),
        "bundles": dict(sorted(bundles.items())),
        "languages": dict(sorted(languages.items())),
        "generatedAt": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "astc": True,
        "lz4": True,
        "targetPlatform": int(BuildTarget.Android),
    }
    path = os.path.join(out_assets, VERSION_FILENAME)
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as fh:
        json.dump(document, fh, indent=1, sort_keys=True)
    os.replace(tmp, path)
    return document


# ---------------------------------------------------------------------------
# Packaging / deployment
# ---------------------------------------------------------------------------


def _make_zip(out: str, zip_path: str) -> str:
    if os.path.isdir(zip_path):
        zip_path = os.path.join(zip_path, "brc-android-assets.zip")
    os.makedirs(os.path.dirname(os.path.abspath(zip_path)), exist_ok=True)
    files: List[tuple] = []
    for folder in ("Assets", "Languages"):
        root = os.path.join(out, folder)
        if not os.path.isdir(root):
            continue
        for entry in sorted(os.listdir(root)):
            path = os.path.join(root, entry)
            if not os.path.isfile(path):
                continue
            files.append((path, f"{folder}/{entry}"))

    total = len(files)
    width = len(str(max(total, 1)))
    t0 = time.monotonic()
    _log(f"\nPackaging ZIP archive {zip_path} ({total} file(s), stored)...")
    tmp = zip_path + ".tmp"
    # Use ZIP_STORED: UnityFS bundles are already LZ4-compressed and FSB5 audio
    # is already Vorbis/ADPCM.  Deflating 1.5 GiB of incompressible data wastes
    # ~1-2 minutes of single-core CPU for ~0% size gain and slows Android SAF
    # extraction.
    with zipfile.ZipFile(tmp, "w", compression=zipfile.ZIP_STORED) as archive:
        for idx, (path, arcname) in enumerate(files, 1):
            size = os.path.getsize(path)
            _log(f"  [zip {idx:>{width}}/{total}] {arcname:<44s} ({_human_bytes(size)})")
            archive.write(path, arcname=arcname)
    os.replace(tmp, zip_path)
    elapsed = time.monotonic() - t0
    _log(f"Packaged {total} file(s) in {elapsed:.1f}s")
    return zip_path


def _adb_binary() -> Optional[str]:
    candidate = os.environ.get("ADB") or os.environ.get("BRC_ADB")
    if candidate and os.path.isfile(candidate):
        return candidate
    found = shutil.which("adb")
    if found:
        return found
    for root in donor_pack_mod.frozen_roots():
        for suffix in ("adb", "adb.exe"):
            local = os.path.join(root, "platform-tools", suffix)
            if os.path.isfile(local):
                return local
            local = os.path.join(root, suffix)
            if os.path.isfile(local):
                return local
    here = os.path.dirname(os.path.abspath(__file__))
    for base in (
        os.path.abspath(os.path.join(here, "..", "..")),
        os.getcwd(),
    ):
        for suffix in ("adb", "adb.exe"):
            local = os.path.join(base, "tools", "platform-tools", suffix)
            if os.path.isfile(local):
                return local
    return None


def _adb(adb: str, args: List[str], serial: Optional[str], capture: bool = False):
    command = [adb] + (["-s", serial] if serial else []) + args
    if capture:
        return subprocess.run(command, check=True, capture_output=True, text=True)
    return subprocess.run(command, check=True)


def _push_via_adb(
    out_assets: str,
    out_languages: str,
    adb_serial: Optional[str] = None,
    verbose: bool = False,
    skip_bundled_shaders: bool = False,
) -> None:
    # NOTE on ``brc_asset_version.json``: it lives in ``out_assets`` (``Assets/``)
    # by design -- D2-06 writes ``Assets/brc_asset_version.json``, D3-02 reads it
    # at boot, and ``verify_output.py`` validates it under ``Assets/``.  It is
    # therefore pushed to ``<base>/Assets/`` like every other entry here.  The
    # APK loader side (``AndroidContent.IsIgnoredBundleFile``) must filter
    # ``*.json`` so the manifest is never registered as a loadable bundle;
    # that is a unity-project change and intentionally out of scope here.  Do
    # NOT move the file to ``files/`` root: converter, verifier and on-device
    # updater all resolve it under ``Assets/``.
    adb = _adb_binary()
    if not adb:
        raise SystemExit("--adb-push requested but no 'adb' binary was found")
    base = f"/sdcard/Android/data/{APK_PACKAGE}/files"
    _log("")
    _log(f"Pushing to device{(' ' + adb_serial) if adb_serial else ''} via {adb}")
    pushed = 0
    for folder, local_root in (("Assets", out_assets), ("Languages", out_languages)):
        if not os.path.isdir(local_root):
            continue
        remote_dir = f"{base}/{folder}"
        try:
            _adb(adb, ["shell", "mkdir", "-p", remote_dir], adb_serial)
        except subprocess.CalledProcessError as exc:
            raise SystemExit(f"adb mkdir failed: {exc}") from exc
        for entry in sorted(os.listdir(local_root)):
            if folder == "Assets" and skip_bundled_shaders and entry == CGS_BUNDLE:
                # Thin APK: the shader bundle is inside the APK, not on disk.
                _log(f"  skipped Assets/{CGS_BUNDLE} (bundled in the APK)")
                continue
            local = os.path.join(local_root, entry)
            if not os.path.isfile(local):
                continue
            remote_tmp = f"{remote_dir}/{entry}.brctmp"
            remote_final = f"{remote_dir}/{entry}"
            _adb(adb, ["push", local, remote_tmp], adb_serial)
            local_md5 = validate_mod.md5_file(local)
            result = _adb(adb, ["shell", "md5sum", remote_tmp], adb_serial, capture=True)
            remote_md5 = result.stdout.split()[0] if result.stdout.strip() else ""
            if remote_md5 != local_md5:
                _adb(adb, ["shell", "rm", "-f", remote_tmp], adb_serial)
                raise SystemExit(
                    f"adb push verification failed for {entry}: {local_md5} != {remote_md5}"
                )
            # Atomic publish: only now does the live file change.
            _adb(adb, ["shell", "mv", "-f", remote_tmp, remote_final], adb_serial)
            pushed += 1
            if verbose:
                _log(f"  pushed {folder}/{entry} ({local_md5})")
    _log(f"adb push complete: {pushed} file(s) md5-verified before the atomic move")


__all__ = ["ConversionSummary", "BundleResult", "convert", "convert_bundle", "CONVERTER_VERSION"]
