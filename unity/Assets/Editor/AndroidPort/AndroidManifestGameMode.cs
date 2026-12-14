// BRC Android port — Track 2/T2.3 "Android Game Mode" manifest + resource injection,
// plus Pass 9 / P9-07 AssetBundle `aaptOptions.noCompress` injection.
//
// WHY THIS EXISTS
// ---------------
// T2.3 wants Android 12+ "Game Mode" scheduling hints. `ProjectSettings.asset`
// carries `AndroidIsGame: 1`, but Unity 2021.3.27f1 has NO PlayerSettings API
// for `android:isGame`, `android:appCategory` or `game-mode-config`, and it
// does NOT emit any of them into the generated manifest (verified 2026-12-08
// with `aapt2 dump xmltree`: the <application> node had only label / icon /
// extractNativeLibs). Those serialized/PlayerSettings fields are inert in this
// Unity version.
//
// This post-processor rewrites the generated Gradle launcher manifest with a
// real XML DOM (System.Xml.XmlDocument + XmlNamespaceManager) right before
// Gradle builds, so the MERGED manifest in the APK carries:
//
//   <application
//       android:isGame="true"                (legacy flag, kept for the aapt proof)
//       android:appCategory="game"           (API 26+ replacement for isGame)
//       android:allowBackup="false"
//       android:usesCleartextTraffic="false" (non-development builds only)>
//     <meta-data
//         android:name="android.app.game_mode_config"
//         android:resource="@xml/game_mode_config" />
//   </application>
//
// and writes `launcher/src/main/res/xml/game_mode_config.xml`
// (`supportsBatteryGameMode` + `supportsPerformanceGameMode`) so the meta-data
// reference resolves at resource-link time.
//
// STANDALONE APK ASSETBUNDLES (Pass 9 / P9-07)
// --------------------------------------------
// Unity copies `Assets/StreamingAssets/Assets/<bundle>` into
// `unityLibrary/src/main/assets/Assets/<bundle>`. Those bundle files have NO
// file extension, so Unity's own `unityStreamingAssets` noCompress list (built
// from StreamingAssets extensions) never covers them and AAPT deflates them.
// A deflated entry cannot be served by the APK offset reader, so
// `AssetBundle.LoadFromFileAsync(jarPath)` fails and the runtime falls back to
// `UnityWebRequestAssetBundle`, which copies the whole bundle into RAM (the
// 305 MB `music` bundle!). This post-processor therefore appends a managed
// `noCompress += [...]` block naming every shipped bundle to BOTH Gradle
// modules. Each block is wrapped in markers and replaced on every run, so the
// patch is idempotent and never fights Unity's regenerated template.
//
// BEHAVIOUR
// ---------
// * XML DOM, not regex: attributes are namespace-aware (`android=…/apk/res/android`)
//   and every attribute is set/updated in place — re-running on an already
//   patched Gradle project is idempotent and never duplicates the <meta-data>.
// * Self-closing `<application … />` templates become `<application …>…</application>`
//   automatically when the <meta-data> child is appended.
// * `android:usesCleartextTraffic` is only forced to "false" for
//   non-development builds; dev builds leave the attribute as-is (profiler /
//   local tooling may legitimately use plain HTTP).
// * Non-development builds also have every generated
//   `<uses-permission android:name="android.permission.INTERNET" />` removed:
//   `forceInternetPermission = false` only selects Unity's "Auto" mode, which
//   still injects INTERNET for UnityWebRequest users even though BRC only ever
//   loads `file://` bundles (no sockets). Dev builds keep the permission.
// * Logs one line per generated project; warning (not failure) when no
//   manifest is found so unrelated editor flows cannot break.
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Xml;
using UnityEditor;
using UnityEditor.Android;
using UnityEngine;

public class AndroidManifestGameMode : IPostGenerateGradleAndroidProject
{
    private const string AndroidNamespace = "http://schemas.android.com/apk/res/android";
    private const string GameModeMetaDataName = "android.app.game_mode_config";
    private const string GameModeConfigResourceRef = "@xml/game_mode_config";
    private const string GameModeConfigEntry = "res/xml/game_mode_config.xml";
    private const string InternetPermissionName = "android.permission.INTERNET";

    // Pass 9 / P9-Input-Clean: AndroidInputDeviceProbe drives the gamepad's own
    // vibrators (API 31+ InputDevice.getVibratorManager) and the device vibrator
    // (API 26+ VibrationEffect / legacy vibrate(long)). Both throw
    // SecurityException without this permission, and Unity 2021.3's generated
    // manifest never declares it unless a PlayerSettings "Vibration" toggle is
    // set — which this project does not use. Injecting it here (idempotently)
    // is what makes rumble audible on device.
    private const string VibratePermissionName = "android.permission.VIBRATE";

    // --- Pass 9 / P9-07: standalone APK AssetBundle noCompress --------------
    private const string AssetBundlesAssetSubdirectory = "Assets";
    private const string BundleManifestProjectPath = "Resources/AndroidPort/assetbundle_manifest.txt";
    private const string NoCompressBlockBeginMarker = "// BRC-P9-07-BEGIN AssetBundle noCompress (managed — do not edit by hand)";
    private const string NoCompressBlockEndMarker = "// BRC-P9-07-END AssetBundle noCompress";

    // --- Phase D1-02: thin APK `.fods` strip --------------------------------
    // Unity stages StreamingAssets/Languages/*.fods into
    // unityLibrary/src/main/assets/Languages/. The thin (playtest/release) APK
    // must NOT ship them (-20 MB uncompressed); dev builds keep them so the
    // legacy APK-extraction path still works for iteration.
    private const string LanguagesAssetSubdirectory = "Languages";

    // --- Phase D1-03: bundle clean-room `common_game_shaders` in APK --------
    private const string CommonGameShadersBundleName = "common_game_shaders";
    private const long CommonGameShadersMinBytes = 100 * 1024;

    // --- Phase D3-03: Java SAF helper staging + manifest <activity> ---------
    private const string SafImporterFileName = "BrcSafImporter.java";
    private const string SafPickerFileName = "BrcSafPickerActivity.java";
    private const string SaveBackupFileName = "BrcSaveBackup.java";
    private const string SafActivityName = "red.cyberhead.brc.BrcSafPickerActivity";

    // Verbatim payload requested by P7-11 (Android 12+ Game Mode contract).
    private const string GameModeConfigXml =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n" +
        "<game-mode-config xmlns:android=\"http://schemas.android.com/apk/res/android\"\n" +
        "    android:supportsBatteryGameMode=\"true\"\n" +
        "    android:supportsPerformanceGameMode=\"true\" />\n";

    public int callbackOrder
    {
        get { return 1; }
    }

