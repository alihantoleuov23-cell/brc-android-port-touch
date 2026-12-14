// BRC Android port — P8-06 mesh optimizer (safe mesh compression + unused
// tangent-channel stripping + the readability guard that protects EasyDecal).
//
// WHY THIS EXISTS (P8-01 verdict — obey it 100%)
// ----------------------------------------------
// `P8-01` decompiled `EasyDecal.Runtime.dll` and proved that
// `BoxProjector.AddMesh` -> `DynamicMesh.Add` -> `MeshBuffer.Convert` reads
// `GetTriangles` / `GetVertices` / `GetNormals` on the TARGET
// `MeshFilter` / `MeshCollider` meshes for the 433 bake-on-awake + 18 dynamic
// Box decals. Therefore:
//
//   * `m_IsReadable` is NEVER written by this script — not to 0, not to 1.
//     The 15,171 currently-readable meshes (818 `Decal Mesh*` templates +
//     14,349 `MeshCollider` meshes + 4 `ParticleSystem` meshes) MUST stay
//     readable, and the 7,751 render-only meshes were already cleared in
//     Pass 5 (Track 3.2). This file only *audits* readability.
//   * TANGENT stripping is 100% safe for EasyDecal & ProBuilder because those
//     code paths read vertices/triangles/normals, never tangents.
//   * MESH COMPRESSION is only ever applied to meshes that are ALREADY
//     `isReadable == false` — i.e. the set P8-01 proved is render-only — and
//     never to skinned meshes, `Decal Mesh*` templates, `MeshCollider` meshes
//     or `ParticleSystem` meshes.
//
// WHAT IT DOES (3 steps, all idempotent)
// --------------------------------------
// A. DISCOVERY — builds the protection sets from the project:
//    * Tangent-critical materials: every `.mat` under `Assets/` that uses
//      `Standard Triplanar` / `Easy Decal/ED Standard` / `Easy Decal/Unlit`
//      (both shaders sample `_BumpMap` unconditionally) or binds a
//      `_BumpMap` / `_NormalMap` / `_DetailNormalMap` / `_DetailBumpMap`
//      texture.
//    * Renderer pairing: scans every `.unity` scene and `.prefab` file once
//      (line-based Unity YAML, bounded memory) for the `!u!33 MeshFilter`,
//      `!u!23 MeshRenderer`, `!u!137 SkinnedMeshRenderer`,
//      `!u!199 ParticleSystemRenderer`, `!u!64 MeshCollider` and
//      `!u!1001 PrefabInstance` blocks, then pairs MeshFilter<->MeshRenderer
//      on the same GameObject. Prefab-instance `m_Materials` overrides that
//      point at a tangent-critical material protect EVERY mesh of the source
//      prefab; `m_Mesh` overrides protect the override mesh itself; an inline
//      `!u!21` material whose shader reads tangents protects every mesh in
//      that file (0 inline materials exist today; this is a safety net).
//    * Skinned meshes: any mesh referenced by a `SkinnedMeshRenderer` OR
//      carrying bindposes / blend shapes / BlendWeight / BlendIndices vertex
//      attributes.
// B. MESH COMPRESSION — `MeshUtility.SetMeshCompression(mesh, Low)` on
//    static, non-skinned, non-decal, non-collider, non-particle meshes with
//    `mesh.isReadable == false`. Compression is purely a serialization
//    (vertex-quantization) setting: it never changes `m_IsReadable`, never
//    touches the asset path/GUID, and cannot break runtime reads because a
//    non-readable mesh already refuses CPU reads by construction.
// C. TANGENT STRIPPING — clears the `Tangent` vertex channel (float4 =
//    16 B/vertex) on referenced, non-skinned, non-decal, non-particle,
//    non-tangent-critical meshes that currently carry tangents. MeshCollider
//    proxies MAY shed tangents (physics cooking reads positions/indices, and
//    EasyDecal reads vertices/triangles/normals — never tangents); meshes with
//    no scene/prefab reference at all are skipped so a runtime-assigned mesh
//    with an unknown (possibly normal-mapped) material can never lose them.
//    Mesh data access is legal in the Editor even for `m_IsReadable: 0`
//    meshes ("Access is always allowed in the Unity Editor outside of the game
//    and rendering loop" — Unity 2021.3 Mesh.isReadable docs), so the whole
//    pass runs through Unity's own Mesh API (no raw `m_VertexData` surgery).
//
// SAFETY / VERIFICATION
// ---------------------
// * `EasyDecalMeshReadability.Validate()` must pass BEFORE and AFTER Apply
//   (818/818 `Decal Mesh*` templates readable on disk).
// * Apply reimports a bounded sample of changed meshes and proves on disk
//   that compression / tangents / `isReadable` persisted exactly as intended
//   (readability is asserted to be UNCHANGED for every sampled mesh).
// * `Validate()` audits the whole mesh set and hard-fails if any
//   `Decal Mesh*` template is unreadable or compressed.
// * Second run: `0 compressed, 0 stripped`.
//
// USAGE
// -----
//   Menu:      BRC/Android/Optimize Meshes (Compression + Tangents)
//              BRC/Android/Validate Mesh Optimizer
//   Batchmode: unity -batchmode -nographics -quit -projectPath unity-project \
//                -buildTarget Android \
//                -executeMethod AndroidMeshOptimizer.Apply \
//                -logFile logs/android-mesh-optimizer.log
//              unity ... -executeMethod AndroidMeshOptimizer.Validate
//
//   Dry run (preview counts, write nothing): set
//     BRC_MESH_OPTIMIZER_DRY_RUN=1
//   before invoking Apply().
//
// BOUNDARIES
// ----------
// * Only `Assets/**/*.asset` Mesh assets are ever written. Scenes, prefabs,
//   materials, `.meta` files, GUIDs and `m_IsReadable` are never modified.
// * NOTHING is planned/executed outside the Editor: the actual vertex-buffer
//   repack is done by Unity's serializer (Mesh API + AssetDatabase save).
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

public static class AndroidMeshOptimizer
{
    // `Decal Mesh*` templates: 818 in the Windows depot (downhill 126,
    // hideout 50, mall 118, osaka 160, prelude 16, pyramid 132, square 94,
    // tower 122). Matched by file name so templates outside a `Mesh/` folder
    // are protected too.
    private const string DecalMeshFilePrefix = "Decal Mesh";

    private const int LogLimit = 25;
    private const int PersistenceSampleLimit = 25;

    // Unload loaded-but-unreferenced Mesh objects every N processed assets.
    private const int UnloadInterval = 2000;

    // Shaders that read vertex tangents unconditionally (both sample
    // `_BumpMap` on every pixel — see the re-authored shader sources).
    private static readonly string[] TangentCriticalShaderExact =
    {
        "Standard Triplanar",
    };

    private static readonly string[] TangentCriticalShaderPrefixes =
    {
        "Easy Decal/ED Standard",
        "Easy Decal/Unlit",
    };

