// AndroidWallProbe — opt-in dev-build diagnostic that NAMES the renderers under
// chosen viewport points, for the layered/overlapping-wall flicker investigation
// (docs/PORT_STATUS.md, android-tester "USER POST-HORIZON REPRO PULLED + TRIAGED").
// The flicker is two surfaces at nearly the same depth whose draw winner is
// unstable; pixels cannot name them, so this probe lists the Renderer, layer,
// shared material + shader and depth of everything whose projected world bounds
// cover each sampled point, and flags depth ties. It proves NAMES + DEPTHS only —
// it reads nothing from the GPU and makes no claim about which surface drew.
//
// Arming: marker file persistentDataPath/wall_probe.txt EXISTS = armed; deleting
// it disarms (live within the 0.5 s poll). Content = one viewport point per line
// as "x,y" in 0..1 with ORIGIN BOTTOM-LEFT (Camera.ViewportToScreenPoint
// convention; screenshot rows are TOP-LEFT, so vpy = 1 - rowPx / screenH).
// "#" starts a comment; ";" / whitespace are accepted as separators. Blank
// lines are ignored; malformed lines and out-of-domain values (NaN, Infinity,
// x or y outside 0..1) are skipped, and the rejected line numbers are logged
// once per distinct marker content. While armed: every 0.5 s, per point ONE log
// line with
// the 12 nearest covering renderers sorted by depth, plus ONE header line
// (active scene, camera name/position/forward). Depth ties < 5 cm get NEAR-TIE.
// Disarmed: no scene scan, only the 0.5 s File.Exists read. No writes, no
// camera/input/save/state access of any kind, nothing is modified. Compiled out
// of playtest/release builds entirely (DEVELOPMENT_BUILD).

