// BRC Android port — Android audio import overrides (Pass 8 / P8-04).
//
// WHAT THIS DOES
// --------------
// Drives Unity's `AudioImporter` API so every audio AssetBundle ships the
// right Android memory / compression behaviour. Grouping is by BUNDLE FOLDER
// (`Assets/AssetBundles/<bundle>/…`), which is exactly how
// `BuildAndroidAssetBundles.CollectBundleBuilds` assigns bundle membership
// (folder name == bundle name, 1:1).
//
//   bundle                    on-disk .ogg size   Android override
//   ------------------------- ------------------ ------------------------------------------
//   sfx, newsfx               <  500 KiB          CompressedInMemory / ADPCM  + mono + preload
//   sfx, newsfx               >= 500 KiB          override CLEARED (authored sustained loops win)
//   voices_*  (7 folders)     any                CompressedInMemory / Vorbis q=0.55 + mono + preload
//   sfx_story                 <  500 KiB          CompressedInMemory / Vorbis q=0.60
//   sfx_story                 >= 500 KiB          Streaming          / Vorbis q=0.60
//
//   UNTOUCHED (long streams, stereo, authored): `music` (39 clips / 637 MiB),
//   `sfx_ambience` (13), `sfx_ambience_story` (10), `credits_movie` (video
//   bundle, 0 AudioClips). Every other bundle (`coreassets`' 2 AudioClips,
//   `Assets/AudioClip/*.ogg` loose UI clips …) is also left alone.
//
// Verified ground truth (2026-12-09, unity-project/Assets/AssetBundles/):
//   sfx                 921 clips (911 short /  10 long) — 623 stereo / 298 mono
//   newsfx               44 clips ( 43 short /   1 long) —  18 stereo /  26 mono
//   sfx_story           270 clips (241 short /  29 long) — 250 stereo /  20 mono
//   voices_dialogue      19 clips
//   voices_group1_tryce_devil_shine_chief            184
//   voices_group2_futurism_irene_flesh_coil          170
//   voices_group3_bel_shine_rave_mesh                162
//   voices_group4_red_felix_faux_dj                  231  (143 stereo)
//   voices_group5_vinyl_solace_franks_medusa         184
//   voices_group6_dotexe_dotexeboss                  124  ( 77 stereo)
//   => 1,074 voice barks total; 2,309 clips across the four managed groups.
//
// WHY (defects this replaces)
// ---------------------------
// * `AndroidTextureOverrides.isStream` used to force all 1,074 short voice
//   barks and all 270 `sfx_story` clips to `Streaming`; on Android every bark
//   opened a streaming handle (FUSE I/O + decode stall on first play) for a
//   ~9 KiB clip. `voices_*` now ships `CompressedInMemory` and `sfx_story`
//   streams only its 29 real cutscene beds.
// * `AndroidAudioOverrides` only covered `sfx`, so `newsfx` (44 clips, 39
//   `DecompressOnLoad`) and every voice/story clip kept desktop defaults.
// * 100% of clips had `forceToMono: 0`; 623/921 `sfx`, 227/1,074 VO and
//   250/270 `sfx_story` clips are authored stereo. 3D-positional SFX and VO
//   barks do not need stereo (Unity spatialises mono; stereo in a 3D emitter
//   is only attenuated), so mono halves the bundle bytes, the decode cost and
//   the resident RAM for the stereo majority (notably `voices_group4` and
//   `voices_group6`).
//
// STEREO-PRESERVE FILTER (exact, documented — everything else gets mono)
// ----------------------------------------------------------------------
// Only two folders keep their authored stereo width, both pure 2D / UI audio
// that is played unspatialised:
//   `Assets/AssetBundles/sfx/audio/sfx/menusfx/`      — 15 clips: menu clicks,
//        phone UI (ui_phone*), pickups, unlock notification, TestUISound.
//   `Assets/AssetBundles/newsfx/audio/sfx/phonesfx/`  — 5 "Bomb Eater" phone
//        minigame clips (2D overlay minigame).
// `sfx/audio/sfx/phonesfx/` (FlipPhone_*) is deliberately NOT preserved: those
// are diegetic phone hardware sounds emitted from the phone in the player's
// hand, i.e. positional 3D.
// => mono is forced on 906/921 `sfx` and 39/44 `newsfx` clips.
//
// PRELOAD DECISION
// ----------------
// `preloadAudioData = true` on every managed `sfx` / `newsfx` short clip and on
// ALL 1,074 voice barks. Rationale: these are one-shot gameplay sounds fired
// mid-trick; with `CompressedInMemory` the compressed block is loaded on first
// play and then stays resident anyway (`loadInBackground = 1` is left as
// authored, so the preload itself runs off the main thread). Preloading moves
// the cost into the bundle/`SfxLibrary` load (behind the loading screen)
// instead of a first-play hitch, at the same steady-state RAM. Worst case all
// 7 voice groups resident ≈ 21 MiB compressed — negligible next to the texture
// budget, and per loaded character group only ≈ 2.3–9.9 MiB. Flip the two
// `…PreloadAudioData` constants below if a RAM regression ever shows up.
// The 10 `sfx` / 1 `newsfx` sustained loops and `sfx_story` are NOT preloaded:
// they are long beds (loops already resident / cutscene timeline plays).
// NOTE: `forceToMono` and `preloadAudioData` are IMPORTER-level flags in Unity
// 2021.3 (they are not part of `AudioImporterSampleSettings`), so they apply to
// every platform. That is intentional here — Android is the only shipping
// target — and it also keeps the Editor/desktop defaults coherent.
//
// CANONICAL API (why the previous hand edit was inert)
// ---------------------------------------------------
// Unity 2021.3 serializes `AudioImporter.platformSettingOverrides` as
// `map<BuildTargetGroup, AudioImporterSampleSettings>` with the INTEGER enum
// key — `BuildTargetGroup.Android == 7`, so the canonical YAML is `    7:`.
// A hand-written string key (`Android:`) parses to `BuildTargetGroup.Unknown`
// and `ContainsSampleSettingsOverride("Android")` returned FALSE for all 921
// clips (probed 2026-12-08), so the built `sfx` bundle shipped
// `Vorbis/DecompressOnLoad` for everything. This script therefore never
// hand-writes the map: it drives `SetOverrideSampleSettings("Android", …)` /
// `ClearSampleSettingOverride("Android")` so Unity serializes the canonical
// integer-keyed YAML itself, then strips legacy invalid keys (`0:` = Unknown,
// `Android:` string) that earlier hand edits left behind — that cleanup helper
// is preserved verbatim and now covers every managed audio bundle.
//
// USAGE
// -----
//   Menu:      BRC/Android/Apply Audio Overrides
//              (legacy path kept: Tools/Android Port/Apply Android SFX ADPCM Overrides)
//              BRC/Android/Validate Audio Overrides   (audit only, no writes)
//   Batchmode: unity -batchmode -nographics -quit -projectPath unity-project \
//                -buildTarget Android \
//                -executeMethod AndroidAudioOverrides.Apply \
//                -logFile logs/audio-overrides.log
//              (`AndroidAudioOverrides.ApplyAll` is an equivalent entry point —
//               both names are kept so existing Wave-8C call sites keep working.)
using System;
using System.Collections.Generic;
using System.IO;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;

