// BRC Android port — T3.1 shadowmask ASTC 6x6 recompression (Wave-2, Unity-side).
//
// WHY THIS EXISTS
// ---------------
// The 13 baked `Lightmap-*_comp_shadowmask` textures under
// `Assets/AssetBundles/*_buildable_assets/` are NativeFormatImporter
// `.texture2D` YAML assets with `m_TextureFormat: 2` (ARGB4444, 16-bit).
// A 4096 shadowmask with full mips is ~44 MB on disk / in VRAM; the 13 files
// together dominate stage-bundle bandwidth and GPU upload on Adreno.
//
// The bake is shadowmask-only (`LightingData.asset` carries ONLY the
// `m_ShadowMask` PPtr; `m_Lightmap`/`m_DirLightmap` are null), so the data is
// a 4-channel light-index mask that compresses cleanly to ASTC 6x6
// (`m_TextureFormat: 50`) with no lightmap-UV or shader change.
//
// SAFETY (verified read-only, 2026-12-08)
// ---------------------------------------
// * `LightingData.asset` is BINARY (not YAML) — never hand-edit it.
// * Its `m_ShadowMask` PPtr is `{m_FileID: 2..6, m_PathID: 2800000}` where
//   `m_FileID - 1` indexes the SerializedFile externals table. The two
//   Hideout externals are both `type: 2` (native asset: `.asset`/`.texture2D`;
//   in Unity YAML `type: 2` = native, `type: 3` = imported `.png`). The five
//   Prelude masks, the single Downhill/Mall/Osaka/Pyramid/Square/Tower masks,
//   and the two Hideout masks were all verified the same way (UnityPy
//   typetree: 13 shadowmasks total, 1+2+1+1+5+1+1+1, matching the 13 files).
// * Every `.texture2D.meta` is `NativeFormatImporter` with
//   `mainObjectFileID: 2800000` and an `assetBundleName` of its
//   `*_buildable_assets` bundle. The GUID + fileID 2800000 + type 2 triple is
//   the reference identity.
// * THEREFORE: this script NEVER renames files, NEVER touches GUIDs, NEVER
//   touches `LightingData.asset` or any `.meta`. It rewrites each
//   `.texture2D` IN PLACE (same path, same GUID, same `NativeFormatImporter`,
//   same fileID 2800000, same type 2) — only `m_TextureFormat` (2 -> 50) and
//   the pixel bytes change. A `.texture2D` -> `.png` conversion would flip
//   the importer to `TextureImporter` (type 3) and risk breaking the binary
//   `type: 2` externals, so it is explicitly NOT used.
//
// WHY NOT `EditorUtility.CompressTexture` DIRECTLY (Wave-2 finding)
// ----------------------------------------------------------------
// `EditorUtility.CompressTexture(tex, ASTC_6x6, Normal)` on the loaded asset
// **keeps only mip 0** (probed 2026-12-08 on Unity 2021.3.27f1: a 4096
// ARGB4444 texture with 13 mips comes back `m_MipCount: 1`,
// `m_CompleteImageSize: 7463824` instead of 9961536). Losing the mip chain
// would alias the shadowmask at distance. This script therefore re-encodes
// PER MIP: each level is copied into a temporary single-mip ARGB4444
// Texture2D, compressed with `EditorUtility.CompressTexture`, read back with
// `GetRawTextureData()` (exact ASTC block bytes), concatenated, loaded into
// one `ASTC_6x6` Texture2D with the ORIGINAL mip count via
// `LoadRawTextureData` + `Apply(false, makeNoLongerReadable: true)`, and
// finally written into the existing native asset object with
// `EditorUtility.CopySerialized(newTex, assetTex)` + `SetDirty` +
// `AssetDatabase.SaveAssets()` — which preserves the GUID, the
// `NativeFormatImporter` and the `m_ShadowMask` PPtr identity (probed
// 2026-12-08: reload shows `fmt=50`, `mipCount=13`, `complete=9961536`,
// `isReadable=0`, GUID unchanged, `.meta` byte-identical).
//
// WHAT IT DOES (deterministic, idempotent)
// -----------------------------------------
// * Scans `Assets/AssetBundles/*_buildable_assets/**/Lightmap-*_comp_shadowmask.texture2D`
//   in Ordinal order (13 files expected: 7x4096, 4x2048, 2x1024).
// * For each: loads the `Texture2D`, records width/height/format/mips/
//   colorspace and every texture-setting serialized property, re-encodes all
//   mips to `ASTC_6x6`, writes them into the same asset object, reloads from
//   disk, and asserts `fmt == ASTC_6x6`, dimensions + mip count unchanged,
//   `m_IsReadable == false` and `m_ColorSpace` unchanged.
// * All other serialized texture settings (filter/aniso/wrap/streaming
//   mipmaps/lightmap format/...) are copied back from the original asset so
//   the only diffs are `m_TextureFormat` + the image payload.
// * Logs one line per file plus a summary. Re-running is a no-op.
//
// USAGE
// -----
//   Menu:      Tools/Android Port/Compress Shadowmasks to ASTC 6x6
//   Batchmode: unity -batchmode -nographics -quit -projectPath unity-project
//                -executeMethod CompressShadowmasksAndroid.CompressAll
//                -logFile logs/compress-shadowmasks.log
//
// PROOF PLAN (Wave-2, before the 86-bundle rebuild)
// -------------------------------------------------
// * Log shows `13 scanned, 13 converted to ASTC_6x6, 0 error(s)`, every file
//   `4096/2048/1024 preserved`, `mip count preserved`.
// * `grep -c "m_TextureFormat: 50"` over the 13 `.texture2D` files == 13 and
//   `m_IsReadable: 0` / `m_ColorSpace: 0` on all 13.
// * `LightingData.asset` untouched: `md5sum` of all 13 `LightingData.asset`
//   files identical before/after; UnityPy typetree still shows 13
//   `m_ShadowMask` PPtrs with `m_PathID 2800000`.
// * Built `*_buildable_assets` bundles contain `fmt == 50` (ASTC_6x6) via
//   `verify-rp6-bundles.py` + UnityPy `m_TextureFormat == 50`, `sRGB == false`,
//   dimensions intact.
using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEngine;

