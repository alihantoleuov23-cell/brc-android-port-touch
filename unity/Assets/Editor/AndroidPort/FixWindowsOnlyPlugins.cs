// BRC Android port: enforce Windows-only / unused managed plugin exclusions.
//
// Background: Phase 2 added `Android: enabled 0` entries to these .metas, but
// left `Any: enabled 1` — and Any Platform wins, so Unity kept feeding
// Rewired_Windows*.dll etc. to IL2CPP for Android (fatal VTable errors).
// This fixup sets Any=0 and enables ONLY StandaloneWindows64 (these are
// Windows/console-SDK shims — they must never load on Linux or Android),
// letting Unity itself rewrite the YAML (no hand-edited schema risk).
//
// Pass 9 (P9-05) also excludes five editor/tooling assemblies that no shipped
// script, serialized asset or DLL references:
//   Unity.Recorder.dll, Unity.Recorder.Base.dll, Unity.MemoryProfiler.dll,
//   Unity.ProBuilder.Csg.dll, Unity.ProBuilder.Stl.dll
// Verified offline: 0 C# refs under Assets/, 0 serialized GUID refs, and 0
// AssemblyRefs from any shipped DLL (Unity.ProBuilder.dll references only
// Unity.ProBuilder.KdTree + Unity.ProBuilder.Poly2Tri, which stay Any-platform).
//
// Run: Unity -batchmode -nographics -quit -projectPath unity-project \
//        -executeMethod FixWindowsOnlyPlugins.Apply -logFile logs/fix-plugins.log
// Idempotent: safe to re-run; logs a before/after compatibility table.
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;

public static class FixWindowsOnlyPlugins
{
    // Managed Windows/console-SDK shims. Rewired_Core stays Any-platform.
    private static readonly string[] WindowsOnlyDlls = new[]
    {
        "Assets/Plugins/Rewired_Windows.dll",
        "Assets/Plugins/Rewired_Windows_Functions.dll",
        "Assets/Plugins/com.rlabrecque.steamworks.net.dll",
        "Assets/Plugins/GalaxyCSharp.dll",
        "Assets/Plugins/GdkUtilities.dll",
        "Assets/Plugins/XGamingRuntime.dll",
        "Assets/Plugins/XblPCSandbox.dll",
        "Assets/Plugins/SonyNP.dll",
        "Assets/Plugins/SonyPS4SaveData.dll",
    };

    // Editor/tooling assemblies unused by the shipped game on every platform.
    // Recorder/Recorder.Base = editor capture tooling; MemoryProfiler = editor
    // memory profiling; ProBuilder.Csg/Stl = editor-only constructive solid
    // geometry + STL export helpers (the runtime ProBuilder assembly never
    // references them). Excluding them from Android also keeps them out of the
    // IL2CPP build, where they were previously dragged in by Any=1.
    private static readonly string[] UnusedEditorAndProBuilderDlls = new[]
    {
        "Assets/Plugins/Unity.Recorder.dll",
        "Assets/Plugins/Unity.Recorder.Base.dll",
        "Assets/Plugins/Unity.MemoryProfiler.dll",
        "Assets/Plugins/Unity.ProBuilder.Csg.dll",
        "Assets/Plugins/Unity.ProBuilder.Stl.dll",
    };

    [MenuItem("BRC/Android/Fix Windows-only plugin exclusions")]
    public static void ApplyMenu() { Apply(); }

    public static void Apply()
    {
        var allDlls = new List<string>(WindowsOnlyDlls.Length + UnusedEditorAndProBuilderDlls.Length);
        allDlls.AddRange(WindowsOnlyDlls);
        allDlls.AddRange(UnusedEditorAndProBuilderDlls);

        int changed = 0;
        foreach (string path in allDlls)
        {
            var pi = AssetImporter.GetAtPath(path) as PluginImporter;
            if (pi == null)
            {
                Debug.LogWarning($"[BRC/Android][plugins] Missing importer (skipped): {path}");
                continue;
            }
            bool beforeAny = pi.GetCompatibleWithAnyPlatform();
            bool beforeAndroid = pi.GetCompatibleWithPlatform(BuildTarget.Android);
            Debug.Log($"[BRC/Android][plugins] BEFORE {path}: Any={beforeAny}, Android={beforeAndroid}, " +
                $"Editor={pi.GetCompatibleWithEditor()}, StandaloneW64={pi.GetCompatibleWithPlatform(BuildTarget.StandaloneWindows64)}");

            pi.SetCompatibleWithAnyPlatform(false);
            pi.SetCompatibleWithEditor(false);
            pi.SetCompatibleWithPlatform(BuildTarget.Android, false);
            pi.SetCompatibleWithPlatform(BuildTarget.iOS, false);
            pi.SetCompatibleWithPlatform(BuildTarget.StandaloneWindows, false);
            // These DLLs are Windows/console-SDK shims (Win32 P/Invokes and
            // GDK/Steam/Sony managed layers) or unused editor tooling: enable
            // them on Windows 64 only.
            pi.SetCompatibleWithPlatform(BuildTarget.StandaloneWindows64, true);
            pi.SetCompatibleWithPlatform(BuildTarget.StandaloneLinux64, false);

            if (AssetDatabase.WriteImportSettingsIfDirty(path))
                changed++;
            Debug.Log($"[BRC/Android][plugins] AFTER  {path}: Any={pi.GetCompatibleWithAnyPlatform()}, " +
                $"Android={pi.GetCompatibleWithPlatform(BuildTarget.Android)}, Editor={pi.GetCompatibleWithEditor()}, " +
                $"StandaloneW64={pi.GetCompatibleWithPlatform(BuildTarget.StandaloneWindows64)}, " +
                $"StandaloneL64={pi.GetCompatibleWithPlatform(BuildTarget.StandaloneLinux64)} (expected false)");
        }
        AssetDatabase.SaveAssets();
        AssetDatabase.Refresh();
        Debug.Log($"[BRC/Android][plugins] Done. Import settings rewritten for {changed}/{allDlls.Count} DLLs. " +
            "Excluded DLLs are enabled for StandaloneWindows64 ONLY (Editor/Android/iOS/Linux64 disabled). " +
            "Rewired_Core and all shared managed libs untouched (Any-platform).");
    }
}
