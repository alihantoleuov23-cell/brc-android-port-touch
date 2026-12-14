// BRC Android port: EasyDecal decal-mesh template readability restore + guard.
//
// WHY THIS EXISTS
// ---------------
// EasyDecal writes sprayed designs / graffiti indicators into its 0-vertex
// `Decal Mesh*.asset` template meshes at runtime (`DynamicMesh.CopyGeometryData`
// -> Mesh.Clear + SetVertices/SetTriangles). Pass 5 T3.2 flipped
// `m_IsReadable: 0` on all 818 templates across the 8 stages (downhill 126,
// hideout 50, mall 118, osaka 160, prelude 16, pyramid 132, square 94,
// tower 122) as part of the broad readability sweep. A non-readable mesh
// refuses the runtime vertex upload, so EVERY graffiti indicator and sprayed
// design renders invisible.
//
// WHAT IT DOES
// ------------
// * `Restore()` — menu BRC/Android/Restore EasyDecal Mesh Readability, or
//   batchmode:
//     unity -batchmode -nographics -quit -projectPath unity-project \
//       -buildTarget Android -executeMethod EasyDecalMeshReadability.Restore \
//       -logFile logs/easydecal-restore.log
//   Discovers `Assets/AssetBundles/*/Mesh/Decal Mesh*.asset` on disk, loads
//   each as a `Mesh`, sets `m_IsReadable` to true through `SerializedObject`,
//   then `AssetDatabase.SaveAssets()` + `Refresh()`. Afterwards it re-reads
//   every template FILE FROM DISK and throws `BuildFailedException`
//   (batchmode) if fewer than 818 templates exist or any template is still
//   `m_IsReadable: 0`.
//   Fallback: if the serialized property is unavailable on a loaded mesh, or
//   Unity's save leaves a file unreadable, the YAML line is flipped in place
//   and the asset reimported (same path / GUID, text-only edit).
// * `Validate(bool logOnly = false)` — menu BRC/Android/Validate EasyDecal
//   Mesh Readability, and the bundle-rebuild preflight guard. Fast,
//   batchmode-safe ON-DISK check (deliberately no AssetDatabase index
//   dependency, which can be stale after an externally-edited YAML): every
//   `Assets/AssetBundles/*/Mesh/Decal Mesh*.asset` file must exist, the total
//   must be >= 818, every file must contain `m_IsReadable: 1` and none may
//   contain `m_IsReadable: 0`. `BuildAndroidAssetBundles.RebuildAllExplicit()`
//   calls it right after `GuardScenesUnmarkedOnDisk()` and aborts the rebuild
//   on failure.
//
// BOUNDARIES
// ----------
// * Only `Decal Mesh*.asset` files under `Assets/AssetBundles/*/Mesh/` are
//   read or written. `.meta` files are NEVER opened, so GUIDs / importers /
//   bundle assignments are untouched. No scene or shader `.meta` is touched.
using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEngine;

public static class EasyDecalMeshReadability
{
    // 818 templates shipped by the Windows depot (126 downhill, 50 hideout,
    // 118 mall, 160 osaka, 16 prelude, 132 pyramid, 94 square, 122 tower).
    public const int ExpectedTemplateCount = 818;

    private const string AssetBundlesRoot = "Assets/AssetBundles";
    private const string FilePattern = "Decal Mesh*.asset";
    private const string MeshFolderSegment = "/Mesh/";
    private const string ReadableLinePrefix = "m_IsReadable:";
    private const string ReadableZero = "m_IsReadable: 0";
    private const string ReadableOne = "m_IsReadable: 1";

    // ------------------------------------------------------------------ menu

