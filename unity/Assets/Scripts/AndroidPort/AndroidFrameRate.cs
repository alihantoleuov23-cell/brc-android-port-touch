using System;
using UnityEngine;

namespace Reptile.AndroidPort
{
	/// <summary>
	/// Android frame-rate policy + hardware refresh-rate negotiation
	/// (Pass 9 / P9-04 — non-Swappy half).
	///
	/// Default 60: the PPv2 mobile cost is still untuned (see docs/SHADERS.md
	/// section 3/5) and Adreno thermals are unproven, so 120 Hz is an explicit
	/// opt-in via <see cref="SetTargetFrameRate"/> (persisted in PlayerPrefs,
	/// default 60 after fresh install). vSync stays ON (panel-paced, no tearing);
	/// raising the cap is what unlocks 120 fps on 120 Hz panels. The vSync half of
	/// the equation is already user-facing in the options menu
	/// (OptionsMenuVideoTab -> VideoSettingsManager.SetVSyncOption -> ApplyVSync);
	/// this file owns the frame-rate cap half. The active mode is logged at boot
	/// (and on every ApplyVSync) as:
	/// <c>[Android] refresh: ...Hz, vSync=..., targetFrame=...</c>.
	///
	/// P9-04 additions:
	/// <list type="bullet">
	/// <item><c>Display.getSupportedModes()</c> (API 23+) discovers the panel's REAL
	/// refresh rates, so a 60 Hz-only phone never offers "120 FPS" and a 90 Hz
	/// panel offers "90 FPS" (see <see cref="MaxSupportedRefreshRate"/>,
	/// <see cref="FrameRateOptionCount"/>, <see cref="GetFrameRateOptionValue"/>).</item>
	/// <item>On API 30+ the matching rate is requested on the player's
	/// <c>Surface</c> (<c>Surface.setFrameRate(fps, FRAME_RATE_COMPATIBILITY_FIXED_SOURCE)</c>)
	/// and, on API 23+, via <c>WindowManager.LayoutParams.preferredDisplayModeId</c>
	/// on the UI thread, so LTPO / Auto-Hz Android displays switch cleanly to
	/// 120 Hz — or drop back to 60 Hz to save power.</item>
	/// <item>Every JNI call is fail-safe: a ROM that rejects the request keeps the
	/// previous pacing instead of throwing.</item>
	/// </list>
	/// Desktop builds never touch this (call sites are #if'd out too).
	/// </summary>
	public static class AndroidFrameRate
	{
		/// <summary>Shipped default cap (all panels, battery/thermal-safe).</summary>
		public const int DefaultFrameRate = 60;

		/// <summary>Cap for 90 Hz panels (Android "Mid" tier).</summary>
		public const int MidFrameRate = 90;

		/// <summary>Opt-in cap for 120 Hz panels (RP6 class hardware).</summary>
		public const int HighFrameRate = 120;

		/// <summary>Below this the panel counts as 60 Hz-only (no high-refresh offer).</summary>
		private const float HighRefreshThresholdHz = 85f;

		/// <summary>At/above this a 120 fps cap is offered (110 Hz tolerates real 120 panels).</summary>
		private const float VeryHighRefreshThresholdHz = 110f;

		/// <summary>Mode matching tolerance when picking a Display.Mode for a target fps.</summary>
		private const float RefreshRateMatchToleranceHz = 3f;

		// android.view.Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE
		private const int FrameRateCompatibilityFixedSource = 1;

		// android.R.id.content
		private const int AndroidContentId = 0x01020002;

		private const string PrefsKey = "BRC_Android_TargetFrameRate";

		/// <summary>Active cap. Default 60; 120 only after explicit opt-in.</summary>
		public static int TargetFrameRate { get; private set; } = DefaultFrameRate;

		// --- Display capability cache (queried once per session/setting change) ---

		private static bool displayCapabilitiesQueried;

		private static float maxSupportedRefreshRate;

		private static int maxTargetFrameRateCache;

		private static int[] modeIds = new int[0];

		private static float[] modeRefreshRates = new float[0];

