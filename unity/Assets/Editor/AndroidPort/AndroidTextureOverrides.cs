// BRC Android port: deterministic Android texture + audio import overrides.
// Applies ASTC compression cleanly across the whole AssetRipper import:
//   - Default (world/prop/stage textures): ASTC 6x6, cap 2048, mipmaps ON.
//   - Hero detail (graffiti decals, normal maps, UI, minimap): ASTC 4x4.
//   - Sprite atlases (`sactx-*`, PauseMenu/DanceWheel 4K pages): ASTC 4x4 with a
//     4096 import ceiling so the baked sprite rects never scramble; no mipmaps.
//   - Font/SDF atlases: ASTC 4x4 (crisp glyph edges, Pass 8 / P8-05), no
//     mipmaps, aniso 0, `isReadable` cleared for bundle-shipped static SDF
//     atlases (TMP samples them on the GPU). The `Resources/`-only dynamic
//     fallback atlas (LiberationSans SDF) is CPU-written when TMP adds a
//     missing glyph, so its `isReadable` is kept/restored to 1.
//   - Skybox panoramas: ASTC 6x6, cap 2048, imported mip setting kept, aniso 0.
//   - 1D cel ramps / swirl palettes / PPv2 blue-noise LDR slices / SMAA
//     Area+Search tables: no mipmaps, aniso 0 (lookup pages, not surfaces).
//   - `graffitiTargetRing.png` (spray-game UI): no mipmaps, aniso 0.
//   - Plain 2D storage (`Texture2D` dump folders, DemiLib editor art): no
//     mipmaps, aniso 0, but they keep the 6x6 budget (not hero art).
//   - Perspective content (everything under `Assets/AssetBundles/` that is not
//     classified as a 2D page, excluding cubemaps and skyboxes): mipmaps ON --
//     AssetRipper left 12 character skins, 12 graffiti `*GrafTex_*`, the
//     pyramid skyline band, `BlinkTex` and `flipPhoneTex` at `mipmapEnabled =
//     false`, which shimmered at distance on device.
//   - Anisotropic filtering: UI/sprite/font/skybox/ramp/palette/LUT/shadowmask
//     pages get `anisoLevel = 0` (Unity honours 0 even under
//     `AnisotropicFiltering.ForceEnable`, which Ultra/High ship); perspective
//     textures keep their imported aniso level (Track 3.6 pins 8 on `SeaTex`,
//     `OsakaGroundsTex` and `OsakaGroundsEmission`) and anything above 8 is
//     clamped to 8. `mipMapsPreserveCoverage` (Track 3.6 cutout atlases) is
//     never written here so those values survive every run.
//   - Audio: Vorbis stereo streaming for `music` + ambience beds (the 634 MB
//     `music` bundle must not ship as raw PCM); short SFX / VO / story clips
//     get their Android overrides from `AndroidAudioOverrides` (P8-04).
// Run via menu BRC/Android/Apply Android Import Overrides (ASTC + Audio), or
// from batchmode (-executeMethod). Deterministic: re-running is a no-op.
using System.IO;
using UnityEditor;
using UnityEngine;

public static class AndroidTextureOverrides
{
    private const string AndroidPlatform = "Android";
    private const string BundleRoot = "assets/assetbundles/";

    // Launcher icon masters (AndroidAppIcon.cs) are build-time PlayerSettings
    // inputs, not shipped textures: the player build reads the assigned
    // Texture2D and generates the res/mipmap-* PNGs. ASTC compression would
    // soften the artwork and can damage the adaptive foreground's alpha edge,
    // so they keep their own uncompressed RGBA32 importer settings.
    private const string AppIconFolder = "assets/androidappicon/";

    // Hero 2D art (real UI / HUD / phone apps): ASTC 4x4 on top of the
    // "no mipmaps, no aniso" treatment shared with every other 2D page.
    private static readonly string[] UiPathTokens =
    {
        "user_interface/", "user interface/", "/ui/", "/games/sprites/", "/graphics/",
        "musicplayingbg", "musicstatusplaying", "collectableicon", "phonescreeninhand",
    };