public static class CompressShadowmasksAndroid
{
    private const string BundleRoot = "Assets/AssetBundles";

    private const int ExpectedFileCount = 13;

    /// <summary>
    /// Serialized texture settings copied verbatim from the original asset
    /// onto the re-encoded texture so the only diffs are format + pixels.
    /// </summary>
    private static readonly string[] PreservedIntProperties =
    {
        "m_ForcedFallbackFormat",
        "m_StreamingMipmapsPriority",
        "m_ImageCount",
        "m_TextureDimension",
        "m_LightmapFormat",
        "m_MipsStripped",
    };

    private static readonly string[] PreservedBoolProperties =
    {
        "m_DownscaleFallback",
        "m_IsAlphaChannelOptional",
        "m_IsPreProcessed",
        "m_IgnoreMasterTextureLimit",
        "m_StreamingMipmaps",
        "m_VTOnly",
        "m_AlphaIsTransparency",
    };

    private static readonly string[] PreservedTextureSettingsIntProperties =
    {
        "m_TextureSettings.m_FilterMode",
        "m_TextureSettings.m_Aniso",
        "m_TextureSettings.m_WrapU",
        "m_TextureSettings.m_WrapV",
        "m_TextureSettings.m_WrapW",
    };

    private static readonly string[] PreservedTextureSettingsFloatProperties =
    {
        "m_TextureSettings.m_MipBias",
    };

    [MenuItem("Tools/Android Port/Compress Shadowmasks to ASTC 6x6")]
    public static void CompressMenu()
    {
        CompressAll();
    }