    [MenuItem("BRC/Android/Restore EasyDecal Mesh Readability")]
    public static void Restore()
    {
        List<string> paths = DiscoverTemplatePaths();
        string stageSummary = SummarizeStages(paths);

        // AssetDatabase cross-check: every on-disk template should also be
        // visible to the importer index. This is a reporting cross-check, not
        // the gate — LoadAssetAtPath below imports on demand for files the
        // index has not seen yet (e.g. after an out-of-Editor checkout).
        List<string> dbPaths = DiscoverAssetDatabaseTemplatePaths();
        var dbSet = new HashSet<string>(dbPaths, StringComparer.Ordinal);
        var missingFromIndex = new List<string>();
        foreach (string p in paths)
        {
            if (!dbSet.Contains(p))
                missingFromIndex.Add(p);
        }

        Debug.Log($"[BRC/Android] EasyDecal restore: {paths.Count} on-disk 'Decal Mesh*.asset' " +
            $"template(s) under {AssetBundlesRoot}/*{MeshFolderSegment} " +
            $"(AssetDatabase index: {dbPaths.Count}; missing from index: {missingFromIndex.Count}). " +
            $"Per-stage: {stageSummary}.");
        if (missingFromIndex.Count > 0)
        {
            for (int i = 0; i < missingFromIndex.Count && i < 10; i++)
                Debug.LogWarning("[BRC/Android] EasyDecal restore: not yet in AssetDatabase index: " + missingFromIndex[i]);
            if (missingFromIndex.Count > 10)
                Debug.LogWarning($"[BRC/Android] EasyDecal restore: ... and {missingFromIndex.Count - 10} more not in the index.");
        }

        int alreadyReadable = 0;
        int flipped = 0;
        int propertyMissing = 0;
        int loadFailures = 0;
        var loadFailurePaths = new List<string>();

        foreach (string relPath in paths)
        {
            Mesh mesh = null;
            try
            {
                mesh = AssetDatabase.LoadAssetAtPath<Mesh>(relPath);
            }
            catch (Exception e)
            {
                Debug.LogWarning($"[BRC/Android] EasyDecal restore: LoadAssetAtPath threw for {relPath}: {e.Message}");
            }
            if (mesh == null)
            {
                loadFailures++;
                loadFailurePaths.Add(relPath);
                continue;
            }

            bool hasProperty = false;
            bool isReadable = false;
            try
            {
                var serialized = new SerializedObject(mesh);
                SerializedProperty readable = serialized.FindProperty("m_IsReadable");
                hasProperty = readable != null;
                if (hasProperty)
                {
                    isReadable = readable.boolValue;
                    if (!isReadable)
                    {
                        readable.boolValue = true;
                        serialized.ApplyModifiedPropertiesWithoutUndo();
                        EditorUtility.SetDirty(mesh);
                        flipped++;
                    }
                }
            }
            catch (Exception e)
            {
                Debug.LogWarning($"[BRC/Android] EasyDecal restore: SerializedObject path failed for {relPath} " +
                    $"(will use the YAML fallback): {e.Message}");
                hasProperty = false;
            }

            if (!hasProperty)
            {
                propertyMissing++;
                continue;
            }
            if (isReadable)
                alreadyReadable++;
        }

        AssetDatabase.SaveAssets();
        AssetDatabase.Refresh();

        // Authoritative verification: re-read the YAML on disk (not the
        // in-memory AssetDatabase state, which can lie in batchmode).
        int missingOnDisk;
        List<string> stillUnreadable = VerifyReadableOnDisk(paths, out missingOnDisk);

        // Fallback for anything Unity's save did not persist: flip the YAML
        // line in place (same path / GUID / importer) and reimport.
        int yamlFallbacks = 0;
        if (stillUnreadable.Count > 0)
        {
            var reimport = new List<string>();
            foreach (string relPath in stillUnreadable)
            {
                string abs = AbsolutePath(relPath);
                if (!File.Exists(abs))
                    continue;
                try
                {
                    string text = File.ReadAllText(abs);
                    if (text.IndexOf(ReadableZero, StringComparison.Ordinal) < 0)
                        continue;
                    File.WriteAllText(abs, text.Replace(ReadableZero, ReadableOne));
                    reimport.Add(relPath);
                    yamlFallbacks++;
                }
                catch (Exception e)
                {
                    Debug.LogError($"[BRC/Android] EasyDecal restore: YAML fallback failed for {relPath}: {e.Message}");
                }
            }
            foreach (string relPath in reimport)
            {
                try
                {
                    AssetDatabase.ImportAsset(relPath,
                        ImportAssetOptions.ForceUpdate | ImportAssetOptions.ForceSynchronousImport);
                }
                catch (Exception e)
                {
                    Debug.LogError($"[BRC/Android] EasyDecal restore: reimport failed for {relPath}: {e.Message}");
                }
            }
            AssetDatabase.SaveAssets();
            AssetDatabase.Refresh();
            stillUnreadable = VerifyReadableOnDisk(paths, out missingOnDisk);
        }

        int verifiedReadable = paths.Count - stillUnreadable.Count - missingOnDisk;

        Debug.Log($"[BRC/Android] EasyDecal restore summary: total={paths.Count} " +
            $"(expected>={ExpectedTemplateCount}), flipped={flipped}, alreadyReadable={alreadyReadable}, " +
            $"yamlFallbacks={yamlFallbacks}, verifiedReadable={verifiedReadable}, " +
            $"stillUnreadable={stillUnreadable.Count}, missingOnDisk={missingOnDisk}, " +
            $"loadFailures={loadFailures}, serializedPropertyMissing={propertyMissing}, " +
            $"assetDatabaseIndexed={dbPaths.Count}.");

        if (paths.Count < ExpectedTemplateCount || stillUnreadable.Count > 0 || missingOnDisk > 0)
        {
            for (int i = 0; i < stillUnreadable.Count; i++)
                Debug.LogError("[BRC/Android] EasyDecal restore: still NOT readable: " + stillUnreadable[i]);
            for (int i = 0; i < loadFailurePaths.Count; i++)
                Debug.LogWarning("[BRC/Android] EasyDecal restore: could not load as Mesh: " + loadFailurePaths[i]);
            if (paths.Count < ExpectedTemplateCount)
                Debug.LogError($"[BRC/Android] EasyDecal restore: found only {paths.Count} 'Decal Mesh*.asset' " +
                    $"template(s) under {AssetBundlesRoot}/*{MeshFolderSegment} (expected {ExpectedTemplateCount}).");
            if (missingOnDisk > 0)
                Debug.LogError($"[BRC/Android] EasyDecal restore: {missingOnDisk} template file(s) disappeared from disk.");
            FailRestore("EasyDecal readability restore FAILED (see errors above).");
            return;
        }

        Debug.Log($"[BRC/Android] EasyDecal restore PASSED: {verifiedReadable}/{paths.Count} " +
            "Decal Mesh templates readable.");
    }

