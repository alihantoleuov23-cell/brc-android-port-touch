// NOTE: the using directives stay OUTSIDE the configuration guard: the release
// stub below derives from MonoBehaviour and therefore needs UnityEngine too.
using System;
using System.Text;
using Rewired;
using UnityEngine;

#if DEVELOPMENT_BUILD || UNITY_EDITOR
namespace Reptile.AndroidPort
{
	/// <summary>
	/// Diagnostic input overlay for the Retroid Pocket 6 (VID 0x2022/PID 0x3001)
	/// mapping mismatch. Dev-builds only, label-only OnGUI (never intercepts
	/// input), ~2 Hz text refresh like <see cref="AndroidFpsOverlay"/>.
	///
	/// Each refresh it scans Unity legacy <c>Joystick1Button0..19</c> +
	/// <c>Joy1AxisRaw 1..29</c> AND the live Rewired joystick (slide/pause
	/// element maps + per-element <c>GetAxisById(0..28)</c> values), so ONE
	/// screenshot while holding a single physical input pins BOTH sides:
	/// which Unity button/axis moves AND which Rewired element id + polarity.
	/// Axes 1..29 matter: Unity's Android mapper puts the analog triggers on
	/// <c>Joy1Axis12</c> (AXIS_GAS / RT) and <c>Joy1Axis13</c> (AXIS_BRAKE /
	/// LT) — the old 1..10 probe range is exactly why they looked dead. A
	/// dedicated LT line prints the analog depth, the full-press gate, and
	/// the current gated slide state.
	///
	/// Shown only while <see cref="AndroidFpsOverlay.Visible"/> is on (same
	/// toggle) plus its own <see cref="Enabled"/> master switch. Attached by
	/// <see cref="AndroidLifecycle"/> on Android; desktop untouched.
	/// <para>
	/// COMPILED OUT OF RELEASE PLAYERS (Pass 7 / P7-06): the probe runs a 2 Hz
	/// 29-axis + 20-button + whole-Rewired-map scan and builds a ~4 KB string,
	/// which has no place in a playtest build. The empty stub below keeps the
	/// type name (and its .meta GUID) intact.
	/// </para>
	/// </summary>
	public class AndroidInputProbe : MonoBehaviour
	{
		/// <summary>Master switch for the probe (FPS overlay visibility also gates it).</summary>
		public static bool Enabled = true;

		private const int ButtonCount = 20;

		private const int UnityAxisCount = 29;

		private const int RewiredAxisSweepCount = 29;

		private readonly bool[] pressedButtons = new bool[ButtonCount];

		private readonly float[] unityAxes = new float[UnityAxisCount];

		private string label = "";

		private float nextRefresh;

		private GUIStyle style;

		private void Update()
		{
			if (Time.unscaledTime < nextRefresh)
			{
				return;
			}
			nextRefresh = Time.unscaledTime + 0.5f;
			RefreshSnapshot();
		}

		private void RefreshSnapshot()
		{
			for (int i = 0; i < ButtonCount; i++)
			{
				bool pressed = false;
				try
				{
					pressed = Input.GetKey((KeyCode)((int)KeyCode.Joystick1Button0 + i));
				}
				catch (Exception)
				{
					pressed = false;
				}
				pressedButtons[i] = pressed;
			}
			for (int n = 0; n < UnityAxisCount; n++)
			{
				float value = 0f;
				try
				{
					value = Input.GetAxisRaw("Joy1Axis" + (n + 1));
				}
				catch (Exception)
				{
					value = 0f;
				}
				unityAxes[n] = value;
			}
			label = BuildLabel();
		}

