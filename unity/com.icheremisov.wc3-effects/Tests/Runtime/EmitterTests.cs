#if UNITY_EDITOR
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.TestTools;
using UnityEngine.VFX;
using static Wc3Effects.Tests.RuntimeFixtures;
using Object = UnityEngine.Object;

namespace Wc3Effects.Tests
{
    // The PE2 emitters on the player's clock, against the viewer's particle simulation
    // (<fixture>.reference.json: 8 seeds at 1/60 s, alive counts after each step).
    public class EmitterTests
    {
        const float Step = 1f / 60;
        // The alive count is read back from the GPU once every 60 frames or so (measured on 6000.6), a
        // couple of frames late; it has settled when it holds for over two of those periods.
        const int SettledFrames = 130;
        const int MaxSettleFrames = 1000;

        [Serializable]
        class Reference
        {
            public float dt;
            public int sampleEvery;
            public SequenceReference[] sequences;
        }

        [Serializable]
        class SequenceReference
        {
            public string name;
            public bool loop;
            public EmitterReference[] emitters;
        }

        [Serializable]
        class EmitterReference
        {
            public string name;
            public float[] aliveMean;
            public float[] squirtTimes;
        }

        static Reference ReadReference(string fx) =>
            JsonUtility.FromJson<Reference>(File.ReadAllText($"Assets/Wc3Fixtures/{fx}/{fx}.reference.json"));

        // Not Pe2SquirtEffect: the viewer clips a burst to a pool it sizes at 1.15 x rate x life span, the template's
        // tier does not; SquirtBurstsMatchReference checks its bursts.
        static IEnumerable<string> EffectSequences()
        {
            foreach (var fx in new[] { "Pe2BlendEffect", "Pe2AnimatedEffect", "Pe2GlobalVisibilityEffect" })
            foreach (var seq in new[] { "Birth", "Stand", "Death" })
                yield return $"{fx}/{seq}";
        }

        Camera m_Camera;

        [SetUp]
        public void SetUp()
        {
            m_Camera = new GameObject("camera").AddComponent<Camera>();
            m_Camera.transform.position = new Vector3(0, 0, -5);
        }

        [TearDown]
        public void TearDown() => Object.Destroy(m_Camera.gameObject);

        // Renders frames until every count has stayed the same for SettledFrames frames.
        IEnumerator Settle(IReadOnlyList<VisualEffect> effects, int[] counts)
        {
            var still = 0;
            for (var i = 0; i < MaxSettleFrames && still < SettledFrames; i++)
            {
                yield return null;
                m_Camera.Render();
                var same = true;
                for (var j = 0; j < effects.Count; j++)
                {
                    var alive = effects[j].aliveParticleCount;
                    same &= alive == counts[j];
                    counts[j] = alive;
                }
                still = same ? still + 1 : 0;
            }
            Assert.AreEqual(SettledFrames, still, "the alive count never settled");
        }

        [UnityTest]
        public IEnumerator AliveCountMatchesReference([ValueSource(nameof(EffectSequences))] string fxSequence)
        {
            var fx = fxSequence.Split('/')[0];
            var sequence = fxSequence.Split('/')[1];
            var reference = ReadReference(fx);
            Assert.AreEqual(Step, reference.dt, 1e-7f);
            var expected = reference.sequences.Single(s => s.name == sequence);

            var player = Spawn(fx);
            player.autoStand = false;
            player.Play(sequence);
            var binders = player.GetComponentsInChildren<Wc3EmitterBinder>();
            Assert.AreEqual(expected.emitters.Length, binders.Length, "emitters");
            var effects = binders.Select(b => b.Effect).ToArray();
            var emitters = binders.Select(b => expected.emitters.Single(e => e.name == b.Emitter.name)).ToArray();
            var counts = new int[effects.Length];

            // An emitter the export reported as approximated is not held to the reference.
            var report = File.ReadAllText($"Assets/Wc3Fixtures/{fx}/report.txt");
            var failures = new List<string>();
            var checks = 0;
            var steps = emitters[0].aliveMean.Length;
            for (var k = 0; k < steps; k++)
            {
                player.Advance(Step);
                yield return null;
                if ((k + 1) % reference.sampleEvery != 0)
                    continue;
                yield return Settle(effects, counts);
                for (var j = 0; j < effects.Length; j++)
                {
                    if (report.Contains($"emitter {emitters[j].name}: visibility runs on more than one clock"))
                        continue;
                    var mean = emitters[j].aliveMean[k];
                    ++checks;
                    if (Mathf.Abs(counts[j] - mean) > Mathf.Max(2, 0.03f * mean))
                        failures.Add($"{emitters[j].name} at {(k + 1) * Step:F3} s: {counts[j]} alive, reference {mean}");
                }
            }
            Object.Destroy(player.gameObject);
            Assert.Greater(checks, 0);
            Assert.IsEmpty(failures, string.Join("\n", failures));
            LogAssert.NoUnexpectedReceived();
        }