    // Additional 2D-page storage: AssetRipper `Texture2D` dump folders, editor
    // art (DemiLib/DOTween images), skyline-independent UI leftovers. These are
    // never mipmapped and never anisotropically filtered, but they keep the
    // 6x6 budget (they are not hero art).
    private static readonly string[] TwoDPathTokens = BuildTwoDPathTokens();

    // Name tokens for Unity sprite-atlas pages (baked sprite rects must stay
    // 1:1 with the original atlas, hence no mips and full resolution).
    private static readonly string[] SpriteNameTokens =
    {
        "sactx-", "spriteatlas", "dancewheel", "phoneui",
    };

    // Lookup pages sampled as tables: 1D ramps, swirl palettes, the PPv2
    // blue-noise LDR slices and the SMAA Area/Search tables. ("palet" is the
    // stem of both `SwirlColorPalletes*` and `SwirlDream*Palette`.)
    private static readonly string[] LookupNameTokens =
    {
        "ldr_lll1", "areatex", "searchtex", "palet", "ramp",
    };

    [MenuItem("BRC/Android/Apply Android Import Overrides (ASTC + Audio)")]
    public static void ApplyAll()
    {
        int texChanged = ApplyTextureOverrides();
        int audioChanged = ApplyAudioOverrides();
        AssetDatabase.SaveAssets();
        AssetDatabase.Refresh();
        Debug.Log($"[BRC/Android] Import overrides done: {texChanged} textures, {audioChanged} audio clips updated.");
    }

    [MenuItem("BRC/Android/Apply Android Texture Overrides (ASTC only)")]
    public static void ApplyTexturesOnly()
    {
        int n = ApplyTextureOverrides();
        AssetDatabase.SaveAssets();
        AssetDatabase.Refresh();
        Debug.Log($"[BRC/Android] Texture overrides done: {n} textures updated.");
    }

