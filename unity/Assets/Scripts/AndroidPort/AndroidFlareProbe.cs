// AndroidFlareProbe — opt-in dev-build A/B toggle for the Hideout white-square
// investigation (docs/SHADERS.md §17). Disables/restores exactly ONE authored
// component (hideout scene, "Sun_Hub" LensFlare, Flare asset "Sun") so ONE dev
// build with ONE bundle set compares stock vs flare-disabled framings. The
// white square is a CANDIDATE, not an assumption; log lines prove component
// transitions only — no runtime claim.
//
// Protocol: stock capture first (no marker; probe inert) -> arm: adb shell
//   "echo 1 > /sdcard/Android/data/com.teamreptile.brc/files/flare_probe.txt"
// (live within the 0.5 s poll) -> same-framing toggled capture -> disarm: echo 0.
// The marker PERSISTS: a lingering "1" re-arms on the next boot; rm does NOT
// disarm mid-session (only a written "0" does). The single write is
// LensFlare.enabled on the exact matched instance, restored on disarm AND probe
// teardown; no FlareLayer/camera/Light/SunGlare/PP/input/save access; the marker
// lives in persistentDataPath root (outside Assets/). Unarmed: no scene scan,
// only the strict 2 Hz read (trimmed "1"/"0"; malformed or unreadable keeps
// state); armed: scan only while hideout is loaded. No writes, no device actions.

#if UNITY_ANDROID && DEVELOPMENT_BUILD
using System;
using System.IO;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace Reptile.AndroidPort
{
	/// <summary>Dev-build-only flare A/B diagnostic; compiled out of release builds entirely.</summary>
	public sealed class AndroidFlareProbe : MonoBehaviour
	{
		private const string TargetScene = "hideout";
		private const string TargetObject = "Sun_Hub";
		private const string TargetFlare = "Sun";
		private const string MarkerFile = "flare_probe.txt";
		private const string LogTag = "[Android][FlareProbe] ";
		private const float PollInterval = 0.5f;

		private LensFlare target; // instance disabled by this probe; Unity-fake-null once its scene unloads
		private bool targetOriginalEnabled;
		private bool armed;
		private float nextPoll;

		[RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.BeforeSceneLoad)]
		private static void Register()
		{
			GameObject go = new GameObject("AndroidFlareProbe");
			DontDestroyOnLoad(go);
			go.AddComponent<AndroidFlareProbe>();
		}

		private void Update()
		{
			if (Time.unscaledTime < nextPoll)
				return;
			nextPoll = Time.unscaledTime + PollInterval;
			int command = ReadCommand();
			if (command == 1)
			{
				bool firstArm = !armed;
				armed = true;
				if (firstArm || target == null)
					Apply(firstArm);
			}
			else if (command == 0 && armed)
				Restore();
		}

		private void OnDisable()
		{
			if (armed)
				Restore(); // teardown safety: restore if the probe dies while armed
		}

		// Strict opt-in read: trimmed "1" arms, trimmed "0" disarms; missing, malformed or unreadable keeps state.
		private static int ReadCommand()
		{
			try
			{
				string path = Path.Combine(Application.persistentDataPath, MarkerFile);
				// Polled at 2 Hz: the common case is "no marker file", and letting
				// File.ReadAllText throw FileNotFoundException there spammed one
				// managed exception (plus a JNI stat) every 0.5 s in dev builds.
				if (!File.Exists(path))
				{
					return -1;
				}
				string text = File.ReadAllText(path).Trim();
				return text == "1" ? 1 : (text == "0" ? 0 : -1);
			}
			catch (Exception) { return -1; }
		}

		private void Apply(bool armTransition)
		{
			LensFlare flare = FindTarget();
			if (flare == null)
			{
				if (armTransition)
					Debug.Log(LogTag + "ARMED: waiting for scene '" + TargetScene + "' to load.");
				return;
			}
			targetOriginalEnabled = flare.enabled;
			flare.enabled = false;
			target = flare;
			Debug.Log(LogTag + (armTransition ? "ARMED: " : "APPLIED: ") + TargetObject + " LensFlare (flare '"
				+ TargetFlare + "') enabled=" + (targetOriginalEnabled ? "1" : "0") + " -> disabled.");
		}

		private void Restore()
		{
			armed = false;
			bool alive = target != null; // Unity fake-null: destroyed with its scene; a fresh load is stock
			if (alive)
				target.enabled = targetOriginalEnabled;
			Debug.Log(alive
				? LogTag + "DISARMED: " + TargetObject + " LensFlare restored enabled=" + (targetOriginalEnabled ? "1" : "0") + "."
				: LogTag + "DISARMED: no live target to restore.");
			target = null;
			targetOriginalEnabled = false;
		}

		// Gate first (never scans while unarmed or in other stages); triple match picks the one authored LensFlare.
		private static LensFlare FindTarget()
		{
			Scene scene = SceneManager.GetSceneByName(TargetScene);
			if (!scene.IsValid() || !scene.isLoaded)
				return null;
			LensFlare[] flares = FindObjectsOfType<LensFlare>();
			return Array.Find(flares, f => f.gameObject.scene == scene
				&& string.Equals(f.gameObject.name, TargetObject, StringComparison.OrdinalIgnoreCase)
				&& f.flare != null && string.Equals(f.flare.name, TargetFlare, StringComparison.OrdinalIgnoreCase));
		}
	}
}
#endif
