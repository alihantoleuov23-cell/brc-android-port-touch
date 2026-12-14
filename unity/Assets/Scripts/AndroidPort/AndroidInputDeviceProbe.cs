using System;
using UnityEngine;

namespace Reptile.AndroidPort
{
	/// <summary>
	/// Universal Android gamepad telemetry + haptics (Pass 9 / P9-Input-Clean).
	///
	/// This replaces the Retroid-Pocket-6-specific probe that the earlier bring-up
	/// passes carried. The input stack no longer guesses per-device element maps:
	/// <c>GameInput.ApplyAndroidStandardGamepadMaps</c> rewrites the zero-GUID
	/// ("UNKNOWN") Rewired maps to Unity's documented, universal Android layout
	/// (buttons <c>32..43</c> = A, B, X, Y, LB, RB, LT, RT, L3, R3, START, SELECT;
	/// axes <c>0..5</c> = LeftX, LeftY, RightX, RightY, HAT_X, HAT_Y; axes
	/// <c>11/12</c> = GAS/BRAKE, i.e. RT/LT — Android has mirrored
	/// <c>AXIS_RTRIGGER-&gt;GAS</c> and <c>AXIS_LTRIGGER-&gt;BRAKE</c> since API 18).
	/// Nothing here is tied to a vendor id, product id or keylayout family.
	///
	/// What the probe is still for:
	/// <list type="bullet">
	/// <item>One logcat line describing the pad Android actually reports
	/// (name / VID / PID / Unity slot / which d-pad and trigger axes exist), so a
	/// future field report can be triaged without a new build.</item>
	/// <item>The Unity joystick <b>slot</b> the physical pad landed on. A ghost
	/// virtual/sensor HID claiming slot 1 pushes the real pad to slot 2, which
	/// silently blanks every <c>Joy1*</c> read in the Legacy-input fallback; the
	/// slot lets <see cref="AndroidGamepadInput"/> address the right joystick.</item>
	/// <item>Modern haptics: API 31+ <c>InputDevice.getVibratorManager()</c>
	/// (per-motor gamepad rumble) → API 26+ <c>VibrationEffect.createOneShot()</c>
	/// → API 24/25 legacy <c>vibrate(long)</c>. Rewired ships without its Android
	/// backend here, so its Unity-input fallback reports
	/// <c>supportsVibration == false</c> for every pad and motor rumble used to be
	/// dropped silently.</item>
	/// </list>
	///
	/// <see cref="Refresh"/> runs only at startup and on Rewired controller
	/// connect/disconnect events — never per frame (each call costs a handful of
	/// JNI round trips). Every JNI call is wrapped so a quirky OEM ROM degrades to
	/// "no telemetry / no rumble", never to a crash. Outside the Android player
	/// every JNI block is compiled out and the same public surface stays as an
	/// inert stub.
	/// </summary>
	public static class AndroidInputDeviceProbe
	{
		// --- android.view.MotionEvent axis ids (public, stable since API 9) ---
		private const int AndroidAxisX = 0;
		private const int AndroidAxisY = 1;
		private const int AndroidAxisZ = 11;
		private const int AndroidAxisRx = 12;
		private const int AndroidAxisRy = 13;
		private const int AndroidAxisRz = 14;
		private const int AndroidAxisHatX = 15;
		private const int AndroidAxisHatY = 16;
		private const int AndroidAxisLTrigger = 17;
		private const int AndroidAxisRTrigger = 18;
		private const int AndroidAxisThrottle = 19;
		private const int AndroidAxisRudder = 20;
		private const int AndroidAxisWheel = 21;
		private const int AndroidAxisGas = 22;
		private const int AndroidAxisBrake = 23;

		// --- android.view.InputDevice source bits ---
		private const int InputSourceGamepad = 0x00000401;
		private const int InputSourceJoystick = 0x01000010;

		// android.view.KeyEvent.KEYCODE_BUTTON_START (109). Reported separately from
		// KEYCODE_BUTTON_START's Unity button index so telemetry can tell a real
		// START key apart from a pad that only has a "mode" button.
		private const int KeyCodeButtonStart = 109;