    public static int ApplyTextureOverrides()
    {
        string[] guids = AssetDatabase.FindAssets("t:Texture2D");
        int changed = 0, processed = 0;
        int mipmapEnabledCount = 0, mipmapDisabledCount = 0;
        int anisoZeroCount = 0, anisoClampCount = 0;
        int sdfTotal = 0, sdfAt4x4 = 0, sdfUpgraded = 0, atlas4x4 = 0, readableCleared = 0, readableRestored = 0;
        foreach (string guid in guids)
        {
            string path = AssetDatabase.GUIDToAssetPath(guid);
            // Skip editor-only / package resources that never ship in bundles.
            if (path.StartsWith("Assets/Resources/cursors/")) continue;
            string lower = path.ToLowerInvariant();
            // Skip the launcher icon masters (uncompressed RGBA32, owned by
            // AndroidAppIcon.cs — see AppIconFolder).
            if (lower.StartsWith(AppIconFolder, System.StringComparison.Ordinal)) continue;
            var importer = AssetImporter.GetAtPath(path) as TextureImporter;
            if (importer == null) continue;

            string fileName = Path.GetFileName(lower);
            // AssetRipper exports atlas pages as plain textures with separate
            // Sprite assets whose baked pixel rects require the original size.
            bool isSpriteAtlas = fileName.StartsWith("sactx-", System.StringComparison.Ordinal)
                || fileName.Contains("spriteatlas") || fileName.Contains("dancewheel");
            // P8-05 classification: sprites (by import type), SDF/font atlases,
            // 2D pages and lookup tables are never mipmapped or aniso'd.
            bool isSprite = importer.textureType == TextureImporterType.Sprite
                || ContainsAny(lower, SpriteNameTokens);
            bool isFont = IsFontAtlas(lower, fileName);
            // Dynamic TMP fallback atlases are CPU-written at runtime when TMP
            // adds missing glyphs, so their `isReadable` MUST stay 1 (P8-05).
            // Only `LiberationSans SDF Atlas.png` is referenced by a font asset
            // with `m_AtlasPopulationMode: 1` (the `- Fallback` asset); its
            // sibling `LiberationSans SDF Atlas_0.png` belongs to the STATIC
            // font asset and must stay non-readable like every bundle SDF
            // atlas. Matched by file name so this cannot drift with folders.
            bool isDynamicFontAtlas = isFont && IsDynamicFontAtlasName(fileName)
                && lower.StartsWith("assets/resources/", System.StringComparison.Ordinal);
            bool isUI = ContainsAny(lower, UiPathTokens);          // hero 2D art -> ASTC 4x4
            bool isFlatPage = ContainsAny(lower, TwoDPathTokens);   // any 2D page  -> no mip/aniso
            bool isGraffiti = lower.Contains("/graffiti/");
            // Type first (authored normal maps import as NormalMap), filename
            // tokens as a fallback for the AssetRipper default-type export.
            bool isNormal = importer.textureType == TextureImporterType.NormalMap
                || fileName.Contains("normal") || fileName.Contains("nrm")
                || fileName.Contains("bump");
            bool isSkybox = lower.Contains("skybox") || lower.Contains("skyboxes");
            bool isMinimap = lower.Contains("minimap/");
            bool isLookup = ContainsAny(fileName, LookupNameTokens);
            bool isTargetRing = fileName.Contains("graffititargetring");
            bool isShadowmask = lower.Contains("shadowmask");
            bool isCubemap = importer.textureShape == TextureImporterShape.TextureCube;
            bool inBundleRoot = lower.StartsWith(BundleRoot, System.StringComparison.Ordinal);
            // 2D pages: no mipmaps at all. is2D additionally drops anisotropy.
            bool is2DPage = isSprite || isFont || isFlatPage || isLookup || isTargetRing;
            bool is2D = is2DPage || isSkybox || isShadowmask;

            TextureImporterFormat format = TextureImporterFormat.ASTC_6x6;
            int maxSize = 2048;
            bool? mipmaps = null; // null = leave as imported

            if (isSkybox)
            {
                // Panoramic sky: bandwidth first, imported mip setting kept.
                format = TextureImporterFormat.ASTC_6x6;
                maxSize = 2048;
            }
            else if (isLookup)
            {
                // Ramps / swirl palettes / LDR blue-noise / SMAA tables stay on
                // the 6x6 budget: they are sampled as tables, never as art.
                format = TextureImporterFormat.ASTC_6x6;
                maxSize = 2048;
            }
            else if (isGraffiti || isNormal || isUI || isMinimap || isSpriteAtlas || isFont)
            {
                // Hero decals / normals / UI / sprite atlases / SDF text:
                // crisp edges win over bandwidth (P8-05 upgraded SDF from 6x6).
                format = TextureImporterFormat.ASTC_4x4;
            }

            // P8-05 mipmaps: ON for 3D world content inside the bundles
            // (character skins, graffiti decals, skyline bands, VFX, props);
            // OFF for every 2D/lookup page. Cubemaps and skyboxes keep whatever
            // their importer already says.
            if (is2DPage) mipmaps = false;
            else if (inBundleRoot && !isCubemap && !isSkybox) mipmaps = true;

            // P8-05 anisotropic filtering: 0 on non-perspective pages (honoured
            // even under ForceEnable), imported level on perspective content,
            // hard cap 8 so Ultra/High never multiply beyond Track 3.6 values.
            int currentAniso = importer.anisoLevel;
            int wantedAniso = is2D ? 0 : Mathf.Min(currentAniso, 8);

            importer.GetSourceTextureWidthAndHeight(out int w, out int h);
            int sourceSize = Mathf.Max(w, h);
            // Keep the 2048 budget elsewhere; only larger baked atlas pages
            // (PauseMenu/DanceWheel) need the 4096 import ceiling.
            if (isSpriteAtlas && sourceSize > 2048) maxSize = 4096;

            if (isFont)
            {
                sdfTotal++;
                if (format == TextureImporterFormat.ASTC_4x4) sdfAt4x4++;
            }
            if (isSpriteAtlas && maxSize == 4096 && format == TextureImporterFormat.ASTC_4x4) atlas4x4++;

            var plat = importer.GetPlatformTextureSettings(AndroidPlatform);
            TextureImporterFormat previousFormat = plat.format;
            bool wasOverridden = plat.overridden;
            bool resizeOverride = (sourceSize > maxSize && plat.maxTextureSize != maxSize)
                || (isSpriteAtlas && plat.maxTextureSize < Mathf.Min(sourceSize, maxSize));
            bool mipChange = mipmaps.HasValue && importer.mipmapEnabled != mipmaps.Value;
            bool anisoChange = importer.anisoLevel != wantedAniso;
            bool readableChange = isFont && !isDynamicFontAtlas && importer.isReadable;
            bool readableRestore = isDynamicFontAtlas && !importer.isReadable;
            bool need = !plat.overridden
                || plat.format != format
                || resizeOverride
                || mipChange
                || anisoChange
                || readableChange
                || readableRestore;
            if (!need) { processed++; continue; }

            plat.overridden = true;
            plat.format = format;
            if (resizeOverride || plat.maxTextureSize == 0) plat.maxTextureSize = maxSize;
            importer.SetPlatformTextureSettings(plat);

            if (mipChange)
            {
                importer.mipmapEnabled = mipmaps.Value;
                if (mipmaps.Value)
                {
                    mipmapEnabledCount++;
                    Debug.Log($"[BRC/Android] mipmaps ON: {path}");
                }
                else
                {
                    mipmapDisabledCount++;
                }
            }
            if (anisoChange)
            {
                importer.anisoLevel = wantedAniso;
                if (wantedAniso == 0) anisoZeroCount++;
                else
                {
                    anisoClampCount++;
                    Debug.Log($"[BRC/Android] aniso clamp {currentAniso} -> {wantedAniso}: {path}");
                }
            }
            if (readableChange)
            {
                importer.isReadable = false;
                readableCleared++;
            }
            else if (readableRestore)
            {
                importer.isReadable = true;
                readableRestored++;
                Debug.Log($"[BRC/Android] dynamic TMP atlas kept readable: {path}");
            }
            if (isFont && format == TextureImporterFormat.ASTC_4x4
                && (!wasOverridden || previousFormat != format)) sdfUpgraded++;

            importer.SaveAndReimport();
            changed++;
            if (++processed % 200 == 0)
                Debug.Log($"[BRC/Android] textures processed: {processed}/{guids.Length} (changed {changed})");
        }
        Debug.Log($"[BRC/Android] Textures: {guids.Length} scanned, {changed} updated (ASTC 6x6 default, "
            + "ASTC 4x4 graffiti/normal/UI/sprite/SDF).");
        Debug.Log($"[BRC/Android] mipmaps: {mipmapEnabledCount} enabled (3D world/character/graffiti/"
            + $"skyline content under AssetBundles), {mipmapDisabledCount} disabled (UI/sprite/font/"
            + "lookup pages + graffitiTargetRing); skyboxes/cubemaps left as imported.");
        Debug.Log($"[BRC/Android] aniso: {anisoZeroCount} set to 0 (UI/sprite/font/SDF/skybox/ramp/palette/"
            + $"LUT/shadowmask), {anisoClampCount} clamped to 8 (Track 3.6 aniso 8 on SeaTex/"
            + "OsakaGroundsTex/OsakaGroundsEmission preserved, mipMapsPreserveCoverage untouched).");
        Debug.Log($"[BRC/Android] SDF: {sdfAt4x4}/{sdfTotal} font atlases at ASTC_4x4 "
            + $"({sdfUpgraded} upgraded this run), {atlas4x4} 4K sprite atlas page(s) at ASTC_4x4/4096, "
            + $"{readableCleared} static font atlas isReadable cleared, "
            + $"{readableRestored} dynamic Resources/ TMP atlas isReadable restored/kept.");
        return changed;
    }