    // Menu wrapper: Unity MenuItem reflection only invokes PARAMETERLESS
    // static methods, so the menu entry delegates to the batchmode-callable
    // Validate(bool) overload.
    [MenuItem("BRC/Android/Validate EasyDecal Mesh Readability")]
    public static void ValidateMenu()
    {
        Validate();
    }

    /// <summary>
    /// Fast, batchmode-safe ON-DISK readability guard (no AssetDatabase index
    /// dependency). Returns false (and logs every offending path) unless at
    /// least <see cref="ExpectedTemplateCount"/> `Decal Mesh*.asset` templates
    /// exist under `Assets/AssetBundles/*/Mesh/`, EVERY one contains
    /// `m_IsReadable: 1` and NONE contains `m_IsReadable: 0`.
    /// </summary>
    public static bool Validate(bool logOnly = false)
    {
        List<string> paths = DiscoverTemplatePaths();
        var unreadable = new List<string>();
        var missing = new List<string>();

        foreach (string relPath in paths)
        {
            string abs = AbsolutePath(relPath);
            if (!File.Exists(abs))
            {
                missing.Add(relPath);
                continue;
            }
            try
            {
                bool flagFound;
                if (!IsReadableOnDisk(abs, out flagFound) || !flagFound)
                    unreadable.Add(relPath);
            }
            catch (Exception e)
            {
                unreadable.Add(relPath);
                Debug.LogError($"[BRC/Android] EasyDecal guard: cannot read {relPath}: {e.Message}");
            }
        }

        int readable = paths.Count - unreadable.Count - missing.Count;
        bool passed = paths.Count >= ExpectedTemplateCount && unreadable.Count == 0 && missing.Count == 0;

        if (passed)
        {
            Debug.Log($"[BRC/Android] EasyDecal readability guard PASSED: {paths.Count}/{paths.Count} " +
                "Decal Mesh templates readable.");
            return true;
        }

        string summary = $"[BRC/Android] EasyDecal readability guard FAILED: {readable}/{paths.Count} " +
            $"Decal Mesh templates readable ({unreadable.Count} unreadable, {missing.Count} missing; " +
            $"expected >= {ExpectedTemplateCount} templates, all m_IsReadable: 1). " +
            $"Per-stage: {SummarizeStages(paths)}.";
        if (logOnly)
            Debug.LogWarning(summary);
        else
            Debug.LogError(summary);

        foreach (string p in unreadable)
        {
            if (logOnly)
                Debug.LogWarning("[BRC/Android] EasyDecal guard: not readable (m_IsReadable is not 1): " + p);
            else
                Debug.LogError("[BRC/Android] EasyDecal guard: not readable (m_IsReadable is not 1): " + p);
        }
        foreach (string p in missing)
        {
            if (logOnly)
                Debug.LogWarning("[BRC/Android] EasyDecal guard: missing on disk: " + p);
            else
                Debug.LogError("[BRC/Android] EasyDecal guard: missing on disk: " + p);
        }
        return false;
    }

    // ------------------------------------------------------------- discovery

