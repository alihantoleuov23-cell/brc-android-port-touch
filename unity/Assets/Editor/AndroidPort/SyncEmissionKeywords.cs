// BRC Android port — Tier B1 helper.
// Keeps the per-material `_BRC_EMISSION` LOCAL shader keyword in sync with the
// material's actual `_Emission` texture binding.
//
// WHY THIS EXISTS
// ---------------
// The 8 Ambient shaders that sample `_Emission` declare
//
//     #pragma multi_compile_local _ _BRC_EMISSION
//
// and only fetch the emission texture under `#ifdef _BRC_EMISSION`.
// `multi_compile_local` (NOT `shader_feature_local`) is deliberate: it forces
// Unity to compile BOTH variants into every bundle — including
// `common_game_shaders`, which holds 0 materials and would otherwise let the
// used variant be stripped out of that bundle.
//
// The keyword must therefore be ON for every material that actually binds an
// emission texture, and OFF otherwise:
//
//   ON  -> identical output to the pre-B1 shader (texture fetch + add).
//   OFF -> skips the fetch. Mathematically identical to the old behaviour with
//          an unbound `"black"` default texture, which samples (0,0,0,1):
//            * 7 of the 8 shaders read only `.rgb`  -> adds exactly 0
//            * `Reptile/Ambient Environment Transparent` also reads `.a`
//              (`alpha = tex.a + emis.a`); its OFF path returns
//              `tex.a + 1.0`, i.e. exactly what the unbound fetch produced,
//              so the alpha NEVER changes.
//
// The script also verifies the 4 Brink Terminal emissive materials really do
// end up ON, and audits the stage scenes for inline `!u!21` Material blocks
// (which `AssetDatabase.FindAssets("t:Material")` cannot see).
//
// USAGE
// -----
//   Menu:      Tools/Android Port/Sync _BRC_EMISSION Keywords
//   Batchmode: unity -batchmode -nographics -quit -projectPath unity-project \
//                -executeMethod SyncEmissionKeywords.SyncAll \
//                -logFile logs/sync-emission-keywords.log
//
// Idempotent: a second run reports `0 modified`.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

public static class SyncEmissionKeywords
{
    /// <summary>Local shader keyword that gates the `_Emission` texture fetch.</summary>
    public const string Keyword = "_BRC_EMISSION";

    /// <summary>
    /// The exact set of shaders that declare `_Emission` + the keyword.
    /// (Reptile/Ambient Environment Decal and Reptile/Water have no
    /// `_Emission` property and must NOT appear here.)
    /// </summary>
    public static readonly string[] EmissionShaders = new[]
    {
        "Reptile/Ambient Environment",
        "Reptile/Ambient Environment Cutout",
        "Reptile/Ambient Environment No Lightmap",
        "Reptile/Ambient Environment Cutout No Lightmap",
        "Reptile/Ambient Character",
        "Reptile/Ambient Environment Glass",
        "Reptile/Ambient Environment Transparent",
        "Reptile/Ambient UV Move",
    };

    /// <summary>
    /// Brink Terminal emissive materials that must end up with the keyword ON.
    /// A missing asset or a material that lost its `_Emission` binding is a
    /// regression (dark neon / dark windows), so it is reported as an error.
    /// </summary>
    public static readonly string[] RequiredEmissiveMaterials = new[]
    {
        "Tower_Buildings05AtlasMat",
        "Tower_Buildings06AtlasMat",
        "TowerProps01_Atlas",
        "Tower_Buildings07AtlasMat",
    };

    private const int ListLimit = 20;

    /// <summary>Errors raised by the most recent run (0 == clean).</summary>
    public static int LastErrorCount { get; private set; }

    [MenuItem("Tools/Android Port/Sync _BRC_EMISSION Keywords")]
    public static void SyncMenu()
    {
        int errors = Sync();
        EditorUtility.DisplayDialog(
            "Sync _BRC_EMISSION Keywords",
            errors == 0
                ? "Done — all Ambient materials are in sync. See the Console for the summary."
                : errors + " error(s). See the Console.",
            "OK");
    }

    /// <summary>Batchmode entry point (also callable from other Editor scripts).</summary>
    public static void SyncAll()
    {
        int errors = Sync();
        if (errors > 0 && Application.isBatchMode)
        {
            Debug.LogError("[SyncEmissionKeywords] FAILED with " + errors + " error(s).");
            EditorApplication.Exit(1);
        }
    }