    // Material texture properties that require a tangent basis when bound.
    private static readonly string[] TangentTextureProperties =
    {
        "_BumpMap",
        "_NormalMap",
        "_DetailNormalMap",
        "_DetailBumpMap",
    };

    // ---------------------------------------------------------------- menu

    [MenuItem("BRC/Android/Optimize Meshes (Compression + Tangents)")]
    public static void ApplyMenu()
    {
        Apply();
    }

    [MenuItem("BRC/Android/Validate Mesh Optimizer")]
    public static void ValidateMenu()
    {
        Validate();
    }

    // --------------------------------------------------------------- apply

    /// <summary>
    /// Batchmode-callable entry point: compresses render-only meshes
    /// (`ModelImporterMeshCompression.Low`) and strips unused tangent channels.
    /// Never writes `m_IsReadable`; aborts unless the EasyDecal guard passes
    /// before and after. Idempotent (second run changes nothing).
    /// </summary>
    public static void Apply()
    {
        // Preflight: EasyDecal writes runtime geometry into the 0-vertex decal
        // templates and reads its target meshes on the CPU, so a broken
        // readability state must abort BEFORE any mesh is touched.
        if (!EasyDecalMeshReadability.Validate(logOnly: true))
        {
            Fail("[BRC/Android] Mesh optimizer ABORTED: EasyDecal decal-mesh readability guard failed before " +
                "optimization. Run BRC/Android/Restore EasyDecal Mesh Readability first (see errors above).");
            return;
        }

        ProjectScan scan = ScanProject(ProjectRoot);
        if (scan.MeshFilterCount == 0 || scan.RenderedMeshGuids.Count == 0)
        {
            Fail("[BRC/Android] Mesh optimizer ABORTED: the scene/prefab scan found 0 renderable MeshFilter " +
                "(scanned " + scan.SceneFiles + " scene + " + scan.PrefabFiles + " prefab file(s)). " +
                "Run this in the FULL AssetRipper tree (Assets/Stages/ and Assets/GameManagement/Scenes/ " +
                "must be present) so the protection sets are meaningful.");
            return;
        }

        Debug.Log("[BRC/Android] Mesh optimizer scan: " + scan.SceneFiles + " scene + " + scan.PrefabFiles +
            " prefab file(s); MeshFilter=" + scan.MeshFilterCount + ", MeshRenderer=" + scan.MeshRendererCount +
            ", SkinnedMeshRenderer=" + scan.SkinnedRendererCount + ", ParticleSystemRenderer=" +
            scan.ParticleRendererCount + ", MeshCollider=" + scan.MeshColliderCount + ", PrefabInstance=" +
            scan.PrefabInstanceCount + " (material/mesh overrides recorded: " + scan.PrefabOverrideCount +
            ", unresolved: " + scan.UnresolvedPrefabInstanceCount + "), inline materials=" +
            scan.InlineMaterialCount + ".");
        Debug.Log("[BRC/Android] Mesh optimizer protection sets: " + scan.NormalMappedMaterialGuids.Count +
            " tangent-critical material(s), " + scan.RenderedMeshGuids.Count + " rendered mesh(es), " +
            scan.ProtectedMeshGuids.Count + " tangent-protected mesh(es), " +
            scan.SkinnedMeshGuids.Count + " skinned mesh(es), " + scan.ColliderMeshGuids.Count +
            " MeshCollider mesh(es), " + scan.ParticleMeshGuids.Count + " ParticleSystem mesh(es).");

        var state = new ApplyState();
        // Safety valve for Wave 8C: BRC_MESH_OPTIMIZER_DRY_RUN=1 reports
        // exactly what WOULD change (and persists nothing) so the pass can be
        // reviewed before it mutates 20k+ mesh assets.
        state.DryRun = System.Environment.GetEnvironmentVariable("BRC_MESH_OPTIMIZER_DRY_RUN") == "1";
        if (state.DryRun)
        {
            Debug.LogWarning("[BRC/Android] Mesh optimizer DRY RUN: no mesh asset will be modified " +
                "(BRC_MESH_OPTIMIZER_DRY_RUN=1). Counts below are the planned changes.");
        }
        string[] meshGuids = AssetDatabase.FindAssets("t:Mesh");
        Array.Sort(meshGuids, StringComparer.Ordinal);
        int processed = 0;
        foreach (string guid in meshGuids)
        {
            string path = AssetDatabase.GUIDToAssetPath(guid);
            if (string.IsNullOrEmpty(path) || !path.StartsWith("Assets/", StringComparison.Ordinal))
                continue; // Packages/ / built-ins are out of scope
            if (!path.EndsWith(".asset", StringComparison.OrdinalIgnoreCase))
            {
                state.NonAssetMeshCount++; // e.g. meshes embedded in an .fbx (none in this project)
                continue;
            }
            if (IsDecalMeshTemplate(path))
            {
                // P8-06 / P8-01: never compress, never strip tangents, never
                // flip readability on a decal template.
                state.DecalTemplateCount++;
                continue;
            }
            ProcessMesh(guid, path, scan, state);
            processed++;
            if (processed % UnloadInterval == 0)
            {
                // Bounded memory: all changes are already saved, so dropping the
                // loaded Mesh objects is safe on the 22,922-mesh walk.
                EditorUtility.UnloadUnusedAssetsImmediate();
            }
        }

        PersistAndVerify(state);

        // Hard post-condition: EasyDecal templates must still be readable on
        // disk after the whole pass (this is the guard that protects graffiti
        // indicators / sprayed designs at runtime).
        if (!EasyDecalMeshReadability.Validate())
        {
            Fail("[BRC/Android] Mesh optimizer POST-CHECK FAILED: EasyDecal decal-mesh readability guard failed " +
                "after optimization. Restore it and re-run (see errors above).");
            return;
        }

        Debug.Log("[BRC/Android] Mesh optimizer done: " + state.MeshAssets + " mesh asset(s) scanned " +
            "(decals skipped: " + state.DecalTemplateCount + ", non-.asset meshes skipped: " +
            state.NonAssetMeshCount + "); readable=" + state.ReadableCount +
            ", render-only=" + (state.MeshAssets - state.ReadableCount) +
            ", skinned=" + state.SkinnedCount + ", tangent-critical=" + state.TangentCriticalCount +
            ", collider=" + state.ColliderMeshCount + ", particle=" + state.ParticleMeshCount +
            ", rendered=" + state.RenderedCount + ", referenced=" + state.ReferencedCount + ".");
        Debug.Log("[BRC/Android] Mesh optimizer compression: changed=" + state.Compressed +
            " (tangent-critical: " + state.CompressedTangentCritical + ")" +
            ", already compressed=" + state.AlreadyCompressed +
            ", skipped (readable)=" + state.CompressSkippedReadable +
            ", skipped (protected)=" + state.CompressSkippedProtected +
            (state.DryRun ? ", WOULD compress=" + state.WouldCompress : "") + ".");
        Debug.Log("[BRC/Android] Mesh optimizer tangents: stripped=" + state.TangentsStripped +
            " of " + state.TangentsPresent + " mesh(es) carrying tangents; " +
            state.TangentsAbsent + " without tangents, " + state.TangentSkippedUnreferenced +
            " skipped (unreferenced), " + state.TangentSkippedProtected + " skipped (protected)" +
            (state.DryRun ? ", WOULD strip=" + state.WouldStrip : "") + ".");
        Debug.Log("[BRC/Android] Mesh optimizer: " + state.Changed.Count + " mesh asset(s) changed, " +
            state.Errors + " error(s), " + state.LoadFailures + " load failure(s).");

        if (state.Errors > 0)
        {
            Fail("[BRC/Android] Mesh optimizer finished with " + state.Errors + " error(s) — see above.");
            return;
        }
        if (state.Changed.Count == 0 && !state.DryRun)
        {
            Debug.Log("[BRC/Android] Mesh optimizer: already up to date (idempotent — 0 changes).");
        }
    }

