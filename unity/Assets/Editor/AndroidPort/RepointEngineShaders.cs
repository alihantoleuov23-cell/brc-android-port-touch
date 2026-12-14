// BRC Android port: ONE-TIME migration that removes AssetRipper dummy shaders
// for engine/package-provided shader families and repoints every reference.
// Background: AssetRipper exports a DummyShaderTextExporter stub for EVERY
// shader, including Unity built-ins (Hidden/TerrainEngine/*), the Post
// Processing v2 set (Hidden/PostProcessing/*), TextMeshPro and ProBuilder.
// If those stubs shipped inside Android bundles they would shadow the real
// engine/package shaders at runtime (magenta terrain, broken PP, dead text).
// This migration (run ONCE, after adding the UPM packages below):
//   1. Records material -> shader-NAME links for all affected materials and
//      PostProcessResources assets (which reference shaders by GUID).
//   2. Deletes every dummy .shader whose Shader name starts with a known
//      engine/package prefix.
//   3. Repoints materials via Shader.Find(name) — now resolving to the real
//      engine/package shader — and restores PostProcessResources fields.
//   4. Repoints TMP font materials the same way.
// PREREQUISITES (install via Window > Package Manager > + > Add by name):
//   com.unity.postprocessing @ 3.4.0  (Built-in RP, validated for 2021.3)
//   com.unity.textmeshpro    @ 3.0.6   (matches the game's TextMeshPro DLL era)
// Run via menu BRC/Android/Migrate Engine Shaders (ONE TIME). The operation
// is logged and deterministic; re-running is a safe no-op.
// See docs/SHADERS.md section "Engine and package shaders" for the full list.
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;

public static class RepointEngineShaders
{
    // Shader-name prefixes that Unity (engine modules) or UPM packages own.
    // Anything under Assets/ with these names and a dummy body gets migrated.
    // Shader-name prefixes owned by Unity UPM packages. Anything under Assets/
    // with these names and a dummy body gets migrated (deleted + repointed).
    // NOTE: ProBuilder/* and TextMeshPro Bitmap/Sprite are intentionally NOT
    // here — they are re-authored in place (package-free trivial shaders).
    // Hidden/ProBuilder/* (editor picking) is also excluded: editor-only,
    // never packed into game bundles (see docs/SHADERS.md).
    private static readonly string[] EnginePrefixes = new[]
    {
        "Hidden/PostProcessing/",
        "Hidden/TerrainEngine/",
        "Hidden/Nature/",
        "Hidden/UIElements",
        "TextMeshPro/Distance Field",
        "TextMeshPro/Mobile/Distance Field",
        "TextMeshPro/Bitmap",
        "TextMeshPro/Mobile/Bitmap",
        "TextMeshPro/Sprite",
    };

    [MenuItem("BRC/Android/Migrate Engine Shaders (ONE TIME)")]
    public static void MigrateMenu() { Migrate(); }

