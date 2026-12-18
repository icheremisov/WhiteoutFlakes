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
using static EffectKit.Tests.RuntimeFixtures;
using Object = UnityEngine.Object;

namespace EffectKit.Tests
{
    // The sprite emitters on the player's clock, against the viewer's particle simulation
    // (<fixture>.reference.json: 8 seeds at 1/60 s, alive counts after each step).
    public class EmitterTests
    {
        const float Step = 1f / 60;
        // Empirical, on 6000.6: the alive count comes back from the GPU about every 60 frames, a couple of frames
        // late, so it has settled when it holds for over two of those periods.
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
            JsonUtility.FromJson<Reference>(File.ReadAllText($"Assets/EffectFixtures/{fx}/{fx}.reference.json"));

        static IEnumerable<string> EffectSequences()
        {
            foreach (var fx in new[] { "SpriteBlendEffect", "SpriteAnimatedEffect", "SpriteSquirtEffect", "SpriteGlobalVisibilityEffect" })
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
            var binders = player.GetComponentsInChildren<EmitterBinder>();
            Assert.AreEqual(expected.emitters.Length, binders.Length, "emitters");
            var effects = binders.Select(b => b.Effect).Distinct().ToArray();
            var emitters = binders.Select(b => expected.emitters.Single(e => e.name == b.Emitter.name)).ToArray();
            var counts = new int[effects.Length];

            // The emitters the export reports the reference does not hold for: Mixed's visibility on two clocks, and
            // Burst's squirts, past what the viewer's pool keeps.
            var report = File.ReadAllText($"Assets/EffectFixtures/{fx}/{fx}_Report.txt");
            var skip = emitters.Select(e => e.name).Where(name =>
                report.Contains($"emitter {name}: visibility runs on more than one clock") ||
                report.Contains($"emitter {name}: squirt bursts keep")).ToArray();
            var expectedSkip = fx switch
            {
                "SpriteGlobalVisibilityEffect" => new[] { "Mixed" },
                "SpriteSquirtEffect" => new[] { "Burst" },
                _ => Array.Empty<string>(),
            };
            CollectionAssert.AreEquivalent(expectedSkip, skip, "reported emitters");
            // A shared system exposes a single live count. Isolate the known unsupported streams.
            foreach (var b in binders)
                if (skip.Contains(b.Emitter.name))
                    b.enabled = false;
            var groups = effects.Select(v => binders.Where(b => b.enabled && b.Effect == v)
                .Select(b => expected.emitters.Single(e => e.name == b.Emitter.name)).ToArray()).ToArray();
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
                    if (groups[j].Length == 0)
                        continue;
                    var mean = groups[j].Sum(e => e.aliveMean[k]);
                    ++checks;
                    if (Mathf.Abs(counts[j] - mean) > Mathf.Max(2, 0.03f * mean))
                        failures.Add($"{effects[j].name} at {(k + 1) * Step:F3} s: {counts[j]} alive, reference {mean}");
                }
            }
            Object.Destroy(player.gameObject);
            Assert.AreEqual(skip.Length == emitters.Length, checks == 0, "checks");
            Assert.IsEmpty(failures, string.Join("\n", failures));
            LogAssert.NoUnexpectedReceived();
        }

        [UnityTest]
        public IEnumerator Step_SequenceAndEnableChange_RebindsStaticAndGlobalCurves()
        {
            var player = Spawn("SpriteAnimatedEffect");
            var binder = player.GetComponentsInChildren<EmitterBinder>().Single(b => b.Emitter.name == "Drift");
            foreach (var seq in player.Data.sequences)
            {
                player.Play(seq.name);
                player.Advance(Step);
                yield return null;
                var speed = binder.Emitter.sequences[player.SequenceIndex].speed;
                var expected = speed.length == 0 ? 0 : speed.Evaluate(0.017f);
                Assert.AreEqual(expected, binder.Effect.GetFloat("FxSpeed"), 1e-4f);
                var global = binder.Emitter.globalSequences[0].rate;
                var time = Mathf.Round(player.GlobalTime(0) * 1000) / 1000;
                Assert.AreEqual(global.Evaluate(time), binder.Effect.GetFloat("FxRate"), 1e-4f);
                binder.enabled = false;
                binder.Effect.SetFloat("FxSpeed", -1234);
                binder.enabled = true;
                player.Advance(Step);
                Assert.AreNotEqual(-1234, binder.Effect.GetFloat("FxSpeed"));
                yield return null;
            }
            Object.Destroy(player.gameObject);
        }

        [UnityTest]
        public IEnumerator SquirtBurstsMatchReference()
        {
            const string fx = "SpriteSquirtEffect";
            var expected = ReadReference(fx).sequences.Single(s => s.name == "Stand").emitters.Single();
            Assert.IsNotEmpty(expected.squirtTimes, "the fixture should squirt in Stand");

            var player = Spawn(fx);
            player.Play("Stand");
            var binder = player.GetComponentInChildren<EmitterBinder>();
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
            const string fx = "SpriteBlendEffect";
            var player = Spawn(fx);
            var go = player.gameObject;
            var data = player.Data;
            var death = data.sequences.Single(s => s.name == "Death");
            var lifeSpan = data.spriteEmitters.Max(e => e.lifeSpan);
            var binders = player.GetComponentsInChildren<EmitterBinder>();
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

            // Then no more are born; once every emitter is spent its particles are gone, and the next step
            // destroys the effect.
            var drained = (deathSteps * Step) - death.length;
            for (var k = 0; k < 600 && !binders.All(b => b.Spent); k++)
            {
                foreach (var b in binders)
                    Assert.AreEqual(0f, b.Effect.GetFloat("FxRate"), $"{b.name} still emits after Death");
                player.Advance(Step);
                drained += Step;
                yield return null;
                m_Camera.Render();
            }
            Assert.IsTrue(go != null, "destroyed before every emitter was spent");
            Assert.IsTrue(binders.All(b => b.Spent), "never spent");
            // Not before the last particle born at Death's end has died, and well before the lifeSpan + 0.5 s cap.
            Assert.GreaterOrEqual(drained, lifeSpan - 2 * Step, "spent with particles alive");
            Assert.LessOrEqual(drained, lifeSpan + 2 * Step, "spent late");
            var counts = new int[binders.Length];
            yield return Settle(binders.Select(b => b.Effect).ToArray(), counts);
            Assert.AreEqual(0, counts.Sum(), "spent with particles alive");
            Assert.AreEqual(0, released);

            player.Advance(Step);
            yield return null;
            Assert.IsTrue(go == null, "not destroyed once spent");
            Assert.AreEqual(1, released);
        }

        // The actor keeps the squirt edge across sequences: a rate already up at the end of one sequence does
        // not burst again at the next one's start, and one rising there does, on its first step.
        [UnityTest]
        public IEnumerator SquirtEdgeCarriesAcrossSequences()
        {
            var player = Spawn("SpriteSquirtEffect");
            player.autoStand = false;
            var binder = player.GetComponentInChildren<EmitterBinder>();
            // A copy of the data with Birth's rate held at 0 and Stand's and Death's at 12 from their first key.
            var data = Object.Instantiate(binder.Data);
            var stand = Array.FindIndex(data.sequences, s => s.name == "Stand");
            var death = Array.FindIndex(data.sequences, s => s.name == "Death");
            var birth = Array.FindIndex(data.sequences, s => s.name == "Birth");
            data.spriteEmitters[binder.Index].sequences[birth].rate = AnimationCurve.Constant(0, 1, 0);
            data.spriteEmitters[binder.Index].sequences[stand].rate = AnimationCurve.Constant(0, 1, 12);
            data.spriteEmitters[binder.Index].sequences[death].rate = AnimationCurve.Constant(0, 1, 12);
            var so = new SerializedObject(binder);
            so.FindProperty("data").objectReferenceValue = data;
            so.ApplyModifiedPropertiesWithoutUndo();

            var step = 0;
            var bursts = new List<(int step, int count)>();
            binder.Squirted += count => bursts.Add((step, count));
            IEnumerator Run(int steps)
            {
                for (var k = 0; k < steps; k++, step++)
                {
                    player.Advance(Step);
                    yield return null;
                }
            }
            player.Play("Birth");
            yield return Run(10);
            player.Play("Stand");
            yield return Run(10);
            player.Play("Death");
            yield return Run(10);
            Object.Destroy(player.gameObject);
            Object.Destroy(data);

            // Birth at 0, then Stand at 12 from its first step: one burst there; Death keeps 12, no edge.
            CollectionAssert.AreEqual(new[] { (10, 12) }, bursts);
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
            const string path = "Packages/com.icheremisov.effect-kit/VFX/Sprite_Blend_World_128.vfx";
            var parent = new GameObject("parent");
            parent.transform.position = new Vector3(3, 0, 0);
            parent.transform.localScale = Vector3.one * scale;
            var vfx = new GameObject("emitter").AddComponent<VisualEffect>();
            vfx.transform.SetParent(parent.transform, false);
            vfx.transform.localPosition = new Vector3(0, 1, 0);
            vfx.visualEffectAsset = AssetDatabase.LoadAssetAtPath<VisualEffectAsset>(path);
            vfx.SetFloat("FxRate", 0);
            vfx.SetFloat("FxSpeed", speed);
            vfx.SetFloat("FxGravity", gravity);
            vfx.SetFloat("FxLifeSpan", 10);
            vfx.SetVector3("FxSize", new Vector3(0.05f, 0.05f, 0.05f));
            vfx.SetBool("FxHeadOn", true);
            vfx.SetBool("FxAgeJitter", false);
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
            vfx.SendEvent("FxSquirt", squirt);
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
