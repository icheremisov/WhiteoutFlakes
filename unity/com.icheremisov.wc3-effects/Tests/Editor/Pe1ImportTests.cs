using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using Wc3Effects.Editor;

namespace Wc3Effects.Tests
{
    // Stage 4: the .wc3fx "pe1" and "events" (schema 4), and what the import builds of them.
    public class Pe1ImportTests
    {
        const string Fixtures = "Assets/Wc3Fixtures";
        const string Doc = @"{""schemaVersion"": 4,
            ""pe1"": [{""name"": ""Spit"", ""node"": ""Spit"", ""model"": ""Effects\\Child.mdx"",
                ""child"": ""children/Child/Child.wc3fx"", ""lifeSpan"": 0.75,
                ""sequences"": [{""rate"": [[0, 12, 0, 0]], ""visible"": [[0, 1, ""inf"", ""inf""]]}],
                ""globalSequences"": [{}, {""gravity"": [[0, 0.5, 0, 0], [1, 1, 0, 0]]}]},
                {""name"": ""Mute"", ""node"": ""Mute"", ""model"": """", ""lifeSpan"": 1,
                ""sequences"": [{}], ""globalSequences"": []}],
            ""events"": [{""name"": ""SPNxEBlood"", ""kind"": ""SPN"", ""id"": ""EBlood"", ""node"": ""SPNxEBlood"",
                ""global"": -1, ""sequences"": [[0, 567, 1000], []], ""globalKeys"": [],
                ""model"": ""Objects\\Spawnmodels\\Blood\\Blood.mdl"", ""child"": ""children/Blood/Blood.wc3fx""},
                {""name"": ""SPLxBlot"", ""kind"": ""SPL"", ""id"": ""Blot"", ""node"": ""SPLxBlot"",
                ""global"": 0, ""sequences"": [], ""globalKeys"": [250]}]}";

        [Test]
        public void Pe1AndEventsAreRead()
        {
            Assert.AreEqual(4, Wc3EffectJson.SupportedSchema);
            var fx = Wc3EffectJson.Parse(Doc);
            Assert.AreEqual(2, fx.pe1.Count);
            var spit = fx.pe1[0];
            Assert.AreEqual("Spit", spit.name);
            Assert.AreEqual("Effects\\Child.mdx", spit.model);
            Assert.AreEqual("children/Child/Child.wc3fx", spit.child);
            Assert.AreEqual(0.75f, spit.lifeSpan, 1e-6f);
            Assert.AreEqual(1, spit.sequences.Count);
            Assert.AreEqual(new Vector4(0, 12, 0, 0), spit.sequences[0].rate[0]);
            Assert.AreEqual(float.PositiveInfinity, spit.sequences[0].visible[0].z, "a stepped visibility");
            Assert.IsEmpty(spit.sequences[0].speed, "a curve the exporter left out");
            Assert.AreEqual(2, spit.globalSequences.Count);
            Assert.AreEqual(2, spit.globalSequences[1].gravity.Length);
            Assert.IsNull(fx.pe1[1].child);
            Assert.AreEqual("", fx.pe1[1].model);

            Assert.AreEqual(2, fx.events.Count);
            var spn = fx.events[0];
            Assert.AreEqual("SPN", spn.kind);
            Assert.AreEqual("EBlood", spn.id);
            Assert.AreEqual(-1, spn.global);
            Assert.AreEqual(2, spn.sequences.Count);
            CollectionAssert.AreEqual(new[] { 0, 567, 1000 }, spn.sequences[0]);
            Assert.IsEmpty(spn.sequences[1]);
            Assert.AreEqual("children/Blood/Blood.wc3fx", spn.child);
            Assert.AreEqual(0, fx.events[1].global);
            CollectionAssert.AreEqual(new[] { 250 }, fx.events[1].globalKeys);
        }

        [Test]
        public void OlderSchemaIgnoresPe1AndEvents()
        {
            var fx = Wc3EffectJson.Parse(Doc.Replace("\"schemaVersion\": 4", "\"schemaVersion\": 3"));
            Assert.IsEmpty(fx.pe1);
            Assert.IsEmpty(fx.events);
        }

        [TestCase("Assets/Fx/Root", "children/K/K.wc3fx", ExpectedResult = "Assets/Fx/Root/children/K/K.wc3fx")]
        [TestCase("Assets/Fx/Root/children/A", "../K/K.wc3fx", ExpectedResult = "Assets/Fx/Root/children/K/K.wc3fx")]
        [TestCase("Assets/Fx", "./a\\b.wc3fx", ExpectedResult = "Assets/Fx/a/b.wc3fx")]
        public string ChildPathsResolveFromThePackage(string dir, string relative) =>
            Wc3EffectImporter.ProjectPath(dir, relative);

        static GameObject Load(string name)
        {
            var path = $"{Fixtures}/{name}/{name}.wc3fx";
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
            var prefab = AssetDatabase.LoadMainAssetAtPath(path) as GameObject;
            Assert.IsNotNull(prefab, $"{name}.wc3fx has no prefab");
            return prefab;
        }

        static Wc3EffectData Data(string name) =>
            AssetDatabase.LoadAllAssetsAtPath($"{Fixtures}/{name}/{name}.wc3fx").OfType<Wc3EffectData>().Single();

        [Test]
        public void Pe1EffectBuildsASpawnerPerModel()
        {
            var prefab = Load("Pe1Effect");
            var data = Data("Pe1Effect");
            Assert.AreEqual(3, data.pe1.Length);
            var spawners = prefab.GetComponentsInChildren<Wc3ModelSpawner>(true);
            CollectionAssert.AreEquivalent(new[] { "Spit", "Drip" }, spawners.Select(s => s.Emitter.name),
                "Mute names no model and gets no spawner");
            foreach (var s in spawners)
            {
                Assert.AreSame(data, s.Data);
                Assert.AreEqual(s.Emitter.path, AnimationUtility.CalculateTransformPath(s.transform, prefab.transform));
                Assert.AreEqual(Vector3.zero, s.transform.localPosition);
                Assert.IsNotNull(s.Emitter.child, $"{s.Emitter.name}: its child package's prefab");
                Assert.IsNotNull(s.Emitter.child.GetComponent<Wc3EffectPlayer>());
            }
            Assert.AreEqual("", data.pe1.Single(e => e.name == "Mute").path);
            Assert.AreEqual("Child", spawners.Single(s => s.Emitter.name == "Spit").Emitter.child.name);
            Assert.AreEqual("Drop", spawners.Single(s => s.Emitter.name == "Drip").Emitter.child.name, "an MDL child");
        }

        [Test]
        public void EventEffectReadsItsEvents()
        {
            var prefab = Load("EventEffect");
            var data = Data("EventEffect");
            CollectionAssert.AreEquivalent(
                new[] { "SPNxEBlood", "SNDxFoot", "SPLxBlot", "FPTxStep", "UBRxScar", "XYZxWhat", "SPNxNope" },
                data.events.Select(e => e.name));
            var blood = data.events.Single(e => e.name == "SPNxEBlood");
            Assert.AreEqual("SPN", blood.kind);
            Assert.IsNotNull(blood.child, "SpawnData.slk named its model, exported as a child package");
            Assert.IsNotNull(prefab.transform.Find(blood.path), "the event's node");
            Assert.IsNull(data.events.Single(e => e.name == "SPNxNope").child, "an id SpawnData.slk does not have");
            Assert.AreEqual("unknown", data.events.Single(e => e.name == "XYZxWhat").kind);
            Assert.AreEqual(0, data.events.Single(e => e.name == "SPLxBlot").global);
            foreach (var e in data.events.Where(e => e.global < 0))
                Assert.AreEqual(data.sequences.Length, e.sequences.Length, $"{e.name}: keys per sequence");
        }

        [Test]
        public void DeepChainImportsEveryLevel()
        {
            Load("Pe1DeepEffect");
            for (var level = 1; level <= 4; ++level)
            {
                var path = $"{Fixtures}/Pe1DeepEffect/children/L{level}/L{level}.wc3fx";
                var child = AssetDatabase.LoadMainAssetAtPath(path) as GameObject;
                Assert.IsNotNull(child, path);
                var spawner = child.GetComponentInChildren<Wc3ModelSpawner>(true);
                if (level < 4)
                    Assert.IsNotNull(spawner?.Emitter?.child, $"L{level} spawns L{level + 1}");
                else
                    Assert.IsNull(spawner, "L4 is a plain quad");
            }
        }
    }
}
