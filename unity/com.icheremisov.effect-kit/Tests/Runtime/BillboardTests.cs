#if UNITY_EDITOR
using System;
using System.Collections;
using System.Collections.Generic;
using System.Linq;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.TestTools;
using static EffectKit.Tests.RuntimeFixtures;
using Object = UnityEngine.Object;

namespace EffectKit.Tests
{
    public class BillboardTests
    {
        const double AngleEps = 0.05;
        const double AxisEps = 0.05;
        const float PositionEps = 1e-4f;
        const float LengthEps = 1e-4f;

        // Every golden pose of the fixture, one camera, sequence and time at a time.
        static void ForEachPose(string fixture, Action<EffectPlayer, RuntimeFixtures.Billboard[]> check,
                                Action<EffectPlayer> atBind = null)
        {
            var expected = ReadExpected(fixture);
            Assert.IsNotEmpty(expected.billboard);
            var player = Spawn(fixture);
            var camera = new GameObject("BillboardTestCamera").AddComponent<Camera>();
            try
            {
                var billboards = player.GetComponentsInChildren<EffectBillboard>();
                Assert.IsNotEmpty(billboards);
                foreach (var b in billboards)
                    b.target = camera;
                atBind?.Invoke(player);
                foreach (var group in expected.billboard.GroupBy(b => (V3(b.camEye), V3(b.camForward), b.seq, b.time)))
                {
                    var first = group.First();
                    camera.transform.SetPositionAndRotation(V3(first.camEye),
                        Quaternion.LookRotation(V3(first.camForward), V3(first.camUp)));
                    player.Play(player.Data.sequences[first.seq].name);
                    player.Advance(first.time);
                    // Twice: facing again must not flip a mirror or slide an anchor further.
                    for (var pass = 0; pass < 2; ++pass)
                        foreach (var b in billboards)
                            b.Apply();
                    check(player, group.ToArray());
                }
            }
            finally
            {
                Object.DestroyImmediate(player.gameObject);
                Object.DestroyImmediate(camera.gameObject);
            }
        }

        static string Kind(Transform node)
        {
            var b = node.GetComponent<EffectBillboard>();
            if (b == null)
                return node.GetComponentInParent<EffectBillboard>() != null ? "child" : "plain";
            return b.cameraAnchored ? $"anchored+{b.mode}" : b.mode.ToString();
        }

        [TestCase("HierarchyEffect")]
        [TestCase("BillboardEffect")]
        public void BillboardMatchesRenderer(string fixture)
        {
            // Worst position, axis and rotation error per kind of node.
            var worst = new Dictionary<string, (float position, double axis, double angle)>();
            ForEachPose(fixture, (player, poses) =>
            {
                foreach (var e in poses)
                {
                    var node = Find(player.transform, e.node);
                    Assert.IsNotNull(node, $"node {e.node}");
                    var at = $"{e.node}, camera at {V3(e.camEye)}, seq {e.seq} at {e.time}";

                    var position = (node.position - V3(e.t)).magnitude;
                    Assert.LessOrEqual(position, PositionEps, $"{at}: position off by {position:G3}");
                    var axis = 0.0;
                    for (var j = 0; j < 3; ++j)
                    {
                        var got = node.TransformVector(j == 0 ? Vector3.right : j == 1 ? Vector3.up : Vector3.forward);
                        var want = e.Axis(j);
                        axis = Math.Max(axis, AngleDeg(got, want));
                        Assert.LessOrEqual(Mathf.Abs(got.magnitude - want.magnitude), LengthEps, $"{at}: axis {j} length");
                    }
                    Assert.LessOrEqual(axis, AxisEps, $"{at}: an axis off by {axis:F4} deg");
                    // A mirrored frame has no rotation of its own; its axes say it all.
                    var angle = 0.0;
                    if (e.Handedness > 0)
                    {
                        angle = AngleDeg(node.rotation, Q(e.r));
                        Assert.LessOrEqual(angle, AngleEps, $"{at}: rotation off by {angle:F4} deg");
                    }

                    var kind = Kind(node);
                    worst.TryGetValue(kind, out var w);
                    worst[kind] = (Mathf.Max(w.position, position), Math.Max(w.axis, axis), Math.Max(w.angle, angle));
                }
            });
            Debug.Log($"BillboardMatchesRenderer({fixture}) worst: " + string.Join("; ", worst.OrderBy(p => p.Key)
                .Select(p => $"{p.Key} position {p.Value.position:G3}, axis {p.Value.axis:G3} deg, rotation {p.Value.angle:G3} deg")));
        }

