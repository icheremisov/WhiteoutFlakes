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
    // Stage 4 (R27, R28): the events against what the viewer's event pool fires at 60 Hz (expected.json "events":
    // per clip, a fresh actor, a loop played twice, anything else once and held for 0.5 s), and the SPN models.
    public class EventTests
    {
        const string Fx = "EventEffect";
        const float Step = 1f / 60;

        [Serializable]
        class Firing
        {
            public int seq, step, count;
            public string name;
        }

        [Serializable]
        class Expected
        {
            public Firing[] events;
        }

        [TearDown]
        public void TearDown()
        {
            foreach (var player in Object.FindObjectsByType<Wc3EffectPlayer>(FindObjectsInactive.Include, FindObjectsSortMode.None))
                Object.DestroyImmediate(player.gameObject);
        }

        static IEnumerable<int> SequenceIndices() => Enumerable.Range(0, 3);

        // The fixture's run of each clip, as the expected file counts its steps.
        static int Steps(Wc3EffectData.Sequence seq)
        {
            var len = Wc3EffectPlayer.WholeMs(seq.length);
            var runMs = seq.loop && len > 0 ? 2 * len : len + 500;
            return (runMs * 60 + 999) / 1000;
        }

        [UnityTest]
        public IEnumerator FiringsMatchTheViewer([ValueSource(nameof(SequenceIndices))] int sequence)
        {
            var expected = JsonUtility.FromJson<Expected>(File.ReadAllText($"Assets/Wc3Fixtures/{Fx}/expected.json"))
                .events.Where(e => e.seq == sequence).ToList();
            var player = Spawn(Fx);
            player.autoStand = false;
            var step = 0;
            var fired = new List<(int step, string name)>();
            var messages = new List<Wc3EffectEvent>();
            player.EventFired += e => fired.Add((step, e.Name));
            player.gameObject.AddComponent<EventSink>().received = messages;
            player.PlayIndex(sequence);
            var steps = Steps(player.Data.sequences[sequence]);
            for (step = 0; step < steps; step++)
            {
                player.Advance(Step);
                yield return null;
            }
            var got = fired.GroupBy(f => f).Select(g => $"{g.Key.step} {g.Key.name} x{g.Count()}").OrderBy(x => x).ToList();
            var want = expected.Select(e => $"{e.step} {e.name} x{e.count}").OrderBy(x => x).ToList();
            CollectionAssert.AreEqual(want, got, "step, event, firings");
            Assert.AreEqual(fired.Count, messages.Count, "each firing also reaches OnWc3Event");
            Assert.IsFalse(fired.Any(f => f.name == "XYZxWhat"), "an unknown kind never fires");
            LogAssert.NoUnexpectedReceived();
        }

        class EventSink : MonoBehaviour
        {
            public List<Wc3EffectEvent> received;
            void OnWc3Event(Wc3EffectEvent e) => received.Add(e);
        }

        [Test]
        public void CrossedKeysCountAsTheViewerCounts()
        {
            var keys = new[] { 0, 500, 1000 };
            Assert.AreEqual(1, Wc3EffectPlayer.CrossedKeyCount(keys, -1, 17, 0, 1000), "the first step takes key 0");
            Assert.AreEqual(0, Wc3EffectPlayer.CrossedKeyCount(keys, 17, 33, 0, 1000));
            Assert.AreEqual(1, Wc3EffectPlayer.CrossedKeyCount(keys, 483, 500, 0, 1000), "a key at the cursor fires");
            Assert.AreEqual(0, Wc3EffectPlayer.CrossedKeyCount(keys, 500, 500, 0, 1000), "and only once");
            Assert.AreEqual(2, Wc3EffectPlayer.CrossedKeyCount(keys, 983, 0, 0, 1000), "a wrap: the tail, then the head");
            Assert.AreEqual(3, Wc3EffectPlayer.CrossedKeyCount(keys, -1, 1000, 0, 1000));
            Assert.AreEqual(0, Wc3EffectPlayer.CrossedKeyCount(keys, -1, 1000, 100, 400), "outside the window");
            Assert.AreEqual(0, Wc3EffectPlayer.CrossedKeyCount(Array.Empty<int>(), -1, 1000, 0, 1000));
            Assert.AreEqual(1000, Wc3EffectPlayer.WholeMs(1f));
            Assert.AreEqual(17, Wc3EffectPlayer.WholeMs(1f / 60));
        }

        [UnityTest]
        public IEnumerator SpnModelsLiveOneSequence()
        {
            var player = Spawn(Fx);
            player.autoStand = false;
            var spawned = new List<(Wc3EffectPlayer model, float born, float life)>();
            var clock = 0f;
            player.EventFired += e =>
            {
                if (e.Kind != "SPN")
                    return;
                if (e.Name == "SPNxNope")
                {
                    Assert.IsNull(e.Spawned, "SPNxNope has no row in SpawnData.slk: a signal, no model");
                    return;
                }
                Assert.AreEqual("SPNxEBlood", e.Name);
                Assert.IsNotNull(e.Spawned);
                var first = e.Spawned.Data.sequences.FirstOrDefault();
                spawned.Add((e.Spawned, clock, first != null && first.length > 0 ? first.length : 1));
            };
            player.Play("Stand");
            for (var k = 0; k < 240; k++)
            {
                clock += Step;
                player.Advance(Step);
                yield return null;
                foreach (var (model, born, life) in spawned)
                {
                    var age = clock - born;
                    if (age < life - 1.5f * Step)
                        Assert.IsTrue(model != null, $"{age:F3} s old, its sequence {life:F3} s: gone too soon");
                    else if (age > life + 1.5f * Step)
                        Assert.IsTrue(model == null, $"{age:F3} s old, its sequence {life:F3} s: still here");
                }
                foreach (var s in player.SpawnedModels)
                {
                    Assert.AreEqual(1, s.Depth);
                    Assert.AreSame(player, s.Root);
                    Assert.IsTrue(s.Driven);
                    Assert.AreEqual(Vector3.one, s.transform.localScale);
                }
            }
            Assert.IsNotEmpty(spawned, "Stand fires SPNxEBlood");
            var alive = spawned.Where(s => s.model != null).Select(s => s.model).ToList();
            Assert.IsNotEmpty(alive);
            Object.Destroy(player.gameObject);
            yield return null;
            Assert.IsTrue(alive.All(m => m == null), "the SPN models go with their owner");
        }

        [UnityTest]
        public IEnumerator SoundFiresOncePerStep()
        {
            var player = Spawn(Fx);
            player.autoStand = false;
            var perStep = new List<int>();
            var count = 0;
            player.EventFired += e =>
            {
                if (e.Kind == "SND")
                    ++count;
            };
            player.Play("Stand");
            for (var k = 0; k < 120; k++)
            {
                count = 0;
                // Two keys a step apart can fall in one long step: the sound still plays once.
                player.Advance(Step * 6);
                perStep.Add(count);
                yield return null;
            }
            Assert.IsTrue(perStep.All(n => n <= 1), "an SND fires at most once a step");
            Assert.IsTrue(perStep.Any(n => n == 1), "and does fire");
        }
    }
}
#endif
