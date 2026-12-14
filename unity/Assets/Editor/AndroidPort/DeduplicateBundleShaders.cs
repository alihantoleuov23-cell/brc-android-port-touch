// BRC Android port — Pass 8 / P8-02: deduplicate the AssetRipper-exported
// duplicate `.shader` copies onto ONE canonical asset per shader name, all of
// them inside `Assets/AssetBundles/common_game_shaders/Shader/`.
//
// WHY THIS EXISTS
// ---------------
// AssetRipper re-exported every shader once per depot bundle that embedded it:
// 161 `.shader` files for 48 distinct `Shader "…"` names (e.g.
// `Reptile/Ambient Environment` existed 13x with 13 DIFFERENT GUIDs, one per
// bundle folder). Each copy was explicitly assigned to its own bundle
// (`assetBundleName:` in the `.shader.meta`), so every bundle that merely
// referenced a shader got its own private copy: 51 of the 86 bundles shipped
// Shader objects, and Unity compiled/serialized the same program blobs over and
// over. Worse, GUID identity is what the runtime keys on:
//
//   * `common_game_shaders/BRCGameplayShaders.shadervariants` resolved
//     **0 of 22** shaders to `common_game_shaders` — each entry pointed at
//     whichever per-bundle duplicate Unity happened to index, injecting five
//     cross-bundle dependencies (`characters`, `city_assets`, `common_assets`,
//     `finalboss_assets`, `hideout_assets`) into the shader bundle. Those
//     bundles call `AssetBundle.Unload(true)` on stage transitions, so the
//     "shader bundle" could be left holding references to unloaded assets.
//   * PSO warm-up could warm a variant set that did not match the program that
//     the stage bundles actually bound.
//
// After this pass exactly 48 `.shader` files remain, all under
// `common_game_shaders/Shader/`, each with the canonical GUID that every `.mat`
// / `.prefab` / `.unity` / `.shadervariants` reference in the project points at.
//
// WHAT IT TOUCHES (and what it deliberately does NOT)
// ---------------------------------------------------
//   * `.shader` + `.shader.meta` under `Assets/AssetBundles/**` — the
//     duplicates are deleted, and a shader that only existed in a single
//     non-canonical bundle is MOVED into `common_game_shaders/Shader/` with
//     `AssetDatabase.MoveAsset`, which preserves its `.meta` GUID exactly (so
//     zero references to a unique shader break).
//   * Reference REWRITES are pure GUID substitutions
//     (`guid: <duplicate>` -> `guid: <canonical>`) applied to every text asset
//     that can serialize a Shader reference, inside `Assets/` **and**
//     `ProjectSettings/`: `.mat`, `.prefab`, `.unity` (scenes carry inline
//     `!u!21` Material blocks and MonoBehaviour `Shader` fields such as
//     `SunFlareGPU.sunFlareReplacementShader`), `.asset` (ShaderVariantCollection
//     and other ScriptableObjects), `.shadervariants`, `.controller`,
//     `.renderTexture`, `.lighting`, `.playable`, `.mixer`, `.anim`.
//     Because duplicate and canonical bodies are verified byte-identical first,
//     the substitution is semantically a no-op.
//   * `Assets/Shaders/UPM/**` is NEVER modified and NEVER moved: those upstream
//     TMP / PPv2 mirrors are shared with `Assets/Resources/` (the TMP font
//     materials and `TMP Settings.asset` reference them by GUID) and with the
//     package defaults. Bundle materials that point at them are reported by
//     `VerifyCanonicalShaders()` as an intentional, allowed exception.
//   * Unity built-in shaders (`guid: 0000000000000000f000000000000000`) are
//     never touched.
//
// USAGE
// -----
//   Menu:      BRC/Android/Deduplicate & Verify Bundle Shaders
//   Verify:    BRC/Android/Verify Canonical Bundle Shaders
//   Batchmode: unity -batchmode -nographics -quit -projectPath unity-project \
//                -executeMethod DeduplicateBundleShaders.DeduplicateAndVerify \
//                -logFile logs/dedupe-bundle-shaders.log
//
// Idempotent: on a already-deduplicated project `Deduplicate()` reports
// `0 promoted, 0 deleted, 0 files rewritten` and `VerifyCanonicalShaders()`
// passes. Safe to re-run after a new bundle export.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;

public static class DeduplicateBundleShaders
{
    /// <summary>Root of the AssetRipper bundle-per-folder layout.</summary>
    public const string BundleRoot = "Assets/AssetBundles";

    /// <summary>Bundle that must own every runtime shader.</summary>
    public const string CanonicalBundle = "common_game_shaders";

    /// <summary>Folder that must hold exactly one copy of every shader name.</summary>
    public const string CanonicalDir = BundleRoot + "/" + CanonicalBundle + "/Shader";

    /// <summary>
    /// Legacy dead variant collection removed by this pass (superseded by
    /// `BRCGameplayShaders.shadervariants` at the bundle root). Only deleted
    /// when nothing in `Assets/` or `ProjectSettings/` references its GUID.
    /// </summary>
    public const string LegacyShaderVariants =
        BundleRoot + "/" + CanonicalBundle + "/shadercollections/ShaderVariants.shadervariants";

    /// <summary>Unity built-in resources pseudo-GUID — never a bundle shader.</summary>
    public const string BuiltInGuid = "0000000000000000f000000000000000";

    /// <summary>Upstream UPM shader mirror kept intact on purpose (see header).</summary>
    public const string UpmShaderRoot = "Assets/Shaders/UPM/";

    private static readonly Regex ShaderNameRx =
        new Regex("^\\s*Shader\\s+\"([^\"]+)\"", RegexOptions.Multiline | RegexOptions.Compiled);

    private static readonly Regex MetaGuidRx =
        new Regex("^guid:\\s*([0-9a-f]{32})", RegexOptions.Multiline | RegexOptions.Compiled);