		private static int[] modeWidths = new int[0];

		private static int[] modeHeights = new int[0];

		// Session memo so repeated menu/applies do not re-issue JNI calls for a
		// frame rate that is already negotiated.
		private static int displayModeAppliedForFrameRate = -1;

		private static int preferredDisplayModeId = -1;

		/// <summary>
		/// Highest refresh rate the panel reports (60 when unknown / non-Android).
		/// Querying <c>Display.getSupportedModes()</c> is done once and cached.
		/// </summary>
		public static float MaxSupportedRefreshRate
		{
			get
			{
				EnsureDisplayCapabilities();
				return maxSupportedRefreshRate;
			}
		}

		/// <summary>Highest cap this panel can actually present (60 / 90 / 120).</summary>
		public static int MaxTargetFrameRate
		{
			get
			{
				EnsureDisplayCapabilities();
				return maxTargetFrameRateCache;
			}
		}

		/// <summary>
		/// Number of options the frame-rate row offers on this device: 1 on a
		/// 60 Hz-only panel, 2 when a higher hardware rate exists.
		/// </summary>
		public static int FrameRateOptionCount
		{
			get
			{
				return MaxTargetFrameRate > DefaultFrameRate ? 2 : 1;
			}
		}

		/// <summary>Frame-rate value for a frame-rate row index (0 = 60, 1 = panel max).</summary>
		public static int GetFrameRateOptionValue(int index)
		{
			if (index <= 0)
			{
				return DefaultFrameRate;
			}
			return MaxTargetFrameRate;
		}

		/// <summary>Frame-rate row index for a cap value (0 = 60, 1 = panel max).</summary>
		public static int GetFrameRateOptionIndex(int fps)
		{
			if (fps > DefaultFrameRate && FrameRateOptionCount > 1)
			{
				return 1;
			}
			return 0;
		}

		/// <summary>"60 FPS" / "90 FPS" / "120 FPS" label for the options row.</summary>
		public static string DescribeFrameRate(int fps)
		{
			return fps + " FPS";
		}

		public static void Apply()
		{
#if UNITY_ANDROID && !UNITY_EDITOR
			Load();
			Application.targetFrameRate = TargetFrameRate;
			ApplyDisplayMode(TargetFrameRate);
			LogActiveMode("boot");
#endif
		}

		/// <summary>
		/// Opt in/out of the high-refresh cap. Values are clamped to what the panel
		/// actually supports (60 on a 60 Hz panel, 90 on a 90 Hz panel, 120 on a
		/// 120 Hz panel), so a corrupt pref — or a save carried from a 120 Hz device
		/// to a 60 Hz one — can never leave the game uncapped or requesting a rate
		/// the panel cannot present. Persists via PlayerPrefs; default after fresh
		/// install stays 60.
		/// </summary>
		public static void SetTargetFrameRate(int fps, bool persist = true)
		{
			int resolved = ResolveSupportedFrameRate(fps);
			TargetFrameRate = resolved;
			// Force the next ApplyDisplayMode to re-negotiate even when the numeric
			// cap did not change (the user re-picked the same row).
			displayModeAppliedForFrameRate = -1;
#if UNITY_ANDROID && !UNITY_EDITOR
			Application.targetFrameRate = TargetFrameRate;
			ApplyDisplayMode(TargetFrameRate);
			if (persist)
			{
				PlayerPrefs.SetInt(PrefsKey, TargetFrameRate);
				PlayerPrefs.Save();
			}
			LogActiveMode("set-" + TargetFrameRate);
#else
			_ = persist;
			// Editor/desktop preview: keep the in-memory value so boot-log
			// comparisons stay meaningful without touching PlayerPrefs.
#endif
		}