        [UnityTest]
        public IEnumerator SquirtBurstsMatchReference()
        {
            const string fx = "Pe2SquirtEffect";
            var expected = ReadReference(fx).sequences.Single(s => s.name == "Stand").emitters.Single();
            Assert.IsNotEmpty(expected.squirtTimes, "the fixture should squirt in Stand");

            var player = Spawn(fx);
            player.Play("Stand");
            var binder = player.GetComponentInChildren<Wc3EmitterBinder>();
            Assert.IsTrue(binder.Emitter.squirt);
            var elapsed = 0f;
            var bursts = new List<(float time, int count)>();
            binder.Squirted += count => bursts.Add((elapsed, count));

            // Two loops of Stand: the bursts include the one at the loop's seam.
            for (var k = 0; k < expected.aliveMean.Length; k++)
            {
                elapsed = (k + 1) * Step;
                player.Advance(Step);
                yield return null;
            }
            Object.Destroy(player.gameObject);

            var times = string.Join(", ", bursts.Select(b => b.time.ToString("F4")));
            Assert.AreEqual(expected.squirtTimes.Length, bursts.Count, $"bursts at {times}");
            for (var i = 0; i < bursts.Count; i++)
            {
                Assert.AreEqual(expected.squirtTimes[i], bursts[i].time, Step / 2, $"burst {i}; bursts at {times}");
                Assert.GreaterOrEqual(bursts[i].count, 1);
            }
        }

        [UnityTest]
        public IEnumerator ReleaseWaitsForParticles()
        {
            const string fx = "Pe2BlendEffect";
            var player = Spawn(fx);
            var go = player.gameObject;
            var data = player.Data;
            var death = data.sequences.Single(s => s.name == "Death");
            var lifeSpan = data.emitters.Max(e => e.lifeSpan);
            var binders = player.GetComponentsInChildren<Wc3EmitterBinder>();
            var released = 0;
            player.Released += _ => ++released;

            player.Play("Stand");
            for (var k = 0; k < 30; k++)
            {
                player.Advance(Step);
                yield return null;
                m_Camera.Render();
            }
            player.Release();
            Assert.AreEqual("Death", player.Current);

            // Death plays out, emitting as its curves say.
            var deathSteps = Mathf.CeilToInt(death.length / Step) + 1;
            for (var k = 0; k < deathSteps; k++)
            {
                player.Advance(Step);
                yield return null;
                m_Camera.Render();
            }
            Assert.IsTrue(go != null, "destroyed when Death ended, with particles alive");
            Assert.AreEqual(0, released);
            Assert.Greater(binders.Sum(b => b.Effect.aliveParticleCount), 0, "no particles alive when Death ended");

            // Then no more are born, and the effect goes when the last one dies.
            var drained = (deathSteps * Step) - death.length;
            for (var k = 0; k < 600 && go != null; k++)
            {
                foreach (var b in binders)
                    Assert.AreEqual(0f, b.Effect.GetFloat("Wc3Rate"), $"{b.name} still emits after Death");
                player.Advance(Step);
                drained += Step;
                yield return null;
                m_Camera.Render();
            }
            Assert.IsTrue(go == null, "never destroyed");
            Assert.AreEqual(1, released);
            // Not before the last particle born at Death's end has died, and on the alive count, before the
            // lifeSpan + 0.5 s cap; the slack is the GPU readback's few frames.
            Assert.GreaterOrEqual(drained, lifeSpan - 2 * Step, "destroyed with particles alive");
            Assert.LessOrEqual(drained, lifeSpan + 0.25f, "destroyed by the cap, not by the alive count");
        }