    private static readonly Regex ShaderReferenceRx =
        new Regex("m_Shader:\\s*\\{fileID:\\s*(\\d+),\\s*guid:\\s*([0-9a-f]{32}),\\s*type:\\s*(\\d+)\\}",
            RegexOptions.Compiled);

    /// <summary>
    /// Text asset types that can serialize a Shader reference. `.asset` is
    /// included because ShaderVariantCollection and several ScriptableObjects
    /// hold Shader fields; `.unity` because a stage scene carries inline
    /// `!u!21` Material blocks and MonoBehaviour `Shader` fields (SunFlareGPU).
    /// </summary>
    private static readonly string[] ReferenceScanExtensions =
    {
        ".mat", ".prefab", ".unity", ".asset", ".shadervariants", ".controller",
        ".renderTexture", ".lighting", ".playable", ".mixer", ".anim",
    };

    // ------------------------------------------------------------------
    // Entry points
    // ------------------------------------------------------------------

    [MenuItem("BRC/Android/Deduplicate & Verify Bundle Shaders", false, 210)]
    public static void DeduplicateAndVerifyMenu()
    {
        if (!EditorUtility.DisplayDialog(
                "Deduplicate Bundle Shaders",
                "This collapses every duplicate .shader under " + BundleRoot + "\n" +
                "onto one canonical asset in " + CanonicalDir + ",\n" +
                "rewrites every shader GUID reference in Assets/ + ProjectSettings/,\n" +
                "and deletes the redundant copies.\n\n" +
                "Duplicates are verified byte-identical before anything is deleted.\n\n" +
                "Continue?",
                "Deduplicate", "Cancel"))
        {
            return;
        }
        DeduplicateAndVerify();
    }

    /// <summary>Batchmode entry point: deduplicate, then verify.</summary>
    public static void DeduplicateAndVerify()
    {
        Deduplicate();
        bool ok = VerifyCanonicalShaders();
        if (!ok && Application.isBatchMode)
        {
            throw new UnityEditor.Build.BuildFailedException("[BRC/Android] DeduplicateBundleShaders: verification failed after deduplication.");
        }
    }

    [MenuItem("BRC/Android/Verify Canonical Bundle Shaders", false, 211)]
    public static void VerifyMenu()
    {
        bool ok = VerifyCanonicalShaders();
        EditorUtility.DisplayDialog("Canonical Bundle Shaders",
            ok ? "PASS — every shader name has exactly one canonical copy in " + CanonicalDir + "."
               : "FAIL — see the Console for details.", "OK");
    }

    // ------------------------------------------------------------------
    // Deduplication
    // ------------------------------------------------------------------

    /// <summary>
    /// Collapses duplicate shader names onto canonical assets and rewrites every
    /// reference. Reports and returns the number of shader files deleted.
    /// </summary>
    public static int Deduplicate()
    {
        string projectRoot = Path.GetFullPath(Path.Combine(Application.dataPath, ".."));
        EnsureCanonicalDir();

        List<ShaderFile> shaders = ScanBundleShaders(projectRoot);
        var byName = new Dictionary<string, List<ShaderFile>>(StringComparer.Ordinal);
        foreach (ShaderFile s in shaders)
        {
            List<ShaderFile> list;
            if (!byName.TryGetValue(s.Name, out list))
            {
                list = new List<ShaderFile>();
                byName.Add(s.Name, list);
            }
            list.Add(s);
        }

        int promoted = 0;
        int harmonised = 0;
        var duplicateToCanonical = new Dictionary<string, string>(StringComparer.Ordinal);
        var canonicalByGuid = new Dictionary<string, ShaderFile>(StringComparer.Ordinal);
        var duplicates = new List<ShaderFile>();
        var problems = new List<string>();

        foreach (KeyValuePair<string, List<ShaderFile>> pair in byName.OrderBy(p => p.Key, StringComparer.Ordinal))
        {
            List<ShaderFile> copies = pair.Value.OrderBy(c => c.Path, StringComparer.Ordinal).ToList();
            ShaderFile canonical = copies.FirstOrDefault(c => IsCanonicalPath(c.Path));

            if (canonical == null)
            {
                // Unique to one bundle (or a name whose copies all sit outside
                // common_game_shaders): MOVE the representative in, keeping its
                // .meta so its GUID — and every reference to it — survives.
                ShaderFile source = PickPromotionSource(copies);
                string destination = CanonicalDir + "/" + Path.GetFileName(source.Path);
                string error = AssetDatabase.MoveAsset(source.Path, destination);
                if (!string.IsNullOrEmpty(error))
                {
                    problems.Add("could not move '" + source.Path + "' -> '" + destination + "': " + error);
                    continue;
                }
                AssetImporter importer = AssetImporter.GetAtPath(destination);
                if (importer != null && importer.assetBundleName != CanonicalBundle)
                {
                    importer.assetBundleName = CanonicalBundle;
                    importer.SaveAndReimport();
                }
                promoted++;
                DateTime promotedStamp;
                try
                {
                    promotedStamp = File.GetLastWriteTimeUtc(ToAbsolute(projectRoot, destination));
                }
                catch (Exception)
                {
                    promotedStamp = DateTime.MinValue;
                }
                canonical = new ShaderFile(destination, pair.Key, source.Guid,
                    File.ReadAllText(ToAbsolute(projectRoot, destination)), CanonicalBundle, promotedStamp);
                copies.Remove(source);
                copies.Add(canonical);
                Debug.Log("[BRC/Android] dedupe: promoted '" + pair.Key + "' " + source.Path + " -> " + destination +
                          " (GUID " + source.Guid + " preserved)");
            }

            canonicalByGuid[canonical.Guid] = canonical;

            // The canonical body must be the newest fixed version. All copies in
            // this project were byte-identical (Tier B1 FP16 + _BRC_EMISSION), so
            // this normally does nothing; if an export ever diverges we take the
            // most recently written body instead of silently dropping a fix.
            ShaderFile newest = copies
                .OrderByDescending(c => c.LastWriteUtc)
                .ThenByDescending(c => IsCanonicalPath(c.Path))
                .First();
            if (!string.Equals(newest.Body, canonical.Body, StringComparison.Ordinal))
            {
                Debug.LogWarning("[BRC/Android] dedupe: copies of '" + pair.Key + "' differ — adopting the newest body from '" +
                                 newest.Path + "' into the canonical '" + canonical.Path + "'.");
                File.WriteAllText(ToAbsolute(projectRoot, canonical.Path), newest.Body, new UTF8Encoding(false));
                canonical = new ShaderFile(canonical.Path, canonical.Name, canonical.Guid, newest.Body,
                    canonical.BundleName, newest.LastWriteUtc);
                canonicalByGuid[canonical.Guid] = canonical;
                harmonised++;
            }

            foreach (ShaderFile copy in copies)
            {
                // Compare by PATH, not reference: `canonical` may have been
                // rebuilt above, and the original object stays in `copies`.
                if (string.Equals(copy.Path, canonical.Path, StringComparison.Ordinal))
                {
                    continue;
                }
                if (!string.Equals(copy.Body, canonical.Body, StringComparison.Ordinal))
                {
                    problems.Add("'" + copy.Path + "' differs from canonical '" + canonical.Path +
                                 "' and cannot be dropped safely");
                    continue;
                }
                duplicates.Add(copy);
                duplicateToCanonical[copy.Guid] = canonical.Guid;
            }
        }

        if (problems.Count > 0)
        {
            foreach (string p in problems)
            {
                Debug.LogError("[BRC/Android] dedupe: " + p);
            }
            throw new UnityEditor.Build.BuildFailedException("[BRC/Android] dedupe aborted: " + problems.Count +
                                            " problem(s); nothing was deleted.");
        }

        int rewritten = RewriteReferences(projectRoot, duplicateToCanonical);
        int deleted = DeleteDuplicates(projectRoot, duplicates, duplicateToCanonical);
        bool legacyRemoved = DeleteLegacyShaderVariants(projectRoot);

        AssetDatabase.Refresh(ImportAssetOptions.ForceUpdate);
        AssetDatabase.SaveAssets();

        Debug.Log("[BRC/Android] dedupe complete: " + shaders.Count + " shader files / " + byName.Count +
                  " distinct names -> " + canonicalByGuid.Count + " canonical in " + CanonicalDir +
                  "; promoted " + promoted + ", harmonised " + harmonised + ", reference files rewritten " +
                  rewritten + ", duplicates deleted " + deleted +
                  ", legacy shadervariants removed " + (legacyRemoved ? "yes" : "no") + ".");
        return deleted;
    }