		/// <summary>
		/// Called by <c>VideoSettingsManager.ApplyVSync</c> on Android. A vSync or
		/// quality-preset apply rewrites <c>QualitySettings.vSyncCount</c> and can
		/// reset Unity's own frame cap, so re-assert the negotiated cap and the
		/// hardware display mode instead of letting desktop VSync semantics
		/// conflict with the Android policy. Skips the JNI work when nothing
		/// changed since the last negotiation.
		/// </summary>
		public static void OnVSyncSettingsApplied(string context)
		{
#if UNITY_ANDROID && !UNITY_EDITOR
			if (Application.targetFrameRate != TargetFrameRate)
			{
				Application.targetFrameRate = TargetFrameRate;
			}
			ApplyDisplayMode(TargetFrameRate);
			LogActiveMode(context);
#else
			_ = context;
#endif
		}

		/// <summary>
		/// Resolves a requested cap against the panel's real capabilities:
		/// <c>60</c>, <c>90</c> or <c>120</c>. Anything above the panel max clamps to
		/// the max; anything between 60 and max keeps 90 when the panel can do 90+;
		/// everything else falls back to 60.
		/// </summary>
		public static int ResolveSupportedFrameRate(int fps)
		{
			int max = MaxTargetFrameRate;
			if (fps <= DefaultFrameRate)
			{
				return DefaultFrameRate;
			}
			if (fps >= max)
			{
				return max;
			}
			if (fps >= MidFrameRate && max >= MidFrameRate)
			{
				return MidFrameRate;
			}
			return DefaultFrameRate;
		}

		private static void Load()
		{
#if UNITY_ANDROID && !UNITY_EDITOR
			int saved = PlayerPrefs.GetInt(PrefsKey, DefaultFrameRate);
			TargetFrameRate = ResolveSupportedFrameRate(saved);
#endif
		}

		public static void LogActiveMode(string context)
		{
#if UNITY_ANDROID && !UNITY_EDITOR
			EnsureDisplayCapabilities();
			Resolution panel = Screen.currentResolution;
			Debug.Log("[Android] refresh: " + panel.width + "x" + panel.height + "@" + panel.refreshRate + "Hz, vSync=" + QualitySettings.vSyncCount + ", targetFrame=" + Application.targetFrameRate + ", panelMax=" + maxSupportedRefreshRate.ToString("0.0") + "Hz" + ((preferredDisplayModeId >= 0) ? (", modeId=" + preferredDisplayModeId) : ", modeId=n/a") + " (" + context + ")");
#else
			_ = context;
#endif
		}

		// ------------------------------------------------------------------
		// Display capability discovery
		// ------------------------------------------------------------------

		private static void EnsureDisplayCapabilities()
		{
			if (displayCapabilitiesQueried)
			{
				return;
			}
			displayCapabilitiesQueried = true;
			maxSupportedRefreshRate = DefaultFrameRate;
			maxTargetFrameRateCache = DefaultFrameRate;
#if UNITY_ANDROID && !UNITY_EDITOR
			try
			{
				QueryDisplayModes();
			}
			catch (Exception exception)
			{
				// Keep the conservative 60 Hz answer.
				Debug.LogWarning("[Android] refresh: display-mode query failed (" + exception.GetType().Name + "); assuming 60 Hz.");
			}
#endif
			maxTargetFrameRateCache = ComputeMaxTargetFrameRate(maxSupportedRefreshRate);
			// Safety net: if the mode list was unusable (old ROM, JNI rejection),
			// still honour a panel Unity itself reports above 60 Hz.
			// Screen.currentResolution is the CURRENT mode, so this can only ever
			// raise the answer, never invent a rate the panel is not running.
#if UNITY_ANDROID && !UNITY_EDITOR
			if (maxSupportedRefreshRate <= DefaultFrameRate)
			{
				float currentHz = Screen.currentResolution.refreshRate;
				if (currentHz > DefaultFrameRate)
				{
					maxSupportedRefreshRate = currentHz;
					maxTargetFrameRateCache = ComputeMaxTargetFrameRate(maxSupportedRefreshRate);
				}
			}
#endif
		}

