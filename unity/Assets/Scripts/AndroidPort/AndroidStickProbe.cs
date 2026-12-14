#if DEVELOPMENT_BUILD || UNITY_EDITOR
using UnityEngine;

namespace Reptile.AndroidPort
{
	/// <summary>
	/// Temporary bring-up diagnostic for the left-stick-Y polarity fix.
	/// Logs a one-line 1 Hz snapshot of live stick axes so a tester can prove
	/// polarity on device ("push left-stick up -> moveY/menuY must read POSITIVE").
	/// Does no input handling and changes no state. Delete this file (and its
	/// Tick call in <see cref="AndroidLifecycle"/>) once gamepad movement polarity
	/// is proven on device.
	/// RETIRED 2026-12-02: user confirmed left-stick-Y working on the
	/// Retroid Pocket 6 — switched OFF to cut logspam. Re-enable for diagnostics.
	/// <para>
	/// COMPILED OUT OF RELEASE PLAYERS (Pass 7 / P7-06): the release stub below
	/// keeps the type name (and its .meta GUID) intact with zero work.
	/// </para>
	/// </summary>
	public static class AndroidStickProbe
	{
		/// <summary>Master switch for the 1 Hz snapshot line. Turn off to silence.</summary>
		public static bool Enabled = false;

		/// <summary>Log every patch application (only logs when a map actually changed).</summary>
		public const bool Verbose = true;

		private static float nextLogTime;

		public static void TickMaybeLog()
		{
#if UNITY_ANDROID
			if (!Enabled)
			{
				return;
			}
			if (Time.time < nextLogTime)
			{
				return;
			}
			nextLogTime = Time.time + 1f;
			try
			{
				if (!Rewired.ReInput.isReady || Core.Instance == null || Core.Instance.GameInput == null)
				{
					return;
				}
				float moveX = Core.Instance.GameInput.GetAxis(TRInputId.moveX);
				float moveY = Core.Instance.GameInput.GetAxis(TRInputId.moveY);
				float menuY = Core.Instance.GameInput.GetAxis(TRInputId.menuY);
				Debug.Log("[Android][StickProbe] moveX=" + moveX.ToString("F2") + " moveY=" + moveY.ToString("F2") + " menuY=" + menuY.ToString("F2") + " (push LEFT-STICK UP: moveY/menuY must read POSITIVE)");
			}
			catch (System.Exception ex)
			{
				Debug.LogWarning("[Android][StickProbe] " + ex.GetType().Name);
				nextLogTime = Time.time + 5f;
			}
#endif
		}
	}
}
#else
namespace Reptile.AndroidPort
{
	/// <summary>
	/// Release stub of the bring-up stick diagnostic: the class name (and its
	/// .meta GUID / any type reference) survives, but <see cref="Enabled"/> and
	/// <see cref="Verbose"/> are constantly false and <see cref="TickMaybeLog"/>
	/// does nothing, so zero dead work remains in a playtest player.
	/// </summary>
	public static class AndroidStickProbe
	{
		/// <summary>Always false in release builds.</summary>
		public static bool Enabled = false;

		/// <summary>Always false in release builds.</summary>
		public const bool Verbose = false;

		public static void TickMaybeLog()
		{
		}
	}
}
#endif