    // ------------------------------------------------------------------
    // Verification
    // ------------------------------------------------------------------

    /// <summary>
    /// Asserts the post-conditions of this pass.
    /// <list type="bullet">
    /// <item>0 duplicate <c>Shader "…"</c> names under <see cref="BundleRoot"/>.</item>
    /// <item>every bundle shader lives in <see cref="CanonicalDir"/> and its
    /// <c>.shader.meta</c> is marked <see cref="CanonicalBundle"/>.</item>
    /// <item>0 bundle materials whose <c>m_Shader</c> points at a non-canonical
    /// shader inside <see cref="BundleRoot"/> (Unity built-ins and the
    /// intentional <see cref="UpmShaderRoot"/> mirror are allowed).</item>
    /// </list>
    /// </summary>
    public static bool VerifyCanonicalShaders()
    {
        string projectRoot = Path.GetFullPath(Path.Combine(Application.dataPath, ".."));
        List<ShaderFile> shaders = ScanBundleShaders(projectRoot);
        var errors = new List<string>();
        var warnings = new List<string>();

        // 1 — no duplicate names.
        var byName = new Dictionary<string, List<ShaderFile>>(StringComparer.Ordinal);
        foreach (ShaderFile s in shaders)
        {
            List<ShaderFile> list;
            if (!byName.TryGetValue(s.Name, out list))
            {
                list = new List<ShaderFile>();
                byName.Add(s.Name, list);
            }
            list.Add(s);
        }
        int duplicateNames = 0;
        foreach (KeyValuePair<string, List<ShaderFile>> pair in byName.OrderBy(p => p.Key, StringComparer.Ordinal))
        {
            if (pair.Value.Count <= 1)
            {
                continue;
            }
            duplicateNames++;
            errors.Add("duplicate shader name '" + pair.Key + "' declared by " + pair.Value.Count + " files: " +
                       string.Join(", ", pair.Value.Select(v => v.Path).ToArray()));
        }

        // 2 — every shader is canonical, correctly bundled, and a unique GUID.
        var guidToShader = new Dictionary<string, ShaderFile>(StringComparer.Ordinal);
        foreach (ShaderFile s in shaders)
        {
            if (!IsCanonicalPath(s.Path))
            {
                errors.Add("shader outside " + CanonicalDir + ": " + s.Path);
            }
            if (!string.Equals(s.BundleName, CanonicalBundle, StringComparison.Ordinal))
            {
                errors.Add("shader .meta not marked '" + CanonicalBundle + "': " + s.Path + ".meta (assetBundleName='" +
                           s.BundleName + "')");
            }
            if (string.IsNullOrEmpty(s.Guid))
            {
                errors.Add("shader has no .meta GUID: " + s.Path);
            }
            else if (guidToShader.ContainsKey(s.Guid))
            {
                errors.Add("two shader files share GUID " + s.Guid + ": " + guidToShader[s.Guid].Path + " + " + s.Path);
            }
            else
            {
                guidToShader.Add(s.Guid, s);
            }
        }

        // 3 — every bundle material resolves to a canonical shader, a built-in,
        //     or the deliberate UPM mirror.
        int materials = 0;
        int builtInRefs = 0;
        int upmRefs = 0;
        int canonicalRefs = 0;
        var upmPaths = new HashSet<string>(StringComparer.Ordinal);
        foreach (string path in EnumerateProjectTextAssets(projectRoot))
        {
            if (!path.EndsWith(".mat", StringComparison.OrdinalIgnoreCase) || !IsUnderBundleRoot(path))
            {
                continue;
            }
            materials++;
            string body;
            try
            {
                body = File.ReadAllText(ToAbsolute(projectRoot, path));
            }
            catch (Exception e)
            {
                warnings.Add("could not read " + path + ": " + e.Message);
                continue;
            }
            Match m = ShaderReferenceRx.Match(body);
            if (!m.Success)
            {
                continue; // material without a shader (or a non-standard layout)
            }
            string guid = m.Groups[2].Value;
            if (guid == BuiltInGuid)
            {
                builtInRefs++;
                continue;
            }
            ShaderFile shader;
            if (guidToShader.TryGetValue(guid, out shader))
            {
                canonicalRefs++;
                continue;
            }
            string owner = ResolveGuidToAssetPath(projectRoot, guid);
            if (owner != null && owner.StartsWith(UpmShaderRoot, StringComparison.Ordinal))
            {
                upmRefs++;
                upmPaths.Add(owner);
                continue;
            }
            errors.Add("bundle material points outside " + CanonicalDir + ": " + path +
                       " -> guid " + guid + (owner != null ? " (" + owner + ")" : " (unresolved)"));
        }

        if (upmRefs > 0)
        {
            warnings.Add(upmRefs + " bundle material(s) reference the intentional Assets/Shaders/UPM mirror (" +
                         upmPaths.Count + " shader(s)); left intact because Assets/Resources shares them.");
        }

        // 4 — advisory: a collection that loads assets referencing a canonical
        //     shader but never lists the shader bundle would resolve those
        //     shaders to null at runtime.
        var canonicalGuids = new HashSet<string>(guidToShader.Keys, StringComparer.Ordinal);
        foreach (string collection in FindCollectionsMissingShaderBundle(projectRoot, canonicalGuids))
        {
            warnings.Add("collection " + collection);
        }

        foreach (string w in warnings)
        {
            Debug.LogWarning("[BRC/Android] verify: " + w);
        }
        if (errors.Count == 0)
        {
            Debug.Log("[BRC/Android] Canonical shader verification PASSED: " + shaders.Count + " shaders, " +
                      byName.Count + " distinct names, " + duplicateNames + " duplicate names, 0 shaders outside " +
                      CanonicalDir + "; " + materials + " bundle material(s) -> " + canonicalRefs + " canonical, " +
                      builtInRefs + " Unity built-in, " + upmRefs + " UPM mirror (" + warnings.Count + " warnings).");
            return true;
        }
        foreach (string e in errors.Take(40))
        {
            Debug.LogError("[BRC/Android] " + e);
        }
        if (errors.Count > 40)
        {
            Debug.LogError("[BRC/Android] ... and " + (errors.Count - 40) + " more errors.");
        }
        Debug.LogError("[BRC/Android] Canonical shader verification FAILED: " + errors.Count + " error(s), " +
                       warnings.Count + " warning(s).");
        return false;
    }

