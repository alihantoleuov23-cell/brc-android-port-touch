using System;
using System.IO;
using UnityEngine;

namespace Reptile.AndroidPort
{
	/// <summary>
	/// Save backup/restore state, mirroring
	/// <c>com.teamreptile.brc.BrcSaveBackup</c>'s <c>getState()</c> codes.
	/// </summary>
	public enum SaveBackupState
	{
		/// <summary>Nothing has been picked yet.</summary>
		Idle = 0,

		/// <summary>The SAF picker activity is in the foreground.</summary>
		Picking = 1,

		/// <summary>The zip is being written or extracted.</summary>
		Working = 2,

		/// <summary>The operation finished successfully.</summary>
		Done = 3,

		/// <summary>The operation failed; <see cref="SaveBackupSnapshot.StatusMessage"/> says why.</summary>
		Error = 4,

		/// <summary>The user backed out of the picker or cancelled the copy.</summary>
		Cancelled = 5
	}

	/// <summary>
	/// One poll of the native save backup helper. Plain data (no JNI handles)
	/// so the options-menu UI can hold/copy it freely.
	/// </summary>
	public struct SaveBackupSnapshot
	{
		/// <summary>Current helper state.</summary>
		public SaveBackupState State;

		/// <summary>Files copied so far.</summary>
		public int FilesCopied;