public static class AndroidAudioOverrides
{
    private const string BundleRoot = "Assets/AssetBundles";
    private const string AndroidPlatform = "Android";

    // Short/long split — source `.ogg` size ON DISK (not the imported size).
    // < 500 KiB = one-shot sfx / bark; >= 500 KiB = sustained loop or cutscene bed.
    private const long ShortClipMaxBytes = 500L * 1024L;

    // Bundle folder names — verified on disk 2026-12-09 (86 bundle folders total).
    private const string SfxBundle = "sfx";              // 921 clips (911 short / 10 long)
    private const string NewsfxBundle = "newsfx";        //  44 clips ( 43 short /  1 long)
    private const string SfxStoryBundle = "sfx_story";   // 270 clips (241 short / 29 long)
    private const string VoiceBundlePrefix = "voices_";  // 7 folders, 1,074 clips

    // Long streams — never touched (stay authored: Streaming / Vorbis, stereo).
    private static readonly string[] UntouchedStreamBundles =
    {
        "music",              // 39 clips, 636.98 MiB — Streaming Vorbis stereo
        "sfx_ambience",       // 13 clips — ambience beds
        "sfx_ambience_story", // 10 clips — story ambience beds
        "credits_movie",      // video-only bundle: 0 AudioClips (kept for the blueprint gate)
    };

