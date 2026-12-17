#if UNITY_EDITOR
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.TestTools;
using UnityEngine.VFX;
using static Wc3Effects.Tests.RuntimeFixtures;
using Object = UnityEngine.Object;

namespace Wc3Effects.Tests
{
    // Pe2SingleEffect's two particles, straight up under gravity from a bone sliding along WC3 y: Fly in world
    // space, Ride in model space. Positions come from each system's bounds, against the closed form and the
    // viewer's centroids (<fixture>.reference.json).
    public class ParticleMotionTests
    {
        const string Fx = "Pe2SingleEffect";
        const float Step = 1f / 60;
        const float Tolerance = 1e-4f;
        // As EmitterTests: the GPU readbacks come back about every 60 frames, a couple late.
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
            public EmitterReference[] emitters;
        }

        [Serializable]
        class EmitterReference
        {
            public string name;
            public float[] squirtTimes;
            public Sample[] samples;
        }

        [Serializable]
        class Sample
        {
            public float time;
            public int count;
            public float[] centroid;
        }

        class Track
        {
            public Wc3EmitterBinder binder;
            public EmitterReference reference;
            public int system;
            public float bornTime = -1;
            public Vector3 born;
            public readonly List<(float time, Vector3 at, Vector3 node)> samples = new();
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

        IEnumerator Settle(VisualEffect[] effects)
        {
            var counts = new int[effects.Length];
            var still = 0;
            for (var i = 0; i < MaxSettleFrames && still < SettledFrames; i++)
            {
                yield return null;
                m_Camera.Render();
                var same = true;
                for (var j = 0; j < effects.Length; j++)
                {
                    same &= effects[j].aliveParticleCount == counts[j];
                    counts[j] = effects[j].aliveParticleCount;
                }
                still = same ? still + 1 : 0;
            }
            Assert.AreEqual(SettledFrames, still, "the alive count never settled");
            Assert.IsTrue(counts.All(c => c == 1), $"alive {string.Join(", ", counts)}, want one each");
        }

        // Plays Stand and records each emitter's single particle at the reference's samples (after steps 0, 6,
        // 12, ...), up to the second burst (the viewer's pool of one drops it; Unity emits it).
        IEnumerator Run(Track[] tracks)
        {
            var reference = JsonUtility.FromJson<Reference>(File.ReadAllText($"Assets/Wc3Fixtures/{Fx}/{Fx}.reference.json"));
            Assert.AreEqual(Step, reference.dt, 1e-7f);
            var stand = reference.sequences.Single(s => s.name == "Stand");
            var player = Spawn(Fx);
            player.autoStand = false;
            var binders = player.GetComponentsInChildren<Wc3EmitterBinder>();
            Assert.AreEqual(2, binders.Length, "emitters");
            for (var i = 0; i < tracks.Length; ++i)
            {
                var t = tracks[i];
                t.binder = binders.Single(b => b.Emitter.name == (i == 0 ? "Fly" : "Ride"));
                t.reference = stand.emitters.Single(e => e.name == t.binder.Emitter.name);
                Assert.GreaterOrEqual(t.reference.squirtTimes.Length, 2, "the fixture squirts once a loop");
                var names = new List<string>();
                t.binder.Effect.GetParticleSystemNames(names);
                t.system = Shader.PropertyToID(names.Single());
            }
            var effects = tracks.Select(t => t.binder.Effect).ToArray();
            var end = tracks[0].reference.squirtTimes[1];
            var now = 0f;
            foreach (var t in tracks)
                t.binder.Squirted += _ =>
                {
                    if (t.bornTime >= 0)
                        return;
                    t.bornTime = now;
                    t.born = t.binder.Effect.transform.position;
                };
            player.Play("Stand");
            for (var k = 0; (k + 1) * Step < end; k++)
            {
                now = (k + 1) * Step;
                player.Advance(Step);
                yield return null;
                if (k % reference.sampleEvery != 0 || tracks.Any(t => t.bornTime < 0))
                    continue;
                yield return Settle(effects);
                foreach (var t in tracks)
                {
                    var vfx = t.binder.Effect;
                    var at = vfx.transform.TransformPoint(vfx.GetParticleSystemInfo(t.system).bounds.center);
                    t.samples.Add((now, player.transform.InverseTransformPoint(at), vfx.transform.position));
                }
            }
            Object.Destroy(player.gameObject);
            Assert.IsTrue(tracks.All(t => t.samples.Count >= 5), "too few samples");
        }