    private static void ProcessMesh(string guid, string path, ProjectScan scan, ApplyState state)
    {
        state.MeshAssets++;

        Mesh mesh;
        try
        {
            mesh = AssetDatabase.LoadAssetAtPath<Mesh>(path);
        }
        catch (Exception e)
        {
            state.LoadFailures++;
            if (state.LoadFailures <= LogLimit)
                Debug.LogWarning("[BRC/Android] Mesh optimizer: could not load " + path + ": " + e.Message);
            return;
        }
        if (mesh == null)
        {
            state.LoadFailures++;
            if (state.LoadFailures <= LogLimit)
                Debug.LogWarning("[BRC/Android] Mesh optimizer: AssetDatabase could not load Mesh at " + path);
            return;
        }

        try
        {
            bool readable = mesh.isReadable;
            bool skinned = IsSkinnedMesh(mesh, guid, scan);
            bool tangentCritical = scan.ProtectedMeshGuids.Contains(guid);
            bool usedByCollider = scan.ColliderMeshGuids.Contains(guid);
            bool usedByParticles = scan.ParticleMeshGuids.Contains(guid);
            bool rendered = scan.RenderedMeshGuids.Contains(guid);
            bool referenced = scan.ReferencedMeshGuids.Contains(guid);

            if (readable) state.ReadableCount++;
            if (skinned) state.SkinnedCount++;
            if (tangentCritical) state.TangentCriticalCount++;
            if (usedByCollider) state.ColliderMeshCount++;
            if (usedByParticles) state.ParticleMeshCount++;
            if (rendered) state.RenderedCount++;
            if (referenced) state.ReferencedCount++;

            // Zero-risk exclusions. `Decal Mesh*` templates never reach this
            // method. Compression excludes every category whose vertex data is
            // consumed beyond rendering (skinned meshes, physics colliders,
            // particle meshes). Tangent stripping only excludes skinned meshes,
            // particle meshes and normal-mapped (tangent-critical) meshes:
            // physics cooking and EasyDecal read positions/indices/normals,
            // never tangents (P8-01), so collider proxies may shed the channel.
            bool compressBlocked = skinned || usedByCollider || usedByParticles;
            bool tangentBlocked = skinned || tangentCritical || usedByParticles;

            bool compressedThisMesh = false;
            bool strippedThisMesh = false;

            // ---- Step B: safe mesh compression -------------------------
            // Only meshes that are ALREADY non-readable (P8-01: the 7,751
            // render-only meshes cleared in Pass 5) and are never read by
            // EasyDecal / physics / particles / skinning.
            if (readable)
            {
                state.CompressSkippedReadable++;
            }
            else if (compressBlocked)
            {
                state.CompressSkippedProtected++;
            }
            else
            {
                ModelImporterMeshCompression current = MeshUtility.GetMeshCompression(mesh);
                if (current != ModelImporterMeshCompression.Off)
                {
                    state.AlreadyCompressed++;
                }
                else if (state.DryRun)
                {
                    state.WouldCompress++;
                }
                else
                {
                    MeshUtility.SetMeshCompression(mesh, ModelImporterMeshCompression.Low);
                    if (MeshUtility.GetMeshCompression(mesh) != ModelImporterMeshCompression.Low)
                    {
                        throw new InvalidOperationException(
                            "MeshUtility.SetMeshCompression did not take effect (m_MeshCompression != Low).");
                    }
                    EditorUtility.SetDirty(mesh);
                    compressedThisMesh = true;
                    state.Compressed++;
                    if (tangentCritical) state.CompressedTangentCritical++;
                }
            }

            // ---- Step C: safe unused-tangent stripping -----------------
            if (!mesh.HasVertexAttribute(VertexAttribute.Tangent))
            {
                state.TangentsAbsent++;
            }
            else
            {
                state.TangentsPresent++;
                if (!referenced)
                {
                    // No scene/prefab component references this mesh: it may
                    // be assigned at runtime with an unknown material, so keep
                    // its tangents (zero-risk).
                    state.TangentSkippedUnreferenced++;
                }
                else if (tangentBlocked)
                {
                    state.TangentSkippedProtected++;
                }
                else if (state.DryRun)
                {
                    state.WouldStrip++;
                }
                else
                {
                    ClearTangents(mesh);
                    EditorUtility.SetDirty(mesh);
                    strippedThisMesh = true;
                    state.TangentsStripped++;
                }
            }

            if (compressedThisMesh || strippedThisMesh)
            {
                // Persist immediately: keeps memory bounded on the 22,922-mesh
                // walk (the loaded Mesh can then be unloaded) and makes the
                // change durable even if a later mesh fails.
                AssetDatabase.SaveAssetIfDirty(mesh);
                state.Changed.Add(new ChangedMesh
                {
                    Path = path,
                    WasReadable = readable,
                    Compressed = compressedThisMesh,
                    TangentsStripped = strippedThisMesh,
                });
            }
        }
        catch (Exception e)
        {
            state.Errors++;
            if (state.Errors <= LogLimit)
                Debug.LogError("[BRC/Android] Mesh optimizer FAILED on " + path + ": " + e.Message);
        }
    }

    /// <summary>
    /// Clears the Tangent vertex channel. A zero-length array is how Unity
    /// removes a vertex channel; `null` is a fallback. The operation is
    /// verified with <see cref="Mesh.HasVertexAttribute"/> (throws on failure
    /// so the caller counts it as an error instead of a silent no-op).
    /// `m_IsReadable` is never touched — Editor-side mesh access is always
    /// allowed regardless of that flag (Unity 2021.3 Mesh.isReadable docs).
    /// </summary>
    private static void ClearTangents(Mesh mesh)
    {
        mesh.tangents = Array.Empty<Vector4>();
        if (!mesh.HasVertexAttribute(VertexAttribute.Tangent))
            return;

        try
        {
            mesh.tangents = null;
        }
        catch (Exception)
        {
            // Zero-length array already applied; null not supported here.
        }

        if (mesh.HasVertexAttribute(VertexAttribute.Tangent))
        {
            throw new InvalidOperationException(
                "tangent channel still present after clearing (vertexCount=" + mesh.vertexCount + ").");
        }
    }

