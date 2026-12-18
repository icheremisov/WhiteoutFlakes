#if UNITY_EDITOR
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.TestTools;
using static Wc3Effects.Tests.RuntimeFixtures;
using Object = UnityEngine.Object;

namespace Wc3Effects.Tests
{
    // Stage 4: the PE1 spawners against the viewer's ChildModelEmitter (<fixture>.reference.json "pe1": seed 0 step
    // by step, R23), and the viewer's caps on the models they spawn (R24).
    public class Pe1Tests
    {
        const float Step = 1f / 60;
        // Seed 0 is the same draws as the reference, so the counts match but for float rounding at a boundary.
        const float MaxOffSteps = 0.01f;
        const float CentroidMetres = 0.001f;

        [Serializable]
        class Reference
        {
            public Pe1Reference pe1;
        }

        [Serializable]
        class Pe1Reference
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
            public int[] aliveSeed0;
            public Sample[] samples;
        }

        [Serializable]
        class Sample
        {
            public float time;
            public int countSeed0;
            public float[] centroidSeed0;
        }

        static Pe1Reference ReadReference(string fx) =>
            JsonUtility.FromJson<Reference>(File.ReadAllText($"Assets/Wc3Fixtures/{fx}/{fx}.reference.json")).pe1;

        static IEnumerable<string> Sequences() => new[] { "Birth", "Stand", "Death" };

        [TearDown]
        public void TearDown()
        {
            foreach (var player in Object.FindObjectsByType<Wc3EffectPlayer>(FindObjectsInactive.Include, FindObjectsSortMode.None))
                Object.DestroyImmediate(player.gameObject);
        }

        static List<Wc3EffectPlayer> Players() =>
            Object.FindObjectsByType<Wc3EffectPlayer>(FindObjectsInactive.Include, FindObjectsSortMode.None).ToList();

        [UnityTest]
        public IEnumerator AliveCountMatchesSeedZero([ValueSource(nameof(Sequences))] string sequence)
        {
            const string fx = "Pe1Effect";
            var reference = ReadReference(fx);
            Assert.AreEqual(Step, reference.dt, 1e-7f);
            var expected = reference.sequences.Single(s => s.name == sequence);

            var player = Spawn(fx);
            Assert.AreEqual(0, player.seed);
            player.autoStand = false;
            player.Play(sequence);
            var spawners = player.Spawners;
            Assert.AreEqual(2, spawners.Length, "Spit and Drip; Mute names no model");
            var emitters = spawners.Select(s => expected.emitters.Single(e => e.name == s.Emitter.name)).ToArray();
            var steps = emitters[0].aliveSeed0.Length;
            var off = new int[spawners.Length];
            var failures = new List<string>();
            var centroids = 0;
            for (var k = 0; k < steps; k++)
            {
                player.Advance(Step);
                for (var j = 0; j < spawners.Length; j++)
                {
                    var alive = spawners[j].Alive.Count;
                    var want = emitters[j].aliveSeed0[k];
                    if (alive == want)
                        continue;
                    ++off[j];
                    if (Math.Abs(alive - want) > 1)
                        failures.Add($"{emitters[j].name} at step {k}: {alive} alive, reference {want}");
                }
                if ((k + 1) % reference.sampleEvery == 0)
                    for (var j = 0; j < spawners.Length; j++)
                    {
                        var sample = emitters[j].samples[(k + 1) / reference.sampleEvery - 1];
                        var alive = spawners[j].Alive;
                        if (alive.Count == 0 || alive.Count != sample.countSeed0)
                            continue;
                        var centroid = alive.Aggregate(Vector3.zero, (sum, p) => sum + p.position) / alive.Count;
                        ++centroids;
                        var distance = Vector3.Distance(centroid, V3(sample.centroidSeed0));
                        if (distance > CentroidMetres)
                            failures.Add($"{emitters[j].name} at {sample.time:F3} s: centroid {centroid:F4}, " +
                                         $"reference {V3(sample.centroidSeed0):F4} ({distance:F4} m)");
                    }
                yield return null;
            }
            for (var j = 0; j < spawners.Length; j++)
                if (off[j] > MaxOffSteps * steps)
                    failures.Add($"{emitters[j].name}: {off[j]} of {steps} steps off the reference");
            Assert.IsEmpty(failures, string.Join("\n", failures));
            if (expected.emitters.Any(e => e.aliveSeed0.Any(n => n > 0) && e.name != "Mute"))
                Assert.Greater(centroids, 0, "no centroid was compared");
            LogAssert.NoUnexpectedReceived();
        }