    // Quality targets (Vorbis only — ADPCM ignores `quality`).
    private const float VoiceQuality = 0.55f;
    private const float StoryQuality = 0.60f;

    // Preload policy — see the header. One constant per group so a future RAM
    // regression can be answered with a single-line change.
    private const bool ShortSfxPreloadAudioData = true;
    private const bool VoicePreloadAudioData = true;

    // Exact stereo-preserve allowlist (2D / UI audio only). Ordinal comparison
    // on the AssetDatabase path (forward slashes, project-relative).
    private static readonly string[] StereoPreservePrefixes =
    {
        "Assets/AssetBundles/sfx/audio/sfx/menusfx/",      // 15 clips: menu / phone UI / pickups
        "Assets/AssetBundles/newsfx/audio/sfx/phonesfx/",  //  5 clips: Bomb Eater phone minigame (2D)
    };

    private enum AudioGroup
    {
        None,             // not an audio bundle we manage (coreassets, loose clips …)
        Sfx,              // sfx + newsfx
        Voices,           // voices_dialogue + voices_group1..6_*
        SfxStory,         // sfx_story
        UntouchedStream   // music / sfx_ambience / sfx_ambience_story / credits_movie
    }

    // ------------------------------------------------------------------ entry points

    /// <summary>
    /// Menu entry point (and batchmode-callable). Applies the Android audio
    /// import rules to every managed audio bundle, then verifies them.
    /// </summary>
    [MenuItem("BRC/Android/Apply Audio Overrides", false, 40)]
    [MenuItem("Tools/Android Port/Apply Android SFX ADPCM Overrides (Legacy)", false, 41)]
    public static void ApplyAll()
    {
        Apply();
    }

    /// <summary>
    /// Batchmode entry point (`-executeMethod AndroidAudioOverrides.Apply`).
    /// Idempotent: re-running is a no-op once the importers match the rules.
    /// </summary>
    public static void Apply()
    {
        List<string> managed = DiscoverBundles(AudioGroup.Sfx, AudioGroup.Voices, AudioGroup.SfxStory);
        Debug.Log("[BRC/Android] audio: scanning " + managed.Count + " managed audio bundle folder(s): " +
                  string.Join(", ", managed.ToArray()));

        int totalScanned = 0;
        int totalSet = 0;
        int totalCleared = 0;
        int totalChanged = 0;
        int totalErrors = 0;
        int sfxBundles = 0;
        int voiceBundles = 0;
        int storyBundles = 0;

        foreach (string bundle in managed)
        {
            AudioGroup group = ClassifyBundle(bundle);
            if (group == AudioGroup.Sfx) sfxBundles++;
            else if (group == AudioGroup.Voices) voiceBundles++;
            else if (group == AudioGroup.SfxStory) storyBundles++;
            string folder = BundleRoot + "/" + bundle;
            string[] guids = AssetDatabase.FindAssets("t:AudioClip", new[] { folder });

            var stats = new BundleStats { Bundle = bundle };
            foreach (string guid in guids)
            {
                string path = AssetDatabase.GUIDToAssetPath(guid);
                stats.Scanned++;
                try
                {
                    ApplyClip(group, path, stats);
                }
                catch (Exception e)
                {
                    stats.Errors++;
                    Debug.LogError("[BRC/Android] audio FAILED " + path + ": " + e.Message);
                }
            }

            Debug.Log("[BRC/Android] audio [" + bundle + "] " + stats.Describe());

            totalScanned += stats.Scanned;
            totalSet += stats.OverridesSet;
            totalCleared += stats.OverridesCleared;
            totalChanged += stats.ImportersChanged;
            totalErrors += stats.Errors;
        }

        AssetDatabase.SaveAssets();

        // Strip legacy invalid `platformSettingOverrides` keys (`0:` / `Android:`)
        // that older hand edits left behind. Runs AFTER Unity has serialized the
        // canonical `7:` entries, so nothing valid is lost.
        int cleaned = CleanInvalidOverrideKeys(managed);

        AssetDatabase.Refresh();

        Debug.Log("[BRC/Android] audio DONE: " + managed.Count + " bundle(s), " + totalScanned +
                  " clip(s) scanned, " + totalSet + " Android override(s) set, " + totalCleared +
                  " cleared, " + totalChanged + " importer(s) reimported, " + cleaned +
                  " invalid key block(s) cleaned, " + totalErrors + " error(s).");
        Debug.Log("[BRC/Android] audio groups: sfx/newsfx=" + sfxBundles + " bundle(s), voices_*=" +
                  voiceBundles + " bundle(s), sfx_story=" + storyBundles + " bundle(s).");

        // Fail fast if a bundle group disappeared (folder rename / bad checkout) —
        // otherwise the gate would silently "pass" while shipping desktop defaults.
        bool missingGroup = sfxBundles == 0 || voiceBundles == 0 || storyBundles == 0;
        if (missingGroup)
        {
            Debug.LogError("[BRC/Android] audio: missing bundle group(s) — expected sfx/newsfx, " +
                           "voices_* and sfx_story under " + BundleRoot + ".");
        }

        int verifyErrors = Verify(managed, false);

        if (Application.isBatchMode &&
            (totalErrors > 0 || verifyErrors > 0 || totalScanned == 0 || missingGroup))
        {
            EditorApplication.Exit(1);
        }
    }