    // --------------------------------------------------------------- verify

    private static void PersistAndVerify(ApplyState state)
    {
        if (state.DryRun)
        {
            Debug.Log("[BRC/Android] Mesh optimizer DRY RUN: skipping save + persistence proof " +
                "(would compress " + state.WouldCompress + ", would strip tangents on " + state.WouldStrip + ").");
            return;
        }
        if (state.Changed.Count == 0)
        {
            Debug.Log("[BRC/Android] Mesh optimizer persistence: nothing changed, nothing to reload.");
            return;
        }

        // Every changed mesh was saved with AssetDatabase.SaveAssetIfDirty()
        // inside ProcessMesh; this is the final flush.
        AssetDatabase.SaveAssets();
        AssetDatabase.Refresh();

        // Persistence proof: reimport a bounded, evenly-spread sample of the
        // changed meshes and read the ON-DISK state back. This is also the
        // "zero unintended readability flips" guard for written meshes.
        int step = Mathf.Max(1, state.Changed.Count / PersistenceSampleLimit);
        int sampled = 0;
        int failures = 0;
        for (int i = 0; i < state.Changed.Count && sampled < PersistenceSampleLimit; i += step)
        {
            ChangedMesh change = state.Changed[i];
            sampled++;
            try
            {
                AssetDatabase.ImportAsset(change.Path,
                    ImportAssetOptions.ForceUpdate | ImportAssetOptions.ForceSynchronousImport);
                Mesh reloaded = AssetDatabase.LoadAssetAtPath<Mesh>(change.Path);
                if (reloaded == null)
                {
                    failures++;
                    Debug.LogError("[BRC/Android] Mesh optimizer proof: reload failed for " + change.Path);
                    continue;
                }
                if (reloaded.isReadable != change.WasReadable)
                {
                    failures++;
                    Debug.LogError("[BRC/Android] Mesh optimizer proof: readability CHANGED (" +
                        change.WasReadable + " -> " + reloaded.isReadable + ") for " + change.Path);
                }
                if (change.Compressed && MeshUtility.GetMeshCompression(reloaded) != ModelImporterMeshCompression.Low)
                {
                    failures++;
                    Debug.LogError("[BRC/Android] Mesh optimizer proof: compression did not persist for " +
                        change.Path + " (got " + MeshUtility.GetMeshCompression(reloaded) + ").");
                }
                if (change.TangentsStripped && reloaded.HasVertexAttribute(VertexAttribute.Tangent))
                {
                    failures++;
                    Debug.LogError("[BRC/Android] Mesh optimizer proof: tangent channel still present on disk for " +
                        change.Path);
                }
            }
            catch (Exception e)
            {
                failures++;
                Debug.LogError("[BRC/Android] Mesh optimizer proof failed for " + change.Path + ": " + e.Message);
            }
        }

        if (failures == 0)
        {
            Debug.Log("[BRC/Android] Mesh optimizer persistence proof PASSED: " + sampled + "/" + sampled +
                " sampled changed mesh(es) reimported with the expected compression / tangent / readability state.");
        }
        else
        {
            state.Errors += failures;
        }
    }

    // -------------------------------------------------------------- validate

    /// <summary>
    /// Read-only audit + readability guard (batchmode-callable, parameterless).
    /// Hard-fails when:
    /// <list type="bullet">
    /// <item>the EasyDecal guard fails (fewer than 818 readable
    ///   <c>Decal Mesh*</c> templates on disk),</item>
    /// <item>any <c>Decal Mesh*</c> template is compressed (never allowed),
    /// </item>
    /// <item>the mesh index is empty (scan/database failure).</item>
    /// </list>
    /// Also logs the full readable / render-only / compressed / tangent counts.
    /// </summary>
    public static void Validate()
    {
        bool ok = true;

        if (!EasyDecalMeshReadability.Validate())
        {
            ok = false;
        }

        int total = 0;
        int readable = 0;
        int unreadable = 0;
        int compressed = 0;
        int compressedLow = 0;
        int tangentCount = 0;
        int skinnedCount = 0;
        int decalTemplates = 0;
        int decalUnreadable = 0;
        int decalCompressed = 0;
        int decalWithTangents = 0;
        int loadFailures = 0;

        foreach (string guid in AssetDatabase.FindAssets("t:Mesh"))
        {
            string path = AssetDatabase.GUIDToAssetPath(guid);
            if (string.IsNullOrEmpty(path) || !path.StartsWith("Assets/", StringComparison.Ordinal))
                continue;
            if (!path.EndsWith(".asset", StringComparison.OrdinalIgnoreCase))
                continue;

            Mesh mesh = null;
            try
            {
                mesh = AssetDatabase.LoadAssetAtPath<Mesh>(path);
            }
            catch (Exception)
            {
                mesh = null;
            }
            if (mesh == null)
            {
                loadFailures++;
                continue;
            }

            bool decal = IsDecalMeshTemplate(path);
            ModelImporterMeshCompression compression = MeshUtility.GetMeshCompression(mesh);
            bool hasTangents = mesh.HasVertexAttribute(VertexAttribute.Tangent);

            if (decal)
            {
                decalTemplates++;
                if (!mesh.isReadable) decalUnreadable++;
                if (compression != ModelImporterMeshCompression.Off) decalCompressed++;
                if (hasTangents) decalWithTangents++;
                continue;
            }

            total++;
            if (mesh.isReadable) readable++; else unreadable++;
            if (compression != ModelImporterMeshCompression.Off)
            {
                compressed++;
                if (compression == ModelImporterMeshCompression.Low) compressedLow++;
            }
            if (hasTangents) tangentCount++;
            if (IsSkinnedMesh(mesh, guid, null)) skinnedCount++;
        }

        Debug.Log("[BRC/Android] Mesh optimizer audit: " + total + " mesh asset(s) -> " + readable +
            " readable / " + unreadable + " render-only; " + compressed + " compressed (" + compressedLow +
            " Low); " + tangentCount + " carry tangents; " + skinnedCount + " skinned; " +
            decalTemplates + " Decal Mesh template(s) (" + decalUnreadable + " unreadable, " +
            decalCompressed + " compressed, " + decalWithTangents + " with tangents); " +
            loadFailures + " load failure(s).");

        if (decalUnreadable > 0)
        {
            Debug.LogError("[BRC/Android] Mesh optimizer audit FAILED: " + decalUnreadable +
                " Decal Mesh template(s) are NOT readable (EasyDecal runtime upload would be refused). " +
                "Run BRC/Android/Restore EasyDecal Mesh Readability.");
            ok = false;
        }
        if (decalCompressed > 0)
        {
            Debug.LogError("[BRC/Android] Mesh optimizer audit FAILED: " + decalCompressed +
                " Decal Mesh template(s) are compressed (this pass must NEVER compress a decal template).");
            ok = false;
        }
        if (decalTemplates < EasyDecalMeshReadability.ExpectedTemplateCount)
        {
            Debug.LogError("[BRC/Android] Mesh optimizer audit FAILED: found only " + decalTemplates +
                " Decal Mesh template(s) (expected " + EasyDecalMeshReadability.ExpectedTemplateCount + ").");
            ok = false;
        }
        if (total == 0)
        {
            Debug.LogError("[BRC/Android] Mesh optimizer audit FAILED: no Mesh assets were found under Assets/ " +
                "(is the AssetDatabase imported?).");
            ok = false;
        }

        if (ok)
        {
            Debug.Log("[BRC/Android] Mesh optimizer validation PASSED: " + decalTemplates +
                " Decal Mesh template(s) readable, 0 compressed; " + readable +
                " readable mesh(es) preserved (readability is never written by this pass).");
            return;
        }

        Fail("[BRC/Android] Mesh optimizer validation FAILED (see errors above).");
    }

