using System.Collections.Generic;
using UnityEngine;

namespace Reptile.AndroidPort
{
#if UNITY_ANDROID && !UNITY_EDITOR
	/// <summary>
	/// Central PlayerLoop driver for every active <see cref="DynamicBone"/> on
	/// Android.
	///
	/// On device the per-instance <c>Update</c>/<c>FixedUpdate</c>/<c>LateUpdate</c>
	/// callbacks are compiled out of <see cref="DynamicBone"/> (that is 350+
	/// individual managed → native PlayerLoop transitions per phase). Instead each
	/// bone registers itself here and this single component fans the frame out in
	/// one loop:
	/// <list type="bullet">
	/// <item>the camera position/forward is fetched once per frame and shared,</item>
	/// <item>nothing at all runs while <see cref="Core"/> is paused,</item>
	/// <item>distance checks are staggered over four frames for bones that are
	/// currently distant or culled, and</item>
	/// <item>non-player bones are visibility/distance culled by the bone itself.</item>
	/// </list>
	///
	/// Registration is O(1) in both directions: each <see cref="DynamicBone"/>
	/// stores the index it occupies in <see cref="m_Bones"/> and removal swaps the
	/// last entry into the vacated slot (no linear scans from
	/// <c>OnDisable</c>/<c>OnDestroy</c>).
	/// </summary>
	public sealed class DynamicBoneManager : MonoBehaviour
	{
		private static DynamicBoneManager s_Instance;

		private static bool s_ApplicationIsQuitting;

		private readonly List<DynamicBone> m_Bones = new List<DynamicBone>(512);

		/// <summary>Live manager instance (null before the first registration).</summary>
		public static DynamicBoneManager Instance => s_Instance;

		/// <summary>Number of currently registered bones (diagnostics only).</summary>
		public static int BoneCount => s_Instance != null ? s_Instance.m_Bones.Count : 0;

