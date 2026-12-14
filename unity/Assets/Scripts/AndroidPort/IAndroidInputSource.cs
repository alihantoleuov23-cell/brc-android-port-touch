namespace Reptile.AndroidPort
{
	/// <summary>
	/// Platform-agnostic input-source contract used by the Android gamepad adapter.
	///
	/// The game keeps talking to Rewired (<see cref="Reptile.TRInputId"/> action IDs) on
	/// every platform. <see cref="AndroidGamepadInput"/> consults the active
	/// <see cref="IAndroidInputSource"/> first so that a future touchscreen overlay
	/// (Phase 5 milestone) can inject virtual stick/button state here without touching
	/// any gameplay code: it only has to push state into
	/// <see cref="VirtualAndroidInput"/> and the rest of the game is unaffected.
	/// </summary>
	public interface IAndroidInputSource
	{
		/// <summary>True when this source can currently provide input.</summary>
		bool IsConnected { get; }

		/// <summary>Poll an axis-style action (see <see cref="Reptile.TRInputId"/>).</summary>
		float GetAxis(int trInputId);

		/// <summary>Poll a held button-style action.</summary>
		bool GetButton(int trInputId);

		/// <summary>Poll a just-pressed button-style action.</summary>
		bool GetButtonDown(int trInputId);

		/// <summary>Poll a just-released button-style action.</summary>
		bool GetButtonUp(int trInputId);
	}
}
