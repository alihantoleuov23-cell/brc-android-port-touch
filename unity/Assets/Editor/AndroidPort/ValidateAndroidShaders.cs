// BRC Android port: validates every re-authored shader for GLES3/Vulkan safety
// BEFORE the 86-bundle rebuild. Fails the build gate on:
//   E1. Any remaining AssetRipper dummy (DummyShaderTextExporter) in bundle
//       sources, Assets/Shader or Assets/Resources.
//   E2. Desktop-only constructs: #pragma target 4.6+/5.0, geometry/hull/domain
//       stages, compute kernels, D3D-only semantics in custom shaders.
//   E3. Missing custom shader names (the 46 gameplay shaders must all exist).
//   E4. Materials with missing/broken shader references.
// Warns (non-fatal) on: runtime-driven property renames (_SwirlControl,
// _MovementAlpha), missing _MainTex defaults, terrain/PP shader leftovers.
// Run via menu BRC/Android/Validate Shaders for Android. The bundle builder
// calls Validate(logOnly: true) and aborts on failure.
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;

public static class ValidateAndroidShaders
{
    // Every gameplay shader that must exist exactly once per name in the project.
    public static readonly string[] RequiredCustomShaders = new[]
    {
        "Custom/Outline", "Custom/ScreenWorldSpace",
        "Easy Decal/ED Standard (Metallic, Vertex Alpha, Cutoff)",
        "Easy Decal/Unlit/ED Alpha",
        "Graphy/Graph Mobile", "Graphy/Graph Standard",
        "Reptile/AlwaysVisible", "Reptile/Ambient Character",
        "Reptile/Ambient Environment", "Reptile/Ambient Environment Cutout",
        "Reptile/Ambient Environment Cutout No Lightmap",
        "Reptile/Ambient Environment Decal",
        "Reptile/Ambient Environment Glass",
        "Reptile/Ambient Environment No Lightmap",
        "Reptile/Ambient Environment Transparent", "Reptile/Ambient UV Move",
        "Reptile/CelShader", "Reptile/celShaderAlphaCutoff",
        "Reptile/celShaderWithOutline",
        "Reptile/celShaderWithOutlineGPUInstancing",
        "Reptile/celShaderWithOutlineRim", "Reptile/collectableShader",
        "Reptile/collectableShineShader", "Reptile/ExplosionShader",
        "Reptile/Light", "Reptile/MapPins", "Reptile/Minimap",
        "Reptile/Osaka Blink", "Reptile/Osaka Fog", "Reptile/ReptileLensFlare",
        "Reptile/Skybox/Panoramic", "Reptile/Skybox/XboxSeriesPanoramic",
        "Reptile/Sprite Sheet Animation", "Reptile/SunFlareReplacement",
        "Reptile/SunFlareSimple", "Reptile/Unlit/ED Swirl",
        "Reptile/Unlit/Empty ED Swirl", "Reptile/Water",
        "Shader Forge/DisolveEffect", "Shader Forge/DisolveEffectTransparent",
        "Shader Forge/DisolveEffectWithTex", "Standard Triplanar",
        "Unlit/DreamSwirlShader", "Unlit/MarkerShineShader", "Unlit/SwirlShader",
        "Unlit/Transparent Color",
        // Package-free ProBuilder preview shaders (re-authored in place).
        "ProBuilder/Standard Vertex Color", "ProBuilder/Unlit Solid Color",
        "ProBuilder/UnlitVertexColor",
    };

    // Runtime-driven property names (C# SetFloat/SetColor targets) that must
    // survive every re-author. Checked via ShaderUtil, warning only.
    private static readonly string[] RuntimeProperties = new[]
    {
        "_SwirlControl", "_MovementAlpha", "_MainTex", "_Color",
    };

    private static readonly Regex Target50 = new Regex(@"#pragma\s+target\s+([45])\.\d",
        RegexOptions.Compiled);
    private static readonly Regex BadStage = new Regex(
        @"#pragma\s+(geometry|hull|domain)\b|#pragma\s+kernel\b",
        RegexOptions.Compiled);