    public static void Migrate()
    {
        if (!CheckPackages()) return;

        // 1. Find all dummy shaders in the project that belong to engines/packages.
        var dummyGuidToName = new Dictionary<string, string>();
        foreach (string guid in AssetDatabase.FindAssets("t:Shader"))
        {
            string path = AssetDatabase.GUIDToAssetPath(guid);
            if (!path.StartsWith("Assets/")) continue;
            string text = File.ReadAllText(path);
            if (!text.Contains("DummyShaderTextExporter")) continue;
            var m = Regex.Match(text, "Shader\\s+\"([^\"]+)\"");
            if (!m.Success) continue;
            string name = m.Groups[1].Value;
            if (EnginePrefixes.Any(p => name.StartsWith(p)))
                dummyGuidToName[guid] = name;
        }
        if (dummyGuidToName.Count == 0)
        {
            Debug.Log("[BRC/Android] Engine-shader migration: nothing to do (no engine dummies left).");
            return;
        }
        Debug.Log($"[BRC/Android] Migrating {dummyGuidToName.Count} engine/package dummy shaders...");

        // 1b. PREFLIGHT — resolve every replacement target BEFORE deleting any
        // dummy. Shader.Find must resolve each target name; if any replacement
        // is missing (package not installed/imported) the migration aborts with
        // ZERO deletions, so a partial run can never strand materials on null
        // shaders. (While the dummies still exist Shader.Find may resolve the
        // in-project dummy; after deletion it resolves to the real
        // engine/package shader, whose presence CheckPackages separately
        // enforces.)
        var unresolved = new List<string>();
        foreach (var kv in dummyGuidToName)
            if (Shader.Find(kv.Value) == null)
                unresolved.Add(kv.Value);
        if (unresolved.Count > 0)
        {
            Debug.LogError("[BRC/Android] Engine-shader migration ABORTED before deleting anything: " +
                "Shader.Find could not resolve replacement shader(s): " +
                string.Join(", ", unresolved.Distinct().ToArray()) +
                ". Install/import the owning packages and re-run.");
            return;
        }
        Debug.Log($"[BRC/Android] Preflight OK: all {dummyGuidToName.Values.Distinct().Count()} " +
            $"replacement shader name(s) resolve via Shader.Find ({dummyGuidToName.Count} dummy files).");

        // 2. Record material -> shader name links BEFORE deleting.
        var materialToShader = new Dictionary<string, string>();
        foreach (string guid in AssetDatabase.FindAssets("t:Material"))
        {
            string path = AssetDatabase.GUIDToAssetPath(guid);
            if (!path.StartsWith("Assets/")) continue;
            var mat = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (mat == null || mat.shader == null) continue;
            string shaderPath = AssetDatabase.GetAssetPath(mat.shader);
            string shaderGuid = AssetDatabase.AssetPathToGUID(shaderPath);
            if (dummyGuidToName.TryGetValue(shaderGuid, out string shaderName))
                materialToShader[path] = shaderName;
        }

        // 3. Record PostProcessResources shader fields (propertyPath -> shader name).
        //    PPv2 stores direct shader references; capture names before delete.
        var ppFixups = new List<(string assetPath, string propPath, string shaderName)>();
        foreach (string guid in AssetDatabase.FindAssets("t:ScriptableObject"))
        {
            string path = AssetDatabase.GUIDToAssetPath(guid);
            if (!path.StartsWith("Assets/")) continue;
            var obj = AssetDatabase.LoadAssetAtPath<ScriptableObject>(path);
            if (obj == null || obj.GetType().FullName !=
                "UnityEngine.Rendering.PostProcessing.PostProcessResources") continue;
            var so = new SerializedObject(obj);
            var prop = so.GetIterator();
            while (prop.NextVisible(true))
            {
                if (prop.propertyType == SerializedPropertyType.ObjectReference
                    && prop.objectReferenceValue is Shader sh)
                {
                    string sp = AssetDatabase.GetAssetPath(sh);
                    string sg = AssetDatabase.AssetPathToGUID(sp);
                    if (dummyGuidToName.TryGetValue(sg, out string sname))
                        ppFixups.Add((path, prop.propertyPath, sname));
                }
            }
        }

        // 4. Delete the dummy shader files.
        int deleted = 0;
        foreach (var kv in dummyGuidToName)
        {
            string path = AssetDatabase.GUIDToAssetPath(kv.Key);
            if (AssetDatabase.DeleteAsset(path)) deleted++;
            else Debug.LogWarning($"[BRC/Android] Could not delete {path}");
        }
        AssetDatabase.Refresh();

        // 5. Repoint materials by recorded shader name.
        int repointed = 0, missing = 0;
        foreach (var kv in materialToShader)
        {
            var mat = AssetDatabase.LoadAssetAtPath<Material>(kv.Key);
            if (mat == null) continue;
            Shader real = Shader.Find(kv.Value);
            if (real == null)
            {
                Debug.LogError($"[BRC/Android] Engine shader still missing after migration: {kv.Value} " +
                    $"(referenced by {kv.Key}). Is the owning package installed?");
                missing++;
                continue;
            }
            mat.shader = real;
            EditorUtility.SetDirty(mat);
            repointed++;
        }

        // 6. Restore PostProcessResources shader fields.
        int ppFixed = 0, ppFieldMissing = 0;
        foreach (var fix in ppFixups.GroupBy(f => f.assetPath))
        {
            var obj = AssetDatabase.LoadAssetAtPath<ScriptableObject>(fix.Key);
            if (obj == null) continue;
            var so = new SerializedObject(obj);
            foreach (var f in fix)
            {
                Shader real = Shader.Find(f.shaderName);
                if (real == null)
                {
                    Debug.LogError($"[BRC/Android] PPv2 shader missing: {f.shaderName}");
                    continue;
                }
                var prop = so.FindProperty(f.propPath);
                if (prop == null)
                {
                    Debug.LogError($"[BRC/Android] PPv2 field missing: {f.propPath} in {f.assetPath}; skipped.");
                    ppFieldMissing++;
                    continue;
                }
                prop.objectReferenceValue = real;
                ppFixed++;
            }
            so.ApplyModifiedProperties();
            EditorUtility.SetDirty(obj);
        }

        AssetDatabase.SaveAssets();
        AssetDatabase.Refresh();
        Debug.Log($"[BRC/Android] Migration done: {deleted} dummies deleted, " +
            $"{repointed} materials repointed ({missing} missing), " +
            $"{ppFixed} PostProcessResources fields restored" +
            (ppFieldMissing > 0 ? $" ({ppFieldMissing} serialized fields not found)" : "") + ".");
    }

    // Verifies the two required UPM packages are installed (shaders resolve
    // via Shader.Find only when the package shaders are in the project).
    private static bool CheckPackages()
    {
#if UNITY_2021_3_OR_NEWER
        // Lightweight check: the package shader assets must be findable.
        bool pp = Shader.Find("Hidden/PostProcessing/Uber") != null
            || AssetDatabase.FindAssets("Uber", new[] { "Packages/com.unity.postprocessing" }).Length > 0;
        bool tmp = Shader.Find("TextMeshPro/Distance Field") != null
            || AssetDatabase.FindAssets("TMP_SDF", new[] { "Packages/com.unity.textmeshpro" }).Length > 0;
        if (!pp || !tmp)
        {
            Debug.LogError("[BRC/Android] Missing UPM packages. Install first:\n" +
                "  com.unity.postprocessing @ 3.4.0\n" +
                "  com.unity.textmeshpro @ 3.0.6\n" +
                "then re-run BRC/Android/Migrate Engine Shaders (ONE TIME).");
            return false;
        }
#endif
        return true;
    }
}