		private string BuildLabel()
		{
			StringBuilder sb = new StringBuilder(4096);
			sb.AppendLine("PROBE hold ONE input, photo screen");
			string joyName = "";
			try
			{
				string[] names = Input.GetJoystickNames();
				if (names != null && names.Length > 0)
				{
					joyName = names[0];
				}
			}
			catch (Exception)
			{
			}
			sb.Append("joy: ").Append(string.IsNullOrEmpty(joyName) ? "(none)" : joyName).AppendLine();
			sb.Append("BTN down:");
			bool anyButton = false;
			for (int i = 0; i < ButtonCount; i++)
			{
				if (pressedButtons[i])
				{
					sb.Append(" [").Append(i).Append("]");
					anyButton = true;
				}
			}
			sb.AppendLine(anyButton ? "" : " none");
			for (int n = 0; n < UnityAxisCount; n++)
			{
				if (n % 5 == 0)
				{
					sb.Append("AX");
				}
				sb.Append(" ").Append(n + 1).Append(":").Append(unityAxes[n].ToString("+0.00;-0.00"));
				if (n % 5 == 4)
				{
					sb.AppendLine();
				}
			}
			if (UnityAxisCount % 5 != 0)
			{
				sb.AppendLine();
			}
			AppendRewiredSnapshot(sb);
			return sb.ToString();
		}

		private void AppendRewiredSnapshot(StringBuilder sb)
		{
			try
			{
				if (!ReInput.isReady)
				{
					sb.AppendLine("RW: not ready");
					return;
				}
				Rewired.Player player = ReInput.players.GetPlayer(0);
				if (player == null || player.controllers.joystickCount == 0)
				{
					sb.AppendLine("RW: no joystick");
					return;
				}
				Joystick stick = player.controllers.Joysticks[0];
				bool recognized = stick.hardwareTypeGuid != Guid.Empty;
				sb.Append("RW: ").Append(stick.name).Append(recognized ? " known" : " UNKNOWN").AppendLine();
				AppendActionMaps(sb, player, stick, TRInputId.slide, "slide");
				AppendActionMaps(sb, player, stick, TRInputId.boost, "boost");
				AppendActionMaps(sb, player, stick, TRInputId.pause, "pause");
				AppendActionMaps(sb, player, stick, TRInputId.dance, "dance");
				AppendActionMaps(sb, player, stick, TRInputId.PhoneMoveUp, "phU");
				AppendActionMaps(sb, player, stick, TRInputId.PhoneMoveRight, "phR");
				AppendActionMaps(sb, player, stick, TRInputId.PhoneMoveDown, "phD");
				AppendActionMaps(sb, player, stick, TRInputId.PhoneMoveLeft, "phL");
				sb.Append("RW btn:");
				AppendLiveButton(sb, player, TRInputId.slide, "sld");
				AppendLiveButton(sb, player, TRInputId.boost, "bst");
				AppendLiveButton(sb, player, TRInputId.pause, "pse");
				AppendLiveButton(sb, player, TRInputId.dance, "dnc");
				AppendLiveButton(sb, player, TRInputId.PhoneMoveUp, "phU");
				AppendLiveButton(sb, player, TRInputId.PhoneMoveRight, "phR");
				AppendLiveButton(sb, player, TRInputId.PhoneMoveDown, "phD");
				AppendLiveButton(sb, player, TRInputId.PhoneMoveLeft, "phL");
				sb.AppendLine();
				sb.Append("RW ax:");
				for (int elId = 0; elId < RewiredAxisSweepCount; elId++)
				{
					float value = 0f;
					try
					{
						value = stick.GetAxisById(elId);
					}
					catch (Exception)
					{
					}
					sb.Append(" ").Append(elId).Append(":").Append(value.ToString("+0.00;-0.00"));
					if ((elId + 1) % 8 == 0 && elId + 1 < RewiredAxisSweepCount)
					{
						sb.AppendLine();
						sb.Append("     ");
					}
				}
				sb.AppendLine();
				float slideValue = 0f;
				try
				{
					slideValue = player.GetAxis(TRInputId.slide);
				}
				catch (Exception)
				{
				}
				sb.Append("RW slide val: ").Append(slideValue.ToString("+0.00;-0.00")).AppendLine();
				sb.Append("LT analog: AX").Append(AndroidGamepadInput.SlideTriggerAxis)
					.Append(" = ").Append(AndroidGamepadInput.ReadSlideTriggerAxisValue().ToString("+0.00;-0.00"))
					.Append(" gate ").Append(AndroidGamepadInput.EnableSlideTriggerAxis ? "on" : "off")
					.Append(" fullPress=").Append(AndroidGamepadInput.IsSlideFullPress() ? "1" : "0")
					.Append(" (digital btn6 ").Append(AndroidGamepadInput.IsSlideButtonPressed() ? "1" : "0").Append(")").AppendLine();
				sb.Append("RT analog: AX").Append(AndroidGamepadInput.BoostTriggerAxis)
					.Append(" = ").Append(AndroidGamepadInput.ReadBoostTriggerAxisValue().ToString("+0.00;-0.00"))
					.Append(" gate ").Append(AndroidGamepadInput.EnableBoostTriggerAxis ? "on" : "off")
					.Append(" threshold ").Append(AndroidGamepadInput.BoostTriggerThreshold.ToString("0.00"))
					.Append(" (digital btn7 ").Append(AndroidGamepadInput.IsBoostButtonPressed() ? "1" : "0").Append(")").AppendLine();
			}
			catch (Exception ex)
			{
				sb.Append("RW err: ").Append(ex.GetType().Name).AppendLine();
			}
		}