    /// <summary>
    /// Audit-only entry point: re-reads every managed (and untouched) audio
    /// bundle and reports whether the importers match the rules. Writes nothing.
    /// Batchmode exit 1 on any mismatch.
    /// </summary>
    [MenuItem("BRC/Android/Validate Audio Overrides", false, 42)]
    public static void Validate()
    {
        List<string> all = DiscoverBundles(AudioGroup.Sfx, AudioGroup.Voices, AudioGroup.SfxStory,
                                           AudioGroup.UntouchedStream);
        Debug.Log("[BRC/Android] audio VALIDATE: checking " + all.Count + " audio bundle folder(s) ...");
        int errors = Verify(all, true);
        Debug.Log("[BRC/Android] audio VALIDATE " + (errors == 0 ? "PASSED" : "FAILED") +
                  ": " + errors + " mismatch(es).");
        if (Application.isBatchMode && errors > 0)
        {
            EditorApplication.Exit(1);
        }
    }

    // ------------------------------------------------------------------ per-clip rules

    private struct Rule
    {
        public bool HasOverride;       // false => any Android override must be CLEARED
        public AudioClipLoadType LoadType;
        public AudioCompressionFormat Format;
        public float Quality;
        public bool QualityMatters;    // ADPCM ignores quality -> keep inherited value
        public bool ManagesMono;
        public bool Mono;
        public bool ManagesPreload;
        public bool Preload;
    }

    private static Rule BuildRule(AudioGroup group, string path, long size)
    {
        var rule = new Rule();
        bool isShort = size < ShortClipMaxBytes;

        switch (group)
        {
            case AudioGroup.Sfx:
                // 3D world / enemy / car / NPC sfx: mono (2D UI allowlist keeps stereo).
                rule.ManagesMono = true;
                rule.Mono = !IsStereoPreserved(path);
                if (isShort)
                {
                    // One-shots: ADPCM in memory (no per-play streaming handle).
                    rule.HasOverride = true;
                    rule.LoadType = AudioClipLoadType.CompressedInMemory;
                    rule.Format = AudioCompressionFormat.ADPCM;
                    rule.QualityMatters = false; // ADPCM ignores quality
                    rule.ManagesPreload = true;
                    rule.Preload = ShortSfxPreloadAudioData;
                }
                // >= 500 KiB sustained loops: override cleared, authored settings win.
                break;

            case AudioGroup.Voices:
                // 1,074 short barks (~9 KiB avg): Vorbis in memory, mono, preloaded.
                rule.HasOverride = true;
                rule.LoadType = AudioClipLoadType.CompressedInMemory;
                rule.Format = AudioCompressionFormat.Vorbis;
                rule.Quality = VoiceQuality;
                rule.QualityMatters = true;
                rule.ManagesMono = true;
                rule.Mono = true;
                rule.ManagesPreload = true;
                rule.Preload = VoicePreloadAudioData;
                break;

            case AudioGroup.SfxStory:
                // Cutscene audio: short SFX in memory, the 29 long beds stream.
                rule.HasOverride = true;
                rule.LoadType = isShort
                    ? AudioClipLoadType.CompressedInMemory
                    : AudioClipLoadType.Streaming;
                rule.Format = AudioCompressionFormat.Vorbis;
                rule.Quality = StoryQuality;
                rule.QualityMatters = true;
                // Mono / preload deliberately NOT managed here (out of P8-04 scope).
                break;
        }

        return rule;
    }

