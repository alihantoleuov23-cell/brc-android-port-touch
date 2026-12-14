// BRC Android port: custom launcher icon pipeline (Legacy + Round + Adaptive).
//
// WHY THIS EXISTS
// ---------------
// `ProjectSettings.asset` currently ships every Android icon slot EMPTY
// (`m_BuildTargetPlatformIcons` -> Android -> `m_Textures: []`), so Gradle
// packages Unity's stock `app_icon` at mdpi only and the handheld launcher
// shows the default Unity logo. Unity 2021.3 exposes the icon slots ONLY
// through `PlayerSettings.GetPlatformIcons` / `SetPlatformIcons` (the legacy
// `SetIconsForTargetGroup` overload does NOT cover the adaptive pair), so a
// dedicated Editor tool + a build-time hook is the deterministic way to brand
// the APK without hand-editing `ProjectSettings.asset`.
//
// WHAT IT DOES
// ------------
// Reads the drop-in art folder `Assets/AndroidAppIcon/`:
//
//   adaptive_background.png  432x432  opaque full-bleed background layer
//   adaptive_foreground.png  432x432  transparent foreground layer
//   legacy_icon.png          192x192  square icon for API < 26 launchers
//   round_icon.png           192x192  optional round icon (falls back to legacy)
//
// and wires them into every Android icon slot (6 densities x 3 kinds):
//
//   Legacy   (API < 26)      192/144/96/72/48/36 px
//   Round    (API 25)        192/144/96/72/48/36 px
//   Adaptive (API 26+)       432/324/216/162/108/81 px, 2 layers each
//                            (index 0 = Background, index 1 = Foreground)
//
// One master texture per kind is assigned to all of that kind's slots; the
// Android player-build pipeline emits the per-density `res/mipmap-*` PNGs and
// the `res/mipmap-anydpi-v26/app_icon.xml` / `app_icon_round.xml` adaptive
// resources from it, and the merged manifest keeps pointing `android:icon`
// at `@mipmap/app_icon`.
//
// IMPORTANT REPO INTERACTION
// --------------------------
// `AndroidTextureOverrides.ApplyTextureOverrides()` ASTC-compresses every
// `t:Texture2D` in the project. Launcher art must stay uncompressed RGBA (ASTC
// blocks soften the artwork and can damage the foreground alpha edge), so that
// tool skips `Assets/AndroidAppIcon/` by path prefix. The importer settings
// this tool enforces (Default type, no mips, no NPOT scaling, Uncompressed
// RGBA32 on Android) therefore survive an "Apply Android Import Overrides" run.
//
// PERSISTENCE
// -----------
// The icon slots store references to the persistent `.png` assets (GUIDs from
// their `.meta` files), NOT runtime-created textures — Unity discards platform
// icons that point at non-asset textures the next time it reloads
// `ProjectSettings`. After assigning, the slots are read back and verified, and
// the project settings are saved; re-running is idempotent.
//
// Menu:
//   BRC/Android/Apply App Icon (Legacy + Round + Adaptive)
//   BRC/Android/Clear App Icon (revert to Unity default)
// Batchmode:
//   Unity -batchmode -nographics -quit -projectPath unity-project \
//     -buildTarget Android -executeMethod AndroidAppIcon.ApplyFromCommandLine \
//     -logFile logs/android-appicon.log
//
// Artwork spec + verification: docs/ANDROID_APP_ICON.md.
using System;
using System.IO;
using UnityEditor;
using UnityEditor.Android;
using UnityEditor.Build;
using UnityEngine;

public static class AndroidAppIcon
{
    /// <summary>Drop-in art folder (tracked in git together with the `.meta` GUIDs).</summary>
    public const string IconFolder = "Assets/AndroidAppIcon";

    public const string AdaptiveBackgroundFileName = "adaptive_background.png";
    public const string AdaptiveForegroundFileName = "adaptive_foreground.png";
    public const string LegacyFileName = "legacy_icon.png";
    public const string RoundFileName = "round_icon.png";

    // Largest slot of each kind. A smaller source would be upscaled by the
    // player build and look blurry on the launcher, so it is rejected.
    private const int AdaptiveMasterPixels = 432;
    private const int LegacyMasterPixels = 192;
    private const int IconMaxImportSize = 2048;

    private const string AndroidPlatform = "Android";
    private const string LogPrefix = "[BRC/Android] app icon: ";

    [MenuItem("BRC/Android/Apply App Icon (Legacy + Round + Adaptive)")]
    public static void ApplyMenu()
    {
        Apply();
    }

    [MenuItem("BRC/Android/Clear App Icon (revert to Unity default)")]
    public static void ClearMenu()
    {
        Clear();
        Debug.Log(LogPrefix + "all Android icon slots cleared (the APK will ship Unity's stock icon). " +
                  "Re-run Apply App Icon to restore them.");
    }