		[RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
		private static void ResetStatics()
		{
			s_Instance = null;
			s_ApplicationIsQuitting = false;
		}

		/// <summary>
		/// Registers <paramref name="bone"/> with the session-wide manager,
		/// creating the hidden <see cref="DontDestroyOnLoad"/> host on demand.
		/// Safe to call from <c>OnEnable</c>; never throws during shutdown.
		/// </summary>
		public static void Register(DynamicBone bone)
		{
			if (ReferenceEquals(bone, null) || s_ApplicationIsQuitting)
			{
				return;
			}
			DynamicBoneManager manager = s_Instance;
			if (manager == null)
			{
				GameObject host = new GameObject("[DynamicBoneManager]");
				host.hideFlags = HideFlags.HideAndDontSave;
				Object.DontDestroyOnLoad(host);
				manager = host.AddComponent<DynamicBoneManager>();
				s_Instance = manager;
			}
			manager.AddBone(bone);
		}

		/// <summary>
		/// Unregisters <paramref name="bone"/> in O(1). Safe to call from
		/// <c>OnDisable</c> and <c>OnDestroy</c>, and when never registered.
		/// </summary>
		public static void Unregister(DynamicBone bone)
		{
			if (ReferenceEquals(bone, null))
			{
				return;
			}
			DynamicBoneManager manager = bone.androidManager;
			if (manager == null)
			{
				return;
			}
			manager.RemoveBone(bone);
		}

		private void AddBone(DynamicBone bone)
		{
			if (ReferenceEquals(bone, null) || ReferenceEquals(bone.androidManager, this))
			{
				return;
			}
			DynamicBoneManager previous = bone.androidManager;
			if (previous != null)
			{
				previous.RemoveBone(bone);
			}
			bone.androidManager = this;
			bone.androidManagerIndex = m_Bones.Count;
			m_Bones.Add(bone);
		}

		internal void RemoveBone(DynamicBone bone)
		{
			if (ReferenceEquals(bone, null))
			{
				return;
			}
			if (!ReferenceEquals(bone.androidManager, this))
			{
				// Stale registration from a destroyed manager: drop the link so a
				// fresh manager can adopt the bone on the next enable.
				bone.androidManager = null;
				bone.androidManagerIndex = -1;
				return;
			}
			int index = bone.androidManagerIndex;
			int lastIndex = m_Bones.Count - 1;
			if (index < 0 || index > lastIndex || !ReferenceEquals(m_Bones[index], bone))
			{
				// Defensive fallback only; the swap-back bookkeeping below keeps the
				// index authoritative during normal play.
				index = m_Bones.IndexOf(bone);
				if (index < 0)
				{
					bone.androidManager = null;
					bone.androidManagerIndex = -1;
					return;
				}
				lastIndex = m_Bones.Count - 1;
			}
			if (index != lastIndex)
			{
				DynamicBone last = m_Bones[lastIndex];
				m_Bones[index] = last;
				last.androidManagerIndex = index;
			}
			m_Bones.RemoveAt(lastIndex);
			bone.androidManager = null;
			bone.androidManagerIndex = -1;
		}

		private void RemoveBoneAt(int index)
		{
			int lastIndex = m_Bones.Count - 1;
			if (index < 0 || index > lastIndex)
			{
				return;
			}
			DynamicBone removed = m_Bones[index];
			if (index != lastIndex)
			{
				DynamicBone last = m_Bones[lastIndex];
				m_Bones[index] = last;
				last.androidManagerIndex = index;
			}
			m_Bones.RemoveAt(lastIndex);
			if (removed != null)
			{
				removed.androidManager = null;
				removed.androidManagerIndex = -1;
			}
		}

		private void Update()
		{
			if (IsCorePaused())
			{
				return;
			}
			int count = m_Bones.Count;
			if (count == 0)
			{
				return;
			}
			int frame = Time.frameCount;
			Vector3 camPosition;
			Vector3 camForward;
			bool hasCamera = TryGetCameraState(out camPosition, out camForward);
			for (int i = count - 1; i >= 0; i--)
			{
				if (i >= m_Bones.Count)
				{
					continue;
				}
				DynamicBone bone = m_Bones[i];
				if (bone == null)
				{
					RemoveBoneAt(i);
					continue;
				}
				bone.ManagedUpdate(camPosition, camForward, hasCamera, frame);
			}
		}

		private void FixedUpdate()
		{
			if (IsCorePaused())
			{
				return;
			}
			int count = m_Bones.Count;
			if (count == 0)
			{
				return;
			}
			int frame = Time.frameCount;
			Vector3 camPosition;
			Vector3 camForward;
			bool hasCamera = TryGetCameraState(out camPosition, out camForward);
			for (int i = count - 1; i >= 0; i--)
			{
				if (i >= m_Bones.Count)
				{
					continue;
				}
				DynamicBone bone = m_Bones[i];
				if (bone == null)
				{
					RemoveBoneAt(i);
					continue;
				}
				bone.ManagedFixedUpdate(camPosition, camForward, hasCamera, frame);
			}
		}

		private void LateUpdate()
		{
			if (IsCorePaused())
			{
				return;
			}
			int count = m_Bones.Count;
			if (count == 0)
			{
				return;
			}
			int frame = Time.frameCount;
			float deltaTime = Time.deltaTime;
			Vector3 camPosition;
			Vector3 camForward;
			bool hasCamera = TryGetCameraState(out camPosition, out camForward);
			for (int i = count - 1; i >= 0; i--)
			{
				if (i >= m_Bones.Count)
				{
					continue;
				}
				DynamicBone bone = m_Bones[i];
				if (bone == null)
				{
					RemoveBoneAt(i);
					continue;
				}
				bone.ManagedLateUpdate(deltaTime, camPosition, camForward, hasCamera, frame, i);
			}
		}

		private static bool IsCorePaused()
		{
			Core core = Core.Instance;
			return core != null && core.IsCorePaused;
		}

		/// <summary>
		/// Reads the camera position/forward exactly once per PlayerLoop phase.
		/// Returns false when no gameplay camera exists yet (main menu, boot).
		/// </summary>
		private static bool TryGetCameraState(out Vector3 camPosition, out Vector3 camForward)
		{
			camPosition = Vector3.zero;
			camForward = Vector3.forward;
			WorldHandler worldHandler = WorldHandler.instance;
			if (worldHandler == null || worldHandler.CurrentCamera == null)
			{
				return false;
			}
			Transform camTransform = worldHandler.CurrentCameraTransform;
			if (camTransform == null)
			{
				return false;
			}
			camPosition = worldHandler.CurrentCameraPosition;
			camForward = camTransform.forward;
			return true;
		}

		private void OnApplicationQuit()
		{
			s_ApplicationIsQuitting = true;
		}

		private void OnDestroy()
		{
			if (ReferenceEquals(s_Instance, this))
			{
				s_Instance = null;
			}
			for (int i = 0; i < m_Bones.Count; i++)
			{
				DynamicBone bone = m_Bones[i];
				if (bone != null)
				{
					bone.androidManager = null;
					bone.androidManagerIndex = -1;
				}
			}
			m_Bones.Clear();
		}
	}
#endif
}