    // --------------------------------------------------------------- scan

    private sealed class ProjectScan
    {
        public int SceneFiles;
        public int PrefabFiles;
        public int MeshFilterCount;
        public int MeshRendererCount;
        public int SkinnedRendererCount;
        public int ParticleRendererCount;
        public int MeshColliderCount;
        public int PrefabInstanceCount;
        public int PrefabOverrideCount;
        public int UnresolvedPrefabInstanceCount;
        public int InlineMaterialCount;
        public int InlineMaterialProtectsFileCount;

        public readonly HashSet<string> NormalMappedMaterialGuids = new HashSet<string>(StringComparer.Ordinal);
        public readonly HashSet<string> RenderedMeshGuids = new HashSet<string>(StringComparer.Ordinal);
        public readonly HashSet<string> ReferencedMeshGuids = new HashSet<string>(StringComparer.Ordinal);
        public readonly HashSet<string> ProtectedMeshGuids = new HashSet<string>(StringComparer.Ordinal);
        public readonly HashSet<string> SkinnedMeshGuids = new HashSet<string>(StringComparer.Ordinal);
        public readonly HashSet<string> ColliderMeshGuids = new HashSet<string>(StringComparer.Ordinal);
        public readonly HashSet<string> ParticleMeshGuids = new HashSet<string>(StringComparer.Ordinal);
    }

    private sealed class PrefabInstanceRecord
    {
        public string File;
        public string SourcePrefabGuid;
        public readonly HashSet<string> MaterialOverrideGuids = new HashSet<string>(StringComparer.Ordinal);
        public readonly HashSet<string> MeshOverrideGuids = new HashSet<string>(StringComparer.Ordinal);
    }

    private sealed class YamlBlockState
    {
        public long ClassId;
        public long BlockId;
        public long GameObjectId;
        public string MeshGuid;
        public List<string> MaterialGuids;
        public bool InMaterialList;
        public string InlineShaderGuid;
        public string SourcePrefabGuid;
        public List<string> ModifiedMaterialGuids;
        public List<string> ModifiedMeshGuids;
        public string LastPropertyPath;

        public void Reset()
        {
            ClassId = 0;
            BlockId = 0;
            GameObjectId = 0;
            MeshGuid = null;
            MaterialGuids = null;
            InMaterialList = false;
            InlineShaderGuid = null;
            SourcePrefabGuid = null;
            ModifiedMaterialGuids = null;
            ModifiedMeshGuids = null;
            LastPropertyPath = null;
        }
    }

    private struct ChangedMesh
    {
        public string Path;
        public bool WasReadable;
        public bool Compressed;
        public bool TangentsStripped;
    }

    private sealed class ApplyState
    {
        public bool DryRun;
        public int WouldCompress;
        public int WouldStrip;
        public int MeshAssets;
        public int NonAssetMeshCount;
        public int DecalTemplateCount;
        public int ReadableCount;
        public int SkinnedCount;
        public int TangentCriticalCount;
        public int ColliderMeshCount;
        public int ParticleMeshCount;
        public int RenderedCount;
        public int ReferencedCount;
        public int Compressed;
        public int CompressedTangentCritical;
        public int AlreadyCompressed;
        public int CompressSkippedReadable;
        public int CompressSkippedProtected;
        public int TangentsPresent;
        public int TangentsAbsent;
        public int TangentsStripped;
        public int TangentSkippedUnreferenced;
        public int TangentSkippedProtected;
        public int LoadFailures;
        public int Errors;
        public readonly List<ChangedMesh> Changed = new List<ChangedMesh>();
    }

    private static ProjectScan ScanProject(string projectRoot)
    {
        var scan = new ProjectScan();
        scan.NormalMappedMaterialGuids.UnionWith(DiscoverTangentCriticalMaterialGuids());

        var prefabMeshGuids = new Dictionary<string, HashSet<string>>(StringComparer.Ordinal);
        var prefabInstances = new List<PrefabInstanceRecord>();

        // Pass 1 — prefabs first so prefab-instance material overrides can be
        // resolved against the source prefab's mesh set afterwards.
        foreach (string absolute in EnumerateYamlFiles(projectRoot, "*.prefab"))
        {
            string projectPath = ToProjectPath(projectRoot, absolute);
            var meshesInPrefab = new HashSet<string>(StringComparer.Ordinal);
            ScanYamlFile(absolute, projectPath, scan, prefabInstances, meshesInPrefab);
            string prefabGuid = AssetDatabase.AssetPathToGUID(projectPath);
            if (!string.IsNullOrEmpty(prefabGuid)) prefabMeshGuids[prefabGuid] = meshesInPrefab;
            scan.PrefabFiles++;
        }

        // Pass 2 — the 13 scenes.
        foreach (string absolute in EnumerateYamlFiles(projectRoot, "*.unity"))
        {
            ScanYamlFile(absolute, ToProjectPath(projectRoot, absolute), scan, prefabInstances, null);
            scan.SceneFiles++;
        }

        ResolvePrefabInstances(scan, prefabInstances, prefabMeshGuids);
        return scan;
    }

    private static IEnumerable<string> EnumerateYamlFiles(string projectRoot, string pattern)
    {
        string assetsDir = Path.Combine(projectRoot, "Assets");
        if (!Directory.Exists(assetsDir))
        {
            yield break;
        }
        var files = Directory.GetFiles(assetsDir, pattern, SearchOption.AllDirectories);
        Array.Sort(files, StringComparer.Ordinal);
        for (int i = 0; i < files.Length; i++)
        {
            yield return files[i];
        }
    }