    private static void ApplyClip(AudioGroup group, string path, BundleStats stats)
    {
        var imp = AssetImporter.GetAtPath(path) as AudioImporter;
        if (imp == null)
        {
            throw new InvalidOperationException("Not an AudioImporter: " + path);
        }

        long size = new FileInfo(ToAbsolutePath(path)).Length;
        if (size < ShortClipMaxBytes) stats.Short++;
        else stats.Long++;

        Rule rule = BuildRule(group, path, size);
        bool importerChanged = false;

        if (rule.ManagesMono)
        {
            if (rule.Mono) stats.MonoForced++;
            else stats.StereoKept++;
            if (imp.forceToMono != rule.Mono)
            {
                imp.forceToMono = rule.Mono;
                importerChanged = true;
            }
        }

        if (rule.ManagesPreload)
        {
            if (rule.Preload) stats.Preloaded++;
            if (imp.preloadAudioData != rule.Preload)
            {
                imp.preloadAudioData = rule.Preload;
                importerChanged = true;
            }
        }

        if (rule.HasOverride)
        {
            AudioImporterSampleSettings wanted = imp.defaultSampleSettings;
            wanted.loadType = rule.LoadType;
            wanted.compressionFormat = rule.Format;
            // Preserve the authored sample rate + conversion mode (all 2,309
            // managed clips are authored `PreserveSampleRate` / `conversionMode 0`).
            if (rule.QualityMatters) wanted.quality = rule.Quality;

            bool needsApply = !imp.ContainsSampleSettingsOverride(AndroidPlatform);
            if (!needsApply)
            {
                AudioImporterSampleSettings cur = imp.GetOverrideSampleSettings(AndroidPlatform);
                needsApply = !Matches(cur, wanted, rule.QualityMatters);
            }

            if (needsApply)
            {
                if (!imp.SetOverrideSampleSettings(AndroidPlatform, wanted))
                {
                    throw new InvalidOperationException("SetOverrideSampleSettings failed: " + path);
                }
                stats.OverridesSet++;
                importerChanged = true;
            }
        }
        else if (imp.ContainsSampleSettingsOverride(AndroidPlatform))
        {
            if (!imp.ClearSampleSettingOverride(AndroidPlatform))
            {
                throw new InvalidOperationException("ClearSampleSettingOverride failed: " + path);
            }
            stats.OverridesCleared++;
            importerChanged = true;
        }

        if (importerChanged)
        {
            imp.SaveAndReimport();
            stats.ImportersChanged++;
            stats.Progress();
        }
    }

    private static bool Matches(AudioImporterSampleSettings cur, AudioImporterSampleSettings wanted,
                                bool qualityMatters)
    {
        // `sampleRateOverride` is intentionally not compared: it is meaningless
        // while `sampleRateSetting == PreserveSampleRate` and Unity normalises it.
        return cur.loadType == wanted.loadType
            && cur.compressionFormat == wanted.compressionFormat
            && cur.sampleRateSetting == wanted.sampleRateSetting
            && (!qualityMatters || Mathf.Abs(cur.quality - wanted.quality) <= 1e-4f);
    }

    private static bool IsStereoPreserved(string path)
    {
        foreach (string prefix in StereoPreservePrefixes)
        {
            if (path.StartsWith(prefix, StringComparison.OrdinalIgnoreCase)) return true;
        }
        return false;
    }

    // ------------------------------------------------------------------ verification