    /// <summary>
    /// All `Decal Mesh*.asset` files under `Assets/AssetBundles/*/Mesh/`,
    /// project-relative, Ordinal-sorted. Pure disk walk (no AssetDatabase).
    /// </summary>
    private static List<string> DiscoverTemplatePaths()
    {
        var result = new List<string>();
        string root = Path.Combine(Application.dataPath, "AssetBundles");
        if (!Directory.Exists(root))
            return result;

        foreach (string abs in Directory.GetFiles(root, FilePattern, SearchOption.AllDirectories))
        {
            string norm = abs.Replace('\\', '/');
            int idx = norm.IndexOf("Assets/AssetBundles/", StringComparison.Ordinal);
            if (idx < 0)
                continue;
            string rel = norm.Substring(idx);
            if (rel.IndexOf(MeshFolderSegment, StringComparison.Ordinal) < 0)
                continue; // task scope: only the per-stage Mesh/ templates
            result.Add(rel);
        }
        result.Sort(StringComparer.Ordinal);
        return result;
    }

    /// <summary>AssetDatabase-side cross-check of the same template set.</summary>
    private static List<string> DiscoverAssetDatabaseTemplatePaths()
    {
        var set = new HashSet<string>(StringComparer.Ordinal);
        string[] guids = AssetDatabase.FindAssets("t:Mesh", new[] { AssetBundlesRoot });
        foreach (string guid in guids)
        {
            string path = AssetDatabase.GUIDToAssetPath(guid);
            if (string.IsNullOrEmpty(path))
                continue;
            string norm = path.Replace('\\', '/');
            string file = Path.GetFileName(norm);
            if (!file.StartsWith("Decal Mesh", StringComparison.Ordinal))
                continue;
            if (!file.EndsWith(".asset", StringComparison.OrdinalIgnoreCase))
                continue;
            if (norm.IndexOf(MeshFolderSegment, StringComparison.Ordinal) < 0)
                continue;
            set.Add(norm);
        }
        var result = new List<string>(set);
        result.Sort(StringComparer.Ordinal);
        return result;
    }

    // ---------------------------------------------------------------- helpers

    private static string ProjectRoot
    {
        get { return Path.GetDirectoryName(Application.dataPath); }
    }

    private static string AbsolutePath(string projectRelativePath)
    {
        return Path.Combine(ProjectRoot, projectRelativePath);
    }

    /// <summary>
    /// Reads the first `m_IsReadable:` line of a mesh YAML file.
    /// <paramref name="flagFound"/> reports whether the line exists at all;
    /// returns whether its value is exactly 1.
    /// </summary>
    private static bool IsReadableOnDisk(string absPath, out bool flagFound)
    {
        flagFound = false;
        foreach (string line in File.ReadLines(absPath))
        {
            string t = line.Trim();
            if (!t.StartsWith(ReadableLinePrefix, StringComparison.Ordinal))
                continue;
            flagFound = true;
            return string.Equals(t, ReadableOne, StringComparison.Ordinal);
        }
        return false;
    }

    /// <summary>
    /// Re-reads every template from disk. Returns the still-unreadable paths
    /// and counts files that vanished from disk in <paramref name="missingOnDisk"/>.
    /// </summary>
    private static List<string> VerifyReadableOnDisk(List<string> paths, out int missingOnDisk)
    {
        missingOnDisk = 0;
        var unreadable = new List<string>();
        foreach (string relPath in paths)
        {
            string abs = AbsolutePath(relPath);
            if (!File.Exists(abs))
            {
                missingOnDisk++;
                continue;
            }
            bool flagFound;
            bool readable;
            try
            {
                readable = IsReadableOnDisk(abs, out flagFound);
            }
            catch (Exception e)
            {
                Debug.LogError($"[BRC/Android] EasyDecal restore: cannot read {relPath}: {e.Message}");
                unreadable.Add(relPath);
                continue;
            }
            if (!flagFound || !readable)
                unreadable.Add(relPath);
        }
        return unreadable;
    }

    private static string SummarizeStages(List<string> paths)
    {
        var counts = new SortedDictionary<string, int>(StringComparer.Ordinal);
        foreach (string relPath in paths)
        {
            string[] parts = relPath.Split('/');
            if (parts.Length < 4)
                continue;
            string stage = parts[2];
            int existing;
            counts.TryGetValue(stage, out existing);
            counts[stage] = existing + 1;
        }
        var sb = new System.Text.StringBuilder();
        foreach (var kv in counts)
        {
            if (sb.Length > 0)
                sb.Append(", ");
            sb.Append(kv.Key).Append('=').Append(kv.Value);
        }
        return sb.Length == 0 ? "(none)" : sb.ToString();
    }

    // Fails the restore. Batchmode throws BuildFailedException so Unity exits
    // non-zero (CI / gate signal); the interactive Editor only logs.
    private static void FailRestore(string message)
    {
        Debug.LogError(message);
        if (Application.isBatchMode)
            throw new UnityEditor.Build.BuildFailedException(message);
    }
}
