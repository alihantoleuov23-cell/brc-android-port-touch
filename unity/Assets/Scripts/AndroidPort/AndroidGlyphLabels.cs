#if UNITY_ANDROID
using System.Text;
using Rewired;

namespace Reptile.AndroidPort
{
	/// <summary>
	/// Display-only label + sprite helpers for the Android gamepad UI
	/// (Pass 9 / P9-Input-Clean).
	///
	/// Three problems are solved here, all strictly cosmetic — no binding, map,
	/// element id, deadzone or guard is touched:
	///
	/// 1. <see cref="Normalize"/> cleans up Rewired's raw
	///    <c>ActionElementMap.elementIdentifierName</c> before it is written to
	///    the keyboard/mouse row — the ONLY place the game writes a raw element
	///    name into UI (<c>InputSelectionRowController.RefreshKeyboardMouseBinding</c>).
	///    Ordinary keyboard labels ("A", "Space", "Left Shift", …) pass through
	///    untouched.
	///
	/// 2. <see cref="GetAndroidStandardSpriteIndex"/> maps the canonical Android
	///    element ids (buttons 32..43, axes 0..5/11/12 — the layout
	///    <c>GameInput.ApplyAndroidStandardGamepadMaps</c> binds) onto the sprite
	///    indices of <c>UnknownControllerButtonAtlas</c>, the atlas the game
	///    resolves for a zero-GUID controller. That atlas is laid out with the
	///    Rewired/DirectInput template rows (which the sprite INDEX alone does not
	///    share with Android), so without this remap START would draw the RB icon,
	///    SELECT the LB icon and the analog triggers the stick-click icons.
	///    Verified against the shipped atlas glyph table
	///    (UnknownControllerButtonAtlas.asset + .png):
	///      0..31 = stick glyphs (4 = LT, 5 = RT),
	///      32..37 = A, B, X, Y, LB, RB,
	///      38..41 = L3, R3, Start, Back,
	///      42..45 = D-Pad Up, Right, Down, Left, 46 = neutral D-Pad.
	///
	/// 3. <see cref="FormatFallbackGamepadGlyph"/> gives the gamepad row a
	///    readable text label when no sprite exists for the bound element id
	///    (previously an empty row read as "broken" on a 7-inch panel).
	/// </summary>
	public static class AndroidGlyphLabels
	{
		// Canonical Android element ids (see GameInput.ApplyAndroidStandardGamepadMaps).
		private const int ElementA = 32;
		private const int ElementB = 33;
		private const int ElementX = 34;
		private const int ElementY = 35;
		private const int ElementLb = 36;
		private const int ElementRb = 37;
		private const int ElementLtDigital = 38;
		private const int ElementRtDigital = 39;
		private const int ElementL3 = 40;
		private const int ElementR3 = 41;
		private const int ElementStart = 42;
		private const int ElementSelect = 43;
		private const int ElementHatX = 4;
		private const int ElementHatY = 5;
		private const int ElementGas = 11;
		private const int ElementBrake = 12;

		// UnknownControllerButtonAtlas sprite indices that carry the real icons.
		private const int SpriteLeftStick = 0;
		private const int SpriteRightStick = 2;
		private const int SpriteLt = 4;
		private const int SpriteRt = 5;
		private const int SpriteL3 = 38;
		private const int SpriteR3 = 39;
		private const int SpriteStart = 40;
		private const int SpriteBack = 41;
		private const int SpriteDpadUp = 42;
		private const int SpriteDpadRight = 43;
		private const int SpriteDpadDown = 44;
		private const int SpriteDpadLeft = 45;
		private const int SpriteDpadNeutral = 46;

		private const int HatDirectionNone = 0;
		private const int HatDirectionUp = 1;
		private const int HatDirectionRight = 2;
		private const int HatDirectionDown = 3;
		private const int HatDirectionLeft = 4;