    private static int Verify(List<string> bundles, bool verbose)
    {
        int errors = 0;
        int checkedClips = 0;

        foreach (string bundle in bundles)
        {
            AudioGroup group = ClassifyBundle(bundle);
            string folder = BundleRoot + "/" + bundle;
            string[] guids = AssetDatabase.FindAssets("t:AudioClip", new[] { folder });

            int shortCount = 0, longCount = 0;
            int monoCount = 0, overridden = 0, streaming = 0;

            foreach (string guid in guids)
            {
                string path = AssetDatabase.GUIDToAssetPath(guid);
                var imp = AssetImporter.GetAtPath(path) as AudioImporter;
                if (imp == null)
                {
                    errors++;
                    Debug.LogError("[BRC/Android] audio verify: not an AudioImporter: " + path);
                    continue;
                }
                checkedClips++;
                long size = new FileInfo(ToAbsolutePath(path)).Length;
                bool isShort = size < ShortClipMaxBytes;
                if (isShort) shortCount++; else longCount++;

                bool has = imp.ContainsSampleSettingsOverride(AndroidPlatform);
                AudioImporterSampleSettings s = imp.GetOverrideSampleSettings(AndroidPlatform);
                if (has) overridden++;
                if (has && s.loadType == AudioClipLoadType.Streaming) streaming++;
                if (imp.forceToMono) monoCount++;

                if (group == AudioGroup.UntouchedStream)
                {
                    if (has)
                    {
                        errors++;
                        Debug.LogError("[BRC/Android] audio verify: untouched bundle clip has an Android " +
                                       "override: " + path + " load=" + s.loadType + " fmt=" + s.compressionFormat);
                    }
                    if (imp.forceToMono)
                    {
                        errors++;
                        Debug.LogError("[BRC/Android] audio verify: untouched bundle clip was forced to mono: " + path);
                    }
                    continue;
                }

                Rule rule = BuildRule(group, path, size);

                if (rule.HasOverride)
                {
                    if (!has)
                    {
                        errors++;
                        Debug.LogError("[BRC/Android] audio verify: missing Android override: " + path);
                    }
                    else if (s.loadType != rule.LoadType || s.compressionFormat != rule.Format ||
                             (rule.QualityMatters && Mathf.Abs(s.quality - rule.Quality) > 1e-3f))
                    {
                        errors++;
                        Debug.LogError("[BRC/Android] audio verify: wrong override: " + path +
                                       " load=" + s.loadType + " (want " + rule.LoadType +
                                       ") fmt=" + s.compressionFormat + " (want " + rule.Format +
                                       ") q=" + s.quality + " (want " + rule.Quality + ")");
                    }
                }
                else if (has)
                {
                    errors++;
                    Debug.LogError("[BRC/Android] audio verify: long clip still has an Android override: " + path +
                                   " load=" + s.loadType + " fmt=" + s.compressionFormat);
                }

                if (rule.ManagesMono && imp.forceToMono != rule.Mono)
                {
                    errors++;
                    Debug.LogError("[BRC/Android] audio verify: wrong forceToMono (" + imp.forceToMono +
                                   ", want " + rule.Mono + "): " + path);
                }
                if (rule.ManagesPreload && imp.preloadAudioData != rule.Preload)
                {
                    errors++;
                    Debug.LogError("[BRC/Android] audio verify: wrong preloadAudioData (" + imp.preloadAudioData +
                                   ", want " + rule.Preload + "): " + path);
                }
            }

            // Acceptance gate: zero Streaming clips in any voices_* bundle.
            if (group == AudioGroup.Voices && streaming > 0)
            {
                errors++;
                Debug.LogError("[BRC/Android] audio verify: " + streaming + " streamed clip(s) remain in " + bundle);
            }

            if (verbose || group != AudioGroup.None)
            {
                Debug.Log("[BRC/Android] audio verify [" + bundle + "] " + guids.Length + " clip(s) (" +
                          shortCount + " short / " + longCount + " long), " + overridden + " with Android " +
                          "override, " + streaming + " streaming, " + monoCount + " mono, " + errors +
                          " error(s) so far.");
            }
        }

        Debug.Log("[BRC/Android] audio verify: " + checkedClips + " clip(s) checked, " + errors + " mismatch(es).");
        return errors;
    }

    // ------------------------------------------------------------------ bundle discovery

    private static AudioGroup ClassifyBundle(string bundle)
    {
        if (string.IsNullOrEmpty(bundle)) return AudioGroup.None;
        if (bundle == SfxBundle || bundle == NewsfxBundle) return AudioGroup.Sfx;
        if (bundle == SfxStoryBundle) return AudioGroup.SfxStory;
        if (bundle.StartsWith(VoiceBundlePrefix, StringComparison.Ordinal)) return AudioGroup.Voices;
        if (Array.IndexOf(UntouchedStreamBundles, bundle) >= 0) return AudioGroup.UntouchedStream;
        return AudioGroup.None;
    }