    private static int Sync()
    {
        int errors = 0;
        var shaderSet = new HashSet<string>(EmissionShaders, StringComparer.Ordinal);
        var requiredSet = new HashSet<string>(RequiredEmissiveMaterials, StringComparer.Ordinal);

        int scanned = 0;
        int matched = 0;
        int enabledCount = 0;
        int disabledCount = 0;
        int changed = 0;

        var enabledPaths = new List<string>();
        var perShader = new SortedDictionary<string, int[]>(StringComparer.Ordinal); // [0]=ON [1]=OFF
        var keywordMissing = new HashSet<string>(StringComparer.Ordinal);
        var requiredFound = new Dictionary<string, string>(StringComparer.Ordinal);   // name -> path
        var requiredOn = new HashSet<string>(StringComparer.Ordinal);
        var requiredNoTex = new HashSet<string>(StringComparer.Ordinal);

        string[] guids = AssetDatabase.FindAssets("t:Material");
        foreach (string guid in guids)
        {
            string path = AssetDatabase.GUIDToAssetPath(guid);
            if (string.IsNullOrEmpty(path) || !path.StartsWith("Assets/", StringComparison.Ordinal))
                continue;

            var mat = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (mat == null) continue;
            scanned++;

            Shader shader = mat.shader;
            if (shader == null) continue;
            string shaderName = shader.name;
            if (!shaderSet.Contains(shaderName)) continue;
            matched++;

            bool hasEmissionTex = mat.HasProperty("_Emission") && mat.GetTexture("_Emission") != null;

            // Resolve the LOCAL keyword. Unity 2021.3 API:
            //   LocalKeywordSpace.FindKeyword(string) -> LocalKeyword
            //   LocalKeyword.isValid                   -> bool
            // If the shader lost its `#pragma multi_compile_local`, report it
            // once per shader name.
            LocalKeyword keyword = shader.keywordSpace.FindKeyword(Keyword);
            bool declared = keyword.isValid;
            bool isOn = declared ? mat.IsKeywordEnabled(keyword) : mat.IsKeywordEnabled(Keyword);

            if (!declared)
            {
                if (keywordMissing.Add(shaderName))
                {
                    Debug.LogError("[SyncEmissionKeywords] " + shaderName +
                        " does not declare `#pragma multi_compile_local _ " + Keyword +
                        "` — cannot drive the emission variant (first seen on " + path + ").");
                }
                errors++;
            }
            else if (isOn != hasEmissionTex)
            {
                mat.SetKeyword(keyword, hasEmissionTex);
                EditorUtility.SetDirty(mat);
                changed++;
                isOn = hasEmissionTex;
            }

            if (isOn)
            {
                enabledCount++;
                enabledPaths.Add(path);
            }
            else
            {
                disabledCount++;
            }

            int[] counts;
            if (!perShader.TryGetValue(shaderName, out counts))
            {
                counts = new int[2];
                perShader.Add(shaderName, counts);
            }
            counts[isOn ? 0 : 1]++;

            string baseName = Path.GetFileNameWithoutExtension(path);
            if (requiredSet.Contains(baseName))
            {
                requiredFound[baseName] = path;
                if (hasEmissionTex) requiredOn.Add(baseName);
                else requiredNoTex.Add(baseName);
            }
        }

        AssetDatabase.SaveAssets();

        // ---------------------------------------------------------------- summary
        Debug.Log("[SyncEmissionKeywords] Scanned " + scanned + " materials: " + matched +
                  " Ambient materials -> " + enabledCount + " " + Keyword + " ON, " +
                  disabledCount + " OFF (" + changed + " modified).");

        for (int i = 0; i < Mathf.Min(ListLimit, enabledPaths.Count); i++)
            Debug.Log("[SyncEmissionKeywords]   ON  " + enabledPaths[i]);
        if (enabledPaths.Count > ListLimit)
            Debug.Log("[SyncEmissionKeywords]   ... and " + (enabledPaths.Count - ListLimit) + " more ON.");

        foreach (KeyValuePair<string, int[]> kv in perShader)
        {
            Debug.Log("[SyncEmissionKeywords]   " + kv.Key + ": ON=" + kv.Value[0] +
                      " OFF=" + kv.Value[1]);
            if (kv.Value[0] + kv.Value[1] == 0)
                Debug.LogWarning("[SyncEmissionKeywords]   (no materials found for " + kv.Key + ")");
        }

        // ------------------------------------------- Brink Terminal emissive gate
        foreach (string required in RequiredEmissiveMaterials)
        {
            string path;
            if (!requiredFound.TryGetValue(required, out path))
            {
                Debug.LogError("[SyncEmissionKeywords] EXPECTED EMISSIVE MATERIAL MISSING: '" +
                               required + "' (no Material asset with that file name was found " +
                               "under Assets/).");
                errors++;
            }
            else if (requiredNoTex.Contains(required))
            {
                Debug.LogError("[SyncEmissionKeywords] '" + required +
                               "' has NO `_Emission` texture bound (" + path +
                               ") — expected an emissive Brink Terminal material.");
                errors++;
            }
            else if (!requiredOn.Contains(required))
            {
                Debug.LogError("[SyncEmissionKeywords] '" + required + "' (" + path +
                               ") did NOT get " + Keyword + " enabled.");
                errors++;
            }
            else
            {
                Debug.Log("[SyncEmissionKeywords]   verified emissive ON: " + required + "  (" + path + ")");
            }
        }

        errors += AuditInlineMaterials();

        if (errors == 0)
            Debug.Log("[SyncEmissionKeywords] OK — " + matched + " Ambient materials in sync, 0 errors.");
        else
            Debug.LogError("[SyncEmissionKeywords] " + errors + " error(s) — see above.");

        LastErrorCount = errors;
        return errors;
    }