    // ------------------------------------------------------------------
    // Reference rewriting
    // ------------------------------------------------------------------

    /// <summary>
    /// Replaces every occurrence of a duplicate shader GUID with its canonical
    /// GUID across all text assets in <c>Assets/</c> and <c>ProjectSettings/</c>.
    /// Returns the number of files changed.
    /// </summary>
    public static int RewriteReferences(string projectRoot, Dictionary<string, string> duplicateToCanonical)
    {
        if (duplicateToCanonical == null || duplicateToCanonical.Count == 0)
        {
            return 0;
        }

        // GUID-level substitution, NOT a line-oriented text rewrite: a stage
        // scene is 19-153 MiB and must not be skipped (or spiked into memory),
        // and every GUID is a fixed 32-ASCII-char token, so an in-place
        // same-length patch preserves the file byte-for-byte apart from the
        // 32 hex chars being swapped. A GUID always denotes exactly one asset,
        // so replacing every occurrence of a duplicate GUID with its canonical
        // GUID is semantically a no-op (the bodies were verified identical).
        int changed = 0;
        var changedPaths = new List<string>();
        foreach (string path in EnumerateProjectTextAssets(projectRoot))
        {
            string absolute = ToAbsolute(projectRoot, path);
            try
            {
                if (ReplaceGuidsInFile(absolute, duplicateToCanonical))
                {
                    changed++;
                    changedPaths.Add(path);
                }
            }
            catch (Exception e)
            {
                Debug.LogError("[BRC/Android] dedupe: could not rewrite " + path + ": " + e.Message);
                throw new UnityEditor.Build.BuildFailedException(
                    "[BRC/Android] dedupe aborted: failed to rewrite " + path + " (" + e.Message + ").");
            }
        }
        foreach (string p in changedPaths)
        {
            Debug.Log("[BRC/Android] dedupe: repointed shader GUID references in " + p);
        }
        return changed;
    }

    // ------------------------------------------------------------------
    // Deletion
    // ------------------------------------------------------------------