    private static void ScanYamlFile(
        string absolutePath,
        string projectPath,
        ProjectScan scan,
        List<PrefabInstanceRecord> prefabInstances,
        HashSet<string> meshesInPrefab)
    {
        var meshFilterByGameObject = new Dictionary<long, string>();
        var rendererMaterialsByGameObject = new Dictionary<long, List<string>>();
        var inlineMaterialShaderGuids = new HashSet<string>(StringComparer.Ordinal);
        var block = new YamlBlockState();

        using (var reader = new StreamReader(absolutePath, System.Text.Encoding.UTF8, true, 1 << 16))
        {
            string line;
            while ((line = reader.ReadLine()) != null)
            {
                if (line.Length > 6 && line[0] == '-' && line.StartsWith("--- !u!", StringComparison.Ordinal))
                {
                    // New YAML document: flush the previous component block.
                    ApplyBlock(block, scan, prefabInstances, projectPath, meshesInPrefab,
                        inlineMaterialShaderGuids, meshFilterByGameObject, rendererMaterialsByGameObject);
                    block.Reset();
                    long id;
                    block.ClassId = ParseClassId(line, out id);
                    block.BlockId = id;
                    continue;
                }
                if (block.ClassId == 0)
                {
                    continue; // file header (%YAML / %TAG) or a binary/unparsed line
                }
                ParseBlockLine(block, line);
            }
        }
        // Flush the last component block.
        ApplyBlock(block, scan, prefabInstances, projectPath, meshesInPrefab,
            inlineMaterialShaderGuids, meshFilterByGameObject, rendererMaterialsByGameObject);

        // Pair MeshFilter <-> MeshRenderer on the same GameObject: a mesh is
        // render-visible only when both exist, and tangent-protected when any
        // of the renderer's materials needs tangents.
        foreach (KeyValuePair<long, string> pair in meshFilterByGameObject)
        {
            List<string> materials;
            if (!rendererMaterialsByGameObject.TryGetValue(pair.Key, out materials))
                continue;
            scan.RenderedMeshGuids.Add(pair.Value);
            if (materials == null || materials.Count == 0)
                continue;
            for (int i = 0; i < materials.Count; i++)
            {
                if (scan.NormalMappedMaterialGuids.Contains(materials[i]))
                {
                    scan.ProtectedMeshGuids.Add(pair.Value);
                    break;
                }
            }
        }

        // Inline (!u!21) materials are not visible to
        // AssetDatabase.FindAssets("t:Material") (0 exist in this project, but
        // this is the safety net): if one uses a tangent-critical shader,
        // protect every mesh referenced by this file.
        if (inlineMaterialShaderGuids.Count > 0)
        {
            scan.InlineMaterialCount += inlineMaterialShaderGuids.Count;
            bool protectsFile = false;
            foreach (string shaderGuid in inlineMaterialShaderGuids)
            {
                if (IsTangentCriticalShaderGuid(shaderGuid))
                {
                    protectsFile = true;
                    break;
                }
            }
            if (protectsFile && meshFilterByGameObject.Count > 0)
            {
                scan.InlineMaterialProtectsFileCount++;
                foreach (string meshGuid in meshFilterByGameObject.Values)
                    scan.ProtectedMeshGuids.Add(meshGuid);
                Debug.LogWarning("[BRC/Android] Mesh optimizer: inline tangent-critical material in " + projectPath +
                    " -> tangents preserved on all " + meshFilterByGameObject.Count + " mesh(es) in that file.");
            }
        }
    }

    private static void ParseBlockLine(YamlBlockState block, string line)
    {
        // Allocation-free key matching: the real tree carries ~668 MiB of
        // stage-scene YAML, so TrimStart()/StartsWith() on every line would
        // create tens of millions of throwaway strings.
        switch (block.ClassId)
        {
            case 33: // MeshFilter
                if (block.GameObjectId == 0 && LineStartsWithKey(line, "m_GameObject:"))
                {
                    long id;
                    if (TryExtractFileId(line, out id)) block.GameObjectId = id;
                }
                else if (block.MeshGuid == null && LineStartsWithKey(line, "m_Mesh:"))
                {
                    string guid;
                    if (TryExtractGuid(line, out guid)) block.MeshGuid = guid;
                }
                break;

            case 23: // MeshRenderer
                if (block.GameObjectId == 0 && LineStartsWithKey(line, "m_GameObject:"))
                {
                    long id;
                    if (TryExtractFileId(line, out id)) block.GameObjectId = id;
                }
                else if (LineStartsWithKey(line, "m_Materials:"))
                {
                    if (block.MaterialGuids == null) block.MaterialGuids = new List<string>();
                    block.InMaterialList = line.IndexOf("[]", StringComparison.Ordinal) < 0;
                }
                else if (block.InMaterialList)
                {
                    if (IsListItemLine(line))
                    {
                        string guid;
                        if (TryExtractGuid(line, out guid)) block.MaterialGuids.Add(guid);
                    }
                    else
                    {
                        block.InMaterialList = false;
                    }
                }
                break;

            case 137: // SkinnedMeshRenderer
            case 199: // ParticleSystemRenderer
                if (block.GameObjectId == 0 && LineStartsWithKey(line, "m_GameObject:"))
                {
                    long id;
                    if (TryExtractFileId(line, out id)) block.GameObjectId = id;
                }
                else if (block.MeshGuid == null && LineStartsWithKey(line, "m_Mesh:"))
                {
                    string guid;
                    if (TryExtractGuid(line, out guid)) block.MeshGuid = guid;
                }
                break;

            case 64: // MeshCollider
                if (block.MeshGuid == null && LineStartsWithKey(line, "m_Mesh:"))
                {
                    string guid;
                    if (TryExtractGuid(line, out guid)) block.MeshGuid = guid;
                }
                break;

            case 21: // inline Material
                if (LineStartsWithKey(line, "m_Shader:"))
                {
                    string guid;
                    if (TryExtractGuid(line, out guid)) block.InlineShaderGuid = guid;
                }
                break;

            case 1001: // PrefabInstance
                if (LineStartsWithKey(line, "m_SourcePrefab:"))
                {
                    string guid;
                    if (TryExtractGuid(line, out guid)) block.SourcePrefabGuid = guid;
                }
                else if (LineStartsWithKey(line, "propertyPath:"))
                {
                    block.LastPropertyPath = ExtractScalar(line, "propertyPath:");
                }
                else if (LineStartsWithKey(line, "objectReference:"))
                {
                    string guid;
                    if (TryExtractGuid(line, out guid) && !string.IsNullOrEmpty(block.LastPropertyPath))
                    {
                        if (block.LastPropertyPath.StartsWith("m_Materials", StringComparison.Ordinal))
                        {
                            if (block.ModifiedMaterialGuids == null)
                                block.ModifiedMaterialGuids = new List<string>();
                            block.ModifiedMaterialGuids.Add(guid);
                        }
                        else if (block.LastPropertyPath == "m_Mesh"
                                 || block.LastPropertyPath.StartsWith("m_Mesh.", StringComparison.Ordinal)
                                 || block.LastPropertyPath.StartsWith("m_Mesh[", StringComparison.Ordinal))
                        {
                            if (block.ModifiedMeshGuids == null)
                                block.ModifiedMeshGuids = new List<string>();
                            block.ModifiedMeshGuids.Add(guid);
                        }
                    }
                    block.LastPropertyPath = null;
                }
                break;
        }
    }

