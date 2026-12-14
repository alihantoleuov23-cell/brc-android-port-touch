using System;
using UnityEngine;

namespace Reptile.AndroidPort
{
	/// <summary>
	/// D3-03 — Android Storage Access Framework import state, mirroring
	/// <c>com.teamreptile.brc.BrcSafImporter</c>'s <c>getState()</c> codes.
	/// </summary>
	public enum SafImportState
	{
		/// <summary>Nothing has been picked yet.</summary>
		Idle = 0,

		/// <summary>The SAF picker activity is in the foreground.</summary>
		Picking = 1,

		/// <summary>Files are being copied/extracted into persistentDataPath.</summary>
		Importing = 2,

		/// <summary>The import finished; the caller re-runs the D3-02 check.</summary>
		Done = 3,

		/// <summary>The import failed; <see cref="SafImportSnapshot.StatusMessage"/> says why.</summary>
		Error = 4,

		/// <summary>The user backed out of the picker or cancelled the copy.</summary>
		Cancelled = 5
	}

	/// <summary>
	/// D3-03 — one poll of the native importer. Fields are plain data (no JNI
	/// handles) so the setup screen can hold/copy it freely.
	/// </summary>
	public struct SafImportSnapshot
	{
		/// <summary>Current importer state.</summary>
		public SafImportState State;

		/// <summary>Files copied so far.</summary>
		public int FilesCopied;

		/// <summary>Total files the import plans to copy (0 while picking).</summary>
		public int FilesTotal;

		/// <summary>Bytes copied so far.</summary>
		public long BytesCopied;

		/// <summary>File currently being copied (may be empty).</summary>
		public string CurrentFile;

		/// <summary>Human-readable status line from the Java side.</summary>
		public string StatusMessage;

		/// <summary>True while the picker or the copy is running.</summary>
		public bool IsBusy
		{
			get
			{
				return State == SafImportState.Picking || State == SafImportState.Importing;
			}
		}
	}

	/// <summary>
	/// D3-03 — thin C# JNI bridge to <c>com.teamreptile.brc.BrcSafImporter</c>
	/// (shipped by the parallel Android-importer worktree). The Java helper opens
	/// <c>ACTION_OPEN_DOCUMENT</c> / <c>ACTION_OPEN_DOCUMENT_TREE</c>, copies the
	/// converted <c>Assets/</c> + <c>Languages/</c> set into
	/// <c>Application.persistentDataPath</c>, and reports progress through the
	/// static getters polled here.
	///
	/// Implementation notes:
	/// <list type="bullet">
	/// <item>The <see cref="AndroidJavaClass"/> is created once (lazy) and reused
	/// for the whole process, so polling every 0.1&nbsp;s from the setup screen does
	/// not re-resolve the class through JNI on every tick.</item>
	/// <item>Every call is wrapped in <c>try/catch</c>: a missing Java class (old
	/// APK without the importer, a JNI failure on a quirky ROM) degrades to
	/// "import unavailable" and NEVER throws into the boot coroutine.</item>
	/// <item>Outside the Android player every method is a clean no-op stub, so
	/// Editor/standalone builds compile and run without JNI.</item>
	/// </list>
	/// </summary>
	public static class AndroidSafImporter
	{
		/// <summary>Fully-qualified Java class that implements the importer.</summary>
		public const string JavaClassName = "com.teamreptile.brc.BrcSafImporter";

		private const string UnityPlayerClassName = "com.unity3d.player.UnityPlayer";

#if UNITY_ANDROID && !UNITY_EDITOR
		/// <summary>Cached JNI class handle (process lifetime).</summary>
		private static AndroidJavaClass s_importerClass;

		/// <summary>Set when the class could not be resolved; stops re-probing.</summary>
		private static bool s_importerClassUnavailable;

		private static bool s_unavailableWarningLogged;
#endif

		/// <summary>
		/// True when the importer class could be resolved. On Android this probes
		/// JNI once (cached); outside Android it is always false.
		/// </summary>
		public static bool IsAvailable
		{
			get
			{
#if UNITY_ANDROID && !UNITY_EDITOR
				return GetImporterClass() != null;
#else
				return false;
#endif
			}
		}

		/// <summary>
		/// Opens the SAF directory picker for a converted
		/// <c>brc-android-data/</c> folder. Returns false when the importer is
		/// unavailable (Editor/desktop/old APK).
		/// </summary>
		public static bool LaunchFolderPicker()
		{
			return LaunchPicker("launchFolderPicker");
		}

		/// <summary>
		/// Opens the SAF document picker for a converted
		/// <c>brc-android-assets.zip</c>. Returns false when the importer is
		/// unavailable (Editor/desktop/old APK).
		/// </summary>
		public static bool LaunchZipPicker()
		{
			return LaunchPicker("launchZipPicker");
		}

		/// <summary>Cancels a running import (no-op when idle/unavailable).</summary>
		public static void CancelImport()
		{
			InvokeImporterVoid("cancelImport");
		}

