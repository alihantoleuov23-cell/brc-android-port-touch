## Summary

<!-- What does this PR change, in one or two sentences? -->

## Why

<!-- Motivation: the issue it fixes, the bug it prevents, the goal it serves.
     Link the issue if there is one: "Fixes #123" -->

## Area

- [ ] `android-port` — `unity/Assets/Scripts/AndroidPort/`
- [ ] `editor-tools` — `unity/Assets/Editor/AndroidPort/`
- [ ] `android-java` — `unity/AndroidJava/`
- [ ] `shaders` — `unity/Assets/AssetBundles/common_game_shaders/Shader/`
- [ ] `converter` — `tools/brc-android-convert/`
- [ ] `scripts`
- [ ] `docs`
- [ ] `patches` (Track B patchset)

## How tested

- [ ] Unity project compiles with **0** `error CS`
- [ ] `BRC/Android/Validate Shaders` → **0 errors** *(required for shader PRs)*
- [ ] `BRC/Android/Rebuild All 86 AssetBundles` → `Built 86/86` *(if bundles changed)*
- [ ] Converter: `python -m compileall tools/brc-android-convert` clean
- [ ] Converter: `--verify` → `0 FAIL` on GOG `1.0.19975`
- [ ] Converter: `--verify` → `0 FAIL` on GOG `1.0.20385`
- [ ] Tested on device:

| | |
|---|---|
| Device | |
| Android | |
| SoC / GPU | |
| API | Vulkan / GLES3 |
| Preset | |

## Desktop non-regression

- [ ] The Windows/Linux/Standalone path is **unchanged** (or the change is
      `#if UNITY_ANDROID`-guarded and verified)

## Repository hygiene

- [ ] No binaries, no game data, no decompiled game source added
- [ ] No personal paths, device serials or `/tmp` scratch paths in code/logs
- [ ] `.meta` GUIDs preserved (no unintended asset reimports)
- [ ] `ProjectSettings/*` changes are called out explicitly below
- [ ] `patches/README.md` manifest and counts updated *(if a patched game file
      was added or removed)*

## ProjectSettings changes

<!-- List each file and what changed. Write "none" if untouched. -->

```text
none
```

## Screenshots / video

<!-- Required for visual/shader changes. Before / after pairs are ideal. -->

## Breaking changes

<!-- Does this invalidate existing converted assets, saves or APK installs?
     If yes, say exactly what a user must redo. Otherwise write "none". -->

none

## Checklist

- [ ] One logical change in this PR
- [ ] Commits follow `<area>: <imperative summary>`
- [ ] I agree my contribution is licensed under PolyForm Noncommercial 1.0.0