    public void OnPostGenerateGradleAndroidProject(string path)
    {
        bool developmentBuild = EditorUserBuildSettings.development;

        // `path` is the unityLibrary project root; the launcher manifest is a
        // sibling and is the MAIN manifest (its <application> attributes win
        // in the manifest merge). Patch the launcher first; fall back to the
        // library manifest only when the launcher module is absent.
        string launcherRoot = Path.GetFullPath(Path.Combine(path, "..", "launcher"));
        string launcherManifest = Path.Combine(launcherRoot, "src/main/AndroidManifest.xml");
        string libraryManifest = Path.Combine(path, "src/main/AndroidManifest.xml");

        string moduleRoot;
        string manifestPath;
        if (File.Exists(launcherManifest))
        {
            moduleRoot = launcherRoot;
            manifestPath = launcherManifest;
        }
        else if (File.Exists(libraryManifest))
        {
            moduleRoot = path;
            manifestPath = libraryManifest;
        }
        else
        {
            Debug.LogWarning("[BRC/Android] game-mode manifest post-processor found no manifest to patch " +
                "(unityLibrary root: " + path + ") — isGame/appCategory/game_mode_config NOT applied.");
            return;
        }

        bool manifestPatched = TryPatchManifest(manifestPath, developmentBuild);
        bool resourceWritten = TryWriteGameModeConfigResource(moduleRoot);

        // Phase D1-02 — strip `.fods` from thin/playtest APK staging.
        // Dev builds keep them for legacy extraction testing.
        bool keepFods = developmentBuild
            || string.Equals(System.Environment.GetEnvironmentVariable("BRC_KEEP_FODS"),
                "1", System.StringComparison.Ordinal);
        int fodsStripped = 0;
        bool fodsHandled = TryStripFodsFromStaging(path, keepFods, out fodsStripped);

        // Phase D1-03 — stage the clean-room Android `common_game_shaders`
        // bundle into APK `assets/Assets/` BEFORE the noCompress patch runs, so
        // the disk scan already sees it. Throws BuildFailedException when the
        // donor is missing or suspiciously small (never ship a shader-less APK).
        bool shadersStaged = TryStageCommonGameShaders(path);

        // Phase D3-03 — stage the pure-framework SAF helper Java sources.
        // Throws BuildFailedException when the sources are missing.
        bool safStaged = TryStageSafHelper(path);

        // Pass 9 / P9-Input-Clean: haptics need android.permission.VIBRATE.
        // Injection is idempotent (per manifest) and applies to BOTH modules so
        // the manifest merger cannot drop it, regardless of which module the
        // merged <application> comes from.
        int vibrateInserted = EnsureUsesPermission(launcherManifest, VibratePermissionName);
        int vibrateInsertedLibrary = EnsureUsesPermission(libraryManifest, VibratePermissionName);
        bool vibrateHandled = vibrateInserted >= 0 && vibrateInsertedLibrary >= 0 &&
                              HasUsesPermission(launcherManifest, VibratePermissionName) &&
                              HasUsesPermission(libraryManifest, VibratePermissionName);
        int vibratePermissionCount = (vibrateInserted > 0 ? vibrateInserted : 0) +
                                     (vibrateInsertedLibrary > 0 ? vibrateInsertedLibrary : 0);

        // Pass 9 / P9-07: keep the shipped AssetBundle entries stored (not
        // deflated) so AssetBundle.LoadFromFileAsync can stream them from the APK.
        int noCompressEntries;
        bool noCompressPatched = TryPatchGradleNoCompress(path, Path.GetFullPath(Path.Combine(path, "..", "launcher")), out noCompressEntries);

        // Release/playtest players must NOT request INTERNET. Setting
        // PlayerSettings.Android.forceInternetPermission = false only switches
        // Unity's "Internet Access" to Auto, and Auto STILL injects the
        // permission because the game references UnityWebRequest (local
        // file:// bundle loading only — no sockets are ever opened). Strip the
        // generated <uses-permission> nodes so the merged manifest is clean.
        bool internetHandled = true;
        int internetPermissionsRemoved = 0;
        if (!developmentBuild)
        {
            int launcherRemoved = StripInternetPermission(launcherManifest);
            int libraryRemoved = StripInternetPermission(libraryManifest);
            internetPermissionsRemoved = (launcherRemoved > 0 ? launcherRemoved : 0) +
                                         (libraryRemoved > 0 ? libraryRemoved : 0);
            internetHandled = launcherRemoved >= 0 && libraryRemoved >= 0 &&
                              !HasInternetPermission(launcherManifest) &&
                              !HasInternetPermission(libraryManifest);
        }

        if (manifestPatched && resourceWritten && internetHandled && noCompressPatched && vibrateHandled
            && fodsHandled && shadersStaged && safStaged)
        {
            Debug.Log("[BRC/Android] game-mode manifest: android:isGame=\"true\", android:appCategory=\"game\", " +
                "android:allowBackup=\"false\"" +
                (developmentBuild ? ", INTERNET permission kept (development Require)" :
                    ", android:usesCleartextTraffic=\"false\", INTERNET permission removed (" +
                    internetPermissionsRemoved + " <uses-permission> node(s))") +
                ", " + VibratePermissionName + " present (" + vibratePermissionCount + " node(s) injected this run)" +
                ", <meta-data android:name=\"" + GameModeMetaDataName + "\" android:resource=\"" +
                GameModeConfigResourceRef + "\" /> and " + GameModeConfigEntry + " written — " + manifestPath +
                "; aaptOptions.noCompress now covers " + noCompressEntries +
                " shipped AssetBundle file name(s) (gradle launcher + unityLibrary)");
        }
        else
        {
            Debug.LogWarning("[BRC/Android] game-mode manifest: INCOMPLETE — manifestPatched=" +
                manifestPatched + ", gameModeConfigResourceWritten=" + resourceWritten +
                ", internetHandled=" + internetHandled + ", vibrateHandled=" + vibrateHandled +
                ", noCompressPatched=" + noCompressPatched +
                " (" + noCompressEntries + " bundle name(s)), fodsHandled=" + fodsHandled +
                " (" + fodsStripped + " stripped, keepFods=" + keepFods + ")" +
                ", shadersStaged=" + shadersStaged + ", safStaged=" + safStaged +
                " (" + manifestPath + ")");
        }
    }