		private static int ComputeMaxTargetFrameRate(float panelMaxHz)
		{
			if (panelMaxHz >= VeryHighRefreshThresholdHz)
			{
				return HighFrameRate;
			}
			if (panelMaxHz >= HighRefreshThresholdHz)
			{
				return MidFrameRate;
			}
			return DefaultFrameRate;
		}

#if UNITY_ANDROID && !UNITY_EDITOR
		/// <summary>
		/// Reads <c>Display.getSupportedModes()</c> (API 23+) into the caches. Modes
		/// carry physical width/height + refresh rate, which is what both the options
		/// row and the mode-id negotiation need.
		/// </summary>
		private static void QueryDisplayModes()
		{
			AndroidJavaObject[] modes = null;
			float fallbackRefreshRate = 0f;
			using (AndroidJavaClass unityPlayer = new AndroidJavaClass("com.unity3d.player.UnityPlayer"))
			using (AndroidJavaObject activity = unityPlayer.GetStatic<AndroidJavaObject>("currentActivity"))
			{
				if (activity == null)
				{
					return;
				}
				using (AndroidJavaObject windowManager = activity.Call<AndroidJavaObject>("getWindowManager"))
				using (AndroidJavaObject display = windowManager.Call<AndroidJavaObject>("getDefaultDisplay"))
				{
					if (display == null)
					{
						return;
					}
					try
					{
						fallbackRefreshRate = display.Call<float>("getRefreshRate");
					}
					catch (Exception)
					{
						fallbackRefreshRate = 0f;
					}
					try
					{
						modes = display.Call<AndroidJavaObject[]>("getSupportedModes");
					}
					catch (Exception)
					{
						modes = null;
					}
				}
			}
			if (modes == null || modes.Length == 0)
			{
				// Older/odd ROMs: fall back to the single current refresh rate.
				if (fallbackRefreshRate > 1f)
				{
					maxSupportedRefreshRate = fallbackRefreshRate;
					modeIds = new int[] { -1 };
					modeRefreshRates = new float[] { fallbackRefreshRate };
					modeWidths = new int[] { Screen.width };
					modeHeights = new int[] { Screen.height };
				}
				return;
			}
			int count = 0;
			int[] ids = new int[modes.Length];
			float[] rates = new float[modes.Length];
			int[] widths = new int[modes.Length];
			int[] heights = new int[modes.Length];
			float best = 0f;
			for (int i = 0; i < modes.Length; i++)
			{
				AndroidJavaObject mode = modes[i];
				if (mode == null)
				{
					continue;
				}
				try
				{
					float refreshRate = mode.Call<float>("getRefreshRate");
					int modeId = mode.Call<int>("getModeId");
					int width = mode.Call<int>("getPhysicalWidth");
					int height = mode.Call<int>("getPhysicalHeight");
					ids[count] = modeId;
					rates[count] = refreshRate;
					widths[count] = width;
					heights[count] = height;
					count++;
					if (refreshRate > best)
					{
						best = refreshRate;
					}
				}
				catch (Exception)
				{
					// Skip a mode the ROM cannot describe.
				}
				finally
				{
					mode.Dispose();
				}
			}
			if (count == 0)
			{
				if (fallbackRefreshRate > 1f)
				{
					maxSupportedRefreshRate = fallbackRefreshRate;
					modeIds = new int[] { -1 };
					modeRefreshRates = new float[] { fallbackRefreshRate };
					modeWidths = new int[] { Screen.width };
					modeHeights = new int[] { Screen.height };
				}
				return;
			}
			modeIds = new int[count];
			modeRefreshRates = new float[count];
			modeWidths = new int[count];
			modeHeights = new int[count];
			Array.Copy(ids, modeIds, count);
			Array.Copy(rates, modeRefreshRates, count);
			Array.Copy(widths, modeWidths, count);
			Array.Copy(heights, modeHeights, count);
			maxSupportedRefreshRate = best > 1f ? best : fallbackRefreshRate;
			if (maxSupportedRefreshRate <= 1f)
			{
				maxSupportedRefreshRate = DefaultFrameRate;
			}
		}