        [UnityTest]
        public IEnumerator ModelsFollowTheirParticles()
        {
            var player = Spawn("Pe1Effect");
            player.autoStand = false;
            player.Play("Stand");
            var spit = player.Spawners.Single(s => s.Emitter.name == "Spit");
            for (var k = 0; k < 60; k++)
            {
                player.Advance(Step);
                yield return null;
            }
            Assert.Greater(spit.Alive.Count, 0);
            foreach (var p in spit.Alive)
            {
                Assert.IsNotNull(p.model, "a particle under both caps carries its model");
                Assert.Less(Vector3.Distance(p.position, p.model.transform.position), 1e-6f);
                Assert.IsNull(p.model.transform.parent, "at the scene root (R24)");
                Assert.AreEqual(Quaternion.identity, p.model.transform.rotation);
                Assert.AreEqual(1, p.model.Depth);
                Assert.AreSame(player, p.model.Root);
                Assert.IsTrue(p.model.Driven);
                Assert.AreEqual("Child", p.model.name);
            }
            Assert.AreEqual(player.Spawners.Sum(s => s.Alive.Count(p => p.model != null)), player.Pe1Instances);
        }

        [UnityTest]
        public IEnumerator DeepChainStopsAtDepthThree()
        {
            var player = Spawn("Pe1DeepEffect");
            player.autoStand = false;
            player.Play("Stand");
            var deepest = 0;
            for (var k = 0; k < 240; k++)
            {
                player.Advance(Step);
                yield return null;
                var tree = Players().Where(p => p != player && p.Root == player).ToList();
                Assert.IsFalse(tree.Any(p => p.name == "L4"), $"step {k}: L4 spawned below the depth cap");
                Assert.LessOrEqual(player.Pe1Instances, Wc3ModelSpawner.MaxInstances, $"step {k}");
                Assert.AreEqual(tree.Count, player.Pe1Instances, $"step {k}: models alive against the count");
                foreach (var p in tree)
                {
                    Assert.AreEqual($"L{p.Depth}", p.name, "each level one deeper");
                    deepest = Math.Max(deepest, p.Depth);
                }
            }
            Assert.AreEqual(Wc3ModelSpawner.MaxDepth, deepest);
        }

        [UnityTest]
        public IEnumerator InstanceCapHoldsAt256()
        {
            var player = Spawn("Pe1CapEffect");
            player.autoStand = false;
            player.Play("Stand");
            var spawner = player.Spawners.Single();
            int mostParticles = 0, mostModels = 0;
            for (var k = 0; k < 120; k++)
            {
                player.Advance(Step);
                yield return null;
                mostParticles = Math.Max(mostParticles, spawner.Alive.Count);
                mostModels = Math.Max(mostModels, player.Pe1Instances);
                Assert.LessOrEqual(player.Pe1Instances, Wc3ModelSpawner.MaxInstances, $"step {k}");
                Assert.AreEqual(spawner.Alive.Count(p => p.model != null), player.Pe1Instances, $"step {k}");
            }
            Assert.Greater(mostParticles, Wc3ModelSpawner.MaxInstances, "particles past the cap still live");
            Assert.AreEqual(Wc3ModelSpawner.MaxInstances, mostModels);
        }

        [UnityTest]
        public IEnumerator ReleaseTakesTheModelsWithIt()
        {
            var player = Spawn("Pe1Effect");
            player.Play("Stand");
            for (var k = 0; k < 60; k++)
            {
                player.Advance(Step);
                yield return null;
            }
            Assert.Greater(player.Pe1Instances, 0);
            player.Release();
            for (var k = 0; k < 600 && player != null; k++)
            {
                player.Advance(Step);
                yield return null;
            }
            Assert.IsTrue(player == null, "the effect went once its particles had");
            Assert.IsEmpty(Players(), "and every model it spawned with it");
        }

        [Test]
        public void SeedsDrawTheReferenceStream()
        {
            // Goldens from the renderer's rnd_seed.h (MixSeed, RndSeed, CRandom), built and run in C++.
            var actor = Wc3Random.MixSeed(Wc3ModelSpawner.SeedBase, 0u);
            Assert.AreEqual(2994656522u, actor);
            var seed = Wc3Random.MixSeed(actor, 0x8000u);
            Assert.AreEqual(3858632837u, seed);
            Assert.AreEqual(2672842292u, Wc3Random.MixSeed(1u));
            var rnd = new Wc3Random(Wc3Random.MixSeed(seed));
            foreach (var want in new[] { 339625928u, 1143086283u, 4040465878u, 245620801u })
                Assert.AreEqual(want, rnd.NextU32());
            var q = new Wc3Random(12345);
            Assert.AreEqual(0.655770242f, q.Real());
            Assert.AreEqual(-0.209654689f, q.Reals());
            Assert.AreEqual(26u, q.Dice(32));
        }
    }
}
#endif