    // P8-02: every runtime shader must live in exactly one place.
    private const string BundleRootFolder = "Assets/AssetBundles";
    private const string CanonicalBundleShaderFolder = "Assets/AssetBundles/common_game_shaders/Shader";
    private static readonly Regex ShaderNameDeclaration =
        new Regex("^\\s*Shader\\s+\"([^\"]+)\"", RegexOptions.Multiline | RegexOptions.Compiled);

    /// <summary>
    /// Every `.shader` file under Assets/AssetBundles/ (text-level, so the answer
    /// does not depend on the AssetDatabase import order).
    /// </summary>
    private static IEnumerable<string> EnumerateBundleShaderFiles()
    {
        string root = Path.GetFullPath(Path.Combine(Application.dataPath, "..", BundleRootFolder));
        if (!Directory.Exists(root)) yield break;
        foreach (string absolute in Directory.GetFiles(root, "*.shader", SearchOption.AllDirectories))
        {
            string full = Path.GetFullPath(absolute);
            string project = Path.GetFullPath(Path.Combine(Application.dataPath, ".."));
            string prefix = project.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
            yield return full.StartsWith(prefix, System.StringComparison.Ordinal)
                ? full.Substring(prefix.Length).Replace('\\', '/')
                : full.Replace('\\', '/');
        }
    }

    [MenuItem("BRC/Android/Validate Shaders for Android")]
    public static void ValidateMenu() { Validate(logOnly: false); }

