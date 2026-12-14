---
name: Device report
about: Report whether the port runs (or fails) on your hardware
title: "[DEVICE] <manufacturer> <model> — <SoC> — <Android version>"
labels: device-report
assignees: ''
---

## Purpose

Device reports help other owners of the same hardware — there is no
maintainer-run compatibility table, so the issue tracker *is* the record. Even a
"does not work" report is valuable: it tells the next owner of the same device
what to expect.

**You do not need to be a developer to file this.**

## Device

| | |
|---|---|
| Manufacturer | |
| Model | |
| SoC | |
| GPU | |
| RAM | |
| Android version | |
| Kernel architecture | e.g. `arm64-v8a` (`adb shell getprop ro.product.cpu.abi`) |
| Display resolution | |
| Display refresh rate | 60 Hz / 90 Hz / 120 Hz / 144 Hz |
| Custom ROM / stock | |

Quick way to fill the above:

```bash
adb shell getprop ro.product.manufacturer
adb shell getprop ro.product.model
adb shell getprop ro.build.version.release
adb shell getprop ro.product.cpu.abi
adb shell wm size
adb shell dumpsys display | grep -i refreshrate
adb shell dumpsys SurfaceFlinger | grep -i gles
```

## Result

- [ ] ✅ **Works** — plays through multiple stages
- [ ] ⚠️ **Works with issues** (describe below)
- [ ] ❌ **Boots but unusable** (crash, black screen, no input)
- [ ] ❌ **Does not install**
- [ ] ❌ **Does not launch**

## What you tested

- [ ] Title screen reached
- [ ] First-run setup screen + SAF import
- [ ] Hideout
- [ ] Millennium Square
- [ ] Versum Hill
- [ ] Brink Terminal
- [ ] Osaka
- [ ] Pyramid
- [ ] Mall
- [ ] Prelude
- [ ] Tricks / graffiti / boost / slide
- [ ] Phone (open, apps, camera)
- [ ] Save + relaunch
- [ ] Controller rumble
- [ ] 120 FPS toggle

## Graphics APIs tried

- [ ] Vulkan (default)
- [ ] OpenGL ES 3 (fallback)

## Performance

| Preset | Frame rate | Notes |
|---|---:|---|
| Low | | |
| Medium | | |
| High | | |
| Ultra | | |

Thermals / throttling after 15 minutes:

## Logs

```text
<paste useful logcat lines, especially glGetString / GL_RENDERER and any
 "Shader error" or "Fatal signal" lines>
```

## Anything unusual

<!-- e.g. specific controller quirks, audio crackle, shadow artifacts, SD card
     import problems -->