    /// <summary>Batchmode entry point for the Apply menu command.</summary>
    public static void ApplyFromCommandLine()
    {
        Apply();
    }

    /// <summary>Batchmode entry point for the Clear menu command.</summary>
    public static void ClearFromCommandLine()
    {
        Clear();
    }

    /// <summary>
    /// Build-time hook used by <see cref="BuildAndroidApk.ConfigureForAndroid"/>:
    /// applies the icons when the drop-in folder carries art, and logs one
    /// explanatory line when it does not. Returns true when icons were wired.
    /// Throws <see cref="BuildFailedException"/> on a partial/invalid art set so
    /// a broken icon can never slip into a build.
    /// </summary>
    public static bool ApplyIfPresent()
    {
        if (!AssetDatabase.IsValidFolder(IconFolder))
        {
            Debug.Log(LogPrefix + IconFolder + " not found — this APK ships Unity's default launcher icon. " +
                      "Drop " + AdaptiveBackgroundFileName + " + " + AdaptiveForegroundFileName +
                      " (432x432) and " + LegacyFileName + " (192x192) there to brand it " +
                      "(spec: docs/ANDROID_APP_ICON.md).");
            return false;
        }

        bool hasBackground = File.Exists(IconPath(AdaptiveBackgroundFileName));
        bool hasForeground = File.Exists(IconPath(AdaptiveForegroundFileName));
        bool hasLegacy = File.Exists(IconPath(LegacyFileName));
        bool hasRound = File.Exists(IconPath(RoundFileName));

        if (!hasBackground && !hasForeground && !hasLegacy && !hasRound)
        {
            Debug.Log(LogPrefix + IconFolder + " is empty — this APK ships Unity's default launcher icon. " +
                      "Add " + AdaptiveBackgroundFileName + " + " + AdaptiveForegroundFileName +
                      " (432x432) and " + LegacyFileName + " (192x192) to brand it (docs/ANDROID_APP_ICON.md).");
            return false;
        }

        return ApplyInternal(true);
    }

    /// <summary>
    /// Assigns the art to every Android icon slot. Failures throw
    /// <see cref="BuildFailedException"/> because a partially applied icon set
    /// (e.g. foreground without background) would produce a blank or generic
    /// launcher icon on device.
    /// </summary>
    public static void Apply()
    {
        ApplyInternal(true);
    }

