# brc-android-convert — Unity-free GOG → Android AssetBundle converter

Re-targets the **stock GOG Windows AssetBundles** of *Bomb Rush Cyberfunk* so the
already-shipped **Android ARM64 (IL2CPP, GLES3 + Vulkan) player** can load them.

* Converts the 85 **data** bundles you own, on your machine, from your own copy.
* **No Unity Editor** at converter runtime. No game files are ever modified.
* **v1.2.0:** no 1.09 GiB local `builds/AndroidAssetBundles/` and no separate
  `common_game_shaders` binary are needed any more — the shader bundle already
  ships **inside the thin APK** (`assets/Assets/common_game_shaders`) and the
  Android-compiled engine shaders come from a **5.3 MiB clean-room donor pack**.
* Both supported GOG builds are first-class sources:

  | GOG build   | Unity engine   | Notes                                        |
  | ----------- | -------------- | -------------------------------------------- |
  | `1.0.19975` | `2021.3.27f1`  | identical engine to the shipped Android player |
  | `1.0.20385` | `2021.3.20f1`  | same bundle layout, CAB names and shader set  |

---

## Quick start (end user)

```bash
# 1. validate a GOG install (accepts the game root or the *_Data directory)
scripts/brc-android-convert.sh --check-only --gog "/games/Bomb Rush Cyberfunk"

# 2. convert all 85 data bundles + package + verify
#    (the ~5.5 MB donor pack is auto-discovered next to the converter, in the
#     current directory, or in release/github-release/)
scripts/brc-android-convert.sh \
    --gog  "/games/Bomb Rush Cyberfunk" \
    --out  builds/converted \
    --zip  builds/converted/brc-android-assets.zip \
    --verify

# 3. or point at the pack explicitly
scripts/brc-android-convert.sh --gog ... --out ... \
    --donor-pack ./brc-android-donor-pack.zip --verify

# 4. push straight to a device (md5-verified, atomic move)
scripts/brc-android-convert.sh --gog ... --out ... --adb-push --adb-serial <DEVICE_SERIAL>
```

The output is the `Assets/` + `Languages/` tree the thin APK reads from
`Android/data/com.teamreptile.brc/files/`: **85 bundles + 9 `.fods` +
`brc_asset_version.json`**. `common_game_shaders` is *not* in it — the APK
already provides it and the converter records that fact in the stamp
(`"commonGameShadersBundledInApk": true`, `bundleCount: 86`), so the shipped
thin APK boots with **zero APK rebuild**.

The launcher picks `$BRC_PYTHON` when set, otherwise `python3`. Install the five
pinned packages first (or use `run-converter.sh` from the Release zip, which
creates its own `.venv`):

```bash
python3 -m pip install -r tools/brc-android-convert/requirements.txt
```

Set `BRC_DONOR_PACK` to select a donor pack and `BRC_ANDROID_DONOR_DIR` to point
at a full local Android reference build (both environment variables are
forwarded as CLI defaults).

`pip install ./tools/brc-android-convert` also works (installs the
`brc-android-convert` console script and the `brc_android_convert` package).

### Standalone binaries (no Python required)

Official release builds are **frozen with PyInstaller**, so end users do not
need Python 3 at all. The release lane ships the **onedir** layout; `onefile`
remains available as an optional manual build mode:

| layout | contents | status |
| ------ | -------- | ------ |
| **onedir** | `brc-android-convert(.exe)` + `_internal/` + donor pack | **shipped** — fast start, least antivirus noise |
| **onefile** | a single `brc-android-convert(.exe)` + donor pack | optional `--onefile` build only, not shipped |

The compact donor pack stays **outside** the executable so it can be updated
without a rebuild; the converter also searches the executable's own directory
(`<exe dir>/brc-android-donor-pack.zip` and `<exe dir>/donor/…`) in addition to
the normal locations. `--version` prints the build version.

Build them from the development checkout with
`tools/brc-android-convert/packaging/build.py`. Findings, architecture,
implementation directions and the open decision checklist live in
`tools/brc-android-convert/packaging/README.md` in the development repository.
Build on the OS you are targeting — PyInstaller does not cross-compile.