		// Amplitude/timing defaults for the phone-vibrator fallback. The old
		// Handheld.Vibrate() always ran 400 ms at full strength, which is why a
		// single trick jolt felt like an alarm. Rumble callers pass a duration;
		// this is the clamp used when they pass nothing useful.
		private const int MinVibrationDurationMs = 12;
		private const int MaxVibrationDurationMs = 90;
		private const int DefaultVibrationDurationMs = 45;

		/// <summary>
		/// True once <see cref="Refresh"/> has completed at least one successful
		/// Android device scan.
		/// </summary>
		public static bool HasSnapshot { get; private set; }

		/// <summary>Active controller vendor id, or -1 when unknown.</summary>
		public static int VendorId { get; private set; } = -1;

		/// <summary>Active controller product id, or -1 when unknown.</summary>
		public static int ProductId { get; private set; } = -1;

		/// <summary>Android-reported controller name, or <see cref="string.Empty"/>.</summary>
		public static string DeviceName { get; private set; } = string.Empty;

		/// <summary>Unity joystick slot (1..4) resolved from <c>Input.GetJoystickNames()</c>.</summary>
		public static int ActiveJoystickSlot { get; private set; } = 1;

		/// <summary>Android <c>InputDevice</c> id of the matched controller, or -1.</summary>
		public static int AndroidDeviceId { get; private set; } = -1;

		/// <summary>Controller exposes <c>AXIS_GAS</c> (Qualcomm/xpad-style RT).</summary>
		public static bool HasAxisGas { get; private set; }

		/// <summary>Controller exposes <c>AXIS_BRAKE</c> (Qualcomm/xpad-style LT).</summary>
		public static bool HasAxisBrake { get; private set; }

		/// <summary>Controller exposes <c>AXIS_LTRIGGER</c> (Xbox BT / DualSense / 8BitDo style LT).</summary>
		public static bool HasAxisLTrigger { get; private set; }

		/// <summary>Controller exposes <c>AXIS_RTRIGGER</c> (Xbox BT / DualSense / 8BitDo style RT).</summary>
		public static bool HasAxisRTrigger { get; private set; }

		/// <summary>Controller exposes the analog <c>AXIS_HAT_X</c> (d-pad as axes).</summary>
		public static bool HasAxisHatX { get; private set; }

		/// <summary>Controller exposes the analog <c>AXIS_HAT_Y</c> (d-pad as axes).</summary>
		public static bool HasAxisHatY { get; private set; }

		/// <summary>
		/// Controller exposes <c>KEYCODE_BUTTON_START</c>, i.e. Android reports a
		/// distinct START key (telemetry only — the canonical maps bind Unity
		/// button 10 = START unconditionally).
		/// </summary>
		public static bool HasDistinctStartButton { get; private set; }

		/// <summary>
		/// Directed analog trigger pair present (<c>GAS+BRAKE</c> or
		/// <c>LTRIGGER+RTRIGGER</c>). Android maps both families onto the same
		/// Unity axes 12/13 (GAS/BRAKE), so this is telemetry, not a routing gate.
		/// </summary>
		public static bool HasAnalogTriggerPair
		{
			get
			{
				return (HasAxisGas && HasAxisBrake) || (HasAxisLTrigger && HasAxisRTrigger);
			}
		}

		/// <summary>One-line device summary for logcat (empty until the first scan).</summary>
		public static string Describe()
		{
			if (!HasSnapshot)
			{
				return "[Android] input-device: no snapshot";
			}
			return "[Android] input-device: name=\"" + DeviceName + "\" vid=0x" + VendorId.ToString("X4") + " pid=0x" + ProductId.ToString("X4")
				+ " slot=" + ActiveJoystickSlot
				+ " gas=" + Bool(HasAxisGas) + " brake=" + Bool(HasAxisBrake)
				+ " ltrig=" + Bool(HasAxisLTrigger) + " rtrig=" + Bool(HasAxisRTrigger)
				+ " hat=" + Bool(HasAxisHatX && HasAxisHatY) + " start=" + Bool(HasDistinctStartButton);
		}

		private static string Bool(bool value)
		{
			return value ? "1" : "0";
		}