        // World systems: the renderer carries a birth to world with the node's full matrix, so a scaled
        // parent scales the velocity, while gravity is world-space and is not scaled.
        [UnityTest]
        public IEnumerator WorldSpaceScalesVelocityNotGravity()
        {
            var shift = new float[2, 2];
            for (var s = 0; s < 2; s++)
            for (var g = 0; g < 2; g++)
            {
                var result = new float[1];
                yield return FlyOne(s == 0 ? 1 : 2, g == 0 ? 1f : 0f, g == 0 ? 0f : 2f, result);
                shift[s, g] = result[0];
            }
            Assert.Greater(shift[0, 0], 0.5f, "the particle did not rise");
            Assert.AreEqual(2 * shift[0, 0], shift[1, 0], 0.01f * shift[0, 0], "velocity under a parent of scale 2");
            Assert.Less(shift[0, 1], -0.5f, "the particle did not fall");
            Assert.AreEqual(shift[0, 1], shift[1, 1], 0.01f * -shift[0, 1], "gravity under a parent of scale 2");
            LogAssert.NoUnexpectedReceived();
        }

        // One particle of a World template, under a parent of `scale`, for 1 s: how far it moved up in world.
        IEnumerator FlyOne(float scale, float speed, float gravity, float[] result)
        {
            const string path = "Packages/com.icheremisov.wc3-effects/VFX/PE2_Blend_World_128.vfx";
            var parent = new GameObject("parent");
            parent.transform.position = new Vector3(3, 0, 0);
            parent.transform.localScale = Vector3.one * scale;
            var vfx = new GameObject("emitter").AddComponent<VisualEffect>();
            vfx.transform.SetParent(parent.transform, false);
            vfx.transform.localPosition = new Vector3(0, 1, 0);
            vfx.visualEffectAsset = AssetDatabase.LoadAssetAtPath<VisualEffectAsset>(path);
            vfx.SetFloat("Wc3Rate", 0);
            vfx.SetFloat("Wc3Speed", speed);
            vfx.SetFloat("Wc3Gravity", gravity);
            vfx.SetFloat("Wc3LifeSpan", 10);
            vfx.SetVector3("Wc3Size", new Vector3(0.05f, 0.05f, 0.05f));
            vfx.SetBool("Wc3HeadOn", true);
            vfx.SetBool("Wc3AgeJitter", false);
            vfx.pause = true;
            var names = new List<string>();
            vfx.GetParticleSystemNames(names);
            var system = Shader.PropertyToID(names.Single());

            var counts = new int[1];
            var effects = new[] { vfx };
            vfx.Simulate(Step, 1);
            yield return null;
            var squirt = vfx.CreateVFXEventAttribute();
            squirt.SetFloat("spawnCount", 1);
            vfx.SendEvent("Wc3Squirt", squirt);
            for (var k = 0; k < 60; k++)
            {
                vfx.Simulate(Step, 1);
                yield return null;
            }
            yield return Settle(effects, counts);
            Assert.AreEqual(1, counts[0], $"scale {scale}: alive");
            // The bounds are in the component's space.
            var born = vfx.transform.position;
            var at = vfx.transform.TransformPoint(vfx.GetParticleSystemInfo(system).bounds.center);
            Assert.AreEqual(born.x, at.x, 1e-4f, $"scale {scale}: not born at the emitter");
            Assert.AreEqual(born.z, at.z, 1e-4f, $"scale {scale}: not born at the emitter");
            result[0] = at.y - born.y;
            Object.Destroy(parent);
        }
    }
}
#endif