        /// <summary>
        /// The quad rides the X-locked bone. Skinned through that mirrored frame it must land where the viewer
        /// puts it; the renderer itself stays unmirrored, so Unity culls the triangles by their winding on
        /// screen, as the viewer does, and the two agree because the vertices do.
        /// </summary>
        [Test]
        public void SkinnedQuadFollowsTheMirroredBone()
        {
            SkinnedMeshRenderer quad = null;
            Vector3[] bind = null;
            var pivot = Vector3.zero;
            var worst = 0f;
            ForEachPose("BillboardEffect", (player, poses) =>
            {
                var bar = poses.Single(p => p.node == "BarX");
                Assert.Less(bar.Handedness, 0f, "the fixture skins the quad to a mirrored bone");
                Assert.Greater(Determinant(quad.transform.localToWorldMatrix), 0f, "the renderer is not mirrored");
                var skinned = World(quad);
                Assert.AreEqual(bind.Length, skinned.Length);
                for (var v = 0; v < bind.Length; ++v)
                {
                    // The bone has no rest rotation: its bind frame is the world's, at its pivot.
                    var d = bind[v] - pivot;
                    var want = V3(bar.t) + bar.Axis(0) * d.x + bar.Axis(1) * d.y + bar.Axis(2) * d.z;
                    var error = (skinned[v] - want).magnitude;
                    worst = Mathf.Max(worst, error);
                    Assert.LessOrEqual(error, PositionEps, $"vertex {v}, seq {bar.seq} at {bar.time}: off by {error:G3}");
                }
            }, player =>
            {
                quad = player.GetComponentInChildren<SkinnedMeshRenderer>();
                Assert.IsNotNull(quad, "the quad is skinned");
                pivot = Find(player.transform, "BarX").position;
                bind = World(quad);
                Assert.IsNotEmpty(bind);
            });
            Debug.Log($"SkinnedQuadFollowsTheMirroredBone: worst vertex {worst:G3}");
        }

        static Vector3[] World(SkinnedMeshRenderer renderer)
        {
            var mesh = new Mesh();
            renderer.BakeMesh(mesh, true);
            var vertices = mesh.vertices;
            Object.DestroyImmediate(mesh);
            var toWorld = renderer.transform.localToWorldMatrix;
            for (var v = 0; v < vertices.Length; ++v)
                vertices[v] = toWorld.MultiplyPoint3x4(vertices[v]);
            return vertices;
        }

        static float Determinant(Matrix4x4 m) =>
            Vector3.Dot(Vector3.Cross(m.GetColumn(0), m.GetColumn(1)), m.GetColumn(2));

        [UnityTest]
        public IEnumerator LateUpdateFacesTheCamera()
        {
            var player = Spawn("HierarchyEffect");
            var camera = new GameObject("BillboardTestCamera").AddComponent<Camera>();
            try
            {
                var glow = Find(player.transform, "Glow").GetComponent<EffectBillboard>();
                glow.target = camera;
                camera.transform.SetPositionAndRotation(new Vector3(3, 2, -4),
                    Quaternion.LookRotation(new Vector3(-3, -2, 4)));
                yield return null;
                yield return null; // twice: a second frame must not turn the node again
                Assert.LessOrEqual(Vector3.Angle(glow.transform.forward, -camera.transform.forward), 0.05f,
                    "a full billboard's forward points back at the camera");
            }
            finally
            {
                Object.Destroy(player.gameObject);
                Object.Destroy(camera.gameObject);
            }
        }
    }
}
#endif