    /// <summary>Batchmode entry point (also callable from other Editor scripts).</summary>
    public static void CompressAll()
    {
        string[] paths = FindShadowmaskPaths();
        Array.Sort(paths, StringComparer.Ordinal);

        Debug.Log("[BRC/Android] Shadowmask recompress: found " + paths.Length + " file(s).");

        int already = 0;
        int converted = 0;
        int errors = 0;

        foreach (string path in paths)
        {
            try
            {
                if (RecompressOne(path))
                {
                    converted++;
                }
                else
                {
                    already++;
                }
            }
            catch (Exception e)
            {
                errors++;
                Debug.LogError("[BRC/Android] Shadowmask FAILED " + path + ": " + e.Message);
            }
        }

        AssetDatabase.SaveAssets();
        AssetDatabase.Refresh();

        Debug.Log("[BRC/Android] Shadowmask recompress done: " + paths.Length + " scanned, " +
            converted + " converted to ASTC_6x6, " + errors + " error(s). (" +
            already + " already ASTC_6x6.)");

        if (paths.Length != ExpectedFileCount)
        {
            Debug.LogError("[BRC/Android] Shadowmask count mismatch: expected " + ExpectedFileCount +
                ", found " + paths.Length + ". Failing the gate.");
            if (Application.isBatchMode)
            {
                // Throw BuildFailedException (same contract as BuildAndroidApk /
                // EasyDecalMeshReadability) instead of EditorApplication.Exit(1):
                // the exception unwinds through the Editor's shutdown path so
                // pending log writes are flushed and Unity exits non-zero.
                throw new UnityEditor.Build.BuildFailedException(
                    "[BRC/Android] Shadowmask count mismatch: expected " + ExpectedFileCount +
                    ", found " + paths.Length + ".");
            }
        }
        else if (errors > 0 && Application.isBatchMode)
        {
            EditorApplication.Exit(1);
        }
    }

    private static string[] FindShadowmaskPaths()
    {
        string root = Path.Combine(Application.dataPath, "AssetBundles");
        if (!Directory.Exists(root))
        {
            return new string[0];
        }

        string[] files = Directory.GetFiles(root, "Lightmap-*_comp_shadowmask.texture2D", SearchOption.AllDirectories);
        for (int i = 0; i < files.Length; i++)
        {
            string abs = files[i].Replace('\\', '/');
            int idx = abs.IndexOf("Assets/AssetBundles/", StringComparison.Ordinal);
            files[i] = idx >= 0 ? abs.Substring(idx) : abs;
        }

        return files;
    }