    private static int DeleteDuplicates(string projectRoot, List<ShaderFile> duplicates,
        Dictionary<string, string> duplicateToCanonical)
    {
        if (duplicates.Count == 0)
        {
            return 0;
        }

        // Final guard: no text asset may still reference a duplicate GUID.
        // The guard set is taken from the FILES being deleted (not from the
        // rewrite map) so a duplicate that needs no remap can never slip through.
        var doomedGuids = new HashSet<string>(
            duplicates.Select(d => d.Guid).Where(g => !string.IsNullOrEmpty(g)), StringComparer.Ordinal);
        foreach (string guid in duplicateToCanonical.Keys)
        {
            doomedGuids.Add(guid);
        }
        // One combined map so every asset is read exactly once, not once per
        // doomed GUID (113 GUIDs × 6 GiB would be hundreds of GiB of I/O).
        var doomedMap = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (string guid in doomedGuids)
        {
            doomedMap[guid] = null;
        }
        var stillReferenced = new HashSet<string>(StringComparer.Ordinal);
        var referencingFiles = new List<string>();
        foreach (string path in EnumerateProjectTextAssets(projectRoot))
        {
            string absolute = ToAbsolute(projectRoot, path);
            try
            {
                foreach (KeyValuePair<long, string> hit in ScanGuids(absolute, doomedMap))
                {
                    string guid = ReadGuidAt(absolute, hit.Key);
                    if (string.IsNullOrEmpty(guid))
                    {
                        continue;
                    }
                    stillReferenced.Add(guid);
                    if (referencingFiles.Count < 20)
                    {
                        referencingFiles.Add(path + " -> " + guid);
                    }
                }
            }
            catch (Exception)
            {
                // unreadable file: not a reference we can prove, keep going
            }
        }
        if (stillReferenced.Count > 0)
        {
            string detail = string.Join("\n  ", referencingFiles.Take(20).ToArray());
            Debug.LogError("[BRC/Android] dedupe: refusing to delete — GUID(s) still referenced:\n  " + detail);
            throw new UnityEditor.Build.BuildFailedException("[BRC/Android] dedupe aborted: " + stillReferenced.Count +
                                            " duplicate shader GUID(s) still referenced; nothing was deleted.");
        }

        int deleted = 0;
        foreach (ShaderFile duplicate in duplicates.OrderBy(d => d.Path, StringComparer.Ordinal))
        {
            if (!AssetDatabase.DeleteAsset(duplicate.Path))
            {
                Debug.LogError("[BRC/Android] dedupe: failed to delete " + duplicate.Path);
                continue;
            }
            deleted++;
        }
        Debug.Log("[BRC/Android] dedupe: deleted " + deleted + "/" + duplicates.Count + " duplicate .shader files (+ .meta).");
        return deleted;
    }

    private static bool DeleteLegacyShaderVariants(string projectRoot)
    {
        if (!File.Exists(ToAbsolute(projectRoot, LegacyShaderVariants)))
        {
            Debug.Log("[BRC/Android] dedupe: legacy " + LegacyShaderVariants + " not present (nothing to remove).");
            return false;
        }
        string guid = ReadMetaGuid(ToAbsolute(projectRoot, LegacyShaderVariants + ".meta"));
        if (string.IsNullOrEmpty(guid))
        {
            Debug.LogWarning("[BRC/Android] dedupe: legacy shadervariants has no .meta GUID; leaving it alone.");
            return false;
        }
        var referencing = new List<string>();
        var legacyMap = new Dictionary<string, string>(StringComparer.Ordinal) { { guid, null } };
        foreach (string path in EnumerateProjectTextAssets(projectRoot))
        {
            if (string.Equals(path, LegacyShaderVariants, StringComparison.Ordinal))
            {
                continue;
            }
            try
            {
                if (ScanGuids(ToAbsolute(projectRoot, path), legacyMap).Count > 0)
                {
                    referencing.Add(path);
                }
            }
            catch (Exception)
            {
            }
        }
        if (referencing.Count > 0)
        {
            Debug.LogWarning("[BRC/Android] dedupe: legacy shadervariants GUID " + guid + " is still referenced by " +
                             referencing.Count + " file(s) (" + string.Join(", ", referencing.Take(8).ToArray()) +
                             "); leaving it in place.");
            return false;
        }
        bool ok = AssetDatabase.DeleteAsset(LegacyShaderVariants);
        Debug.Log("[BRC/Android] dedupe: removed legacy dead " + LegacyShaderVariants + " (GUID " + guid +
                  " referenced nowhere) -> " + (ok ? "deleted" : "FAILED"));
        return ok;
    }

    // ------------------------------------------------------------------
    // Bundle collections (advisory)
    // ------------------------------------------------------------------

    /// <summary>
    /// Returns one message per AssetBundleCollection that does not list
    /// <see cref="CanonicalBundle"/> while one of the bundles it DOES list ships
    /// an asset that references a canonical shader. Those collections would
    /// resolve the shader to null at runtime, because Unity records the
    /// dependency on the shader bundle by name and the runtime loader only loads
    /// what the collection lists.
    /// </summary>
    private static IEnumerable<string> FindCollectionsMissingShaderBundle(string projectRoot,
        HashSet<string> canonicalGuids)
    {
        var results = new List<string>();
        string dir = ToAbsolute(projectRoot, "Assets/MonoBehaviour");
        if (!Directory.Exists(dir) || canonicalGuids.Count == 0)
        {
            return results;
        }

        var referenceIndex = BuildBundleShaderReferenceIndex(projectRoot, canonicalGuids);

        foreach (string file in Directory.GetFiles(dir, "*AssetBundleCollection.asset", SearchOption.TopDirectoryOnly))
        {
            string body;
            try
            {
                body = File.ReadAllText(file);
            }
            catch (Exception)
            {
                continue;
            }
            Match name = Regex.Match(body, "^\\s*assetBundleCollectionName:\\s*(\\S+)", RegexOptions.Multiline);
            string collection = name.Success ? name.Groups[1].Value : Path.GetFileNameWithoutExtension(file);
            List<string> listed = Regex.Matches(body, "^\\s*-\\s+(\\S+)\\s*$", RegexOptions.Multiline)
                .Cast<Match>().Select(m => m.Groups[1].Value).ToList();
            if (listed.Count == 0 || listed.Contains(CanonicalBundle))
            {
                continue;
            }

            var offenders = new List<string>();
            foreach (string bundle in listed)
            {
                if (referenceIndex.ContainsKey(bundle))
                {
                    offenders.Add("'" + bundle + "'");
                }
            }
            // Scene payloads live outside their bundle folder, so the folder index
            // cannot see inline `!u!21` materials or MonoBehaviour Shader fields.
            foreach (string scene in new[]
                     {
                         "Assets/GameManagement/Scenes/" + collection + ".unity",
                         "Assets/Stages/" + collection + "/" + collection + ".unity",
                     })
            {
                string absolute = ToAbsolute(projectRoot, scene);
                if (File.Exists(absolute) && FileReferencesAny(absolute, canonicalGuids))
                {
                    offenders.Add("scene '" + scene + "'");
                }
            }
            if (offenders.Count > 0)
            {
                results.Add("'" + collection + "' does not list '" + CanonicalBundle + "' but " +
                            string.Join(", ", offenders.ToArray()) + " reference canonical shaders");
            }
        }
        return results;
    }

