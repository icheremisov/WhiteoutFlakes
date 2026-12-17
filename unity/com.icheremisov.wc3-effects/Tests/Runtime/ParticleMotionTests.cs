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
    // Pe2SingleEffect's two particles a loop, straight up under gravity from a bone sliding along WC3 y: Fly in
    // world space, Ride in model space. Positions come from each system's bounds, against the closed form and the
    // viewer's centroids (<fixture>.reference.json), all in the player's frame.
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
            public readonly List<(float time, Vector3 at)> bursts = new();
            public readonly List<(float time, Vector3 at, Vector3 node, float bornTime, Vector3 born)> samples = new();
        }

        Camera m_Camera;

        [SetUp]
        public void SetUp()
        {
            m_Camera = new GameObject("camera").AddComponent<Camera>();
            m_Camera.transform.position = new Vector3(0, 0, -5);
        }

        // A failed assert skips the helper's own Destroy: its player would draw into the next test.
        [UnityTearDown]
        public IEnumerator TearDown()
        {
            Object.Destroy(m_Camera.gameObject);
            foreach (var player in Object.FindObjectsByType<Wc3EffectPlayer>(FindObjectsInactive.Include, FindObjectsSortMode.None))
                Object.Destroy(player.gameObject);
            yield return null;
        }

        // Waits until the count and the bounds have held for SettledFrames, two readbacks or more, so the bounds
        // are those of the last step and not an older readback's.
        IEnumerator Settle(VisualEffect[] effects, int[] systems)
        {
            var counts = new int[effects.Length];
            var centres = new Vector3[effects.Length];
            var still = 0;
            for (var i = 0; i < MaxSettleFrames && still < SettledFrames; i++)
            {
                yield return null;
                m_Camera.Render();
                var same = true;
                for (var j = 0; j < effects.Length; j++)
                {
                    var centre = effects[j].GetParticleSystemInfo(systems[j]).bounds.center;
                    same &= effects[j].aliveParticleCount == counts[j] && centre.Equals(centres[j]);
                    counts[j] = effects[j].aliveParticleCount;
                    centres[j] = centre;
                }
                still = same ? still + 1 : 0;
            }
            Assert.AreEqual(SettledFrames, still, "the alive count and bounds never settled");
            Assert.IsTrue(counts.All(c => c == 1), $"alive {string.Join(", ", counts)}, want one each");
        }

        // Plays Stand on a player at `pose` and records each emitter's particle at the reference's samples (after
        // steps 0, 6, 12, ...) where it has one, through both loops' bursts.
        IEnumerator Run(Track[] tracks, Pose pose)
        {
            var reference = JsonUtility.FromJson<Reference>(File.ReadAllText($"Assets/Wc3Fixtures/{Fx}/{Fx}.reference.json"));
            Assert.AreEqual(Step, reference.dt, 1e-7f);
            var stand = reference.sequences.Single(s => s.name == "Stand");
            var player = Spawn(Fx);
            player.transform.SetPositionAndRotation(pose.position, pose.rotation);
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
            var systems = tracks.Select(t => t.system).ToArray();
            var end = tracks[0].reference.samples.Last().time;
            var now = 0f;
            Vector3 Local(Vector3 world) => player.transform.InverseTransformPoint(world);
            foreach (var t in tracks)
                t.binder.Squirted += _ => t.bursts.Add((now, Local(t.binder.Effect.transform.position)));
            player.Play("Stand");
            for (var k = 0; (k + 1) * Step <= end + Step / 4; k++)
            {
                now = (k + 1) * Step;
                player.Advance(Step);
                yield return null;
                if (k % reference.sampleEvery != 0 || tracks.Any(t => Count(t.reference, now) == 0))
                    continue;
                yield return Settle(effects, systems);
                foreach (var t in tracks)
                {
                    var vfx = t.binder.Effect;
                    var at = vfx.transform.TransformPoint(vfx.GetParticleSystemInfo(t.system).bounds.center);
                    Assert.IsNotEmpty(t.bursts, $"{t.binder.Emitter.name} at {now:F4}: alive in the viewer, never squirted");
                    var (bornTime, born) = t.bursts.Last();
                    t.samples.Add((now, Local(at), Local(vfx.transform.position), bornTime, born));
                }
            }
            Object.Destroy(player.gameObject);
            foreach (var t in tracks)
            {
                Assert.AreEqual(t.reference.squirtTimes.Length, t.bursts.Count, $"{t.binder.Emitter.name}: one burst a loop");
                for (var i = 0; i < t.bursts.Count; ++i)
                    Assert.AreEqual(t.reference.squirtTimes[i], t.bursts[i].time, Step / 2, $"{t.binder.Emitter.name}: burst {i}");
                Assert.IsTrue(t.samples.Any(s => s.bornTime == t.bursts[1].time), $"{t.binder.Emitter.name}: nothing sampled after the second burst");
                Assert.GreaterOrEqual(t.samples.Count, 10, $"{t.binder.Emitter.name}: too few samples");
            }
        }

        static Track[] NewTracks() => new[] { new Track(), new Track() };

        static Vector3 V(float[] a) => new(a[0], a[1], a[2]);

        static Sample Find(EmitterReference e, float time) => e.samples.SingleOrDefault(s => Mathf.Abs(s.time - time) < Step / 4);

        // Particles alive in the viewer at a sample time, 0 between samples.
        static int Count(EmitterReference e, float time) => Find(e, time)?.count ?? 0;

        // The reference sample at `time`, which lives one particle in each seed.
        static Sample At(EmitterReference e, float time)
        {
            var sample = Find(e, time);
            Assert.IsNotNull(sample, $"{e.name}: no reference sample at {time:F4}");
            Assert.AreEqual(8, sample.count, $"{e.name} at {time:F4}: one particle per seed");
            return sample;
        }

        [UnityTest]
        public IEnumerator SingleParticleTrajectory()
        {
            var tracks = NewTracks();
            yield return Run(tracks, Pose.identity);
            var data = Data(Fx);
            var failures = new List<string>();
            foreach (var t in tracks)
            {
                var e = t.binder.Emitter;
                var p = e.sequences[data.sequences.ToList().FindIndex(s => s.name == "Stand")];
                var v = p.speed.Evaluate(0);
                var g = p.gravity.Evaluate(0);
                foreach (var (time, at, node, bornTime, born) in t.samples)
                {
                    // Integrated from the birth step on, that step included.
                    var tau = time - bornTime + Step;
                    var y = (t.binder.Emitter.modelSpace ? node.y : born.y) + v * tau - 0.5f * g * tau * tau;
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
            // The player moved and turned about its up axis, which gravity keeps: the frame is the player's.
            var tracks = NewTracks();
            yield return Run(tracks, new Pose(new Vector3(0.7f, -0.3f, 1.1f), Quaternion.Euler(0, 35, 0)));
            var failures = new List<string>();
            var fly = tracks[0];
            var ride = tracks[1];
            Assert.IsFalse(fly.binder.Emitter.modelSpace);
            Assert.IsTrue(ride.binder.Emitter.modelSpace);
            for (var i = 0; i < fly.samples.Count; ++i)
            {
                var (time, flyAt, node, _, born) = fly.samples[i];
                var rideAt = ride.samples[i].at;
                // Fly stays where it was born, which was the node at the time; Ride keeps under the node.
                if (Mathf.Abs(flyAt.x - born.x) > Tolerance || Mathf.Abs(flyAt.z - born.z) > Tolerance)
                    failures.Add($"Fly at {time:F4}: {flyAt.ToString("F5")}, born at {born.ToString("F5")}");
                if (Mathf.Abs(rideAt.x - node.x) > Tolerance || Mathf.Abs(rideAt.z - node.z) > Tolerance)
                    failures.Add($"Ride at {time:F4}: {rideAt.ToString("F5")}, node at {node.ToString("F5")}");
                foreach (var (t, at) in new[] { (fly, flyAt), (ride, rideAt) })
                {
                    var want = V(At(t.reference, time).centroid);
                    if ((at - want).magnitude > Tolerance)
                        failures.Add($"{t.binder.Emitter.name} at {time:F4}: {at.ToString("F5")}, reference {want.ToString("F5")}");
                }
            }
            Assert.Greater(fly.samples.Max(s => Mathf.Abs(s.node.x - s.born.x)), 0.1f, "the node should have moved away");
            Assert.IsEmpty(failures, string.Join("\n", failures));
            LogAssert.NoUnexpectedReceived();
        }
    }
}
#endif