		private static void AppendLiveButton(StringBuilder sb, Rewired.Player player, int actionId, string actionName)
		{
			bool value = false;
			try
			{
				value = player.GetButton(actionId);
			}
			catch (Exception)
			{
			}
			sb.Append(" ").Append(actionName).Append(":").Append(value ? "1" : "0");
		}

		private static void AppendActionMaps(StringBuilder sb, Rewired.Player player, Joystick stick, int actionId, string actionName)
		{
			System.Collections.Generic.List<ActionElementMap> maps = new System.Collections.Generic.List<ActionElementMap>();
			try
			{
				player.controllers.maps.GetElementMapsWithAction(ControllerType.Joystick, stick.id, actionId, false, maps);
			}
			catch (Exception)
			{
				return;
			}
			for (int i = 0; i < maps.Count; i++)
			{
				ActionElementMap map = maps[i];
				string typeName = map.elementType == ControllerElementType.Axis ? "AX" : "BTN";
				string rangeName = map.axisRange == AxisRange.Full ? "full" : (map.axisRange == AxisRange.Positive ? "pos" : "neg");
				bool enabled = false;
				int categoryId = -1;
				try
				{
					enabled = map.controllerMap.enabled;
					categoryId = map.controllerMap.categoryId;
				}
				catch (Exception)
				{
				}
				sb.Append("RW ").Append(actionName).Append(" ").Append(typeName)
					.Append(" el").Append(map.elementIdentifierId)
					.Append(" ").Append(rangeName)
					.Append(map.invert ? " inv" : "")
					.Append(" cat").Append(categoryId)
					.Append(enabled ? " ON" : " off").AppendLine();
			}
		}

		private void OnGUI()
		{
			if (!Enabled || !AndroidFpsOverlay.Visible)
			{
				return;
			}
			if (style == null)
			{
				style = new GUIStyle(GUI.skin.label);
				style.fontSize = 22;
				style.wordWrap = true;
			}
			float width = 700f;
			GUI.Label(new Rect(Screen.width - width - 12f, 60f, width, Screen.height - 72f), label, style);
		}
	}
}
#else
namespace Reptile.AndroidPort
{
	/// <summary>
	/// Release stub of the bring-up input probe: no per-frame scan, no OnGUI, no
	/// string building. Keeps the type name / .meta GUID intact.
	/// </summary>
	public class AndroidInputProbe : MonoBehaviour
	{
		/// <summary>Always false in release builds (nothing to show).</summary>
		public static bool Enabled = false;
	}
}
#endif