    /// <summary>
    /// Loads the manifest into an <see cref="XmlDocument"/>, ensures every
    /// Game Mode attribute on the <c>&lt;application&gt;</c> element and
    /// exactly one <c>game_mode_config</c> <c>&lt;meta-data&gt;</c> child,
    /// plus the Phase D3-03 SAF picker <c>&lt;activity&gt;</c>, then saves the
    /// document back (UTF-8, no BOM) and re-reads it to prove the write landed.
    /// </summary>
    private static bool TryPatchManifest(string manifestPath, bool developmentBuild)
    {
        XmlDocument document = new XmlDocument();
        document.PreserveWhitespace = true;
        document.XmlResolver = null;

        try
        {
            document.Load(manifestPath);
        }
        catch (XmlException exception)
        {
            Debug.LogWarning("[BRC/Android] game-mode manifest: invalid XML in " + manifestPath +
                ": " + exception.Message);
            return false;
        }
        catch (IOException exception)
        {
            Debug.LogWarning("[BRC/Android] game-mode manifest: could not read " + manifestPath +
                ": " + exception.Message);
            return false;
        }

        XmlElement application = document.SelectSingleNode("/manifest/application",
            CreateNamespaceManager(document)) as XmlElement;
        if (application == null)
        {
            Debug.LogWarning("[BRC/Android] game-mode manifest: no <application> tag in " + manifestPath);
            return false;
        }

        // Keep the legacy flag (existing aapt2 assertions) AND add the API 26+
        // appCategory so Android 8+ launchers/AGSA treat this as a game.
        SetAndroidAttribute(application, "isGame", "true");
        SetAndroidAttribute(application, "appCategory", "game");
        SetAndroidAttribute(application, "allowBackup", "false");
        if (!developmentBuild)
        {
            SetAndroidAttribute(application, "usesCleartextTraffic", "false");
        }

        // Idempotent meta-data: update the existing node, otherwise append one.
        XmlElement metaData = FindMetaData(application, GameModeMetaDataName);
        if (metaData == null)
        {
            metaData = document.CreateElement("meta-data");
            SetAndroidAttribute(metaData, "name", GameModeMetaDataName);
            SetAndroidAttribute(metaData, "resource", GameModeConfigResourceRef);
            application.AppendChild(metaData);
        }
        else
        {
            SetAndroidAttribute(metaData, "resource", GameModeConfigResourceRef);
        }

        // Phase D3-03 — idempotent SAF picker <activity> inside <application>.
        // Never add INTERNET / READ_EXTERNAL_STORAGE / WRITE_EXTERNAL_STORAGE;
        // UnityPlayerActivity is left untouched.
        EnsureSafActivity(application, document);

        try
        {
            SaveManifest(document, manifestPath);
        }
        catch (IOException exception)
        {
            Debug.LogWarning("[BRC/Android] game-mode manifest: could not write " + manifestPath +
                ": " + exception.Message);
            return false;
        }
        catch (UnauthorizedAccessException exception)
        {
            Debug.LogWarning("[BRC/Android] game-mode manifest: access denied writing " + manifestPath +
                ": " + exception.Message);
            return false;
        }

        return VerifyManifest(manifestPath, developmentBuild);
    }

    /// <summary>
    /// Namespace manager for the Android manifest dialect: elements are
    /// unqualified, while every manifest attribute lives in the
    /// <c>android</c> namespace (declared once on the root element).
    /// </summary>
    private static XmlNamespaceManager CreateNamespaceManager(XmlDocument document)
    {
        XmlNamespaceManager manager = new XmlNamespaceManager(document.NameTable);
        manager.AddNamespace("android", AndroidNamespace);
        return manager;
    }

    private static XmlElement FindMetaData(XmlElement application, string metaDataName)
    {
        foreach (XmlNode node in application.ChildNodes)
        {
            XmlElement element = node as XmlElement;
            // Manifest ELEMENTS are unqualified; only attributes carry the
            // android: namespace prefix.
            if (element == null || element.LocalName != "meta-data" || element.NamespaceURI.Length != 0)
            {
                continue;
            }
            if (element.GetAttribute("name", AndroidNamespace) == metaDataName)
            {
                return element;
            }
        }
        return null;
    }

    /// <summary>
    /// Removes every top-level
    /// <c>&lt;uses-permission android:name="android.permission.INTERNET" /&gt;</c>
    /// from the manifest. Returns the number removed, 0 when the manifest does
    /// not exist or declares none, or -1 on read/write failure.
    ///
    /// Needed because <c>PlayerSettings.Android.forceInternetPermission</c> = false
    /// only selects Unity's "Internet Access: Auto", and Auto STILL injects the
    /// permission when the C# code references UnityWebRequest (BRC uses it for
    /// LOCAL <c>file://</c> AssetBundle/music loading only — no sockets).
    /// </summary>
    private static int StripInternetPermission(string manifestPath)
    {
        if (!File.Exists(manifestPath))
        {
            return 0;
        }

        XmlDocument document = new XmlDocument();
        document.PreserveWhitespace = true;
        document.XmlResolver = null;

        try
        {
            document.Load(manifestPath);
        }
        catch (Exception exception)
        {
            Debug.LogWarning("[BRC/Android] game-mode manifest: could not read " + manifestPath +
                " while stripping INTERNET permission: " + exception.Message);
            return -1;
        }

        XmlElement root = document.DocumentElement;
        if (root == null)
        {
            return -1;
        }

        int removed = 0;
        for (int i = root.ChildNodes.Count - 1; i >= 0; i--)
        {
            XmlElement element = root.ChildNodes[i] as XmlElement;
            if (element == null || element.LocalName != "uses-permission" || element.NamespaceURI.Length != 0)
            {
                continue;
            }
            if (element.GetAttribute("name", AndroidNamespace) == InternetPermissionName)
            {
                root.RemoveChild(element);
                removed++;
            }
        }

        if (removed == 0)
        {
            return 0;
        }

        try
        {
            SaveManifest(document, manifestPath);
        }
        catch (Exception exception)
        {
            Debug.LogWarning("[BRC/Android] game-mode manifest: could not write " + manifestPath +
                " while stripping INTERNET permission: " + exception.Message);
            return -1;
        }

        return removed;
    }

    private static bool HasInternetPermission(string manifestPath)
    {
        return HasUsesPermission(manifestPath, InternetPermissionName);
    }