    private static bool IsFontAtlas(string lowerPath, string fileName)
    {
        return lowerPath.Contains("/fonts")   // .../fonts/... and 'fonts & materials'
            || lowerPath.Contains("/font/")
            || lowerPath.Contains("sdf")      // *SDF Atlas / *_SDF_Cyrillic Atlas
            || fileName.Contains("font");
    }

    /// <summary>
    /// The one TMP atlas that is populated at runtime: `LiberationSans SDF -
    /// Fallback.asset` has `m_AtlasPopulationMode: 1` (Dynamic) and references
    /// `LiberationSans SDF Atlas.png`, so TMP uploads new glyphs into it with
    /// `Texture2D.SetPixels*` and the texture must stay CPU-readable.
    /// Only the `Assets/Resources/` copy is exempt (the player always loads it,
    /// and it is NOT in any AssetBundle); the `stable_fonts` bundle mirror of
    /// the same file is deliberately cleared so the shipped bundle set keeps
    /// its `0 readable Texture2D` contract (Pass 5 Track 3.2 / Pass 8).
    /// Every static SDF atlas (including `LiberationSans SDF Atlas_0.png`,
    /// which belongs to the STATIC font asset) is GPU-sampled only and is
    /// deliberately cleared.
    /// </summary>
    private static readonly string[] DynamicTmpAtlasFileNames =
    {
        "liberationsans sdf atlas.png",
    };

