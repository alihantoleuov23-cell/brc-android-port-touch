# Contributing

Thanks for wanting to help. This is a small, focused, **non-commercial** fan
project. Please read this before opening a PR — a few rules here are not
negotiable, because they are what keeps the repository legal and publishable.

---

## Before anything else

1. **Never committed game data.** No textures, meshes, audio, fonts, levels,
   localized strings, compiled assemblies or game binaries. Not in a PR, not in
   an issue attachment, not in a log. The staging audit will reject them and a
   maintainer will have to scrub them.
2. **Never committed personal data.** No absolute home paths, device serials,
   internal hostnames or `/tmp` scratch paths in code, scripts or logs.
3. **You need your own copy.** Any build or conversion you test must run against
   a legally owned DRM-free **GOG Windows** copy.

---

## Ways to help

| I want to… | Do this |
|---|---|
| Report a crash or visual bug | [Bug report](../../issues/new?template=bug_report.md) |
| Report a device that doesn't work | [Device report](../../issues/new?template=device_report.md) |
| Improve docs | PR against `docs/` — typos are welcome |
| Fix a bug in the Android layer | PR against `unity/Assets/Scripts/AndroidPort/` |
| Improve the converter | PR against `tools/brc-android-convert/` |
| Improve a shader | PR against `unity/Assets/AssetBundles/common_game_shaders/Shader/` |
| Regenerate the Track B patchset | Only against a fresh GOG `1.0.20385` baseline — see [`patches/README.md`](patches/README.md); coordinate first |
| Add device support | Add a `device_report`, then a quirk note in `docs/INSTALL.md` |

---

## Ground rules

### Do

- Keep diffs **minimal and localized**. Prefer a `#if UNITY_ANDROID` guard or a
  small shim over a rewrite.
- **Preserve Unity GUIDs.** Never edit `.meta` contents unless you are
  deliberately regenerating an asset; changed GUIDs break every reference.
- Keep `AndroidPort` code free of desktop behaviour changes — a change must not
  alter the Windows/Linux path.
- Run the shader validator (`BRC/Android/Validate Shaders`) if you touch a
  shader. It must report **0 errors**.
- Keep allocation out of per-frame paths. This project is heavily optimized;
  a per-frame `string` or `List` allocation is a regression.
- Add a comment explaining **why** for any non-obvious Android workaround.

### Don't

- **Don't** reformat entire files or re-sort usings across a directory; it
  makes review impossible and conflicts with the patchset.
- **Don't** add `UnityEngine.Debug.Log` spam; use the existing `[Android]`
  log prefix and `#if DEVELOPMENT_BUILD` guards for diagnostics.
- **Don't** add dependencies to the converter without discussing it first
  (every dependency is a redistribution-license review).
- **Don't** vendor third-party source. Depend on it, don't copy it.
- **Don't** touch `ProjectSettings/*` without calling it out explicitly in the
  PR description — those files are part of the Track B patchset.
- **Don't** commit build outputs (`builds/`, `release/`, `Library/`).

---

## Development setup

```bash
git clone <this repo>
cd <repo>

# Unity side
#   Unity 2021.3.27f1 (changeset ca3ffb99bcc6) + Android Build Support
#   See docs/BUILDING.md for the AssetRipper baseline workflow.

# Converter side
python3 -m venv .venv
source .venv/bin/activate            # Windows: .venv\Scripts\activate
pip install -r tools/brc-android-convert/requirements.txt

# Quick sanity check everywhere
python -m compileall tools/brc-android-convert
```

---

## Pull request checklist

Copy this into your PR body:

```markdown
### What
<one paragraph>

### Why
<one paragraph, or the issue link>

### How tested
- [ ] Unity project compiles with 0 `error CS`
- [ ] `BRC/Android/Validate Shaders` → 0 errors (if shaders changed)
- [ ] Converter: `python -m compileall` clean (if Python changed)
- [ ] Ran on device: <device model, Android version, GPU>
- [ ] Windows/desktop path unchanged
- [ ] No binaries, no game data, no personal paths added
- [ ] `.meta` GUIDs preserved
```

### Review expectations

- One logical change per PR. "Fix X and also refactor Y" will be split.
- Large PRs need a design comment first.
- Shader PRs need a **before/after screenshot on device** (the screenshot itself
  is fine to attach to the PR — it is your capture, not redistributed art).
- Changes to `patches/` need a matching update to the file manifest and counts
  in `patches/README.md` (the maintainers' staging audit asserts the patch
  count).

---

## Shader contributions

Shaders in `unity/Assets/AssetBundles/common_game_shaders/Shader/` must:

- target `#pragma target 3.0` (GLES3 / Vulkan only — no geometry, no
  tessellation, no compute in this bundle);
- keep both platforms working — the bundle is compiled for
  `[GLES3Plus, Vulkan]` in one payload;
- use `half`/`fixed` for fragment-local lighting math and `float` for
  positions, UVs, shadow coordinates, depth and dither coordinates;
- declare `#pragma multi_compile _ LOD_FADE_CROSSFADE` and call
  `UNITY_APPLY_DITHER_CROSSFADE(i.pos.xy)` if the material can be LOD-dithered;
- gate optional texture fetches behind `multi_compile_local` keywords rather
  than branching on a sampled result;
- preserve the established `Properties` block exactly — the renderer binds by
  name.

**Do not** add a `Properties` entry for an engine-supplied texture (that is the
exact bug that once turned the lens flare into a white square).

---

## Converter contributions

- The converter must **never write into the GOG install**.
- It must remain **deterministic**: the same input produces the same output
  bytes. Anything that depends on dict ordering or timestamps is a bug.
- Every new output must be covered by `verify_output.py` and by a
  `PASS / FAIL` assertion.
- Keep the donor pack **engine-shaders-only**. The exporter hard-fails on any
  canonical CGS name or `Reptile/*` shader — do not weaken that guard.
- Test on both GOG `1.0.19975` and `1.0.20385` before submitting.

---

## Commit messages

```
<area>: <imperative summary, < 72 chars>

<optional body: what and why, wrapped at 72>
```

Areas: `android-port`, `shaders`, `converter`, `docs`, `build`, `patches`,
`release`.

Examples:

```text
shaders: restore unity_ShadowMask sampling in Ambient family

Lightmapped stages lost all baked shadow beyond shadowDistance because the
re-authored shaders used legacy LIGHT_ATTENUATION only.
```

```text
converter: keep full-variant copies for built-in engine shaders

ParticleSparkMat rendered as black quads when repointed at the variant-starved
CGS helper.
```

---

## Licensing of contributions

By submitting a pull request you agree that your contribution is licensed under
the **PolyForm Noncommercial License 1.0.0**, the same terms as the rest of this
repository, and that you have the right to license it.

Do not paste code from another project unless its license is compatible and you
attribute it correctly in `NOTICE`.

---

## Code of conduct

Be decent. No harassment, no piracy links, no "just send me the APK". Reports
about a specific device are useful even if the answer is "not supported yet";
be specific and patient.