    /// <summary>
    /// bundle folder name -> whether any text asset inside it references one of
    /// the canonical shader GUIDs. Single pass over the bundle tree.
    /// </summary>
    private static Dictionary<string, bool> BuildBundleShaderReferenceIndex(string projectRoot,
        HashSet<string> canonicalGuids)
    {
        var index = new Dictionary<string, bool>(StringComparer.Ordinal);
        string root = ToAbsolute(projectRoot, BundleRoot);
        if (!Directory.Exists(root))
        {
            return index;
        }
        foreach (string absolute in Directory.GetFiles(root, "*", SearchOption.AllDirectories))
        {
            string ext = Path.GetExtension(absolute);
            if (!IsReferenceScanExtension(ext))
            {
                continue;
            }
            string assetPath = ToAssetPath(projectRoot, absolute);
            string[] parts = assetPath.Split('/');
            if (parts.Length < 4)
            {
                continue;
            }
            string bundle = parts[2];
            if (index.ContainsKey(bundle))
            {
                continue; // already proven to reference a canonical shader
            }
            if (FileReferencesAny(absolute, canonicalGuids))
            {
                index[bundle] = true;
            }
        }
        return index;
    }

    private static bool FileReferencesAny(string absolutePath, HashSet<string> guids)
    {
        if (guids == null || guids.Count == 0)
        {
            return false;
        }
        // ONE pass over the file with every GUID in the map. The old
        // per-GUID loop re-read the whole file up to 48 times per asset, which
        // over the ~6 GiB bundle tree meant hundreds of GiB of redundant I/O.
        var map = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (string guid in guids)
        {
            if (!string.IsNullOrEmpty(guid))
            {
                map[guid] = null;
            }
        }
        return map.Count > 0 && ScanGuids(absolutePath, map).Count > 0;
    }

    /// <summary>Streaming byte scan for one 32-char GUID token (no size limit).</summary>
    private static bool FileReferencesGuid(string absolutePath, string guid)
    {
        if (string.IsNullOrEmpty(guid))
        {
            return false;
        }
        var map = new Dictionary<string, string>(StringComparer.Ordinal) { { guid, null } };
        return ScanGuids(absolutePath, map).Count > 0;
    }

    private const int GuidLength = 32;
    private const int ScanChunkBytes = 1 << 20;

    /// <summary>
    /// Reusable scan window. The real working tree carries ~6 GiB of
    /// scan-eligible text assets, so allocating a fresh 1 MiB buffer per file
    /// would churn ~9 GB of LOH through the editor GC over the three full-tree
    /// passes. The editor is single-threaded for this work, so one pooled buffer
    /// per thread is safe.
    /// </summary>
    [ThreadStatic] private static byte[] scanBuffer;

    /// <summary>
    /// First-byte bucket index over a GUID map. A GUID token always starts with
    /// a lower-case hex digit, and ~94% of the bytes in a YAML asset are not
    /// hex, so this turns the per-byte "does ANY token start here?" question into
    /// one array index and (usually) no token comparison at all. Without it the
    /// naive every-byte × every-token loop over the 113-deleted-GUID map would
    /// take hours on this tree.
    /// </summary>
    private static List<KeyValuePair<string, string>>[] BuildGuidBuckets(Dictionary<string, string> map)
    {
        var buckets = new List<KeyValuePair<string, string>>[256];
        foreach (KeyValuePair<string, string> kv in map)
        {
            if (string.IsNullOrEmpty(kv.Key) || kv.Key.Length != GuidLength)
            {
                continue;
            }
            byte first = (byte)kv.Key[0];
            List<KeyValuePair<string, string>> bucket = buckets[first];
            if (bucket == null)
            {
                bucket = new List<KeyValuePair<string, string>>(1);
                buckets[first] = bucket;
            }
            bucket.Add(kv);
        }
        return buckets;
    }