    /// <summary>Returns true if the file was converted, false if already ASTC_6x6.</summary>
    private static bool RecompressOne(string path)
    {
        Texture2D tex = AssetDatabase.LoadAssetAtPath<Texture2D>(path);
        if (tex == null)
        {
            throw new InvalidOperationException("AssetDatabase could not load Texture2D at " + path);
        }

        int width = tex.width;
        int height = tex.height;
        int mipCount = tex.mipmapCount;
        TextureFormat before = tex.format;
        string guid = AssetDatabase.AssetPathToGUID(path);
        int colorSpaceBefore = ReadInt(tex, "m_ColorSpace", -1);

        Debug.Log("[BRC/Android] Shadowmask " + path + " guid=" + guid +
            " " + width + "x" + height + " fmt=" + before + " mips=" + mipCount +
            " readable=" + tex.isReadable + " colorspace=" + colorSpaceBefore);

        if (before == TextureFormat.ASTC_6x6)
        {
            // Idempotent re-run: pixels already ASTC_6x6. Make sure the asset
            // is not readable (a readable shadowmask ships a redundant CPU
            // copy) and that the mip chain is still intact.
            EnsureNotReadable(path, tex);
            if (tex.mipmapCount != mipCount)
            {
                throw new InvalidOperationException("Mip count " + tex.mipmapCount + " != " + mipCount +
                    " on an already-ASTC asset: " + path);
            }
            return false;
        }

        if (before != TextureFormat.ARGB4444)
        {
            Debug.LogWarning("[BRC/Android] Shadowmask " + path + " has unexpected format " + before +
                " (expected ARGB4444); attempting ASTC_6x6 anyway.");
        }

        // Snapshot the serialized texture settings we must preserve.
        var preservedInts = CaptureInts(tex, PreservedIntProperties);
        var preservedBools = CaptureBools(tex, PreservedBoolProperties);
        var preservedSettingsInts = CaptureInts(tex, PreservedTextureSettingsIntProperties);
        var preservedSettingsFloats = CaptureFloats(tex, PreservedTextureSettingsFloatProperties);

        // Make readable IN MEMORY only (no save/reimport: the asset file is
        // left untouched until the final CopySerialized persist).
        if (!tex.isReadable)
        {
            SerializedObject so = new SerializedObject(tex);
            SerializedProperty readable = so.FindProperty("m_IsReadable");
            if (readable == null)
            {
                throw new InvalidOperationException("m_IsReadable property not found: " + path);
            }

            readable.boolValue = true;
            so.ApplyModifiedPropertiesWithoutUndo();
            if (!tex.isReadable)
            {
                throw new InvalidOperationException("Texture did not become readable in memory: " + path);
            }
        }

        // Re-encode every mip individually (EditorUtility.CompressTexture
        // only keeps mip 0 on the asset — see header note).
        var mipBytes = new byte[mipCount][];
        int totalBytes = 0;
        for (int m = 0; m < mipCount; m++)
        {
            int mw = Mathf.Max(1, width >> m);
            int mh = Mathf.Max(1, height >> m);
            Color32[] pixels = tex.GetPixels32(m);

            Texture2D temp = new Texture2D(mw, mh, TextureFormat.ARGB4444, false, true);
            try
            {
                temp.SetPixels32(pixels);
                EditorUtility.CompressTexture(temp, TextureFormat.ASTC_6x6, TextureCompressionQuality.Normal);
                byte[] raw = temp.GetRawTextureData();
                int expected = ((mw + 5) / 6) * ((mh + 5) / 6) * 16;
                if (raw.Length != expected)
                {
                    throw new InvalidOperationException("Mip " + m + " (" + mw + "x" + mh + ") raw=" + raw.Length +
                        " expected=" + expected + ": " + path);
                }

                mipBytes[m] = raw;
                totalBytes += raw.Length;
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(temp);
            }
        }

        var all = new byte[totalBytes];
        int offset = 0;
        for (int m = 0; m < mipCount; m++)
        {
            Buffer.BlockCopy(mipBytes[m], 0, all, offset, mipBytes[m].Length);
            offset += mipBytes[m].Length;
        }

        Texture2D rebuilt = new Texture2D(width, height, TextureFormat.ASTC_6x6, mipCount, true);
        try
        {
            rebuilt.name = tex.name;
            rebuilt.LoadRawTextureData(all);
            rebuilt.Apply(false, true); // makeNoLongerReadable = true

            if (rebuilt.format != TextureFormat.ASTC_6x6 || rebuilt.mipmapCount != mipCount)
            {
                throw new InvalidOperationException("Rebuilt texture invalid: fmt=" + rebuilt.format +
                    " mips=" + rebuilt.mipmapCount + " (expected ASTC_6x6/" + mipCount + "): " + path);
            }

            // Persist into the EXISTING native asset object (keeps GUID,
            // NativeFormatImporter and the m_ShadowMask PPtr identity).
            EditorUtility.CopySerialized(rebuilt, tex);
        }
        finally
        {
            UnityEngine.Object.DestroyImmediate(rebuilt);
        }

        // Restore the original serialized settings (streaming mipmaps,
        // filter/aniso/wrap, lightmap format, ...).
        ApplyInts(tex, preservedInts);
        ApplyBools(tex, preservedBools);
        ApplyInts(tex, preservedSettingsInts);
        ApplyFloats(tex, preservedSettingsFloats);

        EditorUtility.SetDirty(tex);
        AssetDatabase.SaveAssets();
        AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);