		/// <summary>
		/// Re-scans Android's controller list and the Unity joystick table, then
		/// re-derives every capability flag. Call ONLY at startup and on Rewired
		/// controller connect/disconnect events — never per frame.
		/// </summary>
		public static void Refresh()
		{
#if UNITY_ANDROID && !UNITY_EDITOR
			try
			{
				RefreshAndroid();
			}
			catch (Exception exception)
			{
				HasSnapshot = false;
				AndroidDeviceId = -1;
				ActiveJoystickSlot = 1;
				Debug.LogWarning("[Android] input-device probe failed (" + exception.GetType().Name + "); assuming Unity joystick slot 1.");
			}
#else
			// Editor/desktop stub: nothing to scan, capabilities stay false.
#endif
		}

		/// <summary>
		/// True when a real (non-virtual) physical pad is currently reported. Cheap:
		/// uses the cached snapshot, never JNI.
		/// </summary>
		public static bool IsGamepadReported
		{
			get
			{
				return HasSnapshot && AndroidDeviceId >= 0;
			}
		}

		/// <summary>
		/// Maps an <c>android.view.MotionEvent</c> axis id to the Unity legacy
		/// joystick axis number it lands on (the table Unity 2021.3's Android input
		/// plugin uses: X=1, Y=2, Z=3, RZ=4, HAT_X=5, HAT_Y=6, LTRIGGER=9,
		/// RTRIGGER=10, GAS=12, BRAKE=13). Returns -1 for axes this game never reads.
		/// </summary>
		public static int GetUnityAxisForAndroidAxis(int androidAxisId)
		{
			switch (androidAxisId)
			{
				case AndroidAxisX: return 1;
				case AndroidAxisY: return 2;
				case AndroidAxisZ: return 3;
				case AndroidAxisRz: return 4;
				case AndroidAxisHatX: return 5;
				case AndroidAxisHatY: return 6;
				case AndroidAxisRx: return 7;
				case AndroidAxisRy: return 8;
				case AndroidAxisLTrigger: return 9;
				case AndroidAxisRTrigger: return 10;
				case AndroidAxisThrottle: return 11;
				case AndroidAxisGas: return 12;
				case AndroidAxisBrake: return 13;
				case AndroidAxisRudder: return 14;
				case AndroidAxisWheel: return 15;
				default: return -1;
			}
		}

		/// <summary>
		/// Modern Android haptics. Prefers the active gamepad's own vibrators
		/// (API 31+ <c>InputDevice.getVibratorManager()</c>, parallel
		/// <c>CombinedVibration</c> when it exposes two motors) and falls back to
		/// the API 26+ system <c>Vibrator</c> with a proportional
		/// <c>VibrationEffect.createOneShot()</c> pulse (legacy <c>vibrate(long)</c>
		/// on API 24/25). Every JNI call is guarded: a quirky OEM ROM degrades to
		/// "no rumble", never to a crash.
		/// </summary>
		/// <returns>True when some vibrator accepted the request.</returns>
		public static bool TriggerVibration(float leftMotor, float rightMotor, float durationSeconds)
		{
#if UNITY_ANDROID && !UNITY_EDITOR
			float left = Mathf.Clamp01(leftMotor);
			float right = Mathf.Clamp01(rightMotor);
			float strongest = Mathf.Max(left, right);
			if (strongest <= 0.01f)
			{
				return false;
			}
			int durationMs = Mathf.Clamp(Mathf.RoundToInt(durationSeconds * 1000f), MinVibrationDurationMs, MaxVibrationDurationMs);
			if (durationSeconds <= 0f)
			{
				durationMs = DefaultVibrationDurationMs;
			}
			int leftAmplitude = Mathf.Clamp(Mathf.RoundToInt(left * 255f), 1, 255);
			int rightAmplitude = Mathf.Clamp(Mathf.RoundToInt(right * 255f), 1, 255);
			if (left <= 0.01f)
			{
				leftAmplitude = 1;
			}
			if (right <= 0.01f)
			{
				rightAmplitude = 1;
			}
			try
			{
				if (TryVibrateGamepad(durationMs, leftAmplitude, rightAmplitude))
				{
					return true;
				}
			}
			catch (Exception)
			{
				// Fall through to the phone vibrator.
			}
			bool systemAccepted = false;
			try
			{
				systemAccepted = TryVibrateSystem(durationMs, Mathf.Clamp(Mathf.RoundToInt(strongest * 255f), 1, 255));
			}
			catch (Exception)
			{
				systemAccepted = false;
			}
			if (!systemAccepted && !s_hapticsFailureLogged)
			{
				// One-shot diagnostic: if the APK manifest has no
				// android.permission.VIBRATE both paths throw SecurityException.
				// AndroidManifestGameMode injects the permission, so a log line here
				// means the merged manifest lost it (or the ROM blocks vibration).
				s_hapticsFailureLogged = true;
				Debug.LogWarning("[Android] haptics: no vibrator accepted the request (gamepad vibrator manager and system Vibrator both failed). Check android.permission.VIBRATE in the merged manifest.");
			}
			return systemAccepted;
#else
			_ = leftMotor;
			_ = rightMotor;
			_ = durationSeconds;
			return false;
#endif
		}

