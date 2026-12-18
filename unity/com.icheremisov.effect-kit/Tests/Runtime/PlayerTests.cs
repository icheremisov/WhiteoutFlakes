#if UNITY_EDITOR
using System;
using System.Collections;
using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.TestTools;
using static EffectKit.Tests.RuntimeFixtures;
using Object = UnityEngine.Object;

namespace EffectKit.Tests
{
    public class PlayerTests
    {
        const float PosEps = 1e-5f;
        const double AngleEps = 0.05;
        const float Step = 0.01f;

        [Test]
        public void NodeWorldMatchesExpected()
        {
            var expected = ReadExpected("AnimatedEffect");
            Assert.IsNotEmpty(expected.nodeWorld);
            var data = Data("AnimatedEffect");
            Assert.IsNotEmpty(data.globalSequences, "the fixture should exercise a global sequence");

            var worstPos = 0f;
            var worstAngle = 0.0;
            foreach (var group in expected.nodeWorld.GroupBy(n => (n.seq, n.time)))
            {
                // A fresh instance, so the global clock equals the time into the sequence, as in the goldens.
                var player = Spawn("AnimatedEffect");
                try
                {
                    var seq = data.sequences[group.Key.seq].name;
                    player.Play(seq);
                    player.Advance(group.Key.time);
                    Assert.AreEqual(seq, player.Current, $"{seq} at {group.Key.time}");
                    foreach (var n in group)
                    {
                        var node = Find(player.transform, n.node);
                        Assert.IsNotNull(node, $"node {n.node}");
                        var pos = (node.position - V3(n.t)).magnitude;
                        var angle = AngleDeg(node.rotation, Q(n.r));
                        worstPos = Mathf.Max(worstPos, pos);
                        worstAngle = System.Math.Max(worstAngle, angle);
                        Assert.LessOrEqual(pos, PosEps,
                            $"{n.node} in {seq} at {n.time}: position {node.position:F6} vs {V3(n.t):F6}");
                        Assert.LessOrEqual(angle, AngleEps,
                            $"{n.node} in {seq} at {n.time}: rotation off by {angle:F4} deg");
                    }
                }
                finally
                {
                    Object.DestroyImmediate(player.gameObject);
                }
            }
            Debug.Log($"NodeWorldMatchesExpected: worst position {worstPos:G3}, worst angle {worstAngle:G3} deg");
        }

        [TestCase(true)]
        [TestCase(false)]
        public void Reactivation_RestartsClocksOnlyWhenRequested(bool restart)
        {
            var player = Spawn("AnimatedEffect");
            try
            {
                player.restartOnEnable = restart;
                player.PlayIndex(0);
                player.Advance(0.1f);
                var time = player.Time;
                var global = player.GlobalTime(0);
                Assert.That(time, Is.Positive);
                Assert.That(global, Is.Positive);
                player.gameObject.SetActive(false);
                player.gameObject.SetActive(true);
                Assert.That(player.Time, Is.EqualTo(restart ? 0f : time));
                Assert.That(player.GlobalTime(0), Is.EqualTo(restart ? 0f : global));
                player.Advance(Step);
                Assert.That(player.Time, Is.GreaterThan(restart ? 0f : time));
            }
            finally
            {
                Object.DestroyImmediate(player.gameObject);
            }
        }

        [Test]
        public void BirthGoesToStand()
        {
            var player = Spawn("HierarchyEffect");
            try
            {
                var birth = player.Data.sequences.Single(s => s.name == "Birth");
                player.Play("Birth");
                player.Advance(birth.length - Step);
                Assert.AreEqual("Birth", player.Current);
                player.Advance(2 * Step);
                Assert.AreEqual("Stand", player.Current);
                Assert.AreEqual(Step, player.Time, 1e-5f, "the overshoot carries into Stand");

                // Without autoStand a non-looping Birth holds its last frame.
                player.autoStand = false;
                player.Play("Birth");
                player.Advance(birth.length + 1);
                Assert.AreEqual("Birth", player.Current);
                Assert.AreEqual(birth.length, player.Time, 1e-6f);
            }
            finally
            {
                Object.DestroyImmediate(player.gameObject);
            }
        }

        [Test]
        public void LoopingSequenceWraps()
        {
            var player = Spawn("HierarchyEffect");
            try
            {
                var stand = player.Data.sequences.Single(s => s.name == "Stand");
                Assert.IsTrue(stand.loop);
                player.Play("Stand");
                player.Advance(stand.length + 0.25f);
                Assert.AreEqual("Stand", player.Current);
                Assert.AreEqual(0.25f, player.Time, 1e-5f);
            }
            finally
            {
                Object.DestroyImmediate(player.gameObject);
            }
        }