		/// <summary>
		/// Normalises a raw Rewired element name for display. Returns the input
		/// unchanged (only whitespace-collapsed) when no mapping applies, so
		/// keyboard labels keep their original spelling.
		/// </summary>
		public static string Normalize(string rewiredName)
		{
			if (rewiredName == null)
			{
				// TMP text sinks accept an empty string; never hand them null.
				return string.Empty;
			}
			if (rewiredName.Length == 0)
			{
				return rewiredName;
			}
			string trimmed = CollapseWhitespace(rewiredName);
			if (trimmed.Length == 0)
			{
				return rewiredName;
			}
			string key = trimmed.ToLowerInvariant();
			switch (key)
			{
				// --- Trigger vocabulary ---------------------------------------
				// Unity's Android mapper binds LT to Joy1Axis13 (AXIS_BRAKE) and
				// RT to Joy1Axis12 (AXIS_GAS); Rewired's UNKNOWN element rows name
				// those axes "Axis 12"/"Axis 13" (0-based element ids 11/12).
				case "stick l":
				case "brake":
				case "left trigger":
				case "l trigger":
				case "l2":
				case "lt":
				case "axis 13":
				case "joy1axis13":
					return "LT";
				case "stick r":
				case "gas":
				case "right trigger":
				case "r trigger":
				case "r2":
				case "rt":
				case "axis 12":
				case "joy1axis12":
					return "RT";

				// --- Stick-click vocabulary -----------------------------------
				case "stick l button":
				case "left stick button":
				case "l3":
					return "L3";
				case "stick r button":
				case "right stick button":
				case "r3":
					return "R3";

				// --- Shoulders / menu buttons ---------------------------------
				case "left shoulder":
				case "left bumper":
				case "lb":
					return "LB";
				case "right shoulder":
				case "right bumper":
				case "rb":
					return "RB";
				case "start":
				case "start button":
					return "START";
				case "select":
				case "back":
				case "back button":
					return "BACK";

				// --- Hat / d-pad vocabulary -----------------------------------
				case "hat up":
				case "d-pad up":
				case "dpad up":
					return "D-Pad Up";
				case "hat down":
				case "d-pad down":
				case "dpad down":
					return "D-Pad Down";
				case "hat left":
				case "d-pad left":
				case "dpad left":
					return "D-Pad Left";
				case "hat right":
				case "d-pad right":
				case "dpad right":
					return "D-Pad Right";

				// --- Stick axes (readable, not remapped) ----------------------
				case "stick x":
					return "Left Stick X";
				case "stick y":
					return "Left Stick Y";
				case "right stick x":
					return "Right Stick X";
				case "right stick y":
					return "Right Stick Y";
				case "stick left":
				case "left stick":
					return "Left Stick";
				case "stick right":
				case "right stick":
					return "Right Stick";
			}
			// Unknown "axis N" names stay readable; nothing else is rewritten.
			if (key.StartsWith("axis "))
			{
				return "Axis " + trimmed.Substring(5).Trim();
			}
			return trimmed;
		}

		/// <summary>
		/// Translates a canonical Android element id into the sprite index of
		/// <c>UnknownControllerButtonAtlas</c> that actually draws that control.
		/// Returns <paramref name="elementId"/> unchanged when the id already
		/// indexes the correct sprite (A/B/X/Y/LB/RB and every out-of-range id).
		/// <para>
		/// Only the sprite INDEX differs — the binding itself is untouched. Split
		/// axis halves are resolved from <paramref name="axisRange"/> and
		/// <paramref name="axisContribution"/>; a Full hat axis (menu navigation)
		/// falls back to the neutral D-Pad glyph.
		/// </para>
		/// </summary>
		public static int GetAndroidStandardSpriteIndex(int elementId, ControllerElementType elementType, AxisRange axisRange, Pole axisContribution, int actionId)
		{
			if (elementId < 0)
			{
				return elementId;
			}
			if (elementType == ControllerElementType.Button || elementId >= ElementA)
			{
				switch (elementId)
				{
					// Digital trigger switches reuse the analog trigger icons.
					case ElementLtDigital:
						return SpriteLt;
					case ElementRtDigital:
						return SpriteRt;
					// Reward the shifted system buttons with their real icons.
					case ElementL3:
						return SpriteL3;
					case ElementR3:
						return SpriteR3;
					case ElementStart:
						return SpriteStart;
					case ElementSelect:
						return SpriteBack;
					default:
						return elementId;
				}
			}
			switch (elementId)
			{
				case ElementGas:
					return SpriteRt;
				case ElementBrake:
					return SpriteLt;
				case 0:
				case 1:
					return SpriteLeftStick;
				case 2:
				case 3:
					return SpriteRightStick;
				case ElementHatX:
				case ElementHatY:
					return GetHatSpriteIndex(elementId, axisRange, axisContribution, actionId);
				default:
					return elementId;
			}
		}

		private static int GetHatSpriteIndex(int elementId, AxisRange axisRange, Pole axisContribution, int actionId)
		{
			switch (ResolveHatDirection(elementId, axisRange, axisContribution, actionId))
			{
				case HatDirectionUp:
					return SpriteDpadUp;
				case HatDirectionRight:
					return SpriteDpadRight;
				case HatDirectionDown:
					return SpriteDpadDown;
				case HatDirectionLeft:
					return SpriteDpadLeft;
				default:
					return SpriteDpadNeutral;
			}
		}

		private static int ResolveHatDirection(int elementId, AxisRange axisRange, Pole axisContribution, int actionId)
		{
			// A split-axis binding tells us the direction directly (this is what
			// the canonical Android maps use for the phone cursor / dance).
			if (axisRange == AxisRange.Negative)
			{
				return elementId == ElementHatY ? HatDirectionUp : HatDirectionLeft;
			}
			if (axisRange == AxisRange.Positive)
			{
				return elementId == ElementHatY ? HatDirectionDown : HatDirectionRight;
			}
			// Full axis (menu navigation) or a user remap onto a full hat axis:
			// infer from the action the row is showing.
			switch (actionId)
			{
				case TRInputId.PhoneMoveUp:
					return HatDirectionUp;
				case TRInputId.PhoneMoveDown:
				case TRInputId.dance:
					return HatDirectionDown;
				case TRInputId.PhoneMoveLeft:
					return HatDirectionLeft;
				case TRInputId.PhoneMoveRight:
					return HatDirectionRight;
				default:
					_ = axisContribution;
					return HatDirectionNone;
			}
		}