		/// <summary>
		/// Cancels any running vibration (gamepad vibrators and the system
		/// vibrator). Called by <c>GameInput.StopVibrationOnCurrentController</c>
		/// when Rewired cannot stop the motors itself.
		/// </summary>
		public static void CancelVibration()
		{
#if UNITY_ANDROID && !UNITY_EDITOR
			try
			{
				if (AndroidDeviceId >= 0)
				{
					using (AndroidJavaClass versionClass = new AndroidJavaClass("android.os.Build$VERSION"))
					{
						if (versionClass.GetStatic<int>("SDK_INT") >= 31)
						{
							using (AndroidJavaClass inputDeviceClass = new AndroidJavaClass("android.view.InputDevice"))
							using (AndroidJavaObject device = inputDeviceClass.CallStatic<AndroidJavaObject>("getDevice", AndroidDeviceId))
							{
								if (device != null)
								{
									using (AndroidJavaObject vibratorManager = device.Call<AndroidJavaObject>("getVibratorManager"))
									{
										if (vibratorManager != null)
										{
											vibratorManager.Call("cancel");
										}
									}
								}
							}
						}
					}
				}
			}
			catch (Exception)
			{
				// Best effort: the system vibrator cancel below still runs.
			}
			try
			{
				using (AndroidJavaClass unityPlayer = new AndroidJavaClass("com.unity3d.player.UnityPlayer"))
				using (AndroidJavaObject activity = unityPlayer.GetStatic<AndroidJavaObject>("currentActivity"))
				{
					if (activity != null)
					{
						using (AndroidJavaObject vibrator = activity.Call<AndroidJavaObject>("getSystemService", "vibrator"))
						{
							if (vibrator != null)
							{
								vibrator.Call("cancel");
							}
						}
					}
				}
			}
			catch (Exception)
			{
				// Nothing else to do: no vibration is better than a crash.
			}
#endif
		}

#if UNITY_ANDROID && !UNITY_EDITOR
		// --- Cached device scan (refreshed only on the documented events) ---

		private sealed class DeviceCapabilities
		{
			public int Id;
			public string Name;
			public int VendorId;
			public int ProductId;
			public bool HasGas;
			public bool HasBrake;
			public bool HasLTrigger;
			public bool HasRTrigger;
			public bool HasHatX;
			public bool HasHatY;
			public bool HasStartKey;
		}

		private static DeviceCapabilities[] cachedDevices;

		private static bool s_hapticsFailureLogged;

		private static void RefreshAndroid()
		{
			// Reset first: a pad swap must never keep a previous pad's capabilities.
			HasSnapshot = false;
			VendorId = -1;
			ProductId = -1;
			DeviceName = string.Empty;
			AndroidDeviceId = -1;
			ActiveJoystickSlot = 1;
			HasAxisGas = false;
			HasAxisBrake = false;
			HasAxisLTrigger = false;
			HasAxisRTrigger = false;
			HasAxisHatX = false;
			HasAxisHatY = false;
			HasDistinctStartButton = false;

			cachedDevices = ScanGamepads();
			int slot;
			DeviceCapabilities active = ResolveActiveDevice(cachedDevices, out slot);
			ActiveJoystickSlot = slot;

			if (active == null)
			{
				// No real gamepad reported (or every JNI call failed).
				cachedDevices = null;
				return;
			}

			HasSnapshot = true;
			AndroidDeviceId = active.Id;
			DeviceName = active.Name ?? string.Empty;
			VendorId = active.VendorId;
			ProductId = active.ProductId;
			HasAxisGas = active.HasGas;
			HasAxisBrake = active.HasBrake;
			HasAxisLTrigger = active.HasLTrigger;
			HasAxisRTrigger = active.HasRTrigger;
			HasAxisHatX = active.HasHatX;
			HasAxisHatY = active.HasHatY;
			HasDistinctStartButton = active.HasStartKey;
			Debug.Log(Describe());
		}