        [UnityTest]
        public IEnumerator ReleasePlaysDeathThenDestroys()
        {
            var player = Spawn("HierarchyEffect");
            var go = player.gameObject;
            var death = player.Data.sequences.Single(s => s.name == "Death");
            var released = 0;
            player.Released += p =>
            {
                Assert.AreSame(player, p);
                ++released;
            };
            player.Play("Stand");
            player.Advance(0.1f);
            player.Release();
            Assert.AreEqual("Death", player.Current);
            Assert.AreEqual(0f, player.Time);
            player.Release(); // a second call changes nothing
            player.Play("Stand"); // nor does a Play while dying
            Assert.AreEqual("Death", player.Current);

            player.Advance(death.length - Step);
            yield return null;
            Assert.IsTrue(go != null, "destroyed before Death ended");
            Assert.AreEqual(0, released);

            player.Advance(2 * Step);
            Assert.AreEqual(1, released);
            yield return null;
            Assert.IsTrue(go == null, "not destroyed after Death");
            Assert.AreEqual(1, released);
        }

        [UnityTest]
        public IEnumerator ReleaseWithoutDeathDestroysAtOnce()
        {
            var player = Spawn("AnimatedEffect");
            Assert.IsFalse(player.Data.sequences.Any(s => s.name == "Death"));
            var go = player.gameObject;
            var released = 0;
            player.Released += _ => ++released;
            player.Play("Stand");
            player.Release();
            Assert.AreEqual(1, released);
            yield return null;
            Assert.IsTrue(go == null, "not destroyed");
            Assert.AreEqual(1, released);
        }

        [UnityTest]
        public IEnumerator ThrowingReleasedSubscriberStillDestroys()
        {
            var player = Spawn("AnimatedEffect");
            var go = player.gameObject;
            player.Released += _ => throw new InvalidOperationException("subscriber");
            player.Play("Stand");
            try
            {
                player.Release();
            }
            catch (InvalidOperationException)
            {
            }
            yield return null;
            Assert.IsTrue(go == null, "kept alive by a throwing subscriber");
        }

        [UnityTest]
        public IEnumerator PromotionSwapsMaterial()
        {
            var player = Spawn("LayeredEffect");
            var go = player.gameObject;
            try
            {
                var data = player.Data;
                var layer = data.layers[0];
                Assert.IsNotNull(layer.promoted, "layer 0 should be promotable");
                var renderer = player.GetComponentsInChildren<Renderer>().Single(r => r.name == layer.binding);
                var stand = data.sequences.Single(s => s.name == "Stand");
                var binding = AnimationUtility.GetCurveBindings(stand.clip)
                    .Single(b => b.path == AnimationUtility.CalculateTransformPath(renderer.transform, player.transform) && b.propertyName == "material._GeosetAlpha");
                var curve = AnimationUtility.GetEditorCurve(stand.clip, binding);
                var layerAlpha = layer.material.GetFloat(LayerKeys.LayerAlpha);

                player.Play("Stand");
                int normal = 0, promoted = 0;
                for (var t = 0f; t < stand.length; t += 0.02f)
                {
                    var alpha = curve.Evaluate(t) * layerAlpha;
                    player.Advance(t - player.Time);
                    yield return null; // the swap runs in LateUpdate

                    // The animated value reaches the Renderer's property block.
                    var block = new MaterialPropertyBlock();
                    renderer.GetPropertyBlock(block);
                    Assert.IsTrue(block.HasFloat(LayerKeys.GeosetAlpha), "_GeosetAlpha is not in the property block");
                    Assert.AreEqual(curve.Evaluate(t), block.GetFloat(LayerKeys.GeosetAlpha), 1e-4f, $"at {t}");

                    if (Mathf.Abs(alpha - 0.99f) < 1e-3f)
                        continue;
                    var want = alpha < 0.99f ? layer.promoted : layer.material;
                    Assert.AreSame(want, renderer.sharedMaterial, $"Stand at {t:F2}: alpha {alpha:F3}");
                    if (want == layer.promoted)
                        ++promoted;
                    else
                        ++normal;
                }
                Assert.Greater(promoted, 0, "the alpha never dropped below 0.99");
                Assert.Greater(normal, 0, "the alpha never stayed opaque");
            }
            finally
            {
                if (go != null)
                    Object.Destroy(go);
            }
        }

        [Test]
        public void CameraFovMatchesViewer()
        {
            foreach (var name in new[] { "AnimatedEffect", "CompareEffect" })
            {
                var expected = ReadExpected(name);
                Assert.IsNotEmpty(expected.fovVertical, name);
                foreach (var f in expected.fovVertical)
                    Assert.AreEqual(f.rad, EffectData.CameraInfo.VerticalFov(f.fovDiagonal, f.aspect), 1e-6f,
                        $"{name}: aspect {f.aspect}, diagonal {f.fovDiagonal}");
            }

            // The model's own camera gives the same answer through its CameraInfo.
            var camera = Data("CompareEffect").cameras.Single();
            foreach (var f in ReadExpected("CompareEffect").fovVertical)
            {
                Assert.AreEqual(f.fovDiagonal, camera.fovDiagonal, 1e-6f);
                Assert.AreEqual(f.rad, camera.VerticalFov(f.aspect), 1e-6f);
            }
        }
    }
}
#endif