    /// <summary>
    /// True when the first non-space character starts <paramref name="key"/>
    /// (Unity YAML indents every property with exactly two spaces). No
    /// allocation: the hot path runs once per line of every scene/prefab.
    /// </summary>
    private static bool LineStartsWithKey(string line, string key)
    {
        int index = FirstNonSpace(line);
        if (line.Length - index < key.Length) return false;
        return string.CompareOrdinal(line, index, key, 0, key.Length) == 0;
    }

    // True for a YAML list entry line (`  - ...`).
    private static bool IsListItemLine(string line)
    {
        int index = FirstNonSpace(line);
        return index + 1 < line.Length && line[index] == '-' && line[index + 1] == ' ';
    }

    private static int FirstNonSpace(string line)
    {
        int index = 0;
        while (index < line.Length && (line[index] == ' ' || line[index] == '\t')) index++;
        return index;
    }

    private static void ApplyBlock(
        YamlBlockState block,
        ProjectScan scan,
        List<PrefabInstanceRecord> prefabInstances,
        string projectPath,
        HashSet<string> meshesInPrefab,
        HashSet<string> inlineMaterialShaderGuids,
        Dictionary<long, string> meshFilterByGameObject,
        Dictionary<long, List<string>> rendererMaterialsByGameObject)
    {
        switch (block.ClassId)
        {
            case 33: // MeshFilter
                scan.MeshFilterCount++;
                if (block.MeshGuid != null)
                {
                    meshFilterByGameObject[block.GameObjectId] = block.MeshGuid;
                    scan.ReferencedMeshGuids.Add(block.MeshGuid);
                    if (meshesInPrefab != null) meshesInPrefab.Add(block.MeshGuid);
                }
                break;

            case 23: // MeshRenderer
                scan.MeshRendererCount++;
                if (block.GameObjectId != 0)
                    rendererMaterialsByGameObject[block.GameObjectId] = block.MaterialGuids;
                break;

            case 137: // SkinnedMeshRenderer — never compressed, never stripped.
                scan.SkinnedRendererCount++;
                if (block.MeshGuid != null)
                {
                    scan.SkinnedMeshGuids.Add(block.MeshGuid);
                    scan.RenderedMeshGuids.Add(block.MeshGuid);
                    scan.ReferencedMeshGuids.Add(block.MeshGuid);
                    scan.ProtectedMeshGuids.Add(block.MeshGuid);
                    if (meshesInPrefab != null) meshesInPrefab.Add(block.MeshGuid);
                }
                break;

            case 199: // ParticleSystemRenderer — protected from both steps.
                scan.ParticleRendererCount++;
                if (block.MeshGuid != null)
                {
                    scan.ParticleMeshGuids.Add(block.MeshGuid);
                    scan.RenderedMeshGuids.Add(block.MeshGuid);
                    scan.ReferencedMeshGuids.Add(block.MeshGuid);
                    if (meshesInPrefab != null) meshesInPrefab.Add(block.MeshGuid);
                }
                break;

            case 64: // MeshCollider — protected from both steps.
                scan.MeshColliderCount++;
                if (block.MeshGuid != null)
                {
                    scan.ColliderMeshGuids.Add(block.MeshGuid);
                    scan.ReferencedMeshGuids.Add(block.MeshGuid);
                    if (meshesInPrefab != null) meshesInPrefab.Add(block.MeshGuid);
                }
                break;

            case 21: // inline Material
                if (block.InlineShaderGuid != null)
                    inlineMaterialShaderGuids.Add(block.InlineShaderGuid);
                break;

            case 1001: // PrefabInstance
                scan.PrefabInstanceCount++;
                bool hasMaterialOverrides = block.ModifiedMaterialGuids != null && block.ModifiedMaterialGuids.Count > 0;
                bool hasMeshOverrides = block.ModifiedMeshGuids != null && block.ModifiedMeshGuids.Count > 0;
                if (hasMaterialOverrides || hasMeshOverrides)
                {
                    var record = new PrefabInstanceRecord
                    {
                        File = projectPath,
                        SourcePrefabGuid = block.SourcePrefabGuid,
                    };
                    if (hasMaterialOverrides) record.MaterialOverrideGuids.UnionWith(block.ModifiedMaterialGuids);
                    if (hasMeshOverrides) record.MeshOverrideGuids.UnionWith(block.ModifiedMeshGuids);
                    prefabInstances.Add(record);
                    scan.PrefabOverrideCount++;
                }
                break;
        }
    }

    private static void ResolvePrefabInstances(
        ProjectScan scan,
        List<PrefabInstanceRecord> records,
        Dictionary<string, HashSet<string>> prefabMeshGuids)
    {
        foreach (PrefabInstanceRecord record in records)
        {
            // A `m_Mesh` override replaces the prefab's mesh; keep its tangents
            // because we cannot prove which material renders it at runtime.
            if (record.MeshOverrideGuids.Count > 0)
            {
                foreach (string meshGuid in record.MeshOverrideGuids)
                    scan.ProtectedMeshGuids.Add(meshGuid);
            }

            bool tangentCriticalOverride = false;
            foreach (string materialGuid in record.MaterialOverrideGuids)
            {
                if (scan.NormalMappedMaterialGuids.Contains(materialGuid))
                {
                    tangentCriticalOverride = true;
                    break;
                }
            }
            if (!tangentCriticalOverride)
                continue;

            HashSet<string> prefabMeshes;
            if (!string.IsNullOrEmpty(record.SourcePrefabGuid)
                && prefabMeshGuids.TryGetValue(record.SourcePrefabGuid, out prefabMeshes)
                && prefabMeshes.Count > 0)
            {
                foreach (string meshGuid in prefabMeshes)
                    scan.ProtectedMeshGuids.Add(meshGuid);
            }
            else
            {
                scan.UnresolvedPrefabInstanceCount++;
                if (scan.UnresolvedPrefabInstanceCount <= LogLimit)
                {
                    Debug.LogWarning("[BRC/Android] Mesh optimizer: prefab instance with a tangent-critical " +
                        "material override but an unresolvable source prefab in " + record.File +
                        " — its meshes could not be protected by name.");
                }
            }
        }
    }

    // ------------------------------------------------------------ discovery

    private static HashSet<string> DiscoverTangentCriticalMaterialGuids()
    {
        var result = new HashSet<string>(StringComparer.Ordinal);
        string[] guids = AssetDatabase.FindAssets("t:Material");
        foreach (string guid in guids)
        {
            string path = AssetDatabase.GUIDToAssetPath(guid);
            if (string.IsNullOrEmpty(path) || !path.StartsWith("Assets/", StringComparison.Ordinal))
                continue;
            Material material = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (material == null)
                continue;
            if (IsTangentCriticalMaterial(material))
                result.Add(guid);
        }
        return result;
    }