		private static DeviceCapabilities[] ScanGamepads()
		{
			using (AndroidJavaClass inputDeviceClass = new AndroidJavaClass("android.view.InputDevice"))
			{
				int[] deviceIds = inputDeviceClass.CallStatic<int[]>("getDeviceIds");
				if (deviceIds == null || deviceIds.Length == 0)
				{
					return null;
				}
				int count = 0;
				DeviceCapabilities[] devices = new DeviceCapabilities[deviceIds.Length];
				for (int i = 0; i < deviceIds.Length; i++)
				{
					DeviceCapabilities capabilities = ReadDevice(inputDeviceClass, deviceIds[i]);
					if (capabilities != null)
					{
						devices[count++] = capabilities;
					}
				}
				if (count == 0)
				{
					return null;
				}
				if (count != devices.Length)
				{
					DeviceCapabilities[] trimmed = new DeviceCapabilities[count];
					Array.Copy(devices, trimmed, count);
					devices = trimmed;
				}
				return devices;
			}
		}

		private static DeviceCapabilities ReadDevice(AndroidJavaClass inputDeviceClass, int deviceId)
		{
			using (AndroidJavaObject device = inputDeviceClass.CallStatic<AndroidJavaObject>("getDevice", deviceId))
			{
				if (device == null)
				{
					return null;
				}
				int sources;
				bool isVirtual;
				try
				{
					sources = device.Call<int>("getSources");
				}
				catch (Exception)
				{
					sources = 0;
				}
				try
				{
					isVirtual = device.Call<bool>("isVirtual");
				}
				catch (Exception)
				{
					// isVirtual() is API 16+; anything older cannot be a real pad.
					isVirtual = true;
				}
				// Ghost virtual/sensor/fingerprint HIDs must never win the slot:
				// they carry no gamepad axes and would blank every Joy1* read.
				if (isVirtual)
				{
					return null;
				}
				if ((sources & (InputSourceGamepad | InputSourceJoystick)) == 0)
				{
					return null;
				}

				DeviceCapabilities capabilities = new DeviceCapabilities();
				capabilities.Id = deviceId;
				try
				{
					capabilities.Name = device.Call<string>("getName") ?? string.Empty;
				}
				catch (Exception)
				{
					capabilities.Name = string.Empty;
				}
				try
				{
					capabilities.VendorId = device.Call<int>("getVendorId");
				}
				catch (Exception)
				{
					capabilities.VendorId = -1;
				}
				try
				{
					capabilities.ProductId = device.Call<int>("getProductId");
				}
				catch (Exception)
				{
					capabilities.ProductId = -1;
				}
				capabilities.HasGas = HasMotionRange(device, AndroidAxisGas);
				capabilities.HasBrake = HasMotionRange(device, AndroidAxisBrake);
				capabilities.HasLTrigger = HasMotionRange(device, AndroidAxisLTrigger);
				capabilities.HasRTrigger = HasMotionRange(device, AndroidAxisRTrigger);
				capabilities.HasHatX = HasMotionRange(device, AndroidAxisHatX);
				capabilities.HasHatY = HasMotionRange(device, AndroidAxisHatY);
				capabilities.HasStartKey = HasAndroidKey(device, KeyCodeButtonStart);
				return capabilities;
			}
		}

		private static bool HasMotionRange(AndroidJavaObject device, int androidAxis)
		{
			AndroidJavaObject range = null;
			try
			{
				range = device.Call<AndroidJavaObject>("getMotionRange", androidAxis);
				return range != null;
			}
			catch (Exception)
			{
				return false;
			}
			finally
			{
				if (range != null)
				{
					range.Dispose();
				}
			}
		}

		private static bool HasAndroidKey(AndroidJavaObject device, int androidKeyCode)
		{
			try
			{
				bool[] keys = device.Call<bool[]>("hasKeys", new int[] { androidKeyCode });
				return keys != null && keys.Length > 0 && keys[0];
			}
			catch (Exception)
			{
				return false;
			}
		}

