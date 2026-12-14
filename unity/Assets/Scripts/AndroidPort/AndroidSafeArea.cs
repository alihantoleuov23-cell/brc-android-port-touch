#if UNITY_ANDROID
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Reptile.AndroidPort
{
	/// <summary>
	/// Display-cutout / notch guard for the Android UI (RP6_OPTIMIZATION_AUDIT.md
	/// §4.3). The game ships no safe-area handling at all, so on a device with a
	/// notch or rounded corners the HUD/menu edges can be clipped.
	///
	/// Attached to an instantiated UI root (the root <see cref="Canvas"/>), it
	/// compares <see cref="Screen.safeArea"/> with the full screen rect and:
	///  - when they are equal (RP6 1920x1080, uniform bezel): does NOTHING —
	///    no GameObject, no anchor change, no CanvasScaler interaction;
	///  - when they genuinely differ: inserts one full-stretch child
	///    ("AndroidSafeAreaRoot") under the canvas, re-parents the canvas
	///    children into it, and pins that wrapper's anchors to the safe area.
	///
	/// A child wrapper is required because a Screen Space canvas drives its own
	/// root RectTransform every frame — anchors set on the Canvas itself are
	/// ignored. The wrapper starts as an exact copy of the canvas rect (so the
	/// re-parent is geometrically neutral) and is then inset to the safe area.
	/// CanvasScaler keeps working: anchors are normalised screen ratios and are
	/// independent of the scaler's reference resolution.
	///
	/// Full-bleed transition surfaces are excluded from the inset: a child whose
	/// name matches a fade / curtain / blackout token stays parented to the canvas
	/// (edge to edge), because a black fade that stops at the safe area would
	/// leave un-dimmed strips in the notch / rounded-corner region. Only the
	/// HUD / interactive children are re-parented into the wrapper.
	///
	/// No per-frame poll: <c>Update()</c> was removed because
	/// <see cref="Screen.safeArea"/> / <see cref="Screen.width"/> every frame cost
	/// 300-600 JNI round trips per second. Re-application now happens on
	/// <see cref="Awake"/>, <see cref="OnEnable"/>,
	/// <see cref="OnRectTransformDimensionsChange"/> and
	/// <see cref="Core.OnScreenSizeChanged"/> — i.e. exactly when the panel,
	/// window mode or cutout can change.
	///
	/// Android-only file; desktop builds never compile or run this.
	/// </summary>
	[DisallowMultipleComponent]
	public class AndroidSafeArea : MonoBehaviour
	{
		/// <summary>
		/// Pixel tolerance for "safe area == full screen". Fractional
		/// Screen.safeArea values on uniform-bezel panels must still count as
		/// full screen (exact no-op on the RP6).
		/// </summary>
		private const float FullScreenTolerancePixels = 1f;

		/// <summary>
		/// Optional explicit content rect. Leave empty for the normal UI-root
		/// usage: the component then creates/adjusts its own wrapper under the
		/// root Canvas. Do not point this at the Canvas RectTransform itself —
		/// Screen Space canvases drive that rect and ignore anchors.
		/// </summary>
		[SerializeField]
		private RectTransform target;

		/// <summary>
		/// Child name fragments that identify a full-bleed transition surface
		/// (black fade / curtain / blackout). Such a child must stay edge to edge:
		/// insetting it would leave un-dimmed notch / corner strips visible during
		/// the fade. Case-insensitive substring match.
		/// </summary>
		private static readonly string[] FullBleedChildNameTokens =
		{
			"fade",
			"curtain",
			"blackout"
		};

		private Rect lastSafeArea;

		private int lastScreenWidth;

		private int lastScreenHeight;

		/// <summary>
		/// Re-entrancy guard: creating the wrapper re-parents the canvas children,
		/// which raises <see cref="OnRectTransformDimensionsChange"/> before
		/// <see cref="target"/> has been assigned — without this flag that nested
		/// call would build a second wrapper.
		/// </summary>
		private bool applying;

		/// <summary>
		/// Attach the guard to an instantiated UI root. Safe to call for every
		/// UIManager UI root; duplicate calls are ignored. The component is
		/// inert (no hierarchy/anchors) while the safe area is full screen.
		/// </summary>
		public static void AttachTo(GameObject uiRoot)
		{
			if (uiRoot == null)
			{
				return;
			}
			if (uiRoot.GetComponent<AndroidSafeArea>() != null)
			{
				return;
			}
			uiRoot.AddComponent<AndroidSafeArea>();
		}

		/// <summary>True when the current safe area covers the whole screen.</summary>
		public static bool IsSafeAreaFullScreen()
		{
			return IsFullScreen(Screen.safeArea, Screen.width, Screen.height);
		}

		private static bool IsFullScreen(Rect safeArea, int width, int height)
		{
			if (width <= 0 || height <= 0)
			{
				return true;
			}
			return Mathf.Abs(safeArea.xMin) <= FullScreenTolerancePixels
				&& Mathf.Abs(safeArea.yMin) <= FullScreenTolerancePixels
				&& Mathf.Abs(safeArea.xMax - width) <= FullScreenTolerancePixels
				&& Mathf.Abs(safeArea.yMax - height) <= FullScreenTolerancePixels;
		}

		private void Awake()
		{
			Apply();
		}

		private void OnEnable()
		{
			Core.OnScreenSizeChanged += OnScreenSizeChanged;
			Apply();
		}

		private void OnDisable()
		{
			Core.OnScreenSizeChanged -= OnScreenSizeChanged;
		}

		/// <summary>
		/// Fired by the canvas rect changing (panel mode, resolution, rotation,
		/// layout pass). Unity raises this during the safe-area wrapper creation
		/// too, which is why <see cref="Apply"/> is re-entrancy guarded.
		/// </summary>
		private void OnRectTransformDimensionsChange()
		{
			Apply();
		}

		private void OnScreenSizeChanged(int newWidth, int newHeight)
		{
			Apply();
		}

		private void Apply()
		{
			if (applying)
			{
				return;
			}
			applying = true;
			try
			{
				ApplyInternal();
			}
			finally
			{
				applying = false;
			}
		}

		private void ApplyInternal()
		{
			lastSafeArea = Screen.safeArea;
			lastScreenWidth = Screen.width;
			lastScreenHeight = Screen.height;
			if (lastScreenWidth <= 0 || lastScreenHeight <= 0)
			{
				return;
			}
			if (IsFullScreen(lastSafeArea, lastScreenWidth, lastScreenHeight))
			{
				// Strict no-op: never create the wrapper on a full-screen safe
				// area. If a previous (notched) layout created it, restore it
				// to full screen.
				if (target != null)
				{
					SetFullScreen(target);
				}
				return;
			}
			RectTransform rect = ResolveTarget();
			if (rect == null)
			{
				return;
			}
			rect.anchorMin = new Vector2((float)lastSafeArea.xMin / lastScreenWidth, (float)lastSafeArea.yMin / lastScreenHeight);
			rect.anchorMax = new Vector2((float)lastSafeArea.xMax / lastScreenWidth, (float)lastSafeArea.yMax / lastScreenHeight);
			rect.offsetMin = Vector2.zero;
			rect.offsetMax = Vector2.zero;
		}

		private RectTransform ResolveTarget()
		{
			if (target != null)
			{
				return target;
			}
			Canvas canvas = GetComponent<Canvas>();
			if (canvas == null)
			{
				canvas = GetComponentInChildren<Canvas>(includeInactive: true);
			}
			if (canvas != null)
			{
				RectTransform canvasRect = canvas.transform as RectTransform;
				if (canvasRect == null)
				{
					return null;
				}
				target = CreateSafeAreaRoot(canvasRect);
				return target;
			}
			// Fallback for a non-canvas root: adjust the root rect directly.
			RectTransform selfRect = transform as RectTransform;
			if (selfRect != null)
			{
				target = selfRect;
				return target;
			}
			return null;
		}

		/// <summary>
		/// True when <paramref name="child"/> is a full-bleed transition surface
		/// (black fade / curtain / blackout) that must stay edge to edge instead
		/// of being inset into the safe area.
		/// </summary>
		private static bool IsFullBleedTransitionChild(Transform child)
		{
			string objectName = child.gameObject.name;
			for (int i = 0; i < FullBleedChildNameTokens.Length; i++)
			{
				if (objectName.IndexOf(FullBleedChildNameTokens[i], StringComparison.OrdinalIgnoreCase) >= 0)
				{
					return true;
				}
			}
			return false;
		}

		/// <summary>
		/// Inserts a full-stretch child under the canvas and moves the existing
		/// HUD / interactive children into it. The wrapper initially covers the
		/// canvas exactly, so every child keeps its authored position; the caller
		/// then insets the wrapper to the safe area.
		///
		/// The wrapper copies the canvas pivot: with full-stretch anchors the
		/// wrapper rect then coincides with the canvas rect AND shares its local
		/// origin, so <c>worldPositionStays: false</c> is geometrically neutral
		/// even for canvases authored with pivot (0,0).
		///
		/// Full-bleed transition children (see
		/// <see cref="IsFullBleedTransitionChild"/>) are left parented to the
		/// canvas. Because the wrapper is the canvas's first sibling they keep
		/// their original draw order relative to the HUD (drawn after / on top of
		/// the wrapper), and their full-stretch anchors still cover the physical
		/// panel edge to edge.
		/// </summary>
		private static RectTransform CreateSafeAreaRoot(RectTransform canvasRect)
		{
			GameObject wrapperObject = new GameObject("AndroidSafeAreaRoot", typeof(RectTransform));
			wrapperObject.layer = canvasRect.gameObject.layer;
			RectTransform wrapper = wrapperObject.GetComponent<RectTransform>();
			wrapper.SetParent(canvasRect, worldPositionStays: false);
			wrapper.SetAsFirstSibling();
			wrapper.anchorMin = Vector2.zero;
			wrapper.anchorMax = Vector2.one;
			wrapper.offsetMin = Vector2.zero;
			wrapper.offsetMax = Vector2.zero;
			wrapper.pivot = canvasRect.pivot;
			wrapper.localScale = Vector3.one;
			List<Transform> children = new List<Transform>(canvasRect.childCount);
			for (int i = 0; i < canvasRect.childCount; i++)
			{
				Transform child = canvasRect.GetChild(i);
				if (child != wrapper && !IsFullBleedTransitionChild(child))
				{
					children.Add(child);
				}
			}
			for (int i = 0; i < children.Count; i++)
			{
				children[i].SetParent(wrapper, worldPositionStays: false);
			}
			return wrapper;
		}

		private static void SetFullScreen(RectTransform rect)
		{
			rect.anchorMin = Vector2.zero;
			rect.anchorMax = Vector2.one;
			rect.offsetMin = Vector2.zero;
			rect.offsetMax = Vector2.zero;
		}
	}
}
#endif