		/// <summary>
		/// Text fallback for a gamepad element whose sprite glyph is missing.
		/// Prefers the bound element's physical label on the canonical Android
		/// layout (so a remapped row reads what it is bound to), then falls back
		/// to the action's canonical control. Returns null when nothing is known
		/// so callers can keep the previous (blank) behaviour. Display only; the
		/// only caller is <c>TextMeshProButtonGlyphFormatter</c> (joystick rows).
		/// </summary>
		/// <param name="elementId">Rewired <c>elementIdentifierId</c> of the binding; -1 when none.</param>
		/// <param name="actionId">Rewired action id of the binding; -1 when unknown.</param>
		public static string FormatFallbackGamepadGlyph(int elementId, int actionId)
		{
			// A negative element id means "no binding" — never invent a label
			// for a row that is genuinely unbound.
			if (elementId < 0)
			{
				return null;
			}
			string elementLabel = GetAndroidStandardElementLabel(elementId);
			if (!string.IsNullOrEmpty(elementLabel))
			{
				return elementLabel;
			}
			return GetActionFallbackLabel(actionId);
		}

		/// <summary>
		/// Canonical Android gamepad control per action. Mirrors the remap-screen
		/// glyph layout and the canonical maps written by
		/// <c>GameInput.ApplyAndroidStandardGamepadMaps</c>; display only.
		/// </summary>
		private static string GetActionFallbackLabel(int actionId)
		{
			switch (actionId)
			{
				case TRInputId.pause:
					return "START";
				case TRInputId.jump:
				case TRInputId.menuConfirm:
				case TRInputId.menuSkip:
				case TRInputId.PhoneSelect:
					return "A";
				case TRInputId.menuCancel:
				case TRInputId.GraffitiGameCancel:
				case TRInputId.PhoneReturn:
					return "B";
				case TRInputId.trick1:
				case TRInputId.PhoneRemove:
					return "X";
				case TRInputId.trick2:
					return "Y";
				// Gameplay dance is D-Pad Down (same physical press as
				// PhoneMoveDown below); Y stays trick2-only.
				case TRInputId.dance:
					return "D-Pad Down";
				case TRInputId.trick3:
					return "B";
				case TRInputId.spray:
					return "RB";
				case TRInputId.switchStyle:
				case TRInputId.menuCycleLeft:
					return "LB";
				case TRInputId.menuCycleRight:
					return "RB";
				case TRInputId.slide:
					return "LT";
				case TRInputId.boost:
					return "RT";
				case TRInputId.walk:
					return "L3";
				case TRInputId.PhoneMoveUp:
					return "D-Pad Up";
				case TRInputId.PhoneMoveRight:
					return "D-Pad Right";
				case TRInputId.PhoneMoveDown:
					return "D-Pad Down";
				case TRInputId.PhoneMoveLeft:
					return "D-Pad Left";
				case TRInputId.menuReset:
				case TRInputId.RemappingCancel:
					return "START";
				default:
					return null;
			}
		}

		/// <summary>
		/// Canonical Android element rows (buttons 32..43 = A, B, X, Y, LB, RB,
		/// LT, RT, L3, R3, START, SELECT; axes 11/12 = RT/LT). Directional hat
		/// axes return null here — the direction is carried by the action, so
		/// <see cref="GetActionFallbackLabel"/> answers instead.
		/// </summary>
		private static string GetAndroidStandardElementLabel(int elementId)
		{
			switch (elementId)
			{
				case ElementGas:
					return "RT";
				case ElementBrake:
					return "LT";
				case ElementA:
					return "A";
				case ElementB:
					return "B";
				case ElementX:
					return "X";
				case ElementY:
					return "Y";
				case ElementLb:
					return "LB";
				case ElementRb:
					return "RB";
				case ElementLtDigital:
					return "LT";
				case ElementRtDigital:
					return "RT";
				case ElementL3:
					return "L3";
				case ElementR3:
					return "R3";
				case ElementStart:
					return "START";
				case ElementSelect:
					return "BACK";
				default:
					return null;
			}
		}

		/// <summary>Collapses runs of whitespace and trims; preserves casing.</summary>
		private static string CollapseWhitespace(string value)
		{
			StringBuilder sb = new StringBuilder(value.Length);
			bool lastWasSpace = false;
			for (int i = 0; i < value.Length; i++)
			{
				char c = value[i];
				bool isSpace = c == ' ' || c == '\t' || c == '\r' || c == '\n';
				if (isSpace)
				{
					if (!lastWasSpace && sb.Length > 0)
					{
						sb.Append(' ');
					}
					lastWasSpace = true;
				}
				else
				{
					sb.Append(c);
					lastWasSpace = false;
				}
			}
			return sb.ToString().Trim();
		}
	}
}
#endif
