#if UNITY_EDITOR
using System.Collections;
using System.Linq;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.TestTools;
using static Wc3Effects.Tests.RuntimeFixtures;
using Object = UnityEngine.Object;

namespace Wc3Effects.Tests
{
    public class BillboardTests
    {
        const double AngleEps = 0.05;

        [Test]
        public void BillboardMatchesRenderer()
        {
            var expected = ReadExpected("HierarchyEffect");
            Assert.IsNotEmpty(expected.billboard);
            var player = Spawn("HierarchyEffect");
            var camera = new GameObject("BillboardTestCamera").AddComponent<Camera>();
            try
            {
                var billboards = player.GetComponentsInChildren<Wc3Billboard>();
                Assert.IsNotEmpty(billboards);
                foreach (var b in billboards)
                    b.target = camera;

                var worst = 0.0;
                foreach (var group in expected.billboard.GroupBy(b => (V3(b.camEye), V3(b.camForward), b.seq, b.time)))
                {
                    var first = group.First();
                    camera.transform.SetPositionAndRotation(V3(first.camEye),
                        Quaternion.LookRotation(V3(first.camForward), V3(first.camUp)));
                    player.Play(player.Data.sequences[first.seq].name);
                    player.Advance(first.time);
                    foreach (var b in billboards)
                        b.Apply();

                    foreach (var e in group)
                    {
                        var node = Find(player.transform, e.node);
                        Assert.IsNotNull(node, $"node {e.node}");
                        var angle = AngleDeg(node.rotation, Q(e.r));
                        worst = System.Math.Max(worst, angle);
                        Assert.LessOrEqual(angle, AngleEps,
                            $"{e.node}, camera at {V3(e.camEye)}, seq {e.seq} at {e.time}: off by {angle:F4} deg");
                    }
                }
                Debug.Log($"BillboardMatchesRenderer: worst angle {worst:G3} deg");
            }
            finally
            {
                Object.DestroyImmediate(player.gameObject);
                Object.DestroyImmediate(camera.gameObject);
            }
        }

        [UnityTest]
        public IEnumerator LateUpdateFacesTheCamera()
        {
            var player = Spawn("HierarchyEffect");
            var camera = new GameObject("BillboardTestCamera").AddComponent<Camera>();
            try
            {
                var glow = Find(player.transform, "Glow").GetComponent<Wc3Billboard>();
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