    private static bool IsTangentCriticalMaterial(Material material)
    {
        Shader shader = material.shader;
        if (shader != null)
        {
            string name = shader.name;
            for (int i = 0; i < TangentCriticalShaderExact.Length; i++)
            {
                if (string.Equals(name, TangentCriticalShaderExact[i], StringComparison.Ordinal))
                    return true;
            }
            for (int i = 0; i < TangentCriticalShaderPrefixes.Length; i++)
            {
                if (name.StartsWith(TangentCriticalShaderPrefixes[i], StringComparison.Ordinal))
                    return true;
            }
        }

        for (int i = 0; i < TangentTextureProperties.Length; i++)
        {
            string property = TangentTextureProperties[i];
            if (material.HasProperty(property) && material.GetTexture(property) != null)
                return true;
        }
        return false;
    }

    private static bool IsTangentCriticalShaderName(string shaderName)
    {
        for (int i = 0; i < TangentCriticalShaderExact.Length; i++)
        {
            if (string.Equals(shaderName, TangentCriticalShaderExact[i], StringComparison.Ordinal))
                return true;
        }
        for (int i = 0; i < TangentCriticalShaderPrefixes.Length; i++)
        {
            if (shaderName.StartsWith(TangentCriticalShaderPrefixes[i], StringComparison.Ordinal))
                return true;
        }
        return false;
    }

    private static bool IsTangentCriticalShaderGuid(string shaderGuid)
    {
        string path = AssetDatabase.GUIDToAssetPath(shaderGuid);
        if (string.IsNullOrEmpty(path))
            return false;
        Shader shader = AssetDatabase.LoadAssetAtPath<Shader>(path);
        return shader != null && IsTangentCriticalShaderName(shader.name);
    }

    private static bool IsSkinnedMesh(Mesh mesh, string guid, ProjectScan scan)
    {
        if (scan != null && scan.SkinnedMeshGuids.Contains(guid))
            return true;
        if (mesh.blendShapeCount > 0)
            return true;
        Matrix4x4[] bindposes = mesh.bindposes;
        if (bindposes != null && bindposes.Length > 0)
            return true;
        if (mesh.HasVertexAttribute(VertexAttribute.BlendWeight))
            return true;
        if (mesh.HasVertexAttribute(VertexAttribute.BlendIndices))
            return true;
        return false;
    }

    private static bool IsDecalMeshTemplate(string assetPath)
    {
        string normalized = assetPath.Replace('\\', '/');
        string fileName = Path.GetFileName(normalized);
        return fileName.StartsWith(DecalMeshFilePrefix, StringComparison.Ordinal)
               && fileName.EndsWith(".asset", StringComparison.OrdinalIgnoreCase);
    }

    // -------------------------------------------------------------- parsing

    private static long ParseClassId(string line, out long blockId)
    {
        blockId = 0;
        int marker = line.IndexOf("!u!", StringComparison.Ordinal);
        if (marker < 0)
            return 0;
        int start = marker + 3;
        int end = start;
        while (end < line.Length && line[end] >= '0' && line[end] <= '9')
            end++;
        if (end == start)
            return 0;
        long classId;
        if (!long.TryParse(line.Substring(start, end - start), NumberStyles.None,
                CultureInfo.InvariantCulture, out classId))
            return 0;

        int ampersand = line.IndexOf('&', end);
        if (ampersand >= 0)
        {
            int idStart = ampersand + 1;
            int idEnd = idStart;
            while (idEnd < line.Length && line[idEnd] >= '0' && line[idEnd] <= '9')
                idEnd++;
            if (idEnd > idStart)
            {
                long.TryParse(line.Substring(idStart, idEnd - idStart), NumberStyles.None,
                    CultureInfo.InvariantCulture, out blockId);
            }
        }
        return classId;
    }

    private static bool TryExtractFileId(string line, out long fileId)
    {
        fileId = 0;
        int key = line.IndexOf("fileID:", StringComparison.Ordinal);
        if (key < 0)
            return false;
        int start = key + "fileID:".Length;
        while (start < line.Length && line[start] == ' ')
            start++;
        bool negative = false;
        if (start < line.Length && line[start] == '-')
        {
            negative = true;
            start++;
        }
        int end = start;
        while (end < line.Length && line[end] >= '0' && line[end] <= '9')
            end++;
        if (end == start)
            return false;
        long value;
        if (!long.TryParse(line.Substring(start, end - start), NumberStyles.None,
                CultureInfo.InvariantCulture, out value))
            return false;
        fileId = negative ? -value : value;
        return true;
    }

    /// <summary>
    /// Extracts a 32-hex `guid:` token. Returns false for Unity built-in
    /// resources (all built-in GUIDs start with 16 zeros: default resources,
    /// <c>unity_builtin_extra</c>, and the null reference).
    /// </summary>
    private static bool TryExtractGuid(string line, out string guid)
    {
        guid = null;
        int key = line.IndexOf("guid:", StringComparison.Ordinal);
        if (key < 0)
            return false;
        int start = key + "guid:".Length;
        while (start < line.Length && line[start] == ' ')
            start++;
        int end = start;
        while (end < line.Length && IsHexDigit(line[end]))
            end++;
        if (end - start != 32)
            return false;
        guid = line.Substring(start, 32);
        return !IsBuiltInGuid(guid);
    }

    private static bool IsHexDigit(char c)
    {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    }

    private static bool IsBuiltInGuid(string guid)
    {
        if (string.IsNullOrEmpty(guid) || guid.Length != 32)
            return true;
        for (int i = 0; i < 16; i++)
        {
            if (guid[i] != '0')
                return false;
        }
        return true;
    }

    private static string ExtractScalar(string line, string key)
    {
        int index = line.IndexOf(key, StringComparison.Ordinal);
        if (index < 0)
            return null;
        return line.Substring(index + key.Length).Trim();
    }

    // -------------------------------------------------------------- helpers

    private static string ProjectRoot
    {
        get { return Path.GetFullPath(Path.Combine(Application.dataPath, "..")); }
    }

    private static string ToProjectPath(string projectRoot, string absolutePath)
    {
        string full = Path.GetFullPath(absolutePath).Replace('\\', '/');
        string root = Path.GetFullPath(projectRoot).Replace('\\', '/').TrimEnd('/');
        if (full.StartsWith(root + "/", StringComparison.Ordinal))
            return full.Substring(root.Length + 1);
        return full;
    }

    // Fails the pass. Batchmode throws BuildFailedException (Unity exits
    // non-zero, logs flushed); the interactive Editor only logs.
    private static void Fail(string message)
    {
        Debug.LogError(message);
        if (Application.isBatchMode)
            throw new UnityEditor.Build.BuildFailedException(message);
    }
}