    private static bool ApplyInternal(bool throwOnError)
    {
        try
        {
            string backgroundPath = IconPath(AdaptiveBackgroundFileName);
            string foregroundPath = IconPath(AdaptiveForegroundFileName);
            string legacyPath = IconPath(LegacyFileName);
            string roundPath = IconPath(RoundFileName);

            bool hasBackground = File.Exists(backgroundPath);
            bool hasForeground = File.Exists(foregroundPath);
            bool hasLegacy = File.Exists(legacyPath);
            bool hasRound = File.Exists(roundPath);

            // Adaptive needs BOTH layers: PlatformIcon.minLayerCount == 2.
            if (hasBackground != hasForeground)
            {
                Fail(throwOnError, "adaptive icon needs both " + AdaptiveBackgroundFileName +
                                   " and " + AdaptiveForegroundFileName +
                                   " (found " + (hasBackground ? "background only" : "foreground only") + ").");
                return false;
            }
            if (!hasLegacy && !hasBackground)
            {
                Fail(throwOnError, "no usable icon set: add " + LegacyFileName + " (192x192) and/or the " +
                                   AdaptiveBackgroundFileName + " + " + AdaptiveForegroundFileName +
                                   " adaptive pair (432x432).");
                return false;
            }
            if (hasRound && !hasLegacy)
            {
                Fail(throwOnError, RoundFileName + " is present but " + LegacyFileName +
                                   " is missing; both are required (round falls back to legacy only when unset).");
                return false;
            }

            Texture2D background = hasBackground
                ? LoadAndPrepare(backgroundPath, AdaptiveMasterPixels, "adaptive background")
                : null;
            Texture2D foreground = hasForeground
                ? LoadAndPrepare(foregroundPath, AdaptiveMasterPixels, "adaptive foreground")
                : null;
            Texture2D legacy = hasLegacy
                ? LoadAndPrepare(legacyPath, LegacyMasterPixels, "legacy icon")
                : null;
            Texture2D round = hasRound
                ? LoadAndPrepare(roundPath, LegacyMasterPixels, "round icon")
                : null;

            // Persist importer changes BEFORE touching the icon slots: a later
            // AssetDatabase reload must never observe half-imported textures.
            AssetDatabase.SaveAssets();

            bool adaptiveApplied = false;
            if (background != null && foreground != null)
            {
                ApplyKind(AndroidPlatformIconKind.Adaptive, new[] { background, foreground });
                adaptiveApplied = true;
            }
            if (legacy != null)
            {
                ApplyKind(AndroidPlatformIconKind.Legacy, new[] { legacy });
            }
            if (round != null)
            {
                ApplyKind(AndroidPlatformIconKind.Round, new[] { round });
            }
            else if (legacy != null)
            {
                // Round icons are optional; mirroring the square art keeps API 25
                // round-icon launchers from falling back to Unity's default.
                ApplyKind(AndroidPlatformIconKind.Round, new[] { legacy });
            }

            AssetDatabase.SaveAssets();

            // Read back and verify: Unity silently drops platform icons that
            // point at non-persistent textures, so prove the serialized slots
            // actually hold the assigned assets before declaring success.
            int adaptiveAssigned = CountAssigned(AndroidPlatformIconKind.Adaptive);
            int legacyAssigned = CountAssigned(AndroidPlatformIconKind.Legacy);
            int roundAssigned = CountAssigned(AndroidPlatformIconKind.Round);
            int adaptiveExpected = adaptiveApplied ? 6 * 2 : 0;
            int legacyExpected = legacy != null ? 6 : 0;
            int roundExpected = (round != null || legacy != null) ? 6 : 0;

            if (adaptiveAssigned != adaptiveExpected
                || legacyAssigned != legacyExpected
                || roundAssigned != roundExpected)
            {
                Fail(throwOnError,
                    "icon slot verification FAILED after save (adaptive " + adaptiveAssigned + "/" +
                    adaptiveExpected + ", legacy " + legacyAssigned + "/" + legacyExpected +
                    ", round " + roundAssigned + "/" + roundExpected +
                    "). Unity may have discarded non-persistent textures; keep the art under " +
                    IconFolder + " with its .meta files.");
                return false;
            }

            Debug.Log(LogPrefix + "APPLIED (adaptive " + adaptiveAssigned + "/12, legacy " +
                      legacyAssigned + "/6, round " + roundAssigned + "/6 slots). " +
                      "Sources: " +
                      (background != null
                          ? AdaptiveBackgroundFileName + "+" + AdaptiveForegroundFileName + " " +
                            background.width + "px"
                          : "none") +
                      ", legacy " + (legacy != null ? LegacyFileName + " " + legacy.width + "px" : "none") +
                      ", round " + (round != null ? RoundFileName + " " + round.width + "px" : "inherits legacy") +
                      ". Player build will emit res/mipmap-{xxxhdpi,xxhdpi,xhdpi,hdpi,mdpi,ldpi}/app_icon* " +
                      "and mipmap-anydpi-v26/app_icon.xml.");
            return true;
        }
        catch (BuildFailedException)
        {
            if (throwOnError)
            {
                throw;
            }
            return false;
        }
        catch (Exception exception)
        {
            if (throwOnError)
            {
                throw new BuildFailedException(LogPrefix + "unexpected failure: " + exception);
            }
            Debug.LogWarning(LogPrefix + "unexpected failure: " + exception);
            return false;
        }
    }

    /// <summary>
    /// Clears every Android icon slot so the next build falls back to Unity's
    /// stock launcher icon. Used to prove the pipeline or to reset the project.
    /// </summary>
    public static void Clear()
    {
        ClearKind(AndroidPlatformIconKind.Adaptive);
        ClearKind(AndroidPlatformIconKind.Legacy);
        ClearKind(AndroidPlatformIconKind.Round);
        AssetDatabase.SaveAssets();
    }

    private static void ClearKind(PlatformIconKind kind)
    {
        PlatformIcon[] slots = PlayerSettings.GetPlatformIcons(BuildTargetGroup.Android, kind);
        if (slots == null)
        {
            return;
        }
        for (int i = 0; i < slots.Length; i++)
        {
            if (slots[i] != null)
            {
                slots[i].SetTextures();
            }
        }
        PlayerSettings.SetPlatformIcons(BuildTargetGroup.Android, kind, slots);
    }

    private static void ApplyKind(PlatformIconKind kind, Texture2D[] layers)
    {
        PlatformIcon[] slots = PlayerSettings.GetPlatformIcons(BuildTargetGroup.Android, kind);
        if (slots == null || slots.Length == 0)
        {
            throw new BuildFailedException(LogPrefix + "PlayerSettings.GetPlatformIcons(Android, " + kind +
                                           ") returned no slots; is the Android player module installed?");
        }
        for (int i = 0; i < slots.Length; i++)
        {
            slots[i].SetTextures(layers);
        }
        PlayerSettings.SetPlatformIcons(BuildTargetGroup.Android, kind, slots);
    }