### CLI

| flag | meaning |
| ---- | ------- |
| `--version` | print the converter version and exit |
| `--gog DIR` | GOG install root **or** its `Bomb Rush Cyberfunk_Data/` (required unless `--check-only` / `--export-donor-pack`) |
| `--out DIR` | output directory (required unless `--check-only`) |
| `--donor-pack PATH` | compact clean-room donor pack (`.zip`). Default search: `$BRC_DONOR_PACK`, `<package>/donor/`, `<exe dir>` (frozen builds), `<cwd>/`, `<repo>/release/github-release/`, then the legacy `builds/AndroidAssetBundles/common_game_shaders` |
| `--apk PATH` | thin APK to extract `assets/Assets/common_game_shaders` from (custom/rebuilt APKs); implies staging an external shader bundle |
| `--export-donor-pack PATH` | regenerate the donor pack from `--android-donor-dir` / `--shaders-bundle` and exit |
| `--shaders-bundle PATH` | Android `common_game_shaders` donor bundle (local Unity dev rig) |
| `--android-donor-dir DIR` | directory with the Android reference bundles (local Unity dev rig) |
| `--check-only` | validate the GOG install and exit 0/1 |
| `--bundles a,b,c` | convert only these bundles |
| `--workers N` | parallel bundle workers (default `min(cpu_count, 16)`) |
| `--quality fast\|medium\|thorough` | ASTC encoder effort (default `medium`) |
| `--force` | ignore the incremental cache |
| `--zip PATH` | write `brc-android-assets.zip` with `Assets/` + `Languages/` |
| `--adb-push` | push to `com.teamreptile.brc` on a connected device |
| `--verify` | run the strict output verifier at the end |
| `--max-texture-size N` | downscale cap for non-protected world textures (default 2048) |

Output layout:

```text
<out>/
├── Assets/
│   ├── brc_asset_version.json     # converter/shader ABI + per-bundle md5/sha256
│   └── <85 converted bundles>     # (no common_game_shaders: it lives in the APK)
├── Languages/                     # 9 localisation .fods documents
└── .brc_convert_cache.json        # incremental resume (source sha256 + version)
```

`--apk` / `--shaders-bundle` add `Assets/common_game_shaders` back (1.2 MiB,
copied verbatim) and flip the stamp to `"commonGameShadersBundledInApk": false`
with a full `{size, md5, sha256}` entry.

---

## The compact donor pack (`brc-android-donor-pack.zip`)

`--export-donor-pack` turns a 1.09 GiB Unity-built `builds/AndroidAssetBundles/`
directory into a **5.3 MiB** archive that holds **no Team Reptile asset at all**:

| entry | contents |
| ----- | -------- |
| `manifest.json` | CGS catalogue (`cab_name`, `external_path`, `abi`, `sha256`, `bundle_size`, the 48 canonical `{name → path_id}` entries, `container_shader_path_ids`, `embedded_shader_names`, `fallback_standard_path_id`, plus `shader_keywords` + `shader_variant_combos` for every canonical CGS shader so the verifier's check `3c` runs without the CGS binary) and **51 Unity built-in / UPM `Shader` typetrees** |
| `mesh_readability.json` | 8 `*_combined_meshes` bundles + per-bundle unreadable mesh names (false-only, ~22 KB compressed) |
| `shaders/<id>-compressedBlob.bin` | the compiled GLES3 + Vulkan program blobs |
| `overrides/<id>-compressedBlob.bin` | bundle-local copies whose compiled variant set is **not** a subset of the global richest copy |

Facts baked into the design:

* **51 engine shaders** (`Hidden/PostProcessing/*` ×24, `Standard`, `Unlit/*`,
  `Skybox/*`, `Nature/Terrain/*`, `Hidden/TerrainEngine/*`, `Particles/*`,
  `Legacy Shaders/*`, `Mobile/Particles/*`, `TextMeshPro/*`) + **12 PPv2
  `ComputeShader`s**, exactly the Unity built-in / UPM names the GOG bundles
  embed. The exporter **asserts** that no canonical `common_game_shaders` name
  and no `Reptile/*` shader is ever packed.
* **`common_game_shaders` is never embedded** (it would be 1.27 MB of Team
  Reptile content and the thin APK already ships it). Only its catalogue
  metadata travels.
* **Richest-copy selection:** per name the copy with the highest compiled
  variant-combination count wins (tie-break: largest `compressedBlob`), so
  `Standard` ships its 433-combo copy and `Particles/Standard Unlit` its
  40-combo `enemies` copy.
* **Per-bundle overrides:** a bundle whose local copy carries combos the
  winner lacks keeps its own copy — 8 bindings / 2 deduplicated copies
  (~23 KB) for the 36-combo `Particles/Standard Unlit` (`_ALPHATEST_ON`
  combinations), e.g. `common_assets` and `downhill`.
* **`dep_paths`:** every `Shader` typetree's PPtrs are exported as
  `[external_path_or_"LOCAL", path_id]` pairs, so a transplant re-points
  `m_Dependencies` at the target bundle's own externals.
* **Safe format:** plain `zipfile` + UTF-8 JSON + raw `.bin` blobs (no
  `pickle`, so loading it can never execute code); binary fields are tagged
  base64 and tuples are tagged, so the typetree round-trips **bit-identically**
  (verified: re-saving a packed shader into its source bundle reproduces the
  exact object bytes).
* **Atomic write:** `<pack>.zip.tmp` → `os.replace`.

Maintainer regeneration (needs a Unity-equipped machine with the Android build):

```bash
scripts/brc-android-convert.sh \
    --export-donor-pack release/github-release/brc-android-donor-pack.zip \
    --android-donor-dir builds/AndroidAssetBundles
```

---

## What the converter actually does

### D2-02 · shaders

Two shader families live inside a BRC bundle.

**CGS (gameplay) shaders** — the 48 re-authored GLES3/Vulkan shaders in the
Android `common_game_shaders` bundle. In a Windows bundle each stage/asset
bundle carries its own **DXBC** copy. The converter:

1. reads the authoritative `CAB-88024da13c3242020d4bf107aaa3942e` name and the
   48-entry `{name → path_id}` table (from the output bundle, the APK, or the
   donor pack catalogue),
2. appends `archive:/CAB-<cgs>/CAB-<cgs>` to `sf.externals` if missing
   (`guid = 16 zero bytes`, `type = 0`, `temp_empty = ""`) and takes its 1-based
   `m_FileID`,
3. rewrites **every** local PPtr `(0, old_shader_path_id)` to
   `(cgs_file_id, cgs_path_id)` — `Material.m_Shader`, `MonoBehaviour` fields,
   `AssetBundle.m_PreloadTable` and `m_Container` alike, using a fast raw-byte
   pre-filter followed by an exact type-tree walk,
4. pops the DXBC `Shader` object from `sf.objects` and records
   `m_Dependencies = ["common_game_shaders"]` on the `AssetBundle`.

>> `UnityPy.read_typetree()` always re-parses the **original** bytes, so an
>> object may only be read-modify-written **once**. Repoint + dependency are
>> therefore merged into a single pass per object — doing them as two passes
>> silently reverts the first (this was an actual, caught bug).

**Engine / UPM shaders** — `Hidden/PostProcessing/*` (PPv2), `TextMeshPro/*`,
`Standard`, `Unlit/*`, `Skybox/*`, `Nature/Terrain/*`,
`Hidden/TerrainEngine/*`, `Particles/*`, `Legacy Shaders/*`,
`Mobile/Particles/*`. The Android reference build **embeds these per bundle**
with `platforms == [9, 18]` (GLES3 + Vulkan) and does **not** serve them from
`Resources/unity_builtin_extra`, so the converter transplants the compiled
Android object into the same `path_id`. `ComputeShader` objects are
transplanted the same way (the Android build stores them with empty kernels,
the Windows build stores DXBC).

With the compact donor pack the transplant additionally **remaps every PPtr**:
the packed typetree keeps the donor's `m_Dependencies` as
`[external_path, path_id]` pairs, and the converter resolves each path against
the *target* bundle (`ensure_external`), so
`Resources/unity_builtin_extra` becomes the target bundle's own index (16 in
GOG `common_assets`, 18 in the Android donor) instead of a stale foreign index.
`"LOCAL"` references map to `m_FileID = 0`.