    /// <summary>Existing bundle folders on disk matching any of the given groups.</summary>
    private static List<string> DiscoverBundles(params AudioGroup[] groups)
    {
        var list = new List<string>();
        string root = ToAbsolutePath(BundleRoot);
        if (!Directory.Exists(root))
        {
            Debug.LogError("[BRC/Android] audio: bundle root missing: " + BundleRoot);
            return list;
        }
        foreach (string dir in Directory.GetDirectories(root))
        {
            string bundle = Path.GetFileName(dir);
            AudioGroup group = ClassifyBundle(bundle);
            if (Array.IndexOf(groups, group) < 0) continue;
            list.Add(bundle);
        }
        list.Sort(StringComparer.Ordinal);
        return list;
    }

    // ------------------------------------------------------------------ legacy cleanup

    /// <summary>
    /// Strips invalid `platformSettingOverrides` blocks (`0:` = Unknown and the
    /// legacy string key `Android:`) from the managed bundles' `.ogg.meta`
    /// files. Runs AFTER Unity has serialized the canonical `7:` entries, so
    /// nothing valid is lost. No-op when no invalid block exists (current state).
    /// </summary>
    private static int CleanInvalidOverrideKeys(List<string> bundles)
    {
        int cleaned = 0;
        foreach (string bundle in bundles)
        {
            string folder = ToAbsolutePath(BundleRoot + "/" + bundle);
            if (!Directory.Exists(folder)) continue;

            string[] metas = Directory.GetFiles(folder, "*.ogg.meta", SearchOption.AllDirectories);
            foreach (string meta in metas)
            {
                string text = File.ReadAllText(meta);
                string before = text;

                // 0: block — 4-space indent key followed by the 6-field struct.
                text = Regex.Replace(
                    text,
                    "\n    0:\n      loadType: [^\n]*\n      sampleRateSetting: [^\n]*\n" +
                        "      sampleRateOverride: [^\n]*\n      compressionFormat: [^\n]*\n" +
                        "      quality: [^\n]*\n      conversionMode: [^\n]*",
                    string.Empty);

                // Legacy hand-written string key.
                text = Regex.Replace(
                    text,
                    "\n    Android:\n      loadType: [^\n]*\n      sampleRateSetting: [^\n]*\n" +
                        "      sampleRateOverride: [^\n]*\n      compressionFormat: [^\n]*\n" +
                        "      quality: [^\n]*\n      conversionMode: [^\n]*",
                    string.Empty);

                if (text != before)
                {
                    File.WriteAllText(meta, text);
                    cleaned++;
                }
            }
        }
        return cleaned;
    }

    // ------------------------------------------------------------------ helpers

    private sealed class BundleStats
    {
        public string Bundle;
        public int Scanned, Short, Long, MonoForced, StereoKept, Preloaded;
        public int OverridesSet, OverridesCleared, ImportersChanged, Errors;

        public void Progress()
        {
            if (ImportersChanged % 200 == 0)
            {
                Debug.Log("[BRC/Android] audio [" + Bundle + "] reimported " + ImportersChanged +
                          "/" + Scanned + " clip(s) so far ...");
            }
        }

        public string Describe()
        {
            return Scanned + " clip(s) (" + Short + " short / " + Long + " long), mono=" + MonoForced +
                   " stereo-kept=" + StereoKept + " preload=" + Preloaded +
                   ", overrides set=" + OverridesSet + " cleared=" + OverridesCleared +
                   ", reimported=" + ImportersChanged + ", errors=" + Errors;
        }
    }

    /// <summary>Project-relative AssetDatabase path -> absolute filesystem path
    /// (independent of the Editor's current working directory).</summary>
    private static string ToAbsolutePath(string assetPath)
    {
        string projectRoot = Path.GetDirectoryName(Application.dataPath.TrimEnd('/', '\\'));
        return Path.Combine(projectRoot ?? string.Empty, assetPath.Replace('/', Path.DirectorySeparatorChar));
    }
}
