using System.Collections.Generic;

namespace Reptile.AndroidPort
{
	/// <summary>
	/// Injectable virtual input state. This is the seam reserved for the Phase 5
	/// touchscreen overlay milestone: the overlay writes stick/button state here
	/// (via <see cref="SetAxis"/>, <see cref="SetButton"/> or <see cref="PressButton"/>),
	/// and <see cref="AndroidGamepadInput"/> merges it over the physical gamepad.
	///
	/// Virtual state only takes effect while <see cref="Enabled"/> is true, so the
	/// overlay can never interfere with pure gamepad play when it is hidden.
	/// </summary>
	public sealed class VirtualAndroidInput : IAndroidInputSource
	{
		/// <summary>Shared instance the touch overlay (and tests) should write to.</summary>
		public static readonly VirtualAndroidInput Shared = new VirtualAndroidInput();

		/// <summary>Master switch. Off by default: physical gamepad owns the input.</summary>
		public bool Enabled;

		private readonly Dictionary<int, float> axes = new Dictionary<int, float>();

		private readonly Dictionary<int, ButtonState> buttons = new Dictionary<int, ButtonState>();

		private sealed class ButtonState
		{
			public bool held;
			public bool down;
			public bool up;
		}

		public bool IsConnected => Enabled;

		public float GetAxis(int trInputId)
		{
			if (!Enabled)
			{
				return 0f;
			}
			float value;
			if (axes.TryGetValue(trInputId, out value))
			{
				return value;
			}
			return 0f;
		}

		public bool GetButton(int trInputId)
		{
			if (!Enabled)
			{
				return false;
			}
			ButtonState state;
			if (buttons.TryGetValue(trInputId, out state))
			{
				return state.held;
			}
			return false;
		}

		public bool GetButtonDown(int trInputId)
		{
			if (!Enabled)
			{
				return false;
			}
			ButtonState state;
			if (buttons.TryGetValue(trInputId, out state))
			{
				return state.down;
			}
			return false;
		}

		public bool GetButtonUp(int trInputId)
		{
			if (!Enabled)
			{
				return false;
			}
			ButtonState state;
			if (buttons.TryGetValue(trInputId, out state))
			{
				return state.up;
			}
			return false;
		}

		/// <summary>Set a virtual axis value (-1..1) for a <see cref="TRInputId"/> action.</summary>
		public void SetAxis(int trInputId, float value)
		{
			axes[trInputId] = value;
		}

		/// <summary>Set the held state of a virtual button action.</summary>
		public void SetButton(int trInputId, bool held)
		{
			ButtonState state;
			if (!buttons.TryGetValue(trInputId, out state))
			{
				state = new ButtonState();
				buttons[trInputId] = state;
			}
			state.held = held;
		}

		/// <summary>Inject a single-frame press (down + held, consumed via <see cref="LateFrame"/>).</summary>
		public void PressButton(int trInputId)
		{
			ButtonState state;
			if (!buttons.TryGetValue(trInputId, out state))
			{
				state = new ButtonState();
				buttons[trInputId] = state;
			}
			state.held = true;
			state.down = true;
		}

		/// <summary>Inject a single-frame release.</summary>
		public void ReleaseButton(int trInputId)
		{
			ButtonState state;
			if (!buttons.TryGetValue(trInputId, out state))
			{
				state = new ButtonState();
				buttons[trInputId] = state;
			}
			state.held = false;
			state.up = true;
		}

		/// <summary>
		/// Call once per frame (after gameplay polling) to clear edge states so that
		/// <see cref="GetButtonDown"/> / <see cref="GetButtonUp"/> behave as one-frame pulses.
		/// </summary>
		public void LateFrame()
		{
			foreach (ButtonState state in buttons.Values)
			{
				state.down = false;
				state.up = false;
			}
		}

		/// <summary>Clear all injected state (e.g. on scene transitions).</summary>
		public void Clear()
		{
			axes.Clear();
			buttons.Clear();
		}

		/// <summary>
		/// Drop held button state (edges too) without touching axes, e.g. on
		/// backgrounding: a touch button held across suspend/resume would
		/// otherwise read stuck-held on return. Axes are left alone — the
		/// overlay rewrites them every frame while enabled, and everything
		/// reads zero while <see cref="Enabled"/> is false.
		/// </summary>
		public void ClearHeld()
		{
			foreach (ButtonState state in buttons.Values)
			{
				state.held = false;
				state.down = false;
				state.up = false;
			}
		}
	}
}