        static Track[] NewTracks() => new[] { new Track(), new Track() };

        static Vector3 V(float[] a) => new(a[0], a[1], a[2]);

        // The reference sample at `time`, which lives one particle in each seed.
        static Sample At(EmitterReference e, float time)
        {
            var sample = e.samples.Single(s => Mathf.Abs(s.time - time) < Step / 4);
            Assert.AreEqual(8, sample.count, $"{e.name} at {time:F4}: one particle per seed");
            return sample;
        }

        [UnityTest]
        public IEnumerator SingleParticleTrajectory()
        {
            var tracks = NewTracks();
            yield return Run(tracks);
            var data = Data(Fx);
            var failures = new List<string>();
            foreach (var t in tracks)
            {
                Assert.AreEqual(t.reference.squirtTimes[0], t.bornTime, Step / 2, $"{t.binder.Emitter.name}: born");
                var e = t.binder.Emitter;
                var p = e.sequences[data.sequences.ToList().FindIndex(s => s.name == "Stand")];
                var v = p.speed.Evaluate(0);
                var g = p.gravity.Evaluate(0);
                foreach (var (time, at, node) in t.samples)
                {
                    // Integrated from the birth step on, that step included.
                    var tau = time - t.bornTime + Step;
                    var y = (t.binder.Emitter.modelSpace ? node.y : t.born.y) + v * tau - 0.5f * g * tau * tau;
                    if (Mathf.Abs(at.y - y) > Tolerance)
                        failures.Add($"{e.name} at {time:F4}: height {at.y:F5}, closed form {y:F5}");
                    var want = V(At(t.reference, time).centroid);
                    if ((at - want).magnitude > Tolerance)
                        failures.Add($"{e.name} at {time:F4}: {at.ToString("F5")}, reference {want.ToString("F5")}");
                }
            }
            Assert.IsEmpty(failures, string.Join("\n", failures));
            LogAssert.NoUnexpectedReceived();
        }

        [UnityTest]
        public IEnumerator SpaceFollowsNodeOrNot()
        {
            var tracks = NewTracks();
            yield return Run(tracks);
            var failures = new List<string>();
            var fly = tracks[0];
            var ride = tracks[1];
            Assert.IsFalse(fly.binder.Emitter.modelSpace);
            Assert.IsTrue(ride.binder.Emitter.modelSpace);
            for (var i = 0; i < fly.samples.Count; ++i)
            {
                var (time, flyAt, node) = fly.samples[i];
                var rideAt = ride.samples[i].at;
                // Fly stays where it was born, which was the node at the time; Ride keeps under the node.
                if (Mathf.Abs(flyAt.x - fly.born.x) > Tolerance || Mathf.Abs(flyAt.z - fly.born.z) > Tolerance)
                    failures.Add($"Fly at {time:F4}: {flyAt.ToString("F5")}, born at {fly.born.ToString("F5")}");
                if (Mathf.Abs(rideAt.x - node.x) > Tolerance || Mathf.Abs(rideAt.z - node.z) > Tolerance)
                    failures.Add($"Ride at {time:F4}: {rideAt.ToString("F5")}, node at {node.ToString("F5")}");
                foreach (var (t, at) in new[] { (fly, flyAt), (ride, rideAt) })
                {
                    var want = V(At(t.reference, time).centroid);
                    if ((at - want).magnitude > Tolerance)
                        failures.Add($"{t.binder.Emitter.name} at {time:F4}: {at.ToString("F5")}, reference {want.ToString("F5")}");
                }
            }
            Assert.Greater(fly.samples.Max(s => Mathf.Abs(s.node.x - fly.born.x)), 0.1f, "the node should have moved away");
            Assert.IsEmpty(failures, string.Join("\n", failures));
            LogAssert.NoUnexpectedReceived();
        }
    }
}
#endif
