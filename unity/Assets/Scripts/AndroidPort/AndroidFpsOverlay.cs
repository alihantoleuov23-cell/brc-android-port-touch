// NOTE: the using directives stay OUTSIDE the configuration guard: the release
// stub below derives from MonoBehaviour and therefore needs UnityEngine too.
using UnityEngine;

#if DEVELOPMENT_BUILD || UNITY_EDITOR
namespace Reptile.AndroidPort
{
	/// <summary>
	/// Minimal FPS counter for Android bring-up. Label-only OnGUI (never
	/// intercepts input), ~2 Hz text refresh, near-zero overhead. Visible by
	/// default in Development builds (and the Editor), hidden in release.
	/// Toggle at runtime via <see cref="Visible"/> (wire to a debug menu later).
	/// <para>
	/// COMPILED OUT OF RELEASE PLAYERS (Pass 7 / P7-06): the <c>Update</c> +
	/// <c>OnGUI</c> pair is a per-frame managed callback plus an IMGUI pass, so a
	/// playtest build uses the empty stub below instead (identical type name, so
	/// .meta GUIDs and any type reference stay intact).
	/// </para>
	/// </summary>
	public class AndroidFpsOverlay : MonoBehaviour
	{
		public const bool DefaultVisible = true;
		public static bool Visible = DefaultVisible;

		private float emaFps = 60f;
		private string label = "";
		private float nextRefresh;

		private void Update()
		{
			float dt = Time.unscaledDeltaTime;
			if (dt > 0f)
			{
				emaFps = Mathf.Lerp(emaFps, 1f / dt, 0.05f);
			}
			if (Time.unscaledTime >= nextRefresh)
			{
				nextRefresh = Time.unscaledTime + 0.5f;
				// YES, this is a live reading: EMA of 1/unscaledDeltaTime,
				// recomputed every frame above and re-rendered here at 2 Hz.
				// It reads 60 on device because targetFrameRate=60 + vSync=1
				// paces the panel at 60; frame-ms + panel Hz are shown alongside
				// so liveness is verifiable in a single screenshot.
				float ms = emaFps > 0f ? 1000f / emaFps : 0f;
				label = emaFps.ToString("F0") + " fps (" + ms.ToString("F1") + "ms) " + Screen.currentResolution.refreshRate + "Hz";
			}
		}

		private void OnGUI()
		{
			if (!Visible)
			{
				return;
			}
			GUI.Label(new Rect(12f, 12f, 260f, 40f), label);
		}
	}
}
#else
namespace Reptile.AndroidPort
{
	/// <summary>
	/// Release stub of the bring-up FPS counter: no Update, no OnGUI, nothing to
	/// draw. <see cref="Visible"/> stays false so anything that still asks (e.g.
	/// a future debug menu) reads the "hidden" state.
	/// </summary>
	public class AndroidFpsOverlay : MonoBehaviour
	{
		/// <summary>Always false in release builds.</summary>
		public const bool DefaultVisible = false;

		public static bool Visible = DefaultVisible;
	}
}
#endif