After conversion **no** `Shader` object carries a non-Android platform and **no**
`ComputeShader` variant holds a `DXBC` blob.

### D2-03 · textures

| class | detection | result |
| ----- | --------- | ------ |
| LUT | `ldr_lll1`, `areatex`, `searchtex`, `palet*`, `ramp*`, ≤256×16 strips | `RGBA32`, 1 mip, aniso 0 |
| UI / 2D | `sactx-*`, sprite atlases, dance wheel, minimap, fonts / SDF atlases, `graffitiTargetRing`, `user_interface` / `in_game_assets` / `minimap` / `*_fonts` bundles | `ASTC_4x4` (48), 1 mip, aniso 0 |
| normal map | `*normal*`, `*.nrm`, `*.bump` | `ASTC_4x4`, full mips, **linear** profile |
| graffiti | `graffiti` bundle | `ASTC_4x4`, full mips |
| shadowmask | `*shadowmask*` | `ASTC_6x6` (50), authored mip count, linear, aniso 0 |
| skybox | `*_skybox*` bundle or cubemap | `ASTC_6x6`, authored mip count, aniso 0 |
| world / prop / character | everything else | `ASTC_6x6`, full mips, aniso ≤ 8 |

* `ASTCProfile.LDR_SRGB` when `m_ColorSpace == 1`, `ASTCProfile.LDR` otherwise
  (normal maps, shadowmasks, LUTs).
* `m_IsReadable = False` on every converted texture (EasyDecal reads *meshes*,
  never compressed textures).
* `m_CompleteImageSize`, `m_MipCount`, `m_TextureFormat`, `m_TextureSettings`
  are always recomputed; the verifier re-derives the expected byte size from
  `w/h/mips/faces` and compares it against the real payload.
* Pixel data is written into the bundle's **`.resS`** exactly like Unity does
  (offsets re-based, non-texture streaming payloads preserved verbatim);
  bundles that had no `.resS` keep their textures inline.
* 4096² shadowmasks, projected skyboxes, packed sprite atlases and SDF atlases
  are **never** downscaled — they are already authored at final resolution.

### D2-04 · audio & meshes

The FSB5/Vorbis payload of every `AudioClip` is **byte-identical** to the GOG
original (FMOD decodes FSB5 on Android natively; re-encoding would need the FMOD
encoder). Only the serialized `m_LoadType` header changes:

| bundle | policy |
| ------ | ------ |
| `voices_*` | `CompressedInMemory` (1) for every clip |
| `sfx`, `newsfx` | < 500 KiB → `CompressedInMemory` (1) |
| `sfx_story` | < 500 KiB → `CompressedInMemory` (1), else `Streaming` (2) |
| `music`, `sfx_ambience*` | untouched (`Streaming` = 2) |

`DecompressOnLoad` (0) is never written — it would expand every clip to PCM RAM.

Meshes are **audited only**. `Decal Mesh*` templates, `MeshCollider` targets and
`SkinnedMeshRenderer` targets keep `m_IsReadable` (EasyDecal's `BoxProjector`
reads the target mesh vertices at runtime). The verifier fails the run if a
single `Decal Mesh*` lost readability.

`optimize_and_audit_meshes(..., donor_pack=pack)` consumes the pack's
`mesh_readability.json` with **identical** semantics to the old
`android_dir/bundle_name` probe: `None` = no donor counterpart (audit only),
`{}` = donor present but nothing readable (`*_combined_meshes`),
`{name: False}` = clearable by name.

