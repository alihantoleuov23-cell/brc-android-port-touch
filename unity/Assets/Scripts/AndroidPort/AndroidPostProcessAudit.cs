#if DEVELOPMENT_BUILD || UNITY_EDITOR
using UnityEngine;
using UnityEngine.SceneManagement;

namespace Reptile.AndroidPort
{
	/// <summary>
	/// Log-only PostProcess audit for the RP6 tuning pass. Counts
	/// PostProcessVolume / PostProcessLayer objects per loaded scene and logs
	/// the layer AA mode + volume profile names. NEVER changes visuals — this
	/// exists so a future device run produces the per-stage effect inventory
	/// needed to gate SSR / motion blur / multi-scale AO behind a quality
	/// toggle (see docs/SHADERS.md section 3/5). Safe on all targets: the
	/// handler only logs on Android device; desktop/Editor are untouched.
	/// <para>
	/// COMPILED OUT OF RELEASE PLAYERS (Pass 7 / P7-06): the subscription and
	/// the two full-scene <c>FindObjectsOfType</c> scans run on every scene
	/// load, which is pure cost in a playtest build. Release builds use the
	/// no-op stub below instead, so call sites (and any future .meta type
	/// reference) still compile cleanly.
	/// </para>
	/// </summary>
	public static class AndroidPostProcessAudit
	{
		private static bool attached;

		public static void Attach()
		{
			if (attached)
				return;
			attached = true;
			SceneManager.sceneLoaded += OnSceneLoaded;
		}

		private static void OnSceneLoaded(Scene scene, LoadSceneMode mode)
		{
			if (Application.platform != RuntimePlatform.Android)
				return;
			try
			{
				var volumes = Object.FindObjectsOfType<UnityEngine.Rendering.PostProcessing.PostProcessVolume>();
				var layers = Object.FindObjectsOfType<UnityEngine.Rendering.PostProcessing.PostProcessLayer>();
				int volCount = (volumes != null) ? volumes.Length : 0;
				int layerCount = (layers != null) ? layers.Length : 0;
				string layerModes = "";
				if (layers != null)
				{
					for (int i = 0; i < layers.Length; i++)
					{
						if (layers[i] == null)
							continue;
						layerModes += layers[i].antialiasingMode.ToString();
						if (i < layers.Length - 1)
							layerModes += ",";
					}
				}
				string profiles = "";
				if (volumes != null)
				{
					int listed = 0;
					for (int i = 0; i < volumes.Length && listed < 6; i++)
					{
						if (volumes[i] == null || volumes[i].profile == null)
							continue;
						if (listed > 0)
							profiles += ",";
						profiles += volumes[i].profile.name;
						listed++;
					}
					if (volumes.Length > listed)
						profiles += ",...(" + volumes.Length + " total)";
				}
				Debug.Log("[Android] PP audit @" + scene.name + ": volumes=" + volCount + " layers=" + layerCount + " aa=[" + layerModes + "] profiles=[" + profiles + "]");
			}
			catch (System.Exception e)
			{
				Debug.LogWarning("[Android] PP audit failed @" + scene.name + ": " + e.GetType().Name);
			}
		}
	}
}
#else
namespace Reptile.AndroidPort
{
	/// <summary>
	/// Release stub of the dev-only PostProcess audit. Kept so every call site
	/// and any serialized/.meta type reference still compiles; it subscribes to
	/// nothing and does no scene scanning.
	/// </summary>
	public static class AndroidPostProcessAudit
	{
		public static void Attach()
		{
		}
	}
}
#endif
