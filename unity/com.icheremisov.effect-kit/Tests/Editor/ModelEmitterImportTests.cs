using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using EffectKit.Editor;

namespace EffectKit.Tests
{
    // Stage 4: the .effect.json "modelEmitters" and "events" (schema 5), and what the import builds of them.
    public class ModelEmitterImportTests
    {
        const string Fixtures = "Assets/EffectFixtures";
        const string Doc = @"{""schemaVersion"": 5,
            ""modelEmitters"": [{""name"": ""Spit"", ""node"": ""Spit"", ""model"": ""Effects\\Child.mdx"",
                ""child"": ""children/Child/Child.effect.json"", ""lifeSpan"": 0.75,
                ""sequences"": [{""rate"": [[0, 12, 0, 0]], ""visible"": [[0, 1, ""inf"", ""inf""]]}],
                ""globalSequences"": [{}, {""gravity"": [[0, 0.5, 0, 0], [1, 1, 0, 0]]}]},
                {""name"": ""Mute"", ""node"": ""Mute"", ""model"": """", ""lifeSpan"": 1,
                ""sequences"": [{}], ""globalSequences"": []}],
            ""events"": [{""name"": ""SPNxEBlood"", ""kind"": ""SPN"", ""id"": ""EBlood"", ""node"": ""SPNxEBlood"",
                ""global"": -1, ""sequences"": [[0, 567, 1000], []], ""globalKeys"": [],
                ""model"": ""Objects\\Spawnmodels\\Blood\\Blood.mdl"", ""child"": ""children/Blood/Blood.effect.json""},
                {""name"": ""SPLxBlot"", ""kind"": ""SPL"", ""id"": ""Blot"", ""node"": ""SPLxBlot"",
                ""global"": 0, ""sequences"": [], ""globalKeys"": [250]}]}";

        [Test]
        public void ModelEmitterAndEventsAreRead()
        {
            Assert.AreEqual(5, EffectJson.SupportedSchema);
            var fx = EffectJson.Parse(Doc);
            Assert.AreEqual(2, fx.modelEmitters.Count);
            var spit = fx.modelEmitters[0];
            Assert.AreEqual("Spit", spit.name);
            Assert.AreEqual("Effects\\Child.mdx", spit.model);
            Assert.AreEqual("children/Child/Child.effect.json", spit.child);
            Assert.AreEqual(0.75f, spit.lifeSpan, 1e-6f);
            Assert.AreEqual(1, spit.sequences.Count);
            Assert.AreEqual(new Vector4(0, 12, 0, 0), spit.sequences[0].rate[0]);
            Assert.AreEqual(float.PositiveInfinity, spit.sequences[0].visible[0].z, "a stepped visibility");
            Assert.IsEmpty(spit.sequences[0].speed, "a curve the exporter left out");
            Assert.AreEqual(2, spit.globalSequences.Count);
            Assert.AreEqual(2, spit.globalSequences[1].gravity.Length);
            Assert.IsNull(fx.modelEmitters[1].child);
            Assert.AreEqual("", fx.modelEmitters[1].model);

            Assert.AreEqual(2, fx.events.Count);
            var spn = fx.events[0];
            Assert.AreEqual("SPN", spn.kind);
            Assert.AreEqual("EBlood", spn.id);
            Assert.AreEqual(-1, spn.global);
            Assert.AreEqual(2, spn.sequences.Count);
            CollectionAssert.AreEqual(new[] { 0, 567, 1000 }, spn.sequences[0]);
            Assert.IsEmpty(spn.sequences[1]);
            Assert.AreEqual("children/Blood/Blood.effect.json", spn.child);
            Assert.AreEqual(0, fx.events[1].global);
            CollectionAssert.AreEqual(new[] { 250 }, fx.events[1].globalKeys);
        }

        [Test]
        public void Parse_LegacyExport_MapsBothEmitterTypes()
        {
            var fx = EffectJson.Parse(@"{""schemaVersion"":4,
                ""emitters"":[{""template"":""PE2_Blend_Local_128""}], ""pe1"":[{""name"":""Drop""}]}");
            Assert.AreEqual("Sprite_Blend_Local_128", fx.spriteEmitters.Single().template);
            Assert.AreEqual("Drop", fx.modelEmitters.Single().name);
        }

        [Test]
        public void OlderSchemaIgnoresModelEmitterAndEvents()
        {
            var fx = EffectJson.Parse(Doc.Replace("\"schemaVersion\": 5", "\"schemaVersion\": 3"));
            Assert.IsEmpty(fx.modelEmitters);
            Assert.IsEmpty(fx.events);
        }

        [TestCase("Assets/Fx/Root", "children/K/K.effect.json", ExpectedResult = "Assets/Fx/Root/children/K/K.effect.json")]
        [TestCase("Assets/Fx/Root/children/A", "../K/K.effect.json", ExpectedResult = "Assets/Fx/Root/children/K/K.effect.json")]
        [TestCase("Assets/Fx", "./a\\b.effect.json", ExpectedResult = "Assets/Fx/a/b.effect.json")]
        public string ChildPathsResolveFromThePackage(string dir, string relative) =>
            EffectImporter.ProjectPath(dir, relative);

        static GameObject Load(string name)
        {
            var path = $"{Fixtures}/{name}/{name}.effect.json";
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
            var prefab = EffectImporter.Build(path);
            Assert.IsNotNull(prefab, $"{name}.effect.json has no prefab");
            return prefab;
        }

        static EffectData Data(string name) =>
            AssetDatabase.LoadAssetAtPath<EffectData>($"{Fixtures}/{name}/{name}_Config.asset");

        [Test]
        public void ModelEmitterEffectBuildsASpawnerPerModel()
        {
            var prefab = Load("ModelEmitterEffect");
            var data = Data("ModelEmitterEffect");
            Assert.AreEqual(3, data.modelEmitters.Length);
            var spawners = prefab.GetComponentsInChildren<ModelSpawner>(true);
            CollectionAssert.AreEquivalent(new[] { "Spit", "Drip" }, spawners.Select(s => s.Emitter.name),
                "Mute names no model and gets no spawner");
            foreach (var s in spawners)
            {
                Assert.AreSame(data, s.Data);
                Assert.AreEqual(s.Emitter.binding, s.name);
                Assert.AreEqual(Vector3.zero, s.transform.localPosition);
                Assert.IsNotNull(s.Emitter.child, $"{s.Emitter.name}: its child package's prefab");
                Assert.IsNotNull(s.Emitter.child.GetComponent<EffectPlayer>());
            }
            Assert.AreEqual("", data.modelEmitters.Single(e => e.name == "Mute").binding);
            Assert.AreEqual("ModelEmitterEffect_Child_Child", spawners.Single(s => s.Emitter.name == "Spit").Emitter.child.name);
            Assert.AreEqual("ModelEmitterEffect_Child_Drop", spawners.Single(s => s.Emitter.name == "Drip").Emitter.child.name, "an MDL child");
        }

        [Test]
        public void EventEffectReadsItsEvents()
        {
            var prefab = Load("EventEffect");
            var data = Data("EventEffect");
            CollectionAssert.AreEquivalent(
                new[] { "Spawn_01", "Sound_01", "Decal_01", "Footprint_01", "LargeDecal_01", "Disabled_01", "Spawn_02" },
                data.events.Select(e => e.name));
            var blood = data.events.Single(e => e.name == "Spawn_01");
            Assert.AreEqual(EffectEventType.Spawn, blood.Type);
            Assert.IsNotNull(blood.child, "SpawnData.slk named its model, exported as a child package");
            Assert.IsNotNull(prefab.GetComponent<EffectPlayer>().NodeAt(blood.nodeIndex), "the event's node");
            Assert.IsNull(data.events.Single(e => e.name == "Spawn_02").child, "an id SpawnData.slk does not have");
            Assert.AreEqual("unknown", data.events.Single(e => e.name == "Disabled_01").kind);
            Assert.AreEqual(0, data.events.Single(e => e.name == "Decal_01").global);
            foreach (var e in data.events.Where(e => e.global < 0))
                Assert.AreEqual(data.sequences.Length, e.sequences.Length, $"{e.name}: keys per sequence");
        }

        [Test]
        public void DeepChainImportsEveryLevel()
        {
            Load("ModelEmitterDeepEffect");
            for (var level = 1; level <= 4; ++level)
            {
                var path = $"{Fixtures}/ModelEmitterDeepEffect/ModelEmitterDeepEffect_Child_L{level}.prefab";
                var child = AssetDatabase.LoadMainAssetAtPath(path) as GameObject;
                Assert.IsNotNull(child, path);
                var spawner = child.GetComponentInChildren<ModelSpawner>(true);
                if (level < 4)
                    Assert.IsNotNull(spawner?.Emitter?.child, $"L{level} spawns L{level + 1}");
                else
                    Assert.IsNull(spawner, "L4 is a plain quad");
            }
        }
    }
}