### D2.5 · emission keywords, instancing & render-only meshes (v1.1.0)
* **P0 — `_BRC_EMISSION`** (`shader_map.py`): for every `Material` whose
  resolved shader is in the 8-shader `SyncEmissionKeywords` family
  (`Reptile/Ambient Environment`, `… Cutout`, `… No Lightmap`,
  `… Cutout No Lightmap`, `Reptile/Ambient Character`,
  `… Glass`, `… Transparent`, `Reptile/Ambient UV Move`), the converter
  inspects `m_SavedProperties.m_TexEnvs[_Emission].m_Texture.m_PathID` and
  ensures `_BRC_EMISSION` is present in `m_ValidKeywords` iff bound
  (matching the Unity-built reference: 83 ON / 276 OFF, 0 mismatches).
  Unity 2021.3 stores no `m_ShaderKeywords` on Materials — only
  `m_ValidKeywords` (+`m_InstancingVariants`) is touched.
* **P1 — GPU instancing** (`shader_map.py`): materials on
  `Reptile/Ambient Environment` / `… Cutout` that are ON in the shipped
  build (25-entry `INSTANCING_ALLOWLIST`) keep
  `m_EnableInstancingVariants = True`. GOG `1.0.19975` already carries the
  identical 38-material set, so this is preserve-and-ensure-ON: nothing is
  ever turned OFF, nothing outside the family/allowlist is enabled.
* **P1 — render-only meshes** (`audio_mesh.py`): `optimize_and_audit_meshes`
  (bundle-scoped; `audit_meshes` stays as the single-file audit alias)
  protects `Decal Mesh*` + `MeshCollider` / `SkinnedMeshRenderer` /
  `ParticleSystem.ShapeModule.m_Mesh` / `ParticleSystemRenderer`
  (`m_Mesh`, `m_Mesh1..3`) targets + (non-combined bundles) anything not
  referenced by a same-bundle `MeshFilter`, then clears `m_IsReadable`
  **only** when the Android reference counterpart carries the same mesh
  *name* as unreadable (GOG↔Android path-ids are disjoint; names are the
  stable key). `*_combined_meshes` clear fully; without a donor counterpart
  every other bundle is audit-only. `Decal Mesh*` stay 100% readable (818/818).
* All three edits ride the **single** `read_typetree() → modify →
  save_typetree()` pass per `Material`/`Mesh` (UnityPy re-parses original
  bytes; a second pass would revert the first).

### D2.5b · canonical CGS catalogue & variant coverage (v1.1.1)

* **Bug (v1.1.0):** `ShaderCatalog` indexed *every* `Shader` object in the
  Android `common_game_shaders` donor (55), including the **7 auto-embedded
  helpers** Unity added as dependencies (`Standard`, `Particles/Standard
  Unlit`, four `Legacy Shaders/Transparent/*`, `Hidden/BRC-ScreenSpaceShadows`).
  Because `convert_bundle_shaders()` strips every local shader whose *name* is
  in the catalogue, the full-variant per-bundle copies were replaced by the
  donor's variant-starved copies (96 / 8 combos, **no** `_ALPHATEST_ON` /
  `_EMISSION`), and 68 materials across 33 bundles were repointed into CGS.
  `ParticleSparkMat` (`boostEffect.prefab` jetpack flame) needs
  `_ALPHATEST_ON` + `_EMISSION`, so the black `BoostSparkTex` background
  rendered as opaque black rectangles.
* **Fix:** `ShaderCatalog.shaders` contains **only** the 48 shaders explicitly
  exported by `common_game_shaders`'s `AssetBundle.m_Container`; the 7 helpers
  are reported in `embedded_shader_names` and go through the normal per-bundle
  `DonorProvider` transplant path. `fallback_standard_path_id` keeps the old
  missing-donor safety net without putting `Standard` in the catalogue.
* **Donor ranking:** the global fallback (a) always skips the shader donor
  bundle itself and (b) when several bundles carry the same engine shader,
  picks the copy with the **highest compiled variant-combination count**
  (tie-break: largest `compressedBlob`). `shader_variant_combos()` extracts the
  combos from `m_ParsedForm.m_KeywordNames` + every sub-program's
  `m_KeywordIndices` (`m_PlayerSubPrograms` on 2021.3, `m_SubPrograms` on older
  serializations). The donor pack applies the same ranking at export time and
  adds per-bundle overrides for the non-subset cases.