        Texture2D after = AssetDatabase.LoadAssetAtPath<Texture2D>(path);
        if (after == null)
        {
            throw new InvalidOperationException("Reload failed after conversion: " + path);
        }

        if (after.format != TextureFormat.ASTC_6x6)
        {
            throw new InvalidOperationException("After conversion fmt=" + after.format + " (expected ASTC_6x6): " + path);
        }

        if (after.width != width || after.height != height)
        {
            throw new InvalidOperationException("Dimension change " + width + "x" + height + " -> " +
                after.width + "x" + after.height + ": " + path);
        }

        if (after.mipmapCount != mipCount)
        {
            throw new InvalidOperationException("Mip count change " + mipCount + " -> " +
                after.mipmapCount + ": " + path);
        }

        // Restore m_IsReadable = false AFTER compression so the shipped bundle
        // never keeps a redundant CPU copy of the shadowmask (VRAM/RAM win).
        EnsureNotReadable(path, after);

        Texture2D final = AssetDatabase.LoadAssetAtPath<Texture2D>(path);
        if (final == null)
        {
            throw new InvalidOperationException("Reload failed after readability restore: " + path);
        }

        if (final.format != TextureFormat.ASTC_6x6)
        {
            throw new InvalidOperationException("Final on-disk fmt=" + final.format + " (expected ASTC_6x6): " + path);
        }

        if (final.isReadable)
        {
            throw new InvalidOperationException("Final on-disk isReadable=true (expected false): " + path);
        }

        if (final.width != width || final.height != height || final.mipmapCount != mipCount)
        {
            throw new InvalidOperationException("Final dimensions/mips changed " + width + "x" + height +
                "/" + mipCount + " -> " + final.width + "x" + final.height + "/" +
                final.mipmapCount + ": " + path);
        }

        int colorSpaceAfter = ReadInt(final, "m_ColorSpace", -1);
        if (colorSpaceBefore >= 0 && colorSpaceAfter >= 0 && colorSpaceAfter != colorSpaceBefore)
        {
            throw new InvalidOperationException("Color space changed " + colorSpaceBefore + " -> " +
                colorSpaceAfter + ": " + path);
        }

        if (AssetDatabase.AssetPathToGUID(path) != guid)
        {
            throw new InvalidOperationException("GUID changed " + guid + " -> " +
                AssetDatabase.AssetPathToGUID(path) + ": " + path);
        }

        var importer = AssetImporter.GetAtPath(path);
        if (importer is TextureImporter)
        {
            throw new InvalidOperationException("Importer flipped to TextureImporter (type 3) for " + path +
                " — expected NativeFormatImporter (type 2). Aborting to protect LightingData references.");
        }

        Debug.Log("[BRC/Android] Shadowmask converted " + path + " ARGB4444 -> ASTC_6x6 " +
            width + "x" + height + " mips=" + mipCount + " bytes=" + totalBytes +
            " readable=" + final.isReadable + " colorspace=" + colorSpaceAfter);