		private static DeviceCapabilities ResolveActiveDevice(DeviceCapabilities[] devices, out int activeSlot)
		{
			activeSlot = 1;
			if (devices == null || devices.Length == 0)
			{
				return null;
			}
			string[] unityNames = null;
			try
			{
				unityNames = Input.GetJoystickNames();
			}
			catch (Exception)
			{
				unityNames = null;
			}
			if (unityNames == null || unityNames.Length == 0)
			{
				// Unity has not enumerated any joystick yet: report the first real
				// Android gamepad so capabilities are still known, but keep slot 1.
				return devices[0];
			}
			// Pass 1: the slot whose name matches a real Android gamepad. This is
			// the case that fixes "ghost virtual HID occupies Joy1".
			for (int slotIndex = 0; slotIndex < unityNames.Length; slotIndex++)
			{
				string unityName = unityNames[slotIndex];
				if (string.IsNullOrEmpty(unityName))
				{
					continue;
				}
				for (int deviceIndex = 0; deviceIndex < devices.Length; deviceIndex++)
				{
					if (NamesMatch(unityName, devices[deviceIndex].Name))
					{
						activeSlot = Mathf.Clamp(slotIndex + 1, 1, 4);
						return devices[deviceIndex];
					}
				}
			}
			// Pass 2: first non-empty slot that does not look virtual.
			for (int slotIndex = 0; slotIndex < unityNames.Length; slotIndex++)
			{
				if (!string.IsNullOrEmpty(unityNames[slotIndex]) && !LooksVirtualName(unityNames[slotIndex]))
				{
					activeSlot = Mathf.Clamp(slotIndex + 1, 1, 4);
					return devices[0];
				}
			}
			// Pass 3: any non-empty slot (Unity may rename pads; better than 1).
			for (int slotIndex = 0; slotIndex < unityNames.Length; slotIndex++)
			{
				if (!string.IsNullOrEmpty(unityNames[slotIndex]))
				{
					activeSlot = Mathf.Clamp(slotIndex + 1, 1, 4);
					return devices[0];
				}
			}
			return devices[0];
		}

		private static bool NamesMatch(string unityName, string androidName)
		{
			if (string.IsNullOrEmpty(unityName) || string.IsNullOrEmpty(androidName))
			{
				return false;
			}
			string left = unityName.Trim();
			string right = androidName.Trim();
			if (left.Length == 0 || right.Length == 0)
			{
				return false;
			}
			return left.IndexOf(right, StringComparison.OrdinalIgnoreCase) >= 0
				|| right.IndexOf(left, StringComparison.OrdinalIgnoreCase) >= 0;
		}

		/// <summary>
		/// True for names that look like virtual/sensor/fingerprint HIDs rather
		/// than a physical pad ("Virtual", "uinput", "sensor", ...). Only used as a
		/// tie-breaker when no real gamepad matched by name.
		/// </summary>
		private static bool LooksVirtualName(string unityJoystickName)
		{
			if (string.IsNullOrEmpty(unityJoystickName))
			{
				return true;
			}
			return unityJoystickName.IndexOf("virtual", StringComparison.OrdinalIgnoreCase) >= 0
				|| unityJoystickName.IndexOf("uinput", StringComparison.OrdinalIgnoreCase) >= 0
				|| unityJoystickName.IndexOf("sensor", StringComparison.OrdinalIgnoreCase) >= 0
				|| unityJoystickName.IndexOf("fingerprint", StringComparison.OrdinalIgnoreCase) >= 0;
		}

		// --- Haptics ---