* **Verifier:** every `Material` whose shader resolves locally or to a
  canonical CGS shader must have its shader-known `m_ValidKeywords` covered by
  at least one compiled combo, and materials may never point into CGS for a
  non-`m_Container` helper.

### D2-06 · packaging

* every bundle is re-packed with **LZ4** (`packer="lz4"`),
* every `SerializedFile` is re-stamped `target_platform = 13` (Android) and
  `unity_version = 2021.3.27f1` so the player logs no cross-version warning,
* `<out>/Assets/brc_asset_version.json` records `converterVersion`,
  `shaderAbiVersion` (sha256[:16] of the donor bundle), `sourceGameVersion`,
  `sourceEngineVersion`, `bundleCount`, `externalBundleCount`,
  `commonGameShadersBundledInApk`, per-bundle `{size, md5, sha256}` and
  per-language `{size, md5}`,
* thin-APK mode writes `bundleCount: 86` + `bundles.common_game_shaders =
  {bundledInApk: true, size, sha256, abi}` — exactly what
  `AndroidContent.CheckExternalAssetsStatus` validates (`ExpectedBundleCount`
  86, `ExpectedShaderAbiVersion`) so the shipped thin APK boots unmodified,
* `.brc_convert_cache.json` keys on the **source sha256 + converter version +
  shader ABI + code fingerprint**, so re-runs skip unchanged bundles
  (`--force` ignores it),
* `--zip` writes one archive with `Assets/` + `Languages/`,
* `--adb-push` pushes to `<dest>/<name>.brctmp`, verifies the remote md5 and only
  then `mv`s it into place (a partially written bundle can never be loaded).
  In thin-APK mode it skips `common_game_shaders` (nothing on disk to push).

---

## Step 1 probe findings (ground truth used by the design)

Measured against `builds/AndroidAssetBundles/` — the already-verified Android
reference build:

1. **The 49 non-CGS shaders are embedded per bundle with `platforms=[9, 18]`.**
   `common_assets` carries 33 of them (`Hidden/PostProcessing/*` ×24, `Standard`,
   `Unlit/Texture`, `Unlit/Color`, `Unlit/Transparent`, `Skybox/Panoramic`,
   `Particles/Standard Unlit`, `Particles/Standard Surface`,
   `Mobile/Particles/Additive`, `Mobile/Particles/Alpha Blended`), `tower` 26,
   `mall_buildable_assets` 26, `minimap` 16 (`Nature/Terrain/*`,
   `Hidden/TerrainEngine/*`). `TextMeshPro/Sprite` shows up in `user_interface`.
   They are **not** referenced from `Resources/unity_builtin_extra`; the GOG
   bundles do reference `Library/unity default resources` for a handful of
   built-ins, and that external survives untouched. **No** non-`Material` object
   was found holding a PPtr to an embedded shader `path_id` other than
   `AssetBundle.m_PreloadTable` / `m_Container`, which is exactly what the
   converter repoints.
   GOG's own `common_game_shaders` also contains one GOG-only name
   (`Hidden/UIElements/EditorUIE`, platforms `[4, 15]`); it is never converted
   because that bundle is *replaced* by the Android donor.

2. **Texture formats.** `Alpha8` (840 GOG textures — the PPv2 `LDR_LLL1_*`
   colour-grading LUT strips, 64²/256², 1 mip) becomes `ASTC_6x6` in the
   reference build; the converter deliberately keeps them lossless `RGBA32`
   (they are tiny and exact grading matters). The 12 `BC6H` **HDR cubemaps**
   (128², 8 mips, 6 faces, 131 232 B) become `ASTC_6x6` cubemaps
   (`m_CompleteImageSize` 10 512 B/face × 6 = 63 072 B). The 13 `ARGB4444`
   shadowmasks (4096²/2048²/1024², 11–13 mips) become `ASTC_6x6` with the mip
   count preserved. Nothing in the reference build keeps `DXT*`/`BC*`/`ARGB4444`.