    /// <summary>
    /// Ensures exactly one top-level
    /// <c>&lt;uses-permission android:name="…" /&gt;</c> node exists in the
    /// manifest. Returns the number of nodes added (1 when the permission was
    /// missing, 0 when it was already declared) or -1 on read/write failure.
    ///
    /// Built on <see cref="XmlDocument"/> like the rest of this post-processor so
    /// the patch is namespace-aware and idempotent: re-running on an already
    /// patched Gradle project never duplicates the node, and any duplicate an
    /// earlier/foreign plugin introduced is collapsed back to one.
    /// </summary>
    private static int EnsureUsesPermission(string manifestPath, string permissionName)
    {
        if (!File.Exists(manifestPath))
        {
            return 0;
        }

        XmlDocument document = new XmlDocument();
        document.PreserveWhitespace = true;
        document.XmlResolver = null;

        try
        {
            document.Load(manifestPath);
        }
        catch (Exception exception)
        {
            Debug.LogWarning("[BRC/Android] manifest permissions: could not read " + manifestPath +
                " while ensuring " + permissionName + ": " + exception.Message);
            return -1;
        }

        XmlElement root = document.DocumentElement;
        if (root == null)
        {
            return -1;
        }

        bool alreadyDeclared = false;
        int duplicatesRemoved = 0;
        for (int i = root.ChildNodes.Count - 1; i >= 0; i--)
        {
            XmlElement element = root.ChildNodes[i] as XmlElement;
            if (element == null || element.LocalName != "uses-permission" || element.NamespaceURI.Length != 0)
            {
                continue;
            }
            if (element.GetAttribute("name", AndroidNamespace) != permissionName)
            {
                continue;
            }
            if (!alreadyDeclared)
            {
                alreadyDeclared = true;
                continue;
            }
            // Collapse duplicates so the merged manifest stays clean.
            root.RemoveChild(element);
            duplicatesRemoved++;
        }

        int added = 0;
        if (!alreadyDeclared)
        {
            XmlElement permission = document.CreateElement("uses-permission");
            SetAndroidAttribute(permission, "name", permissionName);
            // Permissions must precede <application>; append after the last
            // existing permission, otherwise right before the application node.
            XmlNode insertBefore = null;
            for (int i = 0; i < root.ChildNodes.Count; i++)
            {
                XmlElement element = root.ChildNodes[i] as XmlElement;
                if (element == null || element.NamespaceURI.Length != 0)
                {
                    continue;
                }
                if (element.LocalName == "uses-permission")
                {
                    insertBefore = element.NextSibling;
                }
                else if (element.LocalName == "application")
                {
                    break;
                }
            }
            if (insertBefore != null)
            {
                root.InsertBefore(permission, insertBefore);
            }
            else
            {
                XmlElement application = document.SelectSingleNode("/manifest/application", CreateNamespaceManager(document)) as XmlElement;
                if (application != null)
                {
                    root.InsertBefore(permission, application);
                }
                else
                {
                    root.AppendChild(permission);
                }
            }
            added = 1;
        }

        if (added == 0 && duplicatesRemoved == 0)
        {
            return 0;
        }

        try
        {
            SaveManifest(document, manifestPath);
        }
        catch (Exception exception)
        {
            Debug.LogWarning("[BRC/Android] manifest permissions: could not write " + manifestPath +
                " while adding " + permissionName + ": " + exception.Message);
            return -1;
        }

        return added;
    }

    /// <summary>True when the manifest declares the given uses-permission.</summary>
    private static bool HasUsesPermission(string manifestPath, string permissionName)
    {
        if (!File.Exists(manifestPath))
        {
            return false;
        }

        try
        {
            XmlDocument document = new XmlDocument();
            document.PreserveWhitespace = true;
            document.XmlResolver = null;
            document.Load(manifestPath);

            XmlElement root = document.DocumentElement;
            if (root == null)
            {
                return false;
            }

            foreach (XmlNode node in root.ChildNodes)
            {
                XmlElement element = node as XmlElement;
                if (element == null || element.LocalName != "uses-permission" || element.NamespaceURI.Length != 0)
                {
                    continue;
                }
                if (element.GetAttribute("name", AndroidNamespace) == permissionName)
                {
                    return true;
                }
            }
        }
        catch (Exception exception)
        {
            Debug.LogWarning("[BRC/Android] manifest permissions: could not verify " + permissionName + " in " +
                manifestPath + ": " + exception.Message);
            return false;
        }

        return false;
    }

    /// <summary>
    /// Sets (or updates) a namespaced <c>android:*</c> attribute. Uses the
    /// document's existing `android` prefix so the serialized manifest keeps a
    /// single xmlns declaration on the root element.
    /// </summary>
    private static void SetAndroidAttribute(XmlElement element, string localName, string value)
    {
        foreach (XmlAttribute attribute in element.Attributes)
        {
            if (attribute.LocalName == localName && attribute.NamespaceURI == AndroidNamespace)
            {
                attribute.Value = value;
                return;
            }
        }

        XmlAttribute created = element.OwnerDocument.CreateAttribute("android", localName, AndroidNamespace);
        created.Value = value;
        element.Attributes.Append(created);
    }

    private static void SaveManifest(XmlDocument document, string manifestPath)
    {
        XmlWriterSettings settings = new XmlWriterSettings
        {
            Encoding = new UTF8Encoding(false),
            Indent = false,
            OmitXmlDeclaration = false,
            NewLineHandling = NewLineHandling.None,
        };
        using (XmlWriter writer = XmlWriter.Create(manifestPath, settings))
        {
            document.Save(writer);
        }
    }

    /// <summary>
    /// Re-reads the saved manifest and asserts every attribute + the single
    /// meta-data entry + the Phase D3-03 SAF picker activity are really there
    /// (a silent serializer/merge regression must not ship).
    /// </summary>
    private static bool VerifyManifest(string manifestPath, bool developmentBuild)
    {
        try
        {
            XmlDocument document = new XmlDocument();
            document.PreserveWhitespace = true;
            document.XmlResolver = null;
            document.Load(manifestPath);

            XmlElement application = document.SelectSingleNode("/manifest/application",
                CreateNamespaceManager(document)) as XmlElement;
            if (application == null)
            {
                Debug.LogWarning("[BRC/Android] game-mode manifest: verify failed — no <application> after save (" +
                    manifestPath + ")");
                return false;
            }

            bool isGame = application.GetAttribute("isGame", AndroidNamespace) == "true";
            bool appCategory = application.GetAttribute("appCategory", AndroidNamespace) == "game";
            bool allowBackup = application.GetAttribute("allowBackup", AndroidNamespace) == "false";
            bool cleartext = developmentBuild ||
                application.GetAttribute("usesCleartextTraffic", AndroidNamespace) == "false";

            int metaDataCount = 0;
            foreach (XmlNode node in application.ChildNodes)
            {
                XmlElement element = node as XmlElement;
                if (element == null || element.LocalName != "meta-data" || element.NamespaceURI.Length != 0)
                {
                    continue;
                }
                if (element.GetAttribute("name", AndroidNamespace) == GameModeMetaDataName)
                {
                    metaDataCount++;
                }
            }

            // Phase D3-03: BrcSafPickerActivity must be registered exactly once
            // with android:exported="false".
            int safActivityCount = 0;
            bool safExportedFalse = false;
            foreach (XmlNode node in application.ChildNodes)
            {
                XmlElement element = node as XmlElement;
                if (element == null || element.LocalName != "activity" || element.NamespaceURI.Length != 0)
                {
                    continue;
                }
                string activityName = element.GetAttribute("name", AndroidNamespace);
            if (activityName == SafActivityName || activityName.EndsWith(".BrcSafPickerActivity", StringComparison.Ordinal))
                {
                    safActivityCount++;
                    if (element.GetAttribute("exported", AndroidNamespace) == "false")
                    {
                        safExportedFalse = true;
                    }
                }
            }

            bool ok = isGame && appCategory && allowBackup && cleartext && metaDataCount == 1
                && safActivityCount == 1 && safExportedFalse;
            if (!ok)
            {
                Debug.LogWarning("[BRC/Android] game-mode manifest: verify failed (isGame=" + isGame +
                    ", appCategory=" + appCategory + ", allowBackup=" + allowBackup +
                    ", cleartext=" + cleartext + ", metaDataCount=" + metaDataCount +
                    ", safActivityCount=" + safActivityCount + ", safExportedFalse=" + safExportedFalse + ") — " + manifestPath);
            }
            return ok;
        }
        catch (Exception exception)
        {
            Debug.LogWarning("[BRC/Android] game-mode manifest: verify re-read failed for " + manifestPath +
                ": " + exception.Message);
            return false;
        }
    }

