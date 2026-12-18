using System;
using System.IO;
using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.VFX;
using Wc3Effects.Editor;

namespace Wc3Effects.Tests
{
    // Stage 3: the .wc3fx "ribbons" (schema 3) and what the import builds of them.
    public class RibbonImportTests
    {
        const string Fixtures = "Assets/Wc3Fixtures";
        const string Name = "RibbonEffect";
        const string Doc = @"{""schemaVersion"": 3, ""ribbons"": [{
            ""name"": ""Trail"", ""node"": ""Trail"", ""mode"": ""Add"", ""shaderMode"": 1,
            ""template"": ""Ribbon_Add_128"", ""texture"": 0, ""priorityPlane"": 2, ""rows"": 2, ""cols"": 3,
            ""rate"": 30, ""lifeSpan"": 0.6, ""gravity"": 0.390625, ""tier"": 128,
            ""sequences"": [{""above"": [[0, 0.15625, 0, 0]], ""slot"": [[0, 0, ""inf"", ""inf""], [0.267, 4, ""inf"", ""inf""]]}],
            ""globalSequences"": [{}, {""alpha"": [[0, 0.1, 0, 0], [0.35, 1, 0, 0]]}]}]}";

        [Serializable]
        class RibbonDto
        {
            public string name, node, mode, template;
            public int shaderMode, rows, cols, priorityPlane, tier;
            public float rate, lifeSpan, gravity;
        }

        [Serializable]
        class FxDto
        {
            public int schemaVersion;
            public RibbonDto[] ribbons;
        }

        [Test]
        public void RibbonsAreRead()
        {
            var fx = Wc3EffectJson.Parse(Doc);
            Assert.AreEqual(1, fx.ribbons.Count);
            var r = fx.ribbons[0];
            Assert.AreEqual("Trail", r.name);
            Assert.AreEqual("Trail", r.node);
            Assert.AreEqual("Add", r.mode);
            Assert.AreEqual(1, r.shaderMode);
            Assert.AreEqual("Ribbon_Add_128", r.template);
            Assert.AreEqual(0, r.texture);
            Assert.AreEqual(2, r.priorityPlane);
            Assert.AreEqual(2, r.rows);
            Assert.AreEqual(3, r.cols);
            Assert.AreEqual(30f, r.rate);
            Assert.AreEqual(0.6f, r.lifeSpan, 1e-6f);
            Assert.AreEqual(0.390625f, r.gravity, 1e-6f);
            Assert.AreEqual(128, r.tier);
            Assert.AreEqual(1, r.sequences.Count);
            Assert.AreEqual(new Vector4(0, 0.15625f, 0, 0), r.sequences[0].above[0]);
            Assert.AreEqual(2, r.sequences[0].slot.Length);
            Assert.AreEqual(float.PositiveInfinity, r.sequences[0].slot[1].z, "a stepped slot");
            Assert.IsEmpty(r.sequences[0].below, "a curve the exporter left out");
            Assert.AreEqual(2, r.globalSequences.Count);
            Assert.IsEmpty(r.globalSequences[0].alpha);
            Assert.AreEqual(2, r.globalSequences[1].alpha.Length);
        }

        [Test]
        public void OlderSchemaIgnoresRibbons()
        {
            var fx = Wc3EffectJson.Parse(Doc.Replace("\"schemaVersion\": 3", "\"schemaVersion\": 2"));
            Assert.IsEmpty(fx.ribbons);
        }

        static string FxPath => $"{Fixtures}/{Name}/{Name}.wc3fx";

        static GameObject Import()
        {
            AssetDatabase.ImportAsset($"{Fixtures}/{Name}/{Name}.fbx", ImportAssetOptions.ForceSynchronousImport);
            AssetDatabase.ImportAsset(FxPath, ImportAssetOptions.ForceSynchronousImport);
            var prefab = AssetDatabase.LoadMainAssetAtPath(FxPath) as GameObject;
            Assert.IsNotNull(prefab, $"{Name}.wc3fx imported no prefab");
            return prefab;
        }

        [Test]
        public void RibbonsBecomeVisualEffects()
        {
            var prefab = Import();
            var fx = JsonUtility.FromJson<FxDto>(File.ReadAllText(FxPath));
            Assert.AreEqual(3, fx.schemaVersion);
            Assert.AreEqual(2, fx.ribbons.Length, "Trail and Wisp");
            var data = AssetDatabase.LoadAllAssetsAtPath(FxPath).OfType<Wc3EffectData>().Single();
            Assert.AreEqual(2, data.ribbons.Length);

            for (var i = 0; i < fx.ribbons.Length; ++i)
            {
                var r = fx.ribbons[i];
                var d = data.ribbons[i];
                var go = prefab.transform.Find(d.path);
                Assert.IsNotNull(go, $"{r.name} path {d.path}");
                Assert.AreEqual(r.node, go.parent.name, $"{r.name} hangs from its own node");
                Assert.AreEqual(Vector3.zero, go.localPosition, $"{r.name} sits at the node's origin");
                Assert.AreEqual(Quaternion.identity, go.localRotation, $"{r.name} takes the node's axes");

                var vfx = go.GetComponent<VisualEffect>();
                Assert.IsNotNull(vfx, r.name);
                Assert.AreEqual(r.template, vfx.visualEffectAsset.name, $"{r.name} template");
                StringAssert.StartsWith($"Ribbon_{r.mode}_", r.template);
                Assert.AreEqual(r.priorityPlane, go.GetComponent<VFXRenderer>().sortingOrder, $"{r.name} sortingOrder");
                // u runs along the strip, so the flip book is (rows, cols) (R17).
                Assert.AreEqual(new Vector2(r.rows, r.cols), vfx.GetVector2("Wc3FlipBook"), r.name);
                Assert.AreEqual(Mathf.Max(r.lifeSpan, 0.25f), vfx.GetFloat("Wc3Life"), 1e-6f, r.name);
                Assert.AreEqual(r.gravity, vfx.GetFloat("Wc3Gravity"), 1e-6f, r.name);
                Assert.AreEqual(data.gammaBackground, vfx.GetFloat("Wc3GammaB"), 1e-6f, r.name);
                Assert.IsNotNull(vfx.GetTexture("Wc3Texture"), $"{r.name} texture");

                var source = go.GetComponent<Wc3RibbonSource>();
                Assert.IsNotNull(source, r.name);
                Assert.AreSame(data, source.Data, r.name);
                Assert.AreEqual(i, source.Index, r.name);
                Assert.AreSame(d, source.Ribbon, r.name);

                Assert.AreEqual(r.rate, d.rate, r.name);
                Assert.AreEqual(r.lifeSpan, d.lifeSpan, r.name);
                Assert.AreEqual(r.tier, d.tier, r.name);
                Assert.AreEqual(data.sequences.Length, d.sequences.Length, $"{r.name}: a clip each");
                Assert.AreEqual(data.globalSequences.Length, d.globalSequences.Length, $"{r.name}: a global each");
            }

            // Wisp's alpha runs on global sequence 0; Trail's slot steps over Stand.
            var wisp = data.ribbons.Single(r => r.name == "Wisp");
            Assert.Greater(wisp.globalSequences[0].alpha.length, 1);
            var trail = data.ribbons.Single(r => r.name == "Trail");
            var stand = Array.FindIndex(data.sequences, s => s.name == "Stand");
            Assert.GreaterOrEqual(stand, 0);
            var slot = trail.sequences[stand].slot;
            Assert.Greater(slot.length, 1, "the slot is keyed over Stand");
            Assert.AreEqual(float.PositiveInfinity, slot.keys[0].outTangent, "a stepped slot");
        }

        [Test]
        public void MissingRibbonTemplateWarns()
        {
            var tmp = "Assets/Wc3Tmp_" + Guid.NewGuid().ToString("N").Substring(0, 8);
            try
            {
                var src = Path.Combine(Fixtures, Name);
                foreach (var file in Directory.GetFiles(src, "*", SearchOption.AllDirectories))
                {
                    if (file.EndsWith(".meta", StringComparison.Ordinal))
                        continue;
                    var dst = Path.Combine(tmp, Name, Path.GetRelativePath(src, file));
                    Directory.CreateDirectory(Path.GetDirectoryName(dst));
                    File.Copy(file, dst);
                }
                var path = $"{tmp}/{Name}/{Name}.wc3fx";
                var text = File.ReadAllText(path);
                var fx = JsonUtility.FromJson<FxDto>(text);
                var template = fx.ribbons[0].template;
                File.WriteAllText(path, text.Replace(template, "Ribbon_Nope_128"));
                AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
                AssetDatabase.ImportAsset($"{tmp}/{Name}/{Name}.fbx", ImportAssetOptions.ForceSynchronousImport);
                AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
                var prefab = AssetDatabase.LoadMainAssetAtPath(path) as GameObject;
                Assert.IsNotNull(prefab);

                var data = AssetDatabase.LoadAllAssetsAtPath(path).OfType<Wc3EffectData>().Single();
                Assert.AreEqual(2, data.ribbons.Length, "its data stays");
                var go = prefab.transform.Find(data.ribbons[0].path);
                Assert.IsNotNull(go);
                Assert.IsNull(go.GetComponent<VisualEffect>());
                Assert.IsNotNull(go.GetComponent<Wc3RibbonSource>());
                var warnings = AssetImporter.GetImportLog(path).logEntries
                    .Where(e => (e.flags & UnityEditor.AssetImporters.ImportLogFlags.Warning) != 0)
                    .Select(e => e.message).ToList();
                Assert.IsTrue(warnings.Any(w => w.Contains("Ribbon_Nope_128")),
                    "warning names the template; got:\n" + string.Join("\n", warnings));
            }
            finally
            {
                AssetDatabase.DeleteAsset(tmp);
            }
        }
    }
}