		/// <summary>Total files the operation plans to copy (0 while picking).</summary>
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
				return State == SaveBackupState.Picking || State == SaveBackupState.Working;
			}
		}
	}

	/// <summary>
	/// Thin C# JNI bridge to <c>com.teamreptile.brc.BrcSaveBackup</c>.
	/// The Java helper opens the system SAF picker for a single
	/// <c>brc-saves-*.zip</c> file, zips the six
	/// <c>Application.persistentDataPath/SaveData/*.br*</c> files, and can
	/// restore such a zip atomically. No storage permissions are involved.
	///
	/// <para>Outside the Android player every method is a clean no-op stub so
	/// Editor/standalone builds compile and run without JNI.</para>
	/// </summary>
	public static class AndroidSaveBackup
	{
		/// <summary>Fully-qualified Java class that implements the helper.</summary>
		public const string JavaClassName = "com.teamreptile.brc.BrcSaveBackup";

		/// <summary>Subdirectory under persistentDataPath that holds the saves.</summary>
		public const string SaveDataDirectoryName = "SaveData";

		private const string UnityPlayerClassName = "com.unity3d.player.UnityPlayer";

		/// <summary>Full path to the game's SaveData folder.</summary>
		public static string SaveDataDirectory
		{
			get { return Path.Combine(Application.persistentDataPath, SaveDataDirectoryName); }
		}

#if UNITY_ANDROID && !UNITY_EDITOR
		private static AndroidJavaClass s_backupClass;
		private static bool s_backupClassUnavailable;
#endif

		/// <summary>
		/// True when the helper class could be resolved. On Android this probes
		/// JNI once (cached); outside Android it is always false.
		/// </summary>
		public static bool IsAvailable
		{
			get
			{
#if UNITY_ANDROID && !UNITY_EDITOR
				return GetBackupClass() != null;
#else
				return false;
#endif
			}
		}

		/// <summary>
		/// Opens the system "create document" picker for a save-backup zip.
		/// Returns false when the helper is unavailable (Editor/desktop/old APK).
		/// </summary>
		public static bool LaunchExport()
		{
			return LaunchPicker("launchExportPicker");
		}

		/// <summary>
		/// Opens the system "open document" picker for a save-backup zip.
		/// Returns false when the helper is unavailable (Editor/desktop/old APK).
		/// </summary>
		public static bool LaunchImport()
		{
			return LaunchPicker("launchImportPicker");
		}

		/// <summary>Cancels a running backup/restore (no-op when idle/unavailable).</summary>
		public static void Cancel()
		{
			InvokeVoid("cancelBackup");
		}

		/// <summary>Clears the Java state machine so the next operation starts idle.</summary>
		public static void ResetState()
		{
			InvokeVoid("resetState");
		}

		/// <summary>
		/// Restarts the Android app after a successful restore so the game
		/// reloads the restored SaveData before any pause/quit autosave can
		/// overwrite it. The Java helper kills the process after a short delay
		/// so the options-menu status text can be seen.
		/// </summary>
		public static void RestartApplication()
		{
			InvokeVoid("restartApplication");
		}

		/// <summary>
		/// Polls the native helper. Never throws; when JNI is unavailable the
		/// snapshot reports <see cref="SaveBackupState.Idle"/> plus a status
		/// message (Editor/desktop) or <see cref="SaveBackupState.Error"/>
		/// (Android JNI failure).
		/// </summary>
		public static SaveBackupSnapshot PollStatus()
		{
			SaveBackupSnapshot snapshot = new SaveBackupSnapshot();
			snapshot.State = SaveBackupState.Idle;
			snapshot.CurrentFile = string.Empty;
			snapshot.StatusMessage = string.Empty;
#if UNITY_ANDROID && !UNITY_EDITOR
			AndroidJavaClass backup = GetBackupClass();
			if (backup == null)
			{
				snapshot.State = SaveBackupState.Error;
				snapshot.StatusMessage = "Save backup class not found (APK without com.teamreptile.brc.BrcSaveBackup).";
				return snapshot;
			}
			try
			{
				int state = backup.CallStatic<int>("getState");
				snapshot.State = (SaveBackupState)Mathf.Clamp(state, (int)SaveBackupState.Idle, (int)SaveBackupState.Cancelled);
				snapshot.FilesCopied = backup.CallStatic<int>("getFilesCopied");
				snapshot.FilesTotal = backup.CallStatic<int>("getFilesTotal");
				snapshot.BytesCopied = backup.CallStatic<long>("getBytesCopied");
				snapshot.CurrentFile = backup.CallStatic<string>("getCurrentFile") ?? string.Empty;
				snapshot.StatusMessage = backup.CallStatic<string>("getStatusMessage") ?? string.Empty;
			}
			catch (Exception exception)
			{
				snapshot.State = SaveBackupState.Error;
				snapshot.StatusMessage = "Save backup poll failed: " + exception.Message;
			}
#else
			snapshot.StatusMessage = "Save backup is Android-only.";
#endif
			return snapshot;
		}

		private static bool LaunchPicker(string javaMethodName)
		{
#if UNITY_ANDROID && !UNITY_EDITOR
			AndroidJavaClass backup = GetBackupClass();
			if (backup == null)
			{
				return false;
			}
			try
			{
				// NOTE: the activity / UnityPlayer wrappers are intentionally NOT
				// disposed. The Java helper keeps the Activity reference for the
				// picker round-trip (startActivityForResult + onActivityResult).
				AndroidJavaClass unityPlayer = new AndroidJavaClass(UnityPlayerClassName);
				AndroidJavaObject activity = unityPlayer.GetStatic<AndroidJavaObject>("currentActivity");
				if (activity == null)
				{
					Debug.LogWarning("[Android] Save backup: UnityPlayer.currentActivity is null; cannot open the picker.");
					return false;
				}
				backup.CallStatic(javaMethodName, activity, SaveDataDirectory);
				return true;
			}
			catch (Exception exception)
			{
				Debug.LogWarning("[Android] Save backup." + javaMethodName + " failed: " + exception.Message);
				return false;
			}
#else
			_ = javaMethodName;
			Debug.Log("[Android] Save backup is Android-player-only; picker request ignored (Editor/standalone stub).");
			return false;
#endif
		}

		private static void InvokeVoid(string javaMethodName)
		{
#if UNITY_ANDROID && !UNITY_EDITOR
			AndroidJavaClass backup = GetBackupClass();
			if (backup == null)
			{
				return;
			}
			try
			{
				backup.CallStatic(javaMethodName);
			}
			catch (Exception exception)
			{
				Debug.LogWarning("[Android] Save backup." + javaMethodName + " failed: " + exception.Message);
			}
#else
			_ = javaMethodName;
#endif
		}

#if UNITY_ANDROID && !UNITY_EDITOR
		/// <summary>
		/// Lazy, cached <see cref="AndroidJavaClass"/> lookup. A
		/// <c>ClassNotFoundException</c> (old APK) is remembered so the UI does
		/// not retry the JNI lookup on every poll.
		/// </summary>
		private static AndroidJavaClass GetBackupClass()
		{
			if (s_backupClass != null)
			{
				return s_backupClass;
			}
			if (s_backupClassUnavailable)
			{
				return null;
			}
			try
			{
				s_backupClass = new AndroidJavaClass(JavaClassName);
				return s_backupClass;
			}
			catch (Exception exception)
			{
				s_backupClassUnavailable = true;
				Debug.LogWarning("[Android] Save backup class unavailable (" + JavaClassName + "): " + exception.Message);
				return null;
			}
		}
#endif
	}
}
