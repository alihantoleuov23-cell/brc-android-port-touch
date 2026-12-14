"""Unity-free GOG -> Android (ARM64, GLES3/Vulkan) AssetBundle converter for
Bomb Rush Cyberfunk.

This package re-targets the *stock GOG* AssetBundles (Unity ``2021.3.x``,
StandaloneWindows64, DXBC shaders, DXT/BC textures) into bundles that the
already-shipped Android ARM64 IL2CPP player can load:

* every embedded ``Shader`` whose *name* is one of the 48 canonical
  ``common_game_shaders`` exports is stripped and repointed at the Android
  ``common_game_shaders`` bundle (auto-embedded engine helpers such as
  ``Standard`` / ``Particles/Standard Unlit`` keep their full-variant
  per-bundle copy instead),
* every remaining (engine / UPM package) shader is transplanted from a
  **compact donor pack** (5.5 MB, Unity built-in / UPM shaders only) or, for a
  local Unity dev rig, from a full Android donor directory,
* every ``Texture2D`` / ``Cubemap`` is transcoded to ASTC (or kept as ``RGBA32``
  for tiny LUTs) with a rebuilt mip chain and a rebuilt ``.resS``,
* ``AudioClip`` headers are tuned for the mobile RAM budget while the FSB5
  Vorbis payloads stay byte-identical,
* ``Mesh`` readability is *audited only* (EasyDecal needs readable vertices).

Nothing here requires the Unity Editor, and nothing here writes into the GOG
install.

v1.2.0: end users no longer need a 1.09 GiB local ``builds/AndroidAssetBundles/``
directory.  The ``common_game_shaders`` bundle already ships inside the thin APK
(``assets/Assets/common_game_shaders``) and the Android-compiled engine shaders
come from ``brc-android-donor-pack.zip`` (``--donor-pack``, auto-discovered).
The legacy ``--shaders-bundle`` / ``--android-donor-dir`` workflow is unchanged.
"""

__all__ = ["__version__"]

#: Converter version, written into ``brc_asset_version.json``.
__version__ = "1.2.0"

#: Platform we re-target every bundle at (Unity ``BuildTarget.Android``).
TARGET_PLATFORM = 13

#: Engine version of the Android player we target.  Bundles are re-stamped with
#: this so the player does not log a cross-version warning.
TARGET_ENGINE_VERSION = "2021.3.27f1"