    /// <summary>
    /// `AssetDatabase.FindAssets("t:Material")` only sees .mat assets. A scene
    /// (or prefab) can also carry an inline `!u!21` Material block, which this
    /// script cannot touch — so audit the stage scenes and warn if any exist.
    /// </summary>
    private static int AuditInlineMaterials()
    {
        string[] sceneFiles;
        try
        {
            var stages = Directory.Exists("Assets/Stages")
                ? Directory.GetFiles("Assets/Stages", "*.unity", SearchOption.AllDirectories)
                : new string[0];
            var scenes = Directory.Exists("Assets/GameManagement/Scenes")
                ? Directory.GetFiles("Assets/GameManagement/Scenes", "*.unity", SearchOption.AllDirectories)
                : new string[0];
            sceneFiles = stages.Concat(scenes).ToArray();
        }
        catch (Exception e)
        {
            Debug.LogWarning("[SyncEmissionKeywords] inline-material audit skipped: " + e.Message);
            return 0;
        }

        int inlineBlocks = 0;
        int inlineWithEmission = 0;
        var filesWithInline = new List<string>();

        foreach (string file in sceneFiles)
        {
            int blocks = 0;
            bool hasEmissionProp = false;
            try
            {
                foreach (string line in File.ReadLines(file))
                {
                    if (line.StartsWith("--- !u!21 ", StringComparison.Ordinal))
                    {
                        blocks++;
                    }
                    else if (blocks > 0 &&
                             line.TrimStart().StartsWith("_Emission:", StringComparison.Ordinal))
                    {
                        hasEmissionProp = true;
                    }
                }
            }
            catch (Exception e)
            {
                Debug.LogWarning("[SyncEmissionKeywords] could not read " + file + ": " + e.Message);
                continue;
            }

            if (blocks > 0)
            {
                inlineBlocks += blocks;
                filesWithInline.Add(file);
                if (hasEmissionProp) inlineWithEmission++;
            }
        }

        Debug.Log("[SyncEmissionKeywords] Inline-material audit: scanned " + sceneFiles.Length +
                  " scene file(s), " + inlineBlocks + " inline !u!21 Material block(s) in " +
                  filesWithInline.Count + " file(s), " + inlineWithEmission +
                  " of those declare `_Emission`.");

        if (inlineBlocks == 0)
        {
            Debug.Log("[SyncEmissionKeywords]   -> FindAssets(\"t:Material\") covers 100% of materials.");
            return 0;
        }

        foreach (string f in filesWithInline.Take(ListLimit))
            Debug.LogWarning("[SyncEmissionKeywords]   inline material in: " + f);
        Debug.LogWarning("[SyncEmissionKeywords] " + inlineBlocks +
                         " inline scene material(s) exist — they are NOT covered by " +
                         "AssetDatabase.FindAssets(\"t:Material\") and need a manual keyword check.");
        return inlineBlocks;
    }
}