    private static bool TryWriteGameModeConfigResource(string moduleRoot)
    {
        try
        {
            string xmlDirectory = Path.Combine(moduleRoot, "src/main/res/xml");
            Directory.CreateDirectory(xmlDirectory);
            string resourcePath = Path.Combine(xmlDirectory, "game_mode_config.xml");
            File.WriteAllText(resourcePath, GameModeConfigXml, new UTF8Encoding(false));
            return true;
        }
        catch (Exception exception)
        {
            Debug.LogWarning("[BRC/Android] game-mode manifest: could not write " + GameModeConfigEntry +
                " under " + moduleRoot + ": " + exception.Message);
            return false;
        }
    }

    // ------------------------------------------------------------------------
    // Phase D1-02 — strip `.fods` from thin APK staging.
    // ------------------------------------------------------------------------

    /// <summary>
    /// Deletes <c>*.fods</c> inside the Gradle staging
    /// <c>unityLibrary/src/main/assets/Languages</c> for thin (non-dev) APKs.
    /// Never touches <c>unity-project/Assets/StreamingAssets/</c>.
    /// </summary>
    private static bool TryStripFodsFromStaging(string unityLibraryRoot, bool keepFods, out int stripped)
    {
        stripped = 0;
        string languagesDir = Path.Combine(unityLibraryRoot, "src", "main", "assets", LanguagesAssetSubdirectory);
        if (keepFods)
        {
            Debug.Log("[BRC/Android] D1-02: kept .fods in APK staging for dev/legacy extraction testing (" +
                languagesDir + ").");
            return true;
        }
        try
        {
            if (!Directory.Exists(languagesDir))
            {
                Debug.Log("[BRC/Android] D1-02: stripped 0 .fods file(s) from thin APK staging " +
                    "(no Languages/ staging dir).");
                return true;
            }
            string[] fodsFiles = Directory.GetFiles(languagesDir, "*.fods");
            for (int i = 0; i < fodsFiles.Length; i++)
            {
                try
                {
                    File.Delete(fodsFiles[i]);
                    stripped++;
                }
                catch (Exception exception)
                {
                    Debug.LogWarning("[BRC/Android] D1-02: could not delete " + fodsFiles[i] +
                        ": " + exception.Message);
                    return false;
                }
            }
            try
            {
                if (Directory.GetFiles(languagesDir).Length == 0
                    && Directory.GetDirectories(languagesDir).Length == 0)
                {
                    Directory.Delete(languagesDir);
                }
            }
            catch (Exception exception)
            {
                Debug.LogWarning("[BRC/Android] D1-02: could not remove empty Languages/ staging dir (" +
                    languagesDir + "): " + exception.Message);
            }
            Debug.Log("[BRC/Android] D1-02: stripped " + stripped + " .fods file(s) from thin APK staging.");
            return true;
        }
        catch (Exception exception)
        {
            Debug.LogWarning("[BRC/Android] D1-02: fods strip failed (" + languagesDir + "): " +
                exception.Message);
            return false;
        }
    }

    // ------------------------------------------------------------------------
    // Phase D1-03 — clean-room `common_game_shaders` in APK (uncompressed).
    // ------------------------------------------------------------------------

    /// <summary>
    /// Stages the Android <c>common_game_shaders</c> donor bundle into APK
    /// <c>assets/Assets/</c> BEFORE the noCompress patch runs. Throws
    /// <see cref="UnityEditor.Build.BuildFailedException"/> when the donor is
    /// missing or under 100 KB (never ship a shader-less APK).
    /// </summary>
    private static bool TryStageCommonGameShaders(string unityLibraryRoot)
    {
        string overridePath = System.Environment.GetEnvironmentVariable("BRC_SHADERS_BUNDLE");
        string donorPath;
        if (!string.IsNullOrEmpty(overridePath))
        {
            donorPath = Path.GetFullPath(overridePath);
        }
        else
        {
            donorPath = Path.GetFullPath(Path.Combine(Application.dataPath, "..", "..",
                "builds", "AndroidAssetBundles", CommonGameShadersBundleName));
        }
        if (!File.Exists(donorPath))
        {
            throw new UnityEditor.Build.BuildFailedException(
                "[BRC/Android] D1-03: donor common_game_shaders not found: " + donorPath +
                " (build Android bundles first; BRC_SHADERS_BUNDLE override is " +
                (string.IsNullOrEmpty(overridePath) ? "unset" : overridePath) + ").");
        }
        FileInfo donorInfo = new FileInfo(donorPath);
        if (donorInfo.Length < CommonGameShadersMinBytes)
        {
            throw new UnityEditor.Build.BuildFailedException(
                "[BRC/Android] D1-03: donor common_game_shaders is suspiciously small (" +
                donorInfo.Length + " bytes < " + CommonGameShadersMinBytes + "): " + donorPath);
        }
        string destDir = Path.Combine(unityLibraryRoot, "src", "main", "assets", AssetBundlesAssetSubdirectory);
        string destPath = Path.Combine(destDir, CommonGameShadersBundleName);
        try
        {
            Directory.CreateDirectory(destDir);
            File.Copy(donorPath, destPath, true);
        }
        catch (Exception exception)
        {
            throw new UnityEditor.Build.BuildFailedException(
                "[BRC/Android] D1-03: could not stage common_game_shaders (" + donorPath +
                " -> " + destPath + "): " + exception.Message);
        }
        string md5 = ComputeFileMd5(destPath);
        FileInfo stagedInfo = new FileInfo(destPath);
        Debug.Log("[BRC/Android] D1-03: staged Android common_game_shaders (" +
            stagedInfo.Length + " bytes, md5 " + md5 + ", " + donorPath +
            ") into APK Assets/.");
        return true;
    }