		private static bool TryVibrateGamepad(int durationMs, int leftAmplitude, int rightAmplitude)
		{
			if (AndroidDeviceId < 0)
			{
				return false;
			}
			using (AndroidJavaClass versionClass = new AndroidJavaClass("android.os.Build$VERSION"))
			{
				if (versionClass.GetStatic<int>("SDK_INT") < 31)
				{
					return false;
				}
			}
			using (AndroidJavaClass inputDeviceClass = new AndroidJavaClass("android.view.InputDevice"))
			using (AndroidJavaObject device = inputDeviceClass.CallStatic<AndroidJavaObject>("getDevice", AndroidDeviceId))
			{
				if (device == null)
				{
					return false;
				}
				using (AndroidJavaObject vibratorManager = device.Call<AndroidJavaObject>("getVibratorManager"))
				{
					if (vibratorManager == null)
					{
						return false;
					}
					int[] vibratorIds;
					try
					{
						vibratorIds = vibratorManager.Call<int[]>("getVibratorIds");
					}
					catch (Exception)
					{
						vibratorIds = null;
					}
					if (vibratorIds == null || vibratorIds.Length == 0)
					{
						return false;
					}
					using (AndroidJavaClass vibrationEffectClass = new AndroidJavaClass("android.os.VibrationEffect"))
					{
						AndroidJavaObject leftEffect = vibrationEffectClass.CallStatic<AndroidJavaObject>("createOneShot", (long)durationMs, leftAmplitude);
						AndroidJavaObject rightEffect = vibrationEffectClass.CallStatic<AndroidJavaObject>("createOneShot", (long)durationMs, rightAmplitude);
						try
						{
							if (leftEffect == null && rightEffect == null)
							{
								return false;
							}
							if (vibratorIds.Length >= 2 && leftEffect != null && rightEffect != null && leftAmplitude != rightAmplitude)
							{
								// Two independent motors: drive each with its own
								// amplitude so light/heavy effects stay separable.
								using (AndroidJavaClass combinedClass = new AndroidJavaClass("android.os.CombinedVibration"))
								using (AndroidJavaObject parallel = combinedClass.CallStatic<AndroidJavaObject>("startParallel"))
								{
									if (parallel != null)
									{
										parallel.Call<AndroidJavaObject>("addVibrator", vibratorIds[0], leftEffect);
										parallel.Call<AndroidJavaObject>("addVibrator", vibratorIds[1], rightEffect);
										using (AndroidJavaObject combined = parallel.Call<AndroidJavaObject>("combine"))
										{
											if (combined != null)
											{
												vibratorManager.Call("vibrate", combined);
												return true;
											}
										}
									}
								}
							}
							AndroidJavaObject strongestEffect = (leftAmplitude >= rightAmplitude) ? leftEffect : rightEffect;
							if (strongestEffect == null)
							{
								strongestEffect = rightEffect ?? leftEffect;
							}
							if (strongestEffect == null)
							{
								return false;
							}
							using (AndroidJavaObject vibrator = vibratorManager.Call<AndroidJavaObject>("getVibrator", vibratorIds[0]))
							{
								if (vibrator == null)
								{
									return false;
								}
								vibrator.Call("vibrate", strongestEffect);
								return true;
							}
						}
						finally
						{
							if (leftEffect != null)
							{
								leftEffect.Dispose();
							}
							if (rightEffect != null)
							{
								rightEffect.Dispose();
							}
						}
					}
				}
			}
		}

		private static bool TryVibrateSystem(int durationMs, int amplitude)
		{
			using (AndroidJavaClass unityPlayer = new AndroidJavaClass("com.unity3d.player.UnityPlayer"))
			using (AndroidJavaObject activity = unityPlayer.GetStatic<AndroidJavaObject>("currentActivity"))
			{
				if (activity == null)
				{
					return false;
				}
				using (AndroidJavaObject vibrator = activity.Call<AndroidJavaObject>("getSystemService", "vibrator"))
				{
					if (vibrator == null)
					{
						return false;
					}
					int sdkInt;
					using (AndroidJavaClass versionClass = new AndroidJavaClass("android.os.Build$VERSION"))
					{
						sdkInt = versionClass.GetStatic<int>("SDK_INT");
					}
					if (sdkInt >= 26)
					{
						using (AndroidJavaClass vibrationEffectClass = new AndroidJavaClass("android.os.VibrationEffect"))
						using (AndroidJavaObject effect = vibrationEffectClass.CallStatic<AndroidJavaObject>("createOneShot", (long)durationMs, amplitude))
						{
							if (effect == null)
							{
								return false;
							}
							vibrator.Call("vibrate", effect);
							return true;
						}
					}
					// API 24/25 (minSdk is 24): no amplitude control, but a short
					// pulse is still far better than the old 400 ms buzz.
					vibrator.Call("vibrate", (long)durationMs);
					return true;
				}
			}
		}
#endif
	}
}