		/// <summary>
		/// Clears the Java state machine so a fresh setup screen starts from
		/// <see cref="SafImportState.Idle"/> (e.g. after a previous attempt in the
		/// same process).
		/// </summary>
		public static void ResetState()
		{
			InvokeImporterVoid("resetState");
		}

		/// <summary>
		/// Polls the native importer. Never throws; when JNI is unavailable the
		/// snapshot reports <see cref="SafImportState.Idle"/> plus a status message
		/// (Editor/desktop) or <see cref="SafImportState.Error"/> (Android JNI
		/// failure) so the setup screen can show the reason.
		/// </summary>
		public static SafImportSnapshot PollStatus()
		{
			SafImportSnapshot snapshot = new SafImportSnapshot();
			snapshot.State = SafImportState.Idle;
			snapshot.CurrentFile = string.Empty;
			snapshot.StatusMessage = string.Empty;
#if UNITY_ANDROID && !UNITY_EDITOR
			AndroidJavaClass importer = GetImporterClass();
			if (importer == null)
			{
				snapshot.State = SafImportState.Error;
				snapshot.StatusMessage = "SAF importer class not found (APK without com.teamreptile.brc.BrcSafImporter).";
				return snapshot;
			}
			try
			{
				int state = importer.CallStatic<int>("getState");
				snapshot.State = (SafImportState)Mathf.Clamp(state, (int)SafImportState.Idle, (int)SafImportState.Cancelled);
				snapshot.FilesCopied = importer.CallStatic<int>("getFilesCopied");
				snapshot.FilesTotal = importer.CallStatic<int>("getFilesTotal");
				snapshot.BytesCopied = importer.CallStatic<long>("getBytesCopied");
				snapshot.CurrentFile = importer.CallStatic<string>("getCurrentFile") ?? string.Empty;
				snapshot.StatusMessage = importer.CallStatic<string>("getStatusMessage") ?? string.Empty;
			}
			catch (Exception exception)
			{
				snapshot.State = SafImportState.Error;
				snapshot.StatusMessage = "SAF importer poll failed: " + exception.Message;
			}
#else
			snapshot.StatusMessage = "SAF importer is Android-only.";
#endif
			return snapshot;
		}

		private static bool LaunchPicker(string javaMethodName)
		{
#if UNITY_ANDROID && !UNITY_EDITOR
			AndroidJavaClass importer = GetImporterClass();
			if (importer == null)
			{
				return false;
			}
			try
			{
				// NOTE: the activity / UnityPlayer wrappers are intentionally NOT
				// disposed. The Java helper keeps the Activity reference for the
				// picker round-trip (startActivityForResult + onActivityResult), so
				// releasing the managed wrapper here could invalidate that jobject.
				// Picker launches are one-shot, so the two wrappers are harmless.
				AndroidJavaClass unityPlayer = new AndroidJavaClass(UnityPlayerClassName);
				AndroidJavaObject activity = unityPlayer.GetStatic<AndroidJavaObject>("currentActivity");
				if (activity == null)
				{
					Debug.LogWarning("[Android] SAF importer: UnityPlayer.currentActivity is null; cannot open the picker.");
					return false;
				}
				importer.CallStatic(javaMethodName, activity, Application.persistentDataPath);
				return true;
			}
			catch (Exception exception)
			{
				Debug.LogWarning("[Android] SAF importer." + javaMethodName + " failed: " + exception.Message);
				return false;
			}
#else
			_ = javaMethodName;
			Debug.Log("[Android] SAF importer is Android-player-only; picker request ignored (Editor/standalone stub).");
			return false;
#endif
		}

		private static void InvokeImporterVoid(string javaMethodName)
		{
#if UNITY_ANDROID && !UNITY_EDITOR
			AndroidJavaClass importer = GetImporterClass();
			if (importer == null)
			{
				return;
			}
			try
			{
				importer.CallStatic(javaMethodName);
			}
			catch (Exception exception)
			{
				Debug.LogWarning("[Android] SAF importer." + javaMethodName + " failed: " + exception.Message);
			}
#else
			_ = javaMethodName;
#endif
		}

#if UNITY_ANDROID && !UNITY_EDITOR
		/// <summary>
		/// Lazy, cached <see cref="AndroidJavaClass"/> lookup. A
		/// <c>ClassNotFoundException</c> (old APK) is remembered so the setup
		/// screen does not retry the JNI lookup on every 0.1&nbsp;s poll.
		/// </summary>
		private static AndroidJavaClass GetImporterClass()
		{
			if (s_importerClass != null)
			{
				return s_importerClass;
			}
			if (s_importerClassUnavailable)
			{
				return null;
			}
			try
			{
				s_importerClass = new AndroidJavaClass(JavaClassName);
				return s_importerClass;
			}
			catch (Exception exception)
			{
				s_importerClassUnavailable = true;
				if (!s_unavailableWarningLogged)
				{
					s_unavailableWarningLogged = true;
					Debug.LogWarning("[Android] SAF importer unavailable (" + JavaClassName + "): " + exception.Message);
				}
				return null;
			}
		}
#endif
	}
}