    private static string ComputeFileMd5(string filePath)
    {
        try
        {
            using (var algorithm = System.Security.Cryptography.MD5.Create())
            using (var stream = File.OpenRead(filePath))
            {
                byte[] hash = algorithm.ComputeHash(stream);
                StringBuilder builder = new StringBuilder(hash.Length * 2);
                for (int i = 0; i < hash.Length; i++)
                {
                    builder.Append(hash[i].ToString("x2"));
                }
                return builder.ToString();
            }
        }
        catch (Exception)
        {
            return "unknown";
        }
    }

    // ------------------------------------------------------------------------
    // Phase D3-03 — pure-framework SAF helper Java staging + manifest activity.
    // ------------------------------------------------------------------------

    /// <summary>
    /// Copies <c>BrcSafImporter.java</c> + <c>BrcSafPickerActivity.java</c> +
    /// <c>BrcSaveBackup.java</c> from <c>unity-project/AndroidJava/</c> into the
    /// Gradle staging
    /// <c>unityLibrary/src/main/java/red/cyberhead/brc/</c>. Throws
    /// <see cref="UnityEditor.Build.BuildFailedException"/> when a source file
    /// is missing. Never adds INTERNET / READ_EXTERNAL_STORAGE /
    /// WRITE_EXTERNAL_STORAGE permissions; UnityPlayerActivity is untouched.
    /// </summary>
    private static bool TryStageSafHelper(string unityLibraryRoot)
    {
        string sourceDir = Path.GetFullPath(Path.Combine(Application.dataPath, "..", "AndroidJava"));
        string importerSource = Path.Combine(sourceDir, SafImporterFileName);
        string pickerSource = Path.Combine(sourceDir, SafPickerFileName);
        string saveBackupSource = Path.Combine(sourceDir, SaveBackupFileName);
        if (!File.Exists(importerSource))
        {
            throw new UnityEditor.Build.BuildFailedException(
                "[BRC/Android] D3-03: SAF helper source missing: " + importerSource);
        }
        if (!File.Exists(pickerSource))
        {
            throw new UnityEditor.Build.BuildFailedException(
                "[BRC/Android] D3-03: SAF helper source missing: " + pickerSource);
        }
        if (!File.Exists(saveBackupSource))
        {
            throw new UnityEditor.Build.BuildFailedException(
                "[BRC/Android] D3-03: SAF helper source missing: " + saveBackupSource);
        }
        string legacyDir = Path.Combine(unityLibraryRoot, "src", "main", "java", "com", "teamreptile", "brc");
        string destDir = Path.Combine(unityLibraryRoot, "src", "main", "java", "red", "cyberhead", "brc");
        try
        {
            if (Directory.Exists(legacyDir))
            {
                Directory.Delete(legacyDir, true);
            }
            Directory.CreateDirectory(destDir);
            File.Copy(importerSource, Path.Combine(destDir, SafImporterFileName), true);
            File.Copy(pickerSource, Path.Combine(destDir, SafPickerFileName), true);
            File.Copy(saveBackupSource, Path.Combine(destDir, SaveBackupFileName), true);
        }
        catch (Exception exception)
        {
            throw new UnityEditor.Build.BuildFailedException(
                "[BRC/Android] D3-03: could not stage SAF helper Java (" + sourceDir +
                " -> " + destDir + "): " + exception.Message);
        }
        Debug.Log("[BRC/Android] D3-03: staged SAF helper (" + SafImporterFileName + ", " +
            SafPickerFileName + ", " + SaveBackupFileName + ") from " + sourceDir +
            " into " + destDir + ".");
        return true;
    }

    /// <summary>
    /// Ensures exactly one <c>&lt;activity android:name="…BrcSafPickerActivity"&gt;</c>
    /// node inside <c>&lt;application&gt;</c> (idempotent: existing node is
    /// updated in place, re-runs never duplicate). Uses the translucent
    /// NoTitleBar theme with excludeFromRecents + configChanges; deliberately
    /// WITHOUT <c>noHistory</c> (that flag finishes the parent before
    /// <c>onActivityResult</c> and drops the SAF result).
    /// </summary>
    private static void EnsureSafActivity(XmlElement application, XmlDocument document)
    {
        List<XmlElement> matches = new List<XmlElement>();
        foreach (XmlNode node in application.ChildNodes)
        {
            XmlElement element = node as XmlElement;
            if (element == null || element.LocalName != "activity" || element.NamespaceURI.Length != 0)
            {
                continue;
            }
            string activityName = element.GetAttribute("name", AndroidNamespace);
            if (activityName == SafActivityName || activityName.EndsWith(".BrcSafPickerActivity", StringComparison.Ordinal))
            {
                matches.Add(element);
            }
        }
        if (matches.Count > 0)
        {
            // Update the first in place; collapse any duplicates.
            SetAndroidAttribute(matches[0], "name", SafActivityName);
            SetAndroidAttribute(matches[0], "exported", "false");
            SetAndroidAttribute(matches[0], "excludeFromRecents", "true");
            SetAndroidAttribute(matches[0], "theme", "@android:style/Theme.Translucent.NoTitleBar");
            SetAndroidAttribute(matches[0], "configChanges", "orientation|screenSize|keyboardHidden|keyboard|navigation");
            for (int i = 1; i < matches.Count; i++)
            {
                application.RemoveChild(matches[i]);
            }
            return;
        }
        XmlElement activity = document.CreateElement("activity");
        SetAndroidAttribute(activity, "name", SafActivityName);
        SetAndroidAttribute(activity, "exported", "false");
        SetAndroidAttribute(activity, "excludeFromRecents", "true");
        SetAndroidAttribute(activity, "theme", "@android:style/Theme.Translucent.NoTitleBar");
        SetAndroidAttribute(activity, "configChanges", "orientation|screenSize|keyboardHidden|keyboard|navigation");
        application.AppendChild(activity);
    }

    // ------------------------------------------------------------------------
    // Pass 9 / P9-07 — AssetBundle `aaptOptions.noCompress`
    // ------------------------------------------------------------------------