    private static bool IsDynamicFontAtlasName(string fileName)
    {
        for (int i = 0; i < DynamicTmpAtlasFileNames.Length; i++)
            if (string.Equals(fileName, DynamicTmpAtlasFileNames[i],
                System.StringComparison.OrdinalIgnoreCase)) return true;
        return false;
    }

    /// <summary>UiPathTokens + the plain 2D storage folders (Texture2D dumps,
    /// DemiLib editor art). Built once so the arrays cannot drift apart.</summary>
    private static string[] BuildTwoDPathTokens()
    {
        string[] extra = { "/texture2d/", "demigiant/" };
        var tokens = new string[UiPathTokens.Length + extra.Length];
        UiPathTokens.CopyTo(tokens, 0);
        extra.CopyTo(tokens, UiPathTokens.Length);
        return tokens;
    }

    private static bool ContainsAny(string value, string[] tokens)
    {
        for (int i = 0; i < tokens.Length; i++)
            if (value.Contains(tokens[i])) return true;
        return false;
    }

    public static int ApplyAudioOverrides()
    {
        string[] guids = AssetDatabase.FindAssets("t:AudioClip");
        int changed = 0;
        foreach (string guid in guids)
        {
            string path = AssetDatabase.GUIDToAssetPath(guid);
            var importer = AssetImporter.GetAtPath(path) as AudioImporter;
            if (importer == null) continue;
            string lower = path.ToLowerInvariant();
            // Long streams ONLY: `music`, the ambience beds (`sfx_ambience`,
            // `sfx_ambience_story`) and `credits_movie`. VO barks (`voices_*`)
            // and `sfx_story` are deliberately NOT streams (Pass 8 / P8-04):
            // 1,074 ~9 KiB voice barks + 270 story clips as streaming handles
            // cost a FUSE I/O + decode stall on first play, so they ship
            // `CompressedInMemory` via AndroidAudioOverrides instead.
            // `/music/` (not `/music`) so the 2D pickup jingle
            // `AudioClip/musicCollectablePickup.ogg` is not read as a stream.
            bool isStream = lower.Contains("/music/") || lower.Contains("ambience")
                || lower.Contains("credits_movie");
            var settings = importer.defaultSampleSettings;
            bool wantStream = isStream;
            if (settings.compressionFormat != AudioCompressionFormat.Vorbis
                || settings.loadType != (isStream ? AudioClipLoadType.Streaming : AudioClipLoadType.DecompressOnLoad)
                || settings.quality != (isStream ? 0.6f : 0.8f))
            {
                settings.compressionFormat = AudioCompressionFormat.Vorbis;
                settings.quality = isStream ? 0.6f : 0.8f;
                settings.loadType = isStream ? AudioClipLoadType.Streaming : AudioClipLoadType.DecompressOnLoad;
                settings.sampleRateSetting = AudioSampleRateSetting.PreserveSampleRate;
                importer.defaultSampleSettings = settings;
                importer.SaveAndReimport();
                changed++;
            }
        }
        Debug.Log($"[BRC/Android] Audio: {guids.Length} clips scanned, {changed} switched to Vorbis.");
        return changed;
    }
}