		/// <summary>
		/// Picks the Display.Mode that presents <paramref name="fps"/> at the current
		/// panel resolution (largest area wins, so a 1080p/120 mode beats a
		/// 720p/120 one). Returns -1 when no mode matches.
		/// </summary>
		private static int FindDisplayModeIdForFrameRate(int fps)
		{
			int bestIndex = -1;
			long bestArea = -1;
			for (int i = 0; i < modeIds.Length; i++)
			{
				if (Mathf.Abs(modeRefreshRates[i] - fps) > RefreshRateMatchToleranceHz)
				{
					continue;
				}
				long area = (long)modeWidths[i] * modeHeights[i];
				if (area > bestArea)
				{
					bestArea = area;
					bestIndex = i;
				}
			}
			if (bestIndex < 0)
			{
				return -1;
			}
			return modeIds[bestIndex];
		}

		/// <summary>
		/// Requests the hardware refresh rate for <paramref name="fps"/>. Two
		/// independent mechanisms, each optional and fail-safe:
		/// <list type="number">
		/// <item>API 30+ <c>Surface.setFrameRate(fps, FRAME_RATE_COMPATIBILITY_FIXED_SOURCE)</c>
		/// on the player's SurfaceView surface — the modern, per-surface hint that
		/// LTPO/Auto-Hz panels honour.</item>
		/// <item>API 23+ <c>WindowManager.LayoutParams.preferredDisplayModeId</c>
		/// matching the current resolution and target rate, applied on the Android
		/// UI thread — the only way to force a specific Display.Mode.</item>
		/// </list>
		/// </summary>
		private static void ApplyDisplayMode(int fps)
		{
			if (displayModeAppliedForFrameRate == fps)
			{
				return;
			}
			EnsureDisplayCapabilities();
			int requestedFps = fps;
			if (requestedFps <= 0)
			{
				requestedFps = DefaultFrameRate;
			}
			int modeId = FindDisplayModeIdForFrameRate(requestedFps);
			bool surfaceFrameRateSet = TrySetSurfaceFrameRate(requestedFps);
			bool modeSet = false;
			if (modeId >= 0)
			{
				modeSet = TrySetPreferredDisplayModeId(modeId);
			}
			if (surfaceFrameRateSet || modeSet)
			{
				displayModeAppliedForFrameRate = fps;
			}
			else
			{
				// Leave the memo empty so a later ApplyVSync / apply retries.
				displayModeAppliedForFrameRate = -1;
			}
			preferredDisplayModeId = modeSet ? modeId : -1;
		}

		private static bool TrySetSurfaceFrameRate(int fps)
		{
			try
			{
				using (AndroidJavaClass versionClass = new AndroidJavaClass("android.os.Build$VERSION"))
				{
					if (versionClass.GetStatic<int>("SDK_INT") < 30)
					{
						return false;
					}
				}
				using (AndroidJavaClass unityPlayer = new AndroidJavaClass("com.unity3d.player.UnityPlayer"))
				using (AndroidJavaObject activity = unityPlayer.GetStatic<AndroidJavaObject>("currentActivity"))
				{
					if (activity == null)
					{
						return false;
					}
					using (AndroidJavaObject window = activity.Call<AndroidJavaObject>("getWindow"))
					using (AndroidJavaObject decorView = window.Call<AndroidJavaObject>("getDecorView"))
					{
						if (decorView == null)
						{
							return false;
						}
						AndroidJavaObject surfaceView = FindSurfaceView(window, decorView);
						if (surfaceView == null)
						{
							return false;
						}
						try
						{
							using (AndroidJavaObject holder = surfaceView.Call<AndroidJavaObject>("getHolder"))
							using (AndroidJavaObject surface = holder != null ? holder.Call<AndroidJavaObject>("getSurface") : null)
							{
								if (surface == null || !surface.Call<bool>("isValid"))
								{
									return false;
								}
								surface.Call("setFrameRate", (float)fps, FrameRateCompatibilityFixedSource);
								return true;
							}
						}
						finally
						{
							surfaceView.Dispose();
						}
					}
				}
			}
			catch (Exception)
			{
				// No Surface / no such method on this ROM: the mode-id path still runs.
				return false;
			}
		}