    /// <summary>
    /// Appends a managed <c>noCompress += [...]</c> block naming every shipped
    /// AssetBundle file to the generated <c>unityLibrary</c> and (when present)
    /// <c>launcher</c> Gradle modules.
    ///
    /// The Gradle files are Groovy (<c>build.gradle</c>, not <c>.kts</c>) and AGP
    /// 4.0.1 exposes <c>aaptOptions.noCompress</c> as a <c>List&lt;String&gt;</c>
    /// property, so <c>noCompress += [...]</c> is a read-modify-write of that
    /// property (a Kotlin DSL build would need
    /// <c>noCompress.addAll(...)</c> instead). Unity's own
    /// <c>noCompress = [...] + unityStreamingAssets.tokenize(', ')</c> assignment
    /// is left untouched; the block is appended inside the same
    /// <c>aaptOptions { }</c> and replaced (not duplicated) on every run.
    /// </summary>
    private static bool TryPatchGradleNoCompress(string unityLibraryRoot, string launcherRoot, out int entryCount)
    {
        entryCount = 0;

        List<string> bundleFileNames;
        try
        {
            bundleFileNames = CollectShippedBundleFileNames(unityLibraryRoot);
        }
        catch (Exception exception)
        {
            Debug.LogWarning("[BRC/Android] noCompress: could not collect the bundle file names: " + exception.Message);
            return false;
        }

        // Both modules are patched: the launcher is the application module and
        // owns its own aaptOptions, while unityLibrary produces the assets that
        // are actually packaged. Unity 2021.3 templates carry both blocks.
        bool libraryPatched = TryPatchGradleFile(
            Path.Combine(unityLibraryRoot, "build.gradle"), bundleFileNames, "unityLibrary");
        bool launcherPatched = TryPatchGradleFile(
            Path.Combine(launcherRoot, "build.gradle"), bundleFileNames, "launcher");

        if (!libraryPatched && !launcherPatched)
        {
            return false;
        }
        entryCount = bundleFileNames.Count;
        return true;
    }

    /// <summary>
    /// Union of the bundle file names actually staged under
    /// <c>unityLibrary/src/main/assets/Assets</c> (standalone APK mode) and the
    /// project's shipped-bundle manifest (ADB-sideload mode, where StreamingAssets
    /// carries no bundles). Pre-seeding from the manifest means the first
    /// standalone APK that packages the bundles is already correct.
    /// </summary>
    private static List<string> CollectShippedBundleFileNames(string unityLibraryRoot)
    {
        List<string> names = new List<string>();
        HashSet<string> seen = new HashSet<string>(StringComparer.Ordinal);

        string assetsDirectory = Path.Combine(unityLibraryRoot, "src/main/assets", AssetBundlesAssetSubdirectory);
        if (Directory.Exists(assetsDirectory))
        {
            string[] stagedFiles = Directory.GetFiles(assetsDirectory);
            for (int i = 0; i < stagedFiles.Length; i++)
            {
                string fileName = Path.GetFileName(stagedFiles[i]);
                if (IsIgnorableBundleFile(fileName) || !seen.Add(fileName))
                {
                    continue;
                }
                names.Add(fileName);
            }
        }

        string manifestPath = Path.Combine(Application.dataPath, BundleManifestProjectPath);
        if (File.Exists(manifestPath))
        {
            string[] lines = File.ReadAllLines(manifestPath);
            for (int i = 0; i < lines.Length; i++)
            {
                string name = lines[i].Trim();
                if (name.Length == 0 || IsIgnorableBundleFile(name) || !seen.Add(name))
                {
                    continue;
                }
                names.Add(name);
            }
        }

        if (names.Count == 0)
        {
            Debug.LogWarning("[BRC/Android] noCompress: neither '" + assetsDirectory +
                "' nor '" + manifestPath + "' listed any AssetBundle — noCompress left unchanged.");
        }
        names.Sort(StringComparer.Ordinal);
        return names;
    }

    /// <summary>
    /// Mirrors <c>AndroidContent.IsIgnoredBundleFile</c>: sidecars, dot-files and
    /// the per-platform manifest bundles are not loadable AssetBundles.
    /// </summary>
    private static bool IsIgnorableBundleFile(string fileName)
    {
        if (string.IsNullOrEmpty(fileName) || fileName[0] == '.')
        {
            return true;
        }
        if (fileName.EndsWith(".manifest", StringComparison.OrdinalIgnoreCase) ||
            fileName.EndsWith(".meta", StringComparison.OrdinalIgnoreCase))
        {
            return true;
        }
        return fileName == "StandaloneWindows64" || fileName == "AndroidAssetBundles" || fileName == "Assets";
    }

    /// <summary>
    /// Replaces the managed block in one Gradle file. Short-circuits when the file
    /// is missing (a module that does not exist in this Unity version).
    /// </summary>
    private static bool TryPatchGradleFile(string gradlePath, List<string> bundleFileNames, string moduleLabel)
    {
        if (!File.Exists(gradlePath))
        {
            return false;
        }

        string original;
        try
        {
            original = File.ReadAllText(gradlePath);
        }
        catch (Exception exception)
        {
            Debug.LogWarning("[BRC/Android] noCompress: could not read " + gradlePath + ": " + exception.Message);
            return false;
        }

        string stripped = RemoveManagedNoCompressBlock(original);
        if (bundleFileNames.Count == 0)
        {
            // Nothing to inject, but a stale block from an earlier build must not
            // survive a manifest that no longer lists any bundle.
            if (!string.Equals(stripped, original, StringComparison.Ordinal))
            {
                return TryWriteText(gradlePath, stripped, moduleLabel);
            }
            return true;
        }

        bool wrappedInAaptOptions = false;
        int insertionIndex = FindNoCompressInsertionIndex(stripped, out wrappedInAaptOptions);
        if (insertionIndex < 0)
        {
            Debug.LogWarning("[BRC/Android] noCompress: no 'aaptOptions' or 'android {' block in " + gradlePath +
                " — AssetBundle noCompress NOT applied to " + moduleLabel + ".");
            return false;
        }

        string block = BuildNoCompressBlock(bundleFileNames, wrappedInAaptOptions);
        string patched = stripped.Insert(insertionIndex, block);
        if (!TryWriteText(gradlePath, patched, moduleLabel))
        {
            return false;
        }
        return VerifyNoCompressBlock(gradlePath, bundleFileNames, moduleLabel);
    }

    /// <summary>
    /// Removes a previously injected block (marker-delimited) so repeated builds
    /// never stack <c>noCompress +=</c> lines.
    /// </summary>
    private static string RemoveManagedNoCompressBlock(string gradleText)
    {
        int begin = gradleText.IndexOf(NoCompressBlockBeginMarker, StringComparison.Ordinal);
        if (begin < 0)
        {
            return gradleText;
        }
        int endMarker = gradleText.IndexOf(NoCompressBlockEndMarker, begin, StringComparison.Ordinal);
        if (endMarker < 0)
        {
            return gradleText;
        }
        int end = endMarker + NoCompressBlockEndMarker.Length;
        // Consume the trailing line break so repeated runs cannot accumulate blanks.
        if (end < gradleText.Length && gradleText[end] == '\r')
        {
            end++;
        }
        if (end < gradleText.Length && gradleText[end] == '\n')
        {
            end++;
        }
        // Also consume the block's own leading indentation. Without this the eight
        // spaces before the removed marker stay behind and glue themselves to the
        // closing brace of aaptOptions (`    }` becomes `            }`), which
        // would make the second build's Gradle file differ from the first.
        int removalStart = begin;
        while (removalStart > 0 && (gradleText[removalStart - 1] == ' ' || gradleText[removalStart - 1] == '\t'))
        {
            removalStart--;
        }
        return gradleText.Substring(0, removalStart) + gradleText.Substring(end);
    }