        return true;
    }

    /// <summary>
    /// Clears `m_IsReadable` and persists it (never re-compresses pixels), then
    /// verifies the on-disk reload keeps ASTC_6x6 + isReadable == false.
    /// </summary>
    private static void EnsureNotReadable(string path, Texture2D tex)
    {
        if (tex.isReadable)
        {
            SerializedObject so = new SerializedObject(tex);
            SerializedProperty readable = so.FindProperty("m_IsReadable");
            if (readable == null)
            {
                Debug.LogWarning("[BRC/Android] Shadowmask " + path + ": m_IsReadable not found; cannot clear readability.");
                return;
            }

            readable.boolValue = false;
            so.ApplyModifiedPropertiesWithoutUndo();
            EditorUtility.SetDirty(tex);
            AssetDatabase.SaveAssets();
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);
        }

        Texture2D reloaded = AssetDatabase.LoadAssetAtPath<Texture2D>(path);
        if (reloaded == null)
        {
            throw new InvalidOperationException("Reload failed after clearing readability: " + path);
        }

        if (reloaded.format != TextureFormat.ASTC_6x6)
        {
            throw new InvalidOperationException("Format lost after clearing readability: " + reloaded.format + " (expected ASTC_6x6): " + path);
        }

        if (reloaded.isReadable)
        {
            throw new InvalidOperationException("m_IsReadable still true after save+reimport: " + path);
        }
    }

    // ---- Serialized-property preservation helpers -------------------------

    private struct SavedInt
    {
        public string Name;
        public int Value;
    }

    private struct SavedBool
    {
        public string Name;
        public bool Value;
    }

    private struct SavedFloat
    {
        public string Name;
        public float Value;
    }

    private static List<SavedInt> CaptureInts(UnityEngine.Object obj, string[] names)
    {
        var list = new List<SavedInt>(names.Length);
        SerializedObject so = new SerializedObject(obj);
        foreach (string name in names)
        {
            SerializedProperty p = so.FindProperty(name);
            if (p != null && p.propertyType == SerializedPropertyType.Integer)
            {
                list.Add(new SavedInt { Name = name, Value = p.intValue });
            }
        }
        return list;
    }

    private static List<SavedBool> CaptureBools(UnityEngine.Object obj, string[] names)
    {
        var list = new List<SavedBool>(names.Length);
        SerializedObject so = new SerializedObject(obj);
        foreach (string name in names)
        {
            SerializedProperty p = so.FindProperty(name);
            if (p != null && p.propertyType == SerializedPropertyType.Boolean)
            {
                list.Add(new SavedBool { Name = name, Value = p.boolValue });
            }
        }
        return list;
    }

    private static List<SavedFloat> CaptureFloats(UnityEngine.Object obj, string[] names)
    {
        var list = new List<SavedFloat>(names.Length);
        SerializedObject so = new SerializedObject(obj);
        foreach (string name in names)
        {
            SerializedProperty p = so.FindProperty(name);
            if (p != null && p.propertyType == SerializedPropertyType.Float)
            {
                list.Add(new SavedFloat { Name = name, Value = p.floatValue });
            }
        }
        return list;
    }

    private static void ApplyInts(UnityEngine.Object obj, List<SavedInt> values)
    {
        SerializedObject so = new SerializedObject(obj);
        foreach (SavedInt v in values)
        {
            SerializedProperty p = so.FindProperty(v.Name);
            if (p != null && p.propertyType == SerializedPropertyType.Integer && p.intValue != v.Value)
            {
                p.intValue = v.Value;
            }
        }
        so.ApplyModifiedPropertiesWithoutUndo();
    }

    private static void ApplyBools(UnityEngine.Object obj, List<SavedBool> values)
    {
        SerializedObject so = new SerializedObject(obj);
        foreach (SavedBool v in values)
        {
            SerializedProperty p = so.FindProperty(v.Name);
            if (p != null && p.propertyType == SerializedPropertyType.Boolean && p.boolValue != v.Value)
            {
                p.boolValue = v.Value;
            }
        }
        so.ApplyModifiedPropertiesWithoutUndo();
    }

    private static void ApplyFloats(UnityEngine.Object obj, List<SavedFloat> values)
    {
        SerializedObject so = new SerializedObject(obj);
        foreach (SavedFloat v in values)
        {
            SerializedProperty p = so.FindProperty(v.Name);
            if (p != null && p.propertyType == SerializedPropertyType.Float && !Mathf.Approximately(p.floatValue, v.Value))
            {
                p.floatValue = v.Value;
            }
        }
        so.ApplyModifiedPropertiesWithoutUndo();
    }

    /// <summary>Reads an integer serialized property (e.g. `m_ColorSpace`); -1 if absent.</summary>
    private static int ReadInt(UnityEngine.Object obj, string name, int fallback)
    {
        SerializedObject so = new SerializedObject(obj);
        SerializedProperty p = so.FindProperty(name);
        return p != null && p.propertyType == SerializedPropertyType.Integer ? p.intValue : fallback;
    }
}