3. **`astc_encoder 0.1.12` API** — `ASTCConfig(profile, block_x, block_y,
   block_z=1, quality=ASTCQualityPreset.X, flags=...)`,
   `ASTCContext(config, threads=N)`, `ASTCImage(ASTCType.U8, w, h, 1, bytes)`,
   `context.compress(image, ASTCSwizzle())`. Profiles: `LDR_SRGB = 0`,
   `LDR = 1`, `HDR_RGB_LDR_A = 2`, `HDR = 3`. The binding releases the GIL
   (measured 7.6× speedup on 8 threads) and pads non-block-aligned sizes exactly
   like Unity (`calculate_astc_compressed_size`).

4. **`UnityPy 1.25.4` save semantics** — `sf.objects.pop(path_id)` removes an
   object cleanly (the object table is rebuilt on save); `sf.externals.append`
   accepts a hand-made `FileIdentifier`; `obj.save_typetree(tree)` writes the
   `image data`/`m_StreamData` pair and can replace a `.resS` node with an
   `EndianBinaryWriter`; saving with `env.file.save(packer="lz4")` produces a
   bundle that re-loads in `UnityPy` with `target_platform == 13`.
   **Gotcha:** `read_typetree()` always re-reads the *original* bytes, so a
   second read-modify-write of the same object reverts the first.
   **Also:** `CAB-*` names are identical between GOG `1.0.19975`,
   `1.0.20385` and the Android build (86/86), so cross-bundle
   `archive:/CAB-…/CAB-…` references keep resolving after conversion.
   **And (v1.2.0):** a `Shader` typetree stores `compressedBlob` as a
   `list[int]`; assigning `bytes` to it survives `save_typetree`
   byte-identically, which is why the donor pack can keep blobs as raw files.

---

## Verification (`verify_output.py`)

`--verify` (or `python verify_output.py --out DIR --donor-pack PACK.zip`) runs a
strict gate; the exit code is 0 only on zero failures:

1. no desktop texture format survives (`DXT1/3/5`, `BC4/5/6H/7`, `ARGB4444`,
   `RGB565`, `RGBA4444`, `RGBAHalf`, …),
2. every `Shader` carries GLES3 (9) and/or Vulkan (18); no `ComputeShader`
   carries a `DXBC` blob,
2b. (donor-pack mode) every engine shader the pack expects **this** bundle to
   carry is present under its own name (catches a wrong-tree transplant),
3. every `Material.m_Shader` `m_FileID` is in range and every reference into
   `common_game_shaders` hits a real shader `path_id`; every
   `AssetBundle.m_PreloadTable` / `m_Container` PPtr resolves (no orphaned entry
   after a shader strip),
3b. every `Reptile/Ambient*` family material carries `_BRC_EMISSION` in
   `m_ValidKeywords` exactly when its `_Emission` slot is bound (P0),
3c. every material's shader-known `m_ValidKeywords` are covered by at least one
   compiled variant combination of its (local or canonical CGS) shader, and no
   material points into `common_game_shaders` for an auto-embedded helper,
4. every `voices_*` clip is `CompressedInMemory` and `music` stays `Streaming`,
5. 100 % of `Decal Mesh*` meshes keep `m_IsReadable == True`,
5b. every `*_combined_meshes` bundle carries 0 readable meshes (P1),
6. every bundle re-loads in `UnityPy` with `target_platform == 13`, for **every**
   serialized file in the bundle (scene bundles hold two), and every mip chain
   matches `m_CompleteImageSize`,
7. full mode: all 86 canonical bundles (85 external + `common_game_shaders`
   inside the APK in thin mode) + 9 `.fods` + a valid `brc_asset_version.json`
   with an entry per bundle, `bundleCount == 86`, `shaderAbiVersion` set and
   `bundles.common_game_shaders.bundledInApk == true`,
8. every on-disk bundle's `size` / `md5` / `sha256` matches its
   `brc_asset_version.json` entry (a stale/wrong `sha256` FAILs),