    /// <summary>
    /// Index at which to insert the managed block: the line that starts the closing
    /// brace of <c>aaptOptions { }</c>, or — when the module has no aaptOptions
    /// block — the closing brace of <c>android { }</c>, in which case the block
    /// brings its own <c>aaptOptions { }</c> wrapper.
    /// </summary>
    private static int FindNoCompressInsertionIndex(string gradleText, out bool needsAaptOptionsWrapper)
    {
        needsAaptOptionsWrapper = false;

        int aaptIndex = gradleText.IndexOf("aaptOptions", StringComparison.Ordinal);
        if (aaptIndex >= 0)
        {
            int aaptOpenBrace = gradleText.IndexOf('{', aaptIndex);
            if (aaptOpenBrace >= 0)
            {
                int aaptCloseBrace = FindMatchingBrace(gradleText, aaptOpenBrace);
                if (aaptCloseBrace > aaptOpenBrace)
                {
                    return FindLineStart(gradleText, aaptCloseBrace);
                }
            }
        }

        int androidIndex = gradleText.IndexOf("android {", StringComparison.Ordinal);
        if (androidIndex < 0)
        {
            androidIndex = gradleText.IndexOf("android{", StringComparison.Ordinal);
        }
        if (androidIndex >= 0)
        {
            int androidOpenBrace = gradleText.IndexOf('{', androidIndex);
            if (androidOpenBrace >= 0)
            {
                int androidCloseBrace = FindMatchingBrace(gradleText, androidOpenBrace);
                if (androidCloseBrace > androidOpenBrace)
                {
                    needsAaptOptionsWrapper = true;
                    return FindLineStart(gradleText, androidCloseBrace);
                }
            }
        }
        return -1;
    }

    private static int FindLineStart(string text, int index)
    {
        int lineStart = index;
        while (lineStart > 0 && text[lineStart - 1] != '\n')
        {
            lineStart--;
        }
        return lineStart;
    }

    private static int FindMatchingBrace(string text, int openBraceIndex)
    {
        int depth = 0;
        for (int i = openBraceIndex; i < text.Length; i++)
        {
            char c = text[i];
            if (c == '{')
            {
                depth++;
            }
            else if (c == '}')
            {
                depth--;
                if (depth == 0)
                {
                    return i;
                }
            }
        }
        return -1;
    }

    /// <summary>
    /// Builds the marker-delimited Groovy block. The list spans lines so the
    /// generated file stays diff-friendly; every name is single-quoted (Groovy
    /// accepts single-quoted string literals) and aapt2's <c>-0</c> suffix match
    /// accepts a full file name, which is what extensionless bundles need.
    /// </summary>
    private static string BuildNoCompressBlock(List<string> bundleFileNames, bool wrapInAaptOptions)
    {
        string newLine = "\n";
        StringBuilder builder = new StringBuilder(bundleFileNames.Count * 32 + 512);
        if (wrapInAaptOptions)
        {
            builder.Append("    aaptOptions {").Append(newLine);
        }
        builder.Append("        ").Append(NoCompressBlockBeginMarker).Append(newLine);
        builder.Append("        // Unity packages StreamingAssets/Assets/<bundle> without a file").Append(newLine);
        builder.Append("        // extension and aapt2's -0 (AGP aaptOptions.noCompress) matches by").Append(newLine);
        builder.Append("        // file suffix, so the exact bundle names are listed instead of a").Append(newLine);
        builder.Append("        // wildcard. Stored entries let AssetBundle.LoadFromFileAsync stream").Append(newLine);
        builder.Append("        // in place (APK offset reader) instead of buffering e.g. the 305 MB").Append(newLine);
        builder.Append("        // music bundle through UnityWebRequest.").Append(newLine);
        builder.Append("        noCompress += [").Append(newLine);
        for (int i = 0; i < bundleFileNames.Count; i++)
        {
            builder.Append("            '").Append(EscapeGroovyString(bundleFileNames[i])).Append("',").Append(newLine);
        }
        builder.Append("        ]").Append(newLine);
        builder.Append("        ").Append(NoCompressBlockEndMarker).Append(newLine);
        if (wrapInAaptOptions)
        {
            builder.Append("    }").Append(newLine);
        }
        return builder.ToString();
    }

    private static string EscapeGroovyString(string value)
    {
        return value.Replace("\\", "\\\\").Replace("'", "\\'");
    }

    private static bool TryWriteText(string path, string contents, string moduleLabel)
    {
        try
        {
            File.WriteAllText(path, contents, new UTF8Encoding(false));
            return true;
        }
        catch (Exception exception)
        {
            Debug.LogWarning("[BRC/Android] noCompress: could not write " + moduleLabel + " build.gradle (" +
                path + "): " + exception.Message);
            return false;
        }
    }

    /// <summary>
    /// Re-reads the patched Gradle file and asserts the block (and every name) is
    /// present with balanced braces — a silent write/merge failure must not ship.
    /// </summary>
    private static bool VerifyNoCompressBlock(string gradlePath, List<string> bundleFileNames, string moduleLabel)
    {
        try
        {
            string text = File.ReadAllText(gradlePath);
            if (text.IndexOf(NoCompressBlockBeginMarker, StringComparison.Ordinal) < 0 ||
                text.IndexOf(NoCompressBlockEndMarker, StringComparison.Ordinal) < 0)
            {
                Debug.LogWarning("[BRC/Android] noCompress: managed block missing after save in " + moduleLabel + " (" + gradlePath + ").");
                return false;
            }
            for (int i = 0; i < bundleFileNames.Count; i++)
            {
                string token = "'" + EscapeGroovyString(bundleFileNames[i]) + "'";
                if (text.IndexOf(token, StringComparison.Ordinal) < 0)
                {
                    Debug.LogWarning("[BRC/Android] noCompress: '" + bundleFileNames[i] + "' missing after save in " +
                        moduleLabel + " (" + gradlePath + ").");
                    return false;
                }
            }
            int openBraces = CountCharacter(text, '{');
            int closeBraces = CountCharacter(text, '}');
            if (openBraces != closeBraces)
            {
                Debug.LogWarning("[BRC/Android] noCompress: unbalanced braces after save in " + moduleLabel +
                    " (" + gradlePath + "): " + openBraces + " '{' vs " + closeBraces + " '}'.");
                return false;
            }
            return true;
        }
        catch (Exception exception)
        {
            Debug.LogWarning("[BRC/Android] noCompress: verify re-read failed for " + gradlePath + ": " + exception.Message);
            return false;
        }
    }

    private static int CountCharacter(string text, char character)
    {
        int count = 0;
        for (int i = 0; i < text.Length; i++)
        {
            if (text[i] == character)
            {
                count++;
            }
        }
        return count;
    }
}