    public static bool Validate(bool logOnly)
    {
        var errors = new List<string>();
        var warnings = new List<string>();

        string[] shaderPaths = AssetDatabase.FindAssets("t:Shader")
            .Select(AssetDatabase.GUIDToAssetPath).ToArray();

        // E1: leftover dummies (in shippable locations — the ProBuilder editor
        // picking stubs under Assets/Shader/Hidden_ProBuilder* and
        // Assets/Resources/materials are editor-only and intentionally kept).
        // NOTE: the skip is narrowed to the Hidden_ProBuilder* picking stubs so
        // the three SHIPPED ProBuilder shaders (ProBuilder/Standard Vertex Color,
        // ProBuilder/Unlit Solid Color, ProBuilder/UnlitVertexColor) really are
        // validated — they serialize into gameplay bundles.
        foreach (string p in shaderPaths)
        {
            if (!p.StartsWith("Assets/")) continue; // skip Packages
            if (p.Contains("Hidden_ProBuilder")) continue; // editor-only picking stubs
            string text = File.ReadAllText(p);
            if (text.Contains("DummyShaderTextExporter"))
                errors.Add($"E1 dummy shader not re-authored: {p}");
        }

        // E2: desktop-only constructs in PROJECT shaders (packages exempt).
        // NOTE: unmodified upstream UPM mirrors under Assets/Shaders/UPM/
        // (postprocessing 3.4.0, textmeshpro 3.0.6 shader-only copies — no .cs,
        // no .asmdef, so no duplicate DLL types) are exempt exactly like
        // Packages/. PPv2 ships desktop-only passes (target 4.5/5.0) for
        // effects gated off on mobile (SSR, multi-scale VO, DoF, debug
        // monitors — see docs/SHADERS.md section 5); exclude_renderers drops
        // the GLES-incompatible passes, and the Android bundle-build log scan
        // remains the real compile proof for those files.
        foreach (string p in shaderPaths)
        {
            if (!p.StartsWith("Assets/")) continue;
            if (p.StartsWith("Assets/Shaders/UPM/")) continue; // upstream mirror
            string text = File.ReadAllText(p);
            var m = Target50.Match(text);
            if (m.Success && (m.Groups[1].Value == "5" || m.Groups[1].Value == "4"))
                errors.Add($"E2 {p} uses #pragma target {m.Groups[0].Value} (max 3.5 for mobile)");
            if (BadStage.IsMatch(text))
                errors.Add($"E2 {p} uses geometry/tessellation/compute stages (unsupported on mobile GPUs)");
        }

        // E3: required custom shaders present and loadable.
        foreach (string name in RequiredCustomShaders)
        {
            Shader s = Shader.Find(name);
            if (s == null)
                errors.Add($"E3 required gameplay shader missing (Shader.Find failed): {name}");
        }

        // E4: materials with missing shaders.
        foreach (string guid in AssetDatabase.FindAssets("t:Material"))
        {
            string p = AssetDatabase.GUIDToAssetPath(guid);
            if (!p.StartsWith("Assets/")) continue;
            var mat = AssetDatabase.LoadAssetAtPath<Material>(p);
            if (mat != null && mat.shader == null)
                errors.Add($"E4 material has missing shader: {p}");
        }

        // E5: no duplicate shader names under Assets/AssetBundles/ (P8-02).
        // AssetRipper re-exported one copy per depot bundle that embedded a
        // shader (161 files for 48 names, each copy with its own GUID), which
        // split every shader into 2-13 independent assets: shader RAM/PSOs were
        // duplicated, ShaderVariantCollection entries resolved to copies in other
        // bundles (injecting cross-bundle dependencies into common_game_shaders),
        // and `Shader.Find` became import-order dependent. Text-level scan so the
        // result does not depend on AssetDatabase import order.
        var bundleShaderNames = new Dictionary<string, List<string>>();
        foreach (string p in EnumerateBundleShaderFiles())
        {
            string text = File.ReadAllText(p);
            Match m = ShaderNameDeclaration.Match(text);
            if (!m.Success)
            {
                warnings.Add($"E5 no Shader \"...\" declaration in bundle shader: {p}");
                continue;
            }
            string name = m.Groups[1].Value;
            List<string> owners;
            if (!bundleShaderNames.TryGetValue(name, out owners))
            {
                owners = new List<string>();
                bundleShaderNames.Add(name, owners);
            }
            owners.Add(p);
            if (!p.StartsWith(CanonicalBundleShaderFolder + "/"))
                warnings.Add($"E5 shader outside {CanonicalBundleShaderFolder}: {p} (run BRC/Android/Deduplicate & Verify Bundle Shaders)");
        }
        int duplicateShaderNames = 0;
        foreach (var pair in bundleShaderNames.OrderBy(kv => kv.Key, System.StringComparer.Ordinal))
        {
            if (pair.Value.Count <= 1) continue;
            duplicateShaderNames++;
            errors.Add($"E5 duplicate shader name '{pair.Key}' declared by {pair.Value.Count} files: " +
                string.Join(", ", pair.Value.ToArray()));
        }

        // W: runtime property survival.
        foreach (string name in new[] { "Reptile/Unlit/ED Swirl", "Reptile/Unlit/Empty ED Swirl", "Unlit/DreamSwirlShader" })
        {
            Shader s = Shader.Find(name);
            if (s == null) continue;
            foreach (string prop in RuntimeProperties)
            {
                bool found = false;
                for (int i = 0; i < ShaderUtil.GetPropertyCount(s); i++)
                    if (ShaderUtil.GetPropertyName(s, i) == prop) { found = true; break; }
                if (!found)
                    warnings.Add($"W {name} lost runtime property {prop} (game code drives it!)");
            }
        }

        foreach (string w in warnings) Debug.LogWarning("[BRC/Android] " + w);
        if (errors.Count == 0)
        {
            Debug.Log($"[BRC/Android] Shader validation PASSED: {shaderPaths.Length} shaders, " +
                $"{RequiredCustomShaders.Length} required gameplay shaders present, " +
                $"{bundleShaderNames.Count} bundle shader names / {duplicateShaderNames} duplicate names, 0 errors " +
                $"({warnings.Count} warnings).");
            return true;
        }
        foreach (string e in errors.Take(60)) Debug.LogError("[BRC/Android] " + e);
        if (errors.Count > 60)
            Debug.LogError($"[BRC/Android] ... and {errors.Count - 60} more errors.");
        if (!logOnly)
            EditorUtility.DisplayDialog("Android Shader Validation",
                $"{errors.Count} errors, {warnings.Count} warnings. See Console.", "OK");
        return false;
    }
}