9. `common_game_shaders` is a real Android shader donor (>= 40 `Shader`
   objects, hash-identical to its version entry and — when the donor bundle is
   locatable — to the Android donor). In thin mode the APK-bundled
   `{size, sha256, abi}` entry must match the donor pack catalogue.

In thin mode checks 3/3c run against the pack's `shader_keywords` /
`shader_variant_combos`, so the material gate is as strict as with the bundle
binary.

---

## Notes, deviations and limits

* **`m_TextureFormat` 48 / 50** are Unity's `ASTC_RGB_4x4` / `ASTC_RGB_6x6`
  enum slots — exactly what the shipping Android build writes. Unity's Android
  GLES3/Vulkan backends decode those slots as full RGBA ASTC blocks, and
  `astcenc` always compresses RGBA.
* **LUTs stay `RGBA32`** (task rule) whereas the older reference build used
  `ASTC_6x6`; that costs ≈ 15 KiB per LUT and keeps colour grading bit-exact.
  `Alpha8 → RGBA32` replicates the alpha value into RGB so both `.rgb` and `.a`
  consumers keep working.
* **Audio payloads are copied verbatim**, so `voices_*` bundles are larger than
  the reference build (whose project re-encoded the clips). Zero quality loss,
  zero re-encode.
* `sf.unity_version` is re-stamped `2021.3.27f1`; the CAB name (the thing Unity
  actually resolves cross-bundle references by) is untouched.
* A bundle whose embedded shader has **no Android donor** is repointed at the
  CGS `Standard` shader and reported in `missingDonors` rather than left with a
  DXBC blob. (With the shipped donor pack this list is empty.)
* **Legacy `--shaders-bundle` / `--android-donor-dir` mode is byte-for-byte the
  v1.1.1 behaviour** — including the fact that a donor-dir transplant copies
  the donor's own `m_FileID` indices (the pack path is the one that remaps
  them). Use the pack for exact dependency remapping.
* The converter only ever *reads* the GOG install, `builds/AndroidAssetBundles/`
  and the APK; it writes into `--out` and (with `--export-donor-pack`) the
  requested `.zip` path.

## Requirements

Python 3.11+ and the five pinned packages. Install them into your environment:

```bash
python3 -m pip install -r requirements.txt          # from tools/brc-android-convert/
python3 -m pip install ./tools/brc-android-convert  # or from the repo root (console script)
```

```
UnityPy==1.25.4  Pillow==13.0.0  astc-encoder-py==0.1.12
lz4==4.4.5       texture2ddecoder==1.0.6
```

The Release zip's `run-converter.sh` / `run-converter.bat` create a local
`.venv` and install these automatically. `python -m "brc-android-convert" --help`
works directly; the package directory
name is hyphenated, so the launcher puts `tools/` on `PYTHONPATH` and uses
`-m` with the literal package name (module names are arbitrary strings to the
import system). The installed package is the conventional
`brc_android_convert` with a `brc-android-convert` console script; every module
imports its siblings relatively when installed and flat otherwise.

## Module map

| file | role |
| ---- | ---- |
| `validate.py` | D2-01 GOG validator, build/engine detection, incremental cache |
| `shader_map.py` | D2-02 shader catalogue (bundle / APK / donor pack), DXBC stripping, PPtr repointing, donor transplant + dependency remap |
| `texture_transcode.py` | D2-03 ASTC/`RGBA32` transcoder, mip chains, `.resS` rebuild |
| `audio_mesh.py` | D2-04 `AudioClip.m_LoadType` tuning + mesh readability audit |
| `donor_pack.py` | D2.6 compact clean-room donor pack (export + loader, no `pickle`) |
| `converter.py` | D2-06 parallel pipeline, languages, version JSON, `--zip`, `--adb-push`, donor resolution |
| `verify_output.py` | strict self-verification gate (86-file and 85-file thin modes) |
| `pyproject.toml` | `pip install ./tools/brc-android-convert` packaging (v1.2.0) |