    /// <summary>
    /// Streaming scan for the fixed-width 32-hex-digit GUID tokens in
    /// <paramref name="map"/>. Returns every match as (absolute byte offset,
    /// replacement) so a caller can patch the same-length tokens in place.
    /// Memory use is one pooled 1 MiB window regardless of file size, so the
    /// 153 MiB stage scenes are covered exactly like a 2 KiB material.
    /// </summary>
    private static List<KeyValuePair<long, string>> ScanGuids(string absolutePath,
        Dictionary<string, string> map)
    {
        var hits = new List<KeyValuePair<long, string>>();
        if (map == null || map.Count == 0)
        {
            return hits;
        }
        List<KeyValuePair<string, string>>[] buckets = BuildGuidBuckets(map);
        byte[] buffer = scanBuffer;
        if (buffer == null)
        {
            buffer = new byte[ScanChunkBytes + GuidLength];
            scanBuffer = buffer;
        }
        using (var stream = new FileStream(absolutePath, FileMode.Open, FileAccess.Read, FileShare.Read,
                   4096, FileOptions.SequentialScan))
        {
            int carry = 0;
            long consumed = 0;
            while (true)
            {
                int read = stream.Read(buffer, carry, ScanChunkBytes);
                bool eof = read == 0;
                int available = carry + read;
                // The last (GuidLength-1) bytes may start a token that continues
                // in the next window, so only emit up to `safe`.
                int safe = eof ? available : Math.Max(0, available - (GuidLength - 1));
                int i = 0;
                while (i < safe)
                {
                    string replacement = null;
                    bool matched = false;
                    if (i + GuidLength <= available)
                    {
                        List<KeyValuePair<string, string>> bucket = buckets[buffer[i]];
                        if (bucket != null)
                        {
                            for (int b = 0; b < bucket.Count; b++)
                            {
                                if (AsciiEqualsAt(buffer, i, bucket[b].Key))
                                {
                                    replacement = bucket[b].Value;
                                    matched = true;
                                    break;
                                }
                            }
                        }
                    }
                    if (matched)
                    {
                        hits.Add(new KeyValuePair<long, string>(consumed + i, replacement));
                        i += GuidLength;
                    }
                    else
                    {
                        i++;
                    }
                }
                int tail = available - safe;
                if (tail > 0)
                {
                    Buffer.BlockCopy(buffer, safe, buffer, 0, tail);
                }
                consumed += safe;
                carry = tail;
                if (eof)
                {
                    break;
                }
            }
        }
        return hits;
    }

    /// <summary>
    /// Diagnostic re-read of the 32-char token at a hit offset. Used only when
    /// the delete guard has to name the GUID that is still referenced.
    /// </summary>
    private static string ReadGuidAt(string absolutePath, long offset)
    {
        try
        {
            using (var stream = new FileStream(absolutePath, FileMode.Open, FileAccess.Read, FileShare.Read))
            {
                stream.Position = offset;
                var bytes = new byte[GuidLength];
                int read = 0;
                while (read < GuidLength)
                {
                    int n = stream.Read(bytes, read, GuidLength - read);
                    if (n == 0)
                    {
                        break;
                    }
                    read += n;
                }
                return read == GuidLength ? Encoding.ASCII.GetString(bytes) : null;
            }
        }
        catch (Exception)
        {
            return null;
        }
    }

    /// <summary>
    /// Patches every duplicate GUID in <paramref name="map"/> to its canonical GUID
    /// in place. Both sides are exactly 32 ASCII characters, so offsets and every
    /// other byte in the file are preserved.
    /// </summary>
    private static bool ReplaceGuidsInFile(string absolutePath, Dictionary<string, string> map)
    {
        List<KeyValuePair<long, string>> hits = ScanGuids(absolutePath, map);
        if (hits.Count == 0)
        {
            return false;
        }
        using (var stream = new FileStream(absolutePath, FileMode.Open, FileAccess.Write, FileShare.None))
        {
            foreach (KeyValuePair<long, string> hit in hits)
            {
                if (string.IsNullOrEmpty(hit.Value) || hit.Value.Length != GuidLength)
                {
                    throw new InvalidOperationException("replacement GUID '" + hit.Value + "' is not a 32-char token");
                }
                byte[] bytes = Encoding.ASCII.GetBytes(hit.Value);
                stream.Position = hit.Key;
                stream.Write(bytes, 0, bytes.Length);
            }
            stream.Flush();
        }
        return true;
    }

    private static bool AsciiEqualsAt(byte[] buffer, int offset, string ascii)
    {
        if (ascii == null || ascii.Length != GuidLength || offset + GuidLength > buffer.Length)
        {
            return false;
        }
        for (int i = 0; i < GuidLength; i++)
        {
            if (buffer[offset + i] != (byte)ascii[i])
            {
                return false;
            }
        }
        return true;
    }

    private static bool IsReferenceScanExtension(string extension)
    {
        for (int i = 0; i < ReferenceScanExtensions.Length; i++)
        {
            if (string.Equals(extension, ReferenceScanExtensions[i], StringComparison.OrdinalIgnoreCase))
            {
                return true;
            }
        }
        return false;
    }

    // ------------------------------------------------------------------
    // Helpers
    // ------------------------------------------------------------------

    /// <summary>Immutable snapshot of one `.shader` file plus its `.meta` metadata.</summary>
    private sealed class ShaderFile
    {
        public readonly string Path;
        public readonly string Name;
        public readonly string Guid;
        public readonly string Body;
        public readonly string BundleName;
        public readonly DateTime LastWriteUtc;

        public ShaderFile(string path, string name, string guid, string body, string bundleName, DateTime lastWriteUtc)
        {
            Path = path;
            Name = name;
            Guid = guid;
            Body = body;
            BundleName = bundleName;
            LastWriteUtc = lastWriteUtc;
        }
    }

    private static void EnsureCanonicalDir()
    {
        if (AssetDatabase.IsValidFolder(CanonicalDir))
        {
            return;
        }
        string current = BundleRoot;
        foreach (string segment in new[] { CanonicalBundle, "Shader" })
        {
            string next = current + "/" + segment;
            if (!AssetDatabase.IsValidFolder(next))
            {
                AssetDatabase.CreateFolder(current, segment);
            }
            current = next;
        }
        AssetDatabase.Refresh();
    }

    private static List<ShaderFile> ScanBundleShaders(string projectRoot)
    {
        var result = new List<ShaderFile>();
        string root = ToAbsolute(projectRoot, BundleRoot);
        if (!Directory.Exists(root))
        {
            return result;
        }
        foreach (string absolute in Directory.GetFiles(root, "*.shader", SearchOption.AllDirectories))
        {
            string body;
            try
            {
                body = File.ReadAllText(absolute);
            }
            catch (Exception e)
            {
                Debug.LogWarning("[BRC/Android] dedupe: could not read " + absolute + ": " + e.Message);
                continue;
            }
            Match name = ShaderNameRx.Match(body);
            if (!name.Success)
            {
                Debug.LogWarning("[BRC/Android] dedupe: no Shader \"…\" declaration in " + absolute);
                continue;
            }
            string meta = absolute + ".meta";
            string guid = File.Exists(meta) ? ReadMetaGuid(meta) : null;
            string bundleName = File.Exists(meta) ? ReadMetaBundleName(meta) : null;
            DateTime stamp;
            try
            {
                stamp = File.GetLastWriteTimeUtc(absolute);
            }
            catch (Exception)
            {
                stamp = DateTime.MinValue;
            }
            result.Add(new ShaderFile(ToAssetPath(projectRoot, absolute), name.Groups[1].Value, guid, body,
                bundleName, stamp));
        }
        return result;
    }