		/// <summary>
		/// Locates the Unity player's SurfaceView: android.R.id.content's first child
		/// (Unity puts its player view there), with a decorView descent as fallback.
		/// Returns a NEW AndroidJavaObject the caller must dispose, or null.
		/// </summary>
		private static AndroidJavaObject FindSurfaceView(AndroidJavaObject window, AndroidJavaObject decorView)
		{
			AndroidJavaObject candidate = TryChildViewViaContent(window);
			if (!HasSurfaceHolder(candidate))
			{
				DisposeQuietly(candidate);
				candidate = TryChildViewViaDecor(decorView);
			}
			if (!HasSurfaceHolder(candidate))
			{
				DisposeQuietly(candidate);
				return null;
			}
			return candidate;
		}

		private static AndroidJavaObject TryChildViewViaContent(AndroidJavaObject window)
		{
			try
			{
				using (AndroidJavaObject content = window.Call<AndroidJavaObject>("findViewById", AndroidContentId))
				{
					if (content != null && content.Call<int>("getChildCount") > 0)
					{
						return content.Call<AndroidJavaObject>("getChildAt", 0);
					}
				}
			}
			catch (Exception)
			{
				// Not a ViewGroup / no content view on this ROM.
			}
			return null;
		}

		private static AndroidJavaObject TryChildViewViaDecor(AndroidJavaObject decorView)
		{
			try
			{
				if (decorView.Call<int>("getChildCount") > 0)
				{
					using (AndroidJavaObject child = decorView.Call<AndroidJavaObject>("getChildAt", 0))
					{
						if (child != null && child.Call<int>("getChildCount") > 0)
						{
							return child.Call<AndroidJavaObject>("getChildAt", 0);
						}
					}
				}
			}
			catch (Exception)
			{
				// Decor tree does not match the expected shape.
			}
			return null;
		}

		private static bool HasSurfaceHolder(AndroidJavaObject view)
		{
			if (view == null)
			{
				return false;
			}
			try
			{
				using (AndroidJavaObject holder = view.Call<AndroidJavaObject>("getHolder"))
				{
					return holder != null;
				}
			}
			catch (Exception)
			{
				return false;
			}
		}

		private static void DisposeQuietly(AndroidJavaObject androidObject)
		{
			if (androidObject == null)
			{
				return;
			}
			try
			{
				androidObject.Dispose();
			}
			catch (Exception)
			{
				// Nothing to do: a failed dispose must never break pacing.
			}
		}

		private static bool TrySetPreferredDisplayModeId(int modeId)
		{
			try
			{
				using (AndroidJavaClass unityPlayer = new AndroidJavaClass("com.unity3d.player.UnityPlayer"))
				using (AndroidJavaObject activity = unityPlayer.GetStatic<AndroidJavaObject>("currentActivity"))
				{
					if (activity == null)
					{
						return false;
					}
					// LayoutParams writes must happen on the Android UI thread; Unity's
					// main thread is not it, so hop over and re-resolve the activity
					// there (the wrapper's lifetime then stays inside the callback).
					AndroidJavaRunnable apply = () =>
					{
						try
						{
							using (AndroidJavaClass playerClass = new AndroidJavaClass("com.unity3d.player.UnityPlayer"))
							using (AndroidJavaObject uiActivity = playerClass.GetStatic<AndroidJavaObject>("currentActivity"))
							using (AndroidJavaObject uiWindow = uiActivity.Call<AndroidJavaObject>("getWindow"))
							using (AndroidJavaObject attributes = uiWindow.Call<AndroidJavaObject>("getAttributes"))
							{
								if (attributes == null)
								{
									return;
								}
								attributes.Set("preferredDisplayModeId", modeId);
								uiWindow.Call("setAttributes", attributes);
							}
						}
						catch (Exception)
						{
							// Ignored: the surface hint (if any) still governs pacing.
						}
					};
					activity.Call("runOnUiThread", apply);
					return true;
				}
			}
			catch (Exception)
			{
				return false;
			}
		}
#endif
	}
}
