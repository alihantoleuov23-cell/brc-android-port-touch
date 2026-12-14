# Converter packaging — findings, architecture and decision notes

**Status:** decisions taken 2026-12-11; build lane proven on Linux. Windows/macOS
artifacts have not been built yet (PyInstaller cannot cross-compile). The CI
smoke fixture is deliberately deferred ([§9.1](#91-deferred-item--ci-smoke-conversion-fixture));
a maintainer `--smoke-convert` run on Windows and Linux is a release-checklist
item. The decision summary is in [§9](#9-decisions-2026-12-11).

This document is the canonical packaging record for the PC-side converter.
In the development repository, `docs/PACKAGING.md` is a short pointer to it.

> **Scope note:** paths such as `builds/`, `release/` and
> `scripts/stage-release.sh` are development-repository paths. The public
> source tree contains the converter and `packaging/` sources; it does not
> contain the release staging area or the game-derived inputs.

---

## 1. Problem

The release converter currently ships as source plus launchers:

- `run-converter.sh` / `run-converter.bat`
- `python -m "brc-android-convert"`

That requires **Python 3.11+** on the end-user machine. The GitHub release notes
state *“Runtime: Python 3.11+ on Windows, macOS, Linux”*. For a player who just
wants to convert their own GOG copy, installing Python is unnecessary friction.

**Goal:** distribute a self-contained executable (or portable bundle) that runs
with no Python installed, while keeping the converter's source, checksums and
clean-room story intact.

---

## 2. Findings — is freezing feasible?

**Yes.** The converter is a plain CLI. Its runtime stack is:

| package | role | distribution |
| ------- | ---- | ------------ |
| `UnityPy==1.25.4` | AssetBundle container/typetree access | wheel + `UnityPyBoost` extension (MIT) |
| `Pillow==13.0.0` | image decode/encode | wheel with native libs (MIT-CMU) |
| `astc-encoder-py==0.1.12` | ASTC encoder, CPU-dispatched (AVX2/SSE4.1/SSE2/NEON) | wheel + per-CPU extension (MIT) |
| `lz4==4.4.5` | UnityFS LZ4 blocks | wheel (BSD) |
| `texture2ddecoder==1.0.6` | BCn/DXT decode | wheel (MIT) |

Transitive packages: `brotli`, `etcpak`, `fmod_toolkit` (bundles the FMOD
runtime; MIT wrapper, FMOD terms apply), `fsspec`, `attrs`, `tpk_ar` (sdist
only, pure Python), `archspec` (Apache-2.0/MIT).

**Wheel availability (verified with `pip download`):**

```text
astc_encoder_py-0.1.12-cp37-abi3-win_amd64.whl
brotli-1.2.1-cp312-cp312-win_amd64.whl
etcpak-0.9.15-cp37-abi3-win_amd64.whl
fmod_toolkit-0.1.3-cp38-abi3.abi3t-win_amd64.whl
lz4-4.4.5-cp312-cp312-win_amd64.whl
pillow-13.0.0-cp312-cp312-win_amd64.whl
texture2ddecoder-1.0.6-cp311-abi3-win_amd64.whl
unitypy-1.25.4-cp312-cp312-win_amd64.whl
```

macOS (x86_64 + arm64) and Linux (manylinux) wheels exist for the same set.
Only `tpk_ar` is sdist-only and pure Python, so a Windows build does not need a
C compiler for it.

The converter never touches Unity, adb, the APK or the network on the default
path. The only external file it needs is the **5.3 MiB donor pack** (optional
`--adb-push` reaches adb; `--apk` reads a custom APK).

---

## 3. Measured proof (Linux x86_64, this workspace)

Built from the real GOG `1.0.19975` install with:

```bash
python tools/brc-android-convert/packaging/build.py --onedir \
    --donor-pack release/github-release/brc-android-donor-pack.zip \
    --gog . --smoke-convert
```

| artifact | uncompressed | release zip | startup | smoke result |
| -------- | ------------ | ----------- | ------- | ------------ |
| **onedir** | 102 MiB (exe 3.9 MiB + `_internal/` + 5.3 MiB donor pack) | **43.9 MB** | **0.72 s** | `--check-only` OK; `minimap` 4.3 MiB in 3.3 s; **20 PASS / 0 FAIL** |
| **onefile** | 32.9 MB exe + 5.3 MiB donor pack | **38.0 MB** | **1.02 s** | `--check-only` OK; `minimap` conversion OK; **20 PASS / 0 FAIL** |

Additional proofs:

- Both binaries were run from `/tmp` (not the repo root) **without**
  `--donor-pack`; they found the pack next to the executable.
- Frozen `--export-donor-pack` produced `5,532,602 B`; all 55 zip entries were
  byte-identical to the released pack except `manifest.createdAt`.
- Frozen incremental cache reports `cached` on the second run and produces the
  **same `minimap` target sha256** as the source run (`6fdb7f…`), with a
  frozen-specific `codeFingerprint` (`13c78249…` vs source `2ac011c8…`).
- `--version` prints `brc-android-convert 1.2.0`.
- The source lane still works unchanged: `scripts/brc-android-convert.sh
  --check-only --gog .` → `RESULT: OK`.

The proof artifacts were kept outside the repository and were not committed.

---

## 4. Options considered

| option | verdict |
| ------ | ------- |
| **PyInstaller** | **chosen** — mature, handles all wheels, onedir/onefile, trivial CI, one `.keep` workaround |
| Nuitka `--standalone` | viable, but compiles the app + Cython extensions; longer builds and more failure modes for no user-visible gain |
| PyOxidizer | unmaintained, painful with C-extension wheels |
| shiv / pex / zipapp | still needs a Python interpreter on the target — does not solve the problem |
| `python-build-standalone` + launcher | works without compiling, but ships a 60–80 MiB directory of runtime files and a `.bat`, not a compiled executable. Useful fallback if CI is unavailable |
| Briefcase (MSI/AppImage/DMG) | good installer UX later; adds a framework and still builds on each OS. Revisit after code signing |
| Rewrite in Rust/C# | ~6.4 k lines + UnityPy semantics; unjustifiable risk |

---

## 5. Recommended architecture

```text
GitHub Actions matrix (or native machines)
  windows-latest   -> win64        -> brc-android-convert-<ver>-win64.zip        (+ -onefile.zip)
  ubuntu-22.04     -> linux-x86_64 -> brc-android-convert-<ver>-linux-x86_64.zip (+ -onefile.zip)
  macos-13         -> macos-x86_64 -> ...-macos-x86_64.zip
  macos-14         -> macos-arm64  -> ...-macos-arm64.zip
        |
        v
  Release asset zip:
    brc-android-convert(.exe)          <- frozen executable (no Python)
    _internal/                         <- onedir payload (runtime + wheels)
    brc-android-donor-pack.zip         <- separate 5.3 MiB asset, auto-discovered
    LICENSE
    QUICKSTART.txt
    RUN-CONVERTER.bat / run-converter.sh
```

Design choices and rationale:

1. **onedir only is the release lane** (decision 2026-12-11). It starts in
   ~0.7 s (vs ~1.0 s onefile), does not unpack ~100 MiB into `%TEMP%` on every
   run, and is much less likely to be quarantined by antivirus. `--onefile`
   remains available in `build.py` as an optional/manual mode but is not part
   of the release artifacts.
2. **The donor pack stays external.** It is a 5.3 MiB release asset regenerated
   by maintainers from Unity-built bundles. Keeping it outside the executable
   means it can be updated without a rebuild, and the frozen-build inputs stay
   free of generated binaries (the clean-room source repo stays text-only).
   Discovery order includes `<exe dir>/brc-android-donor-pack.zip` and
   `<exe dir>/donor/…`.
3. **Build on the target OS.** PyInstaller does not cross-compile and the
   runtime wheels are platform-specific. GitHub Actions provides all four
   targets; a Windows VM works for a local build.
4. **Pin Python 3.12 and the build toolchain.** `pyinstaller==6.16.0`,
   `pyinstaller-hooks-contrib==2026.11`, and the five runtime pins.
5. **No UPX.** UPX-compressed PyInstaller executables are a well-known
   antivirus false-positive magnet.
6. **No embedded game data.** The executable contains only the converter and
   its MIT/BSD/Apache dependencies. The donor pack contains engine shaders only.

### Artifact naming

```text
brc-android-convert-<version>-<tag>.zip           # release artifact (onedir)
brc-android-convert-<version>-<tag>-onefile.zip   # optional manual build only
```

Tags: `win64`, `linux-x86_64`, `linux-arm64`, `macos-x86_64`, `macos-arm64`.

---

## 6. Implementation directions

### 6.1 Local build

```bash
# onedir (default), stage donor pack, smoke-test check-only + a real conversion
python tools/brc-android-convert/packaging/build.py \
    --onedir \
    --donor-pack release/github-release/brc-android-donor-pack.zip \
    --gog "/path/to/Bomb Rush Cyberfunk" --smoke-convert

# both layouts
python tools/brc-android-convert/packaging/build.py --both
```

Output (git-ignored): `builds/converter-binaries/`.

Useful flags: `--clean` (recreate venv), `--no-venv` (use current interpreter),
`--keep-work` (keep PyInstaller work dirs), `--tag` (override platform tag),
`--outdir`.

### 6.2 Windows

```powershell
py -3.12 tools\brc-android-convert\packaging\build.py --both
```

Artifacts: `...-win64.zip` and `...-win64-onefile.zip`.

### 6.3 CI

`packaging/github-workflow.yml` is a ready-to-copy workflow for
`.github/workflows/build-converter-binaries.yml`. It builds all four targets on
`workflow_dispatch` and on release publication, and uploads one zip per target.

The donor pack is **not** in the source repository. Set the repository variable
`BRC_DONOR_PACK_URL` to a release-asset URL and the workflow downloads it before
building; otherwise the executable still works but the user must pass
`--donor-pack` or drop the pack next to it.

### 6.4 Release integration (next steps)

`scripts/stage-release.sh` currently stages the source converter zip and the
donor pack. To ship binaries:

1. Run the CI matrix (or local Windows build), collect the four
   `brc-android-convert-<ver>-<tag>.zip` files.
2. Copy them into `release/github-release/` and add them to `SHA256SUMS.txt`.
3. Copy `packaging/` (text only) into the clean-room source repo so the binaries
   are reproducible from published sources.
4. Update `RELEASE_NOTES.md` / `QUICKSTART.txt`: “No Python required”.
5. (Optional, not part of the release lane) If a single-file onefile is ever
   wanted, add `--add-data <pack><sep>brc_android_convert/donor` to the onefile
   PyInstaller command (`<sep>` is `;` on Windows and `:` elsewhere). The
   discovery code already supports an embedded pack; an external pack next to
   the exe still wins.

The build script already emits the release folder layout (executable +
`_internal/` + donor pack + licence + quick start), so step 1 is the only new
manual/CI step.

### 6.5 Continuous improvement ideas

- Add a minimal `--smoke` self-test that runs an in-tree conversion against a
  tiny fixture bundle, so CI can prove the frozen binary beyond `--version`.
- Cache the build venv in CI (keyed on `requirements-build.txt`).
- Consider a Tkinter/Textual wizard later; the CLI remains the supported
  interface.
- Consider excluding `fmod_toolkit` with a lazy-import shim (saves ~1.6 MiB and
  the FMOD runtime); low priority and riskier than it looks.

---

## 7. Frozen-mode source changes (already implemented)

| file | change |
| ---- | ------ |
| `donor_pack.py` | new `frozen_roots()`; `find_donor_pack()` searches `<exe dir>/` and `<exe dir>/donor/` before the package copy and cwd |
| `converter.py` | legacy `common_game_shaders` lookup and `adb` lookup also search the executable directory (`platform-tools/adb[.exe]`) |
| `validate.py` | `code_fingerprint()` hashes the frozen executable's size + mtime instead of the (non-existent) `.py` sources, so the incremental cache invalidates per build |
| `__main__.py` | `--version`; `--export-donor-pack` works from installed/frozen packages |

Desktop/source behaviour is unchanged: `frozen_roots()` returns `[]` outside a
PyInstaller build.

### PyInstaller-specific details (all proven)

- `astc-encoder-py` → `archspec` resolves its JSON through
  `archspec/cpu/../json/cpu`. PyInstaller puts pure-Python modules in the
  archive, so the `archspec/cpu` directory does not exist on disk and `open()`
  fails. The builder adds `archspec/json/cpu` as data **and** a one-byte
  placeholder at `archspec/cpu/.keep` so the directory is real. This was the
  only hook needed.
- `UnityPy` needs `resources/lzma.tpk` and `UnityPyBoost`; `astc-encoder-py`
  loads one of four CPU-specific extensions at import time. Both are collected
  with `--collect-all`.
- `UnityPy.export` eagerly imports `fmod_toolkit` even though the converter never
  decodes audio; it is included so the import chain is intact.
- `pip install --only-binary=:all:` fails because `tpk_ar` has no wheel. The
  builder uses `--prefer-binary`; the five compiled packages still resolve to
  wheels.
- `--add-data` uses `os.pathsep` (`;` on Windows, `:` elsewhere).

---

## 8. Distribution caveats

- **Windows SmartScreen:** an unsigned downloaded `.exe` shows “Windows
  protected your PC”. Users can click “More info → Run anyway”; publishing a
  SHA-256 and release notes helps. An OV/EV code-signing certificate removes the
  warning but costs money and needs a hardware token/cloud HSM.
- **Antivirus:** PyInstaller onefile binaries are occasionally quarantined. The
  onedir artifact is the fallback; do not UPX-compress.
- **macOS Gatekeeper:** the binary is ad-hoc signed by PyInstaller but not
  notarized. Users must allow it in System Settings or run
  `xattr -d com.apple.quarantine brc-android-convert`. Proper notarization needs
  an Apple Developer account.
- **Linux glibc floor:** build on the oldest runner you intend to support
  (`ubuntu-22.04` in the template). A binary built on a newer glibc will not
  start on older distributions.
- **Reproducibility:** PyInstaller output is not bit-reproducible; pin the
  toolchain and publish SHA-256 sums.
- **Licensing:** all bundled dependencies are MIT/BSD/Apache-2.0 compatible; the
  converter itself stays PolyForm Noncommercial 1.0.0. Keep `LICENSE` in the
  artifact and add third-party notices when the binary release is published.
  `UnityPy` 1.25.4 is MIT (verified from the installed wheel metadata);
  `fmod_toolkit` is MIT but bundles the FMOD native runtime — re-check FMOD's
  redistribution terms at release time.
- **CI without the donor pack:** the executable builds and starts, but a real
  conversion needs the pack. Set `BRC_DONOR_PACK_URL` or upload the pack as a
  workflow artifact.

---

## 9. Decisions (2026-12-11)

| # | decision | choice |
| - | -------- | ------ |
| 1 | Ship frozen binaries | **yes, now** |
| 2 | Platform scope | **all four**: `win64`, `linux-x86_64`, `macos-x86_64`, `macos-arm64` |
| 3 | Primary artifact | **onedir only**; `--onefile` stays as an optional manual build mode, not shipped |
| 4 | Donor pack | **external** next to the executable; an embedded onefile is a future variant only |
| 5 | Frozen-mode source edits | **keep** the four gated edits (§7) |
| 6 | Windows signing | **unsigned + SHA-256** initially; revisit OV/EV if traffic warrants |
| 7 | macOS | **unsigned + Gatekeeper instructions** initially; notarize only with an Apple account |
| 8 | CI host | **GitHub Actions** matrix |
| 9 | Release integration | **add to `stage-release.sh` + `SHA256SUMS.txt`** when artifacts exist |
| 10 | Version | **keep 1.2.0** (packaging-only; conversion output byte-identical) |
| 11 | Packaging sources in clean-room repo | **yes**, for reproducibility |
| 12 | adb (`--adb-push`) | **not bundled**; use `ADB`/PATH or the SAF importer |
| 13 | CI smoke fixture | **deferred** — a maintainer `--smoke-convert` on Windows + Linux is a release-checklist item; the synthetic fixture is a follow-up (§9.1) |
| 14 | GUI/TUI wrapper | **defer**; CLI is the supported interface |
| 15 | Artifact naming | **accept default**: `brc-android-convert-<ver>-<tag>.zip` |

### 9.1 Deferred item — CI smoke conversion fixture

**What it is.** A tiny, license-clean GOG-shaped fixture checked into the repo
(or generated by the build) that lets CI run a **real conversion** of the frozen
binary, not just `--version`/`--help`.

**What CI proves today.** `--version` and `--help` import the full dependency
chain (`UnityPy`, `UnityPyBoost`, `astc_encoder`, `fmod_toolkit`) and would
catch a missing extension or data file at import time. If a `--gog` path is
supplied (only on a self-hosted/developer runner), `--check-only` and a
`minimap` conversion are also exercised.

**What it does not prove.** A public CI job cannot legally include the GOG
install. So a missing data file or a broken code path that only fails during
bundle parsing, texture transcoding, donor-shader transplant, cache handling or
the verifier could still ship unnoticed.

**Options:**

| option | what it buys | cost |
| ------ | ------------ | ---- |
| **No fixture** (default) | `--version`/`--help` only in CI; maintainer runs `--smoke-convert` on Windows + Linux with a real GOG copy before release | free; release checklist depends on a human |
| **Synthetic fixture** | CI converts a tiny self-authored bundle through the real pipeline (UnityPy load → ASTC → donor shaders → verifier) | author/commit a fixture: ~86 placeholder bundle names + 9 `.fods` + a valid `globalgamemanagers` version + one tiny Unity 2021.3 Windows bundle (texture + material), plus a fake GOG layout and a CI step. ~1–2 h one-off, tens of KB |
| **Self-hosted runner** with a real GOG install | strongest available gate (real bundles) | requires a private runner and a licensed install; not portable/public |

**Decision (2026-12-11):** defer the fixture for the first binary release. A
maintainer must run `--smoke-convert` on **Windows and Linux** with a real GOG
copy before publishing; this is recorded in
`release/github-release/RELEASE_CHECKLIST.md`. Add the synthetic fixture as a
follow-up if the binary lane becomes regular. If it is added later, build the
tiny bundle with the installed Unity 2021.3.27f1 (only our own test
texture/material), commit it under `packaging/fixtures/`, and add a
`--gog packaging/fixtures/gog --bundles smoke --donor-pack … --verify` step to
the workflow.

---

## 10. What is already implemented vs. not

**Implemented and verified:**

- `packaging/build.py` — cross-platform builder (venv, pinned wheels,
  PyInstaller, staging, smoke tests, zips, hashes); defaults to onedir.
- `packaging/entrypoint.py`, `packaging/requirements-build.txt`,
  `packaging/github-workflow.yml` (now onedir-only for the release lane).
- Frozen-mode source changes listed in §7.
- Linux onedir artifact, real conversion + verifier proof (§3); the onefile
  build mode was also proven but is not shipped.
- `scripts/stage-release.sh` integration: it now copies `packaging/` and
  `.github/workflows/build-converter-binaries.yml` into the clean-room repo,
  stages onedir zips from `builds/converter-binaries/`, and adds them to
  `SHA256SUMS.txt`. Verified with the Linux onedir zip: **25/25 audit, 4
  verified checksums**.
- `docs/PACKAGING.md` pointer, converter `README.md` section, `PORT_STATUS.md`
  entry.

**Decided but not done yet:**

- Windows/macOS onedir artifacts (needs a native runner or CI).
- Code signing / notarization (unsigned + SHA-256 for now).
- CI smoke conversion fixture (deferred item §9.1; maintainer `--smoke-convert`
  on Windows + Linux is the release gate).
- Optional true single-file onefile with embedded donor pack (not part of the
  release lane).