    private static int CountAssigned(PlatformIconKind kind)
    {
        PlatformIcon[] slots = PlayerSettings.GetPlatformIcons(BuildTargetGroup.Android, kind);
        if (slots == null)
        {
            return 0;
        }
        int count = 0;
        for (int i = 0; i < slots.Length; i++)
        {
            Texture2D[] textures = slots[i].GetTextures();
            for (int j = 0; j < textures.Length; j++)
            {
                if (textures[j] != null)
                {
                    count++;
                }
            }
        }
        return count;
    }

    /// <summary>
    /// Imports one master PNG with launcher-safe importer settings (Default
    /// type, sRGB, alpha from input, no mipmaps, no NPOT scaling, uncompressed
    /// RGBA32 on Android) and validates shape/size.
    /// </summary>
    private static Texture2D LoadAndPrepare(string path, int minimumPixels, string label)
    {
        AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);

        var importer = AssetImporter.GetAtPath(path) as TextureImporter;
        if (importer == null)
        {
            throw new BuildFailedException(LogPrefix + path + " is not importable as a Texture2D.");
        }

        bool dirty = false;
        if (importer.textureType != TextureImporterType.Default) { importer.textureType = TextureImporterType.Default; dirty = true; }
        if (importer.textureShape != TextureImporterShape.Texture2D) { importer.textureShape = TextureImporterShape.Texture2D; dirty = true; }
        if (!importer.sRGBTexture) { importer.sRGBTexture = true; dirty = true; }
        if (importer.alphaSource != TextureImporterAlphaSource.FromInput) { importer.alphaSource = TextureImporterAlphaSource.FromInput; dirty = true; }
        if (!importer.alphaIsTransparency) { importer.alphaIsTransparency = true; dirty = true; }
        if (importer.mipmapEnabled) { importer.mipmapEnabled = false; dirty = true; }
        if (importer.wrapMode != TextureWrapMode.Clamp) { importer.wrapMode = TextureWrapMode.Clamp; dirty = true; }
        if (importer.anisoLevel != 0) { importer.anisoLevel = 0; dirty = true; }
        if (importer.npotScale != TextureImporterNPOTScale.None) { importer.npotScale = TextureImporterNPOTScale.None; dirty = true; }
        if (importer.maxTextureSize < IconMaxImportSize) { importer.maxTextureSize = IconMaxImportSize; dirty = true; }
        if (importer.textureCompression != TextureImporterCompression.Uncompressed)
        {
            importer.textureCompression = TextureImporterCompression.Uncompressed;
            dirty = true;
        }
        if (importer.crunchedCompression) { importer.crunchedCompression = false; dirty = true; }

        TextureImporterPlatformSettings android = importer.GetPlatformTextureSettings(AndroidPlatform);
        if (!android.overridden
            || android.format != TextureImporterFormat.RGBA32
            || android.maxTextureSize < IconMaxImportSize
            || android.textureCompression != TextureImporterCompression.Uncompressed)
        {
            android.overridden = true;
            android.format = TextureImporterFormat.RGBA32;
            android.maxTextureSize = IconMaxImportSize;
            android.textureCompression = TextureImporterCompression.Uncompressed;
            android.compressionQuality = 100;
            importer.SetPlatformTextureSettings(android);
            dirty = true;
        }

        if (dirty)
        {
            importer.SaveAndReimport();
        }

        Texture2D texture = AssetDatabase.LoadAssetAtPath<Texture2D>(path);
        if (texture == null)
        {
            throw new BuildFailedException(LogPrefix + "could not load " + label + " texture at " + path + ".");
        }
        if (texture.width != texture.height)
        {
            throw new BuildFailedException(LogPrefix + label + " must be SQUARE: " + path + " is " +
                                           texture.width + "x" + texture.height + ".");
        }
        if (texture.width < minimumPixels)
        {
            throw new BuildFailedException(LogPrefix + label + " must be at least " + minimumPixels +
                                           "x" + minimumPixels + " (largest Android density): " + path +
                                           " is " + texture.width + "x" + texture.height + ".");
        }
        if (texture.width != minimumPixels)
        {
            Debug.Log(LogPrefix + label + " is " + texture.width + "x" + texture.height +
                      " (largest slot is " + minimumPixels + "x" + minimumPixels +
                      ") — the player build downscales it; exact-size art is sharper.");
        }
        return texture;
    }

    private static string IconPath(string fileName)
    {
        return IconFolder + "/" + fileName;
    }

    private static void Fail(bool throwOnError, string message)
    {
        if (throwOnError)
        {
            throw new BuildFailedException(LogPrefix + message);
        }
        Debug.LogWarning(LogPrefix + message);
    }
}