#if UNITY_ANDROID && DEVELOPMENT_BUILD
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Text;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace Reptile.AndroidPort
{
	/// <summary>Dev-build-only wall-flicker diagnostic; compiled out of release builds entirely.</summary>
	public sealed class AndroidWallProbe : MonoBehaviour
	{
		private const string MarkerFile = "wall_probe.txt";
		private const string LogTag = "[Android][WallProbe] ";
		private const float PollInterval = 0.5f;
		private const float TieDistance = 0.05f;      // metres (along camera forward) between two covering bounds
		private const float PointTolerancePx = 4f;    // screen-space bbox slack around the sample point
		private const int MaxLogged = 12;             // nearest covering renderers logged per point
		private const int MaxPoints = 16;             // sanity cap on marker-file points

		private sealed class Hit
		{
			public Renderer renderer;
			public string label;
			public float minX, maxX, minY, maxY;
			public float depth;      // nearest bounds corner, view-space z, metres
			public float distance;   // camera position to closest point on bounds, metres
			public bool straddles;   // at least one bounds corner behind the camera (bbox is a lower bound)
		}

		private readonly List<Vector2> points = new List<Vector2>();
		private readonly List<Hit> hits = new List<Hit>();     // depth-sorted, every renderer with a corner in front of the camera
		private readonly List<Hit> cover = new List<Hit>();   // subset of hits whose screen bbox covers the current point
		private readonly List<int> rejectedLines = new List<int>(); // 1-based file line numbers skipped this poll
		private readonly StringBuilder sb = new StringBuilder(2048);
		private readonly StringBuilder rejectionSb = new StringBuilder(256);
		private readonly Vector3[] corners = new Vector3[8];
		private bool armed;
		private float nextPoll;
		private bool warnedOnce;
		private string lastNotice;
		private string lastRejectedSignature;

		[RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.BeforeSceneLoad)]
		private static void Register()
		{
			GameObject go = new GameObject("AndroidWallProbe");
			DontDestroyOnLoad(go);
			go.AddComponent<AndroidWallProbe>();
		}

		private void Update()
		{
			if (Time.unscaledTime < nextPoll)
				return;
			nextPoll = Time.unscaledTime + PollInterval;
			try
			{
				Tick();
			}
			catch (Exception e)
			{
				WarnOnce(e);
			}
		}

		private void Tick()
		{
			string path = Path.Combine(Application.persistentDataPath, MarkerFile);
			if (!File.Exists(path))
			{
				if (armed)
					Debug.Log(LogTag + "DISARMED: marker file removed.");
				armed = false;
				lastNotice = null;
				lastRejectedSignature = null;
				return;
			}

			List<Vector2> parsed = ReadPoints(path, rejectedLines);
			if (parsed == null)
			{
				Notice("marker present but unreadable (I/O error) — not sampling.");
				armed = false;
				lastRejectedSignature = null;
				return;
			}
			LogRejectedLinesOnce();
			if (parsed.Count == 0)
			{
				Notice("marker present but holds no valid 'x,y' point — not sampling.");
				armed = false;
				return;
			}
			bool changed = parsed.Count != points.Count;
			for (int i = 0; !changed && i < parsed.Count; i++)
				changed = parsed[i] != points[i];
			if (changed)
			{
				points.Clear();
				points.AddRange(parsed);
				Debug.Log(LogTag + (armed ? "RE-ARMED: " : "ARMED: ") + DescribePoints()
					+ " (bottom-left normalized; sampling every " + PollInterval.ToString(CultureInfo.InvariantCulture) + " s).");
			}
			armed = true;
			Sample();
		}

		// Strict opt-in read: only "x,y" (0..1, bottom-left origin) lines become points.
		// Comments/blank lines are skipped; malformed lines and out-of-domain values
		// (NaN, Infinity, |x|/|y| outside 0..1) are skipped too, and their 1-based
		// line numbers are reported back so the caller can log them once.
		private static List<Vector2> ReadPoints(string path, List<int> rejectedLineNumbers)
		{
			rejectedLineNumbers.Clear();
			string[] lines;
			try
			{
				lines = File.ReadAllLines(path);
			}
			catch (Exception)
			{
				return null;
			}
			List<Vector2> result = new List<Vector2>();
			for (int i = 0; i < lines.Length && result.Count < MaxPoints; i++)
			{
				string line = lines[i];
				int hash = line.IndexOf('#');
				if (hash >= 0)
					line = line.Substring(0, hash);
				line = line.Replace(';', ' ').Replace('\t', ' ').Replace(',', ' ');
				string[] parts = line.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);
				if (parts.Length == 0)
				{
					continue; // blank / comment-only line: not a rejection
				}
				float x, y;
				if (parts.Length == 2
					&& float.TryParse(parts[0], NumberStyles.Float, CultureInfo.InvariantCulture, out x)
					&& float.TryParse(parts[1], NumberStyles.Float, CultureInfo.InvariantCulture, out y)
					&& IsValidViewportPoint(x, y))
				{
					result.Add(new Vector2(x, y));
				}
				else
				{
					// NaN/Infinity parse "successfully" and out-of-range values
					// project to garbage pixels; never sample them.
					rejectedLineNumbers.Add(i + 1);
				}
			}
			return result;
		}

		private static bool IsValidViewportPoint(float x, float y)
		{
			if (float.IsNaN(x) || float.IsInfinity(x) || float.IsNaN(y) || float.IsInfinity(y))
			{
				return false;
			}
			return x >= 0f && x <= 1f && y >= 0f && y <= 1f;
		}

		// One log line per distinct rejected-line set (not per 0.5 s poll). Blank and
		// comment-only lines are not rejections; only malformed/out-of-range ones are.
		private void LogRejectedLinesOnce()
		{
			string signature = BuildRejectedSignature();
			if (signature == lastRejectedSignature)
			{
				return;
			}
			lastRejectedSignature = signature;
			if (rejectedLines.Count == 0)
			{
				return;
			}
			sb.Length = 0;
			sb.Append("REJECTED ").Append(rejectedLines.Count)
				.Append(" marker line(s) — not a finite x,y inside 0..1 (bottom-left origin), skipped: line");
			int shown = Mathf.Min(rejectedLines.Count, 24);
			for (int i = 0; i < shown; i++)
			{
				sb.Append(i == 0 ? " " : ",").Append(rejectedLines[i]);
			}
			if (rejectedLines.Count > shown)
			{
				sb.Append(" (+").Append(rejectedLines.Count - shown).Append(" more)");
			}
			Debug.Log(LogTag + sb.ToString());
		}

		private string BuildRejectedSignature()
		{
			// Cheap change key: total count + the first few line numbers. Collisions
			// are harmless (the emitted text still carries the exact count).
			rejectionSb.Length = 0;
			rejectionSb.Append(rejectedLines.Count);
			int shown = Mathf.Min(rejectedLines.Count, 24);
			for (int i = 0; i < shown; i++)
			{
				rejectionSb.Append(':').Append(rejectedLines[i]);
			}
			return rejectionSb.ToString();
		}

		private string DescribePoints()
		{
			sb.Length = 0;
			sb.Append(points.Count).Append(" point(s):");
			for (int i = 0; i < points.Count; i++)
			{
				sb.Append(" P").Append(i).Append("=(")
					.Append(points[i].x.ToString("0.###", CultureInfo.InvariantCulture)).Append(',')
					.Append(points[i].y.ToString("0.###", CultureInfo.InvariantCulture)).Append(')');
			}
			return sb.ToString();
		}

		private void Sample()
		{
			Camera camera = Camera.main;
			bool fallback = false;
			if (camera == null)
			{
				// Diagnostic fallback so a read-out is still possible if the gameplay camera is untagged; flagged in the header.
				Camera[] cameras = FindObjectsOfType<Camera>();
				for (int i = 0; i < cameras.Length; i++)
				{
					if (cameras[i] != null && cameras[i].enabled && cameras[i].gameObject.activeInHierarchy)
					{
						camera = cameras[i];
						fallback = true;
						break;
					}
				}
			}
			if (camera == null)
			{
				Notice("no enabled Camera found — not sampling.");
				return;
			}

			CollectHits(camera);

			Transform ct = camera.transform;
			Vector3 pos = ct.position;
			Vector3 fwd = ct.forward;
			Scene active = SceneManager.GetActiveScene();
			sb.Length = 0;
			sb.Append("#").Append(Time.frameCount)
				.Append(" scene=").Append(active.isLoaded ? active.name : "<none>")
				.Append(" cam=").Append(camera.name);
			if (fallback)
				sb.Append("(FALLBACK: Camera.main null)");
			sb.Append(" px=").Append(camera.pixelWidth).Append('x').Append(camera.pixelHeight)
				.Append(" pos=(").Append(F(pos.x)).Append(',').Append(F(pos.y)).Append(',').Append(F(pos.z)).Append(')')
				.Append(" fwd=(").Append(F(fwd.x)).Append(',').Append(F(fwd.y)).Append(',').Append(F(fwd.z)).Append(')')
				.Append(" activeRenderers=").Append(hits.Count)
				.Append(" pts=").Append(points.Count);
			Debug.Log(LogTag + sb.ToString());

			for (int p = 0; p < points.Count; p++)
			{
				Vector2 vp = points[p];
				Vector3 sp = camera.ViewportToScreenPoint(new Vector3(vp.x, vp.y, 0f));
				Vector3 dir = camera.ViewportPointToRay(new Vector3(vp.x, vp.y, 0f)).direction;

				// Filter the depth-sorted set to hits covering this point (order preserved; the full set is reused for the next point).
				cover.Clear();
				for (int i = 0; i < hits.Count; i++)
				{
					Hit h = hits[i];
					if (sp.x >= h.minX - PointTolerancePx && sp.x <= h.maxX + PointTolerancePx
						&& sp.y >= h.minY - PointTolerancePx && sp.y <= h.maxY + PointTolerancePx)
						cover.Add(h);
				}
				int hitCount = cover.Count;

				sb.Length = 0;
				sb.Append("P").Append(p)
					.Append(" vp=(").Append(F(vp.x)).Append(',').Append(F(vp.y)).Append(')')
					.Append(" px=(").Append(Mathf.RoundToInt(sp.x)).Append(',').Append(Mathf.RoundToInt(sp.y)).Append(')')
					.Append(" dir=(").Append(F(dir.x)).Append(',').Append(F(dir.y)).Append(',').Append(F(dir.z)).Append(')')
					.Append(" covering=").Append(hitCount).Append(':');
				int logged = Mathf.Min(hitCount, MaxLogged);
				bool anyTie = false;
				for (int i = 0; i < logged; i++)
				{
					Hit h = cover[i];
					bool tie = i > 0 && h.depth - cover[i - 1].depth < TieDistance;
					anyTie |= tie;
					sb.Append(' ').Append(i + 1).Append(tie ? ")NEAR-TIE " : ")").Append(h.label)
						.Append(" d=").Append(h.depth.ToString("0.000", CultureInfo.InvariantCulture))
						.Append(" dist=").Append(h.distance.ToString("0.0#", CultureInfo.InvariantCulture))
						.Append(" sz=").Append(Mathf.RoundToInt(h.maxX - h.minX)).Append('x').Append(Mathf.RoundToInt(h.maxY - h.minY))
						.Append(h.straddles ? "~" : "");
				}
				if (hitCount > logged)
					sb.Append(" (+").Append(hitCount - logged).Append(" farther)");
				if (hitCount == 0)
					sb.Append(" none");
				if (anyTie)
					sb.Append(" <== NEAR-TIE: two covering surfaces within ").Append((TieDistance * 100f).ToString("0", CultureInfo.InvariantCulture)).Append(" cm");
				Debug.Log(LogTag + sb.ToString());
			}
		}

		// Depth-sorted (nearest first) list of every active+enabled Renderer in loaded scenes that has any bounds corner in front of the camera.
		private void CollectHits(Camera camera)
		{
			hits.Clear();
			Vector3 camPos = camera.transform.position;
			Renderer[] renderers = FindObjectsOfType<Renderer>();
			for (int i = 0; i < renderers.Length; i++)
			{
				Renderer r = renderers[i];
				if (r == null || !r.enabled || !r.gameObject.activeInHierarchy)
					continue;
				Bounds b = r.bounds;
				Vector3 min = b.min;
				Vector3 max = b.max;
				corners[0] = new Vector3(min.x, min.y, min.z);
				corners[1] = new Vector3(max.x, min.y, min.z);
				corners[2] = new Vector3(min.x, max.y, min.z);
				corners[3] = new Vector3(max.x, max.y, min.z);
				corners[4] = new Vector3(min.x, min.y, max.z);
				corners[5] = new Vector3(max.x, min.y, max.z);
				corners[6] = new Vector3(min.x, max.y, max.z);
				corners[7] = new Vector3(max.x, max.y, max.z);

				float minX = float.PositiveInfinity, minY = float.PositiveInfinity;
				float maxX = float.NegativeInfinity, maxY = float.NegativeInfinity;
				float nearest = float.PositiveInfinity;
				int behind = 0;
				for (int c = 0; c < 8; c++)
				{
					Vector3 view = camera.WorldToViewportPoint(corners[c]);
					if (view.z <= 0f)
					{
						behind++;
						continue; // projection is invalid behind the camera; bbox becomes a lower bound (flagged "~")
					}
					if (view.z < nearest)
						nearest = view.z;
					Vector3 screen = camera.WorldToScreenPoint(corners[c]);
					if (screen.x < minX) minX = screen.x;
					if (screen.x > maxX) maxX = screen.x;
					if (screen.y < minY) minY = screen.y;
					if (screen.y > maxY) maxY = screen.y;
				}
				if (behind == 8)
					continue;
				Hit hit = new Hit();
				hit.renderer = r;
				hit.minX = minX;
				hit.maxX = maxX;
				hit.minY = minY;
				hit.maxY = maxY;
				hit.depth = nearest;
				hit.distance = Vector3.Distance(camPos, b.ClosestPoint(camPos));
				hit.straddles = behind > 0;
				hit.label = Describe(r);
				hits.Add(hit);
			}
			hits.Sort((a, b2) => a.depth.CompareTo(b2.depth));
		}

		// Name[L:layer|M:materials|S:shaders]; never throws on null materials/shaders.
		private static string Describe(Renderer r)
		{
			StringBuilder s = new StringBuilder(160);
			string name = r.gameObject != null ? r.gameObject.name : "<null go>";
			s.Append(name);
			if (!(r is MeshRenderer))
				s.Append('(').Append(r.GetType().Name).Append(')');
			s.Append("[L:");
			s.Append(r.gameObject != null ? LayerMask.LayerToName(r.gameObject.layer) : "?");
			s.Append("|M:");
			try
			{
				Material[] mats = r.sharedMaterials;
				if (mats == null || mats.Length == 0)
				{
					s.Append("<no material>");
				}
				else
				{
					for (int i = 0; i < mats.Length; i++)
						s.Append(i == 0 ? "" : "+").Append(mats[i] != null ? mats[i].name : "<null material>");
				}
				s.Append("|S:");
				if (mats != null && mats.Length > 0)
				{
					for (int i = 0; i < mats.Length; i++)
					{
						Shader shader = mats[i] != null ? mats[i].shader : null;
						s.Append(i == 0 ? "" : "+").Append(shader != null ? shader.name : "<null shader>");
					}
				}
			}
			catch (Exception e)
			{
				s.Append("<material read failed: ").Append(e.GetType().Name).Append('>');
			}
			s.Append(']');
			return s.ToString();
		}

		private static string F(float v)
		{
			return v.ToString("0.###", CultureInfo.InvariantCulture);
		}

		// Notices repeat only when their text changes (no log spam while a bad marker / missing camera persists).
		private void Notice(string text)
		{
			if (text == lastNotice)
				return;
			lastNotice = text;
			Debug.Log(LogTag + "NOTICE: " + text);
		}

		private void WarnOnce(Exception e)
		{
			if (warnedOnce)
				return;
			warnedOnce = true;
			Debug.LogWarning(LogTag + "probe tick threw (" + e.GetType().Name + ": " + e.Message + "); further errors suppressed. Probe stays read-only.");
		}
	}
}
#endif