    /// <summary>
    /// Prefer the copy that already lives in a bundle folder listed most often by
    /// the game's AssetBundleCollection assets, then fall back to the ordinal-first
    /// path so the choice is deterministic across machines.
    /// </summary>
    private static ShaderFile PickPromotionSource(List<ShaderFile> copies)
    {
        return copies
            .OrderByDescending(c => CollectionCountForBundle(c.Path))
            .ThenBy(c => c.Path, StringComparer.Ordinal)
            .First();
    }

    private static readonly Dictionary<string, int> BundleCollectionCountCache =
        new Dictionary<string, int>(StringComparer.Ordinal);

    private static int CollectionCountForBundle(string assetPath)
    {
        // "Assets/AssetBundles/<bundle>/Shader/x.shader" -> "<bundle>"
        string[] parts = assetPath.Split('/');
        if (parts.Length < 4)
        {
            return 0;
        }
        string bundle = parts[2];
        int cached;
        if (BundleCollectionCountCache.TryGetValue(bundle, out cached))
        {
            return cached;
        }
        int count = 0;
        string projectRoot = Path.GetFullPath(Path.Combine(Application.dataPath, ".."));
        string dir = ToAbsolute(projectRoot, "Assets/MonoBehaviour");
        if (Directory.Exists(dir))
        {
            foreach (string file in Directory.GetFiles(dir, "*AssetBundleCollection.asset", SearchOption.TopDirectoryOnly))
            {
                try
                {
                    foreach (Match m in Regex.Matches(File.ReadAllText(file), "^\\s*-\\s+(\\S+)\\s*$", RegexOptions.Multiline))
                    {
                        if (string.Equals(m.Groups[1].Value, bundle, StringComparison.Ordinal))
                        {
                            count++;
                            break;
                        }
                    }
                }
                catch (Exception)
                {
                }
            }
        }
        BundleCollectionCountCache[bundle] = count;
        return count;
    }

    private static IEnumerable<string> EnumerateProjectTextAssets(string projectRoot)
    {
        foreach (string root in new[] { "Assets", "ProjectSettings" })
        {
            string dir = ToAbsolute(projectRoot, root);
            if (!Directory.Exists(dir))
            {
                continue;
            }
            foreach (string absolute in Directory.GetFiles(dir, "*", SearchOption.AllDirectories))
            {
                if (IsReferenceScanExtension(Path.GetExtension(absolute)))
                {
                    yield return ToAssetPath(projectRoot, absolute);
                }
            }
        }
    }

    private static string ResolveGuidToAssetPath(string projectRoot, string guid)
    {
        if (string.IsNullOrEmpty(guid))
        {
            return null;
        }
        // Cheap targeted lookup: the GUID lives in a ".meta" beside the asset.
        // Scanning every .meta would be far too slow, so ask the AssetDatabase
        // first and fall back to a bounded search under Assets/Shaders/UPM.
        string fromDatabase = AssetDatabase.GUIDToAssetPath(guid);
        if (!string.IsNullOrEmpty(fromDatabase))
        {
            return fromDatabase.Replace('\\', '/');
        }
        string upm = ToAbsolute(projectRoot, UpmShaderRoot);
        if (Directory.Exists(upm))
        {
            foreach (string meta in Directory.GetFiles(upm, "*.shader.meta", SearchOption.AllDirectories))
            {
                if (string.Equals(ReadMetaGuid(meta), guid, StringComparison.Ordinal))
                {
                    return ToAssetPath(projectRoot, meta.Substring(0, meta.Length - 5));
                }
            }
        }
        return null;
    }

    private static bool IsCanonicalPath(string assetPath)
    {
        return assetPath.StartsWith(CanonicalDir + "/", StringComparison.Ordinal);
    }

    private static bool IsUnderBundleRoot(string assetPath)
    {
        return assetPath.StartsWith(BundleRoot + "/", StringComparison.Ordinal);
    }

    private static string ReadMetaGuid(string metaAbsolutePath)
    {
        try
        {
            Match m = MetaGuidRx.Match(File.ReadAllText(metaAbsolutePath));
            return m.Success ? m.Groups[1].Value : null;
        }
        catch (Exception)
        {
            return null;
        }
    }

    private static string ReadMetaBundleName(string metaAbsolutePath)
    {
        try
        {
            foreach (string line in File.ReadAllLines(metaAbsolutePath))
            {
                string trimmed = line.Trim();
                if (trimmed.StartsWith("assetBundleName:", StringComparison.Ordinal))
                {
                    return trimmed.Substring("assetBundleName:".Length).Trim();
                }
            }
        }
        catch (Exception)
        {
        }
        return null;
    }

    private static string ToAbsolute(string projectRoot, string assetPath)
    {
        return Path.GetFullPath(Path.Combine(projectRoot, assetPath.Replace('/', Path.DirectorySeparatorChar)));
    }

    private static string ToAssetPath(string projectRoot, string absolutePath)
    {
        string full = Path.GetFullPath(absolutePath);
        string root = Path.GetFullPath(projectRoot).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
        return full.StartsWith(root, StringComparison.Ordinal)
            ? full.Substring(root.Length).Replace('\\', '/')
            : full.Replace('\\', '/');
    }
}
