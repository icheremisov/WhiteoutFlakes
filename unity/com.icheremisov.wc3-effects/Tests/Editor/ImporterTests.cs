using System;
using System.IO;
using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Wc3Effects.Tests
{
    public class ImporterTests
    {
        [Test]
        public void SchemaVersionIsRead()
        {
            Assert.AreEqual(0, Wc3Effects.Editor.Wc3EffectJson.Parse("{}").schemaVersion);
            Assert.AreEqual(2, Wc3Effects.Editor.Wc3EffectJson.Parse("{\"schemaVersion\": 2}").schemaVersion);
            Assert.Greater(2, Wc3Effects.Editor.Wc3EffectJson.SupportedSchema);
        }

        const string Fixtures = "Assets/Wc3Fixtures";
        const float Eps = 1e-5f;

        // Only the fields the tests read; JsonUtility skips the rest.
        [Serializable]
        class PromotedDto
        {
            public string gxAlpha, srcBlend, dstBlend, zTest, cull;
            public bool zWrite;
        }

        [Serializable]
        class LayerDto
        {
            public string gxAlpha, srcBlend, dstBlend, zTest, cull;
            public bool zWrite, promotable;
            public PromotedDto promoted;
        }

        [Serializable]
        class SequenceDto
        {
            public string name;
        }

        [Serializable]
        class FxDto
        {
            public float unitScale;
            public LayerDto[] layers;
            public SequenceDto[] sequences;
            public SequenceDto[] globalSequences;
        }

        [Serializable]
        class NodeWorldDto
        {
            public int seq;
            public float time;
            public string node;
            public float[] t;
        }

        [Serializable]
        class ExpectedDto
        {
            public NodeWorldDto[] nodeWorld;
        }

        string tmp;

        [TearDown]
        public void TearDown()
        {
            if (tmp != null)
                AssetDatabase.DeleteAsset(tmp);
            tmp = null;
        }

        static string FxPath(string dir, string name) => $"{dir}/{name}/{name}.wc3fx";

        static GameObject Import(string dir, string name)
        {
            var fbx = $"{dir}/{name}/{name}.fbx";
            AssetDatabase.ImportAsset(fbx, ImportAssetOptions.ForceSynchronousImport);
            AssetDatabase.ImportAsset(FxPath(dir, name), ImportAssetOptions.ForceSynchronousImport);
            var prefab = AssetDatabase.LoadMainAssetAtPath(FxPath(dir, name)) as GameObject;
            Assert.IsNotNull(prefab, $"{name}.wc3fx imported no prefab");
            return prefab;
        }

        static T ReadJson<T>(string path) => JsonUtility.FromJson<T>(File.ReadAllText(path));

        // A copy of a fixture folder (without .meta) under a fresh temp folder in Assets/.
        string CopyFixture(string name)
        {
            tmp = "Assets/Wc3Tmp_" + Guid.NewGuid().ToString("N").Substring(0, 8);
            var src = Path.Combine(Fixtures, name);
            foreach (var file in Directory.GetFiles(src, "*", SearchOption.AllDirectories))
            {
                if (file.EndsWith(".meta", StringComparison.Ordinal))
                    continue;
                var dst = Path.Combine(tmp, name, Path.GetRelativePath(src, file));
                Directory.CreateDirectory(Path.GetDirectoryName(dst));
                File.Copy(file, dst);
            }
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
            return tmp;
        }

        static Transform Find(Transform root, string name) =>
            root.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name == name);

        static void ExpectBlend(Material actual, string gxAlpha, string src, string dst, string what)
        {
            var reference = new Material(Shader.Find(Wc3LayerKeys.ShaderName));
            try
            {
                Wc3LayerKeys.ApplyMode(reference, Enum.Parse<Wc3GxAlpha>(gxAlpha), Enum.Parse<BlendMode>(src),
                    Enum.Parse<BlendMode>(dst));
                Assert.AreEqual(reference.GetFloat(Wc3LayerKeys.SrcBlend), actual.GetFloat(Wc3LayerKeys.SrcBlend),
                    $"{what} _SrcBlend");
                Assert.AreEqual(reference.GetFloat(Wc3LayerKeys.DstBlend), actual.GetFloat(Wc3LayerKeys.DstBlend),
                    $"{what} _DstBlend");
            }
            finally
            {
                Object.DestroyImmediate(reference);
            }
        }

        static void ExpectDepth(Material m, bool zWrite, string zTest, string cull, string what)
        {
            Assert.AreEqual(zWrite ? 1f : 0f, m.GetFloat(Wc3LayerKeys.ZWrite), $"{what} _ZWrite");
            Assert.AreEqual((float)Enum.Parse<CompareFunction>(zTest), m.GetFloat(Wc3LayerKeys.ZTest), $"{what} _ZTest");
            Assert.AreEqual((float)Enum.Parse<CullMode>(cull), m.GetFloat(Wc3LayerKeys.Cull), $"{what} _Cull");
        }

        [Test]
        public void PrefabStructure()
        {
            var prefab = Import(Fixtures, "LayeredEffect");
            var path = FxPath(Fixtures, "LayeredEffect");
            var fx = ReadJson<FxDto>(path);

            var renderers = prefab.GetComponentsInChildren<Renderer>(true);
            Assert.AreEqual(fx.layers.Length, renderers.Length, "one Renderer per layer");

            var data = AssetDatabase.LoadAllAssetsAtPath(path).OfType<Wc3EffectData>().SingleOrDefault();
            Assert.IsNotNull(data, "Wc3EffectData sub-asset");
            Assert.AreEqual(fx.layers.Length, data.layers.Length);

            for (var j = 0; j < fx.layers.Length; ++j)
            {
                var layer = fx.layers[j];
                var renderer = renderers.SingleOrDefault(r => r.name.StartsWith($"L{j}_", StringComparison.Ordinal));
                Assert.IsNotNull(renderer, $"renderer of layer {j}");
                var m = renderer.sharedMaterial;
                Assert.IsNotNull(m, $"layer {j} material");
                Assert.AreEqual(Wc3LayerKeys.ShaderName, m.shader.name, $"layer {j} shader");
                Assert.AreSame(m, data.layers[j].material, $"layer {j} data material");
                Assert.AreSame(renderer.transform, prefab.transform.Find(data.layers[j].rendererPath),
                    $"layer {j} renderer path");
                ExpectBlend(m, layer.gxAlpha, layer.srcBlend, layer.dstBlend, $"layer {j}");
                ExpectDepth(m, layer.zWrite, layer.zTest, layer.cull, $"layer {j}");
                Assert.IsFalse(m.IsKeywordEnabled(Wc3LayerKeys.Replaceable), $"layer {j} never REPLACEABLE");

                if (!layer.promotable)
                {
                    Assert.IsNull(data.layers[j].promoted, $"layer {j} has no promoted variant");
                    continue;
                }
                var p = data.layers[j].promoted;
                Assert.IsNotNull(p, $"layer {j} promoted variant");
                Assert.AreEqual(Wc3LayerKeys.ShaderName, p.shader.name);
                Assert.IsTrue(AssetDatabase.IsSubAsset(p), $"layer {j} promoted is a sub-asset");
                ExpectBlend(p, layer.promoted.gxAlpha, layer.promoted.srcBlend, layer.promoted.dstBlend,
                    $"layer {j} promoted");
                ExpectDepth(p, layer.promoted.zWrite, layer.promoted.zTest, layer.promoted.cull, $"layer {j} promoted");
            }

            var expectedClips = fx.sequences.Select(s => s.name).Concat(fx.globalSequences.Select(s => s.name));
            var clips = AssetDatabase.LoadAllAssetsAtPath(path).OfType<AnimationClip>().Select(c => c.name);
            CollectionAssert.AreEquivalent(expectedClips, clips);
            CollectionAssert.AreEqual(fx.sequences.Select(s => s.name), data.sequences.Select(s => s.name));
            Assert.IsNotNull(prefab.GetComponent<Wc3EffectPlayer>(), "Wc3EffectPlayer on the root");
        }

        [Test]
        public void BindPoseWorldPositions()
        {
            var prefab = Import(Fixtures, "HierarchyEffect");
            var expected = ReadJson<ExpectedDto>($"{Fixtures}/HierarchyEffect/expected.json");
            var bind = expected.nodeWorld.Where(n => n.seq == 0 && n.time == 0).ToArray();
            Assert.IsNotEmpty(bind);

            var instance = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
            try
            {
                foreach (var n in bind)
                {
                    var node = Find(instance.transform, n.node);
                    Assert.IsNotNull(node, $"node {n.node}");
                    var want = new Vector3(n.t[0], n.t[1], n.t[2]);
                    var got = node.position;
                    for (var c = 0; c < 3; ++c)
                        Assert.AreEqual(want[c], got[c], Eps, $"{n.node} world position {got} vs {want}");
                }

                var glow = Find(instance.transform, "Glow").GetComponent<Wc3Billboard>();
                Assert.IsNotNull(glow);
                Assert.AreEqual(Wc3BillboardMode.Full, glow.mode);
                Assert.AreEqual(Wc3BillboardMode.LockZ, Find(instance.transform, "Spin").GetComponent<Wc3Billboard>().mode);
                Assert.IsNull(Find(instance.transform, "Arm").GetComponent<Wc3Billboard>());
            }
            finally
            {
                Object.DestroyImmediate(instance);
            }
        }

        [Test]
        public void ReexportReimports()
        {
            var dir = CopyFixture("HierarchyEffect");
            var path = FxPath(dir, "HierarchyEffect");
            var before = Find(Import(dir, "HierarchyEffect").transform, "Base").localPosition;
            Assert.Greater(before.magnitude, 0f);

            var text = File.ReadAllText(path);
            const string scale = "\"unitScale\":0.0078125";
            StringAssert.Contains(scale, text);
            File.WriteAllText(path, text.Replace(scale, "\"unitScale\":0.015625"));
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);

            var prefab = AssetDatabase.LoadMainAssetAtPath(path) as GameObject;
            Assert.IsNotNull(prefab);
            var after = Find(prefab.transform, "Base").localPosition;
            for (var c = 0; c < 3; ++c)
                Assert.AreEqual(before[c] * 2, after[c], Eps, $"Base after rescale {after} vs {before}");
            var data = AssetDatabase.LoadAllAssetsAtPath(path).OfType<Wc3EffectData>().Single();
            Assert.AreEqual(0.015625f, data.unitScale);
        }

        [Test]
        public void MissingTextureFallsBackWithWarning()
        {
            var dir = CopyFixture("QuadEffect");
            AssetDatabase.DeleteAsset($"{dir}/QuadEffect/Textures/Quad.png");
            var path = FxPath(dir, "QuadEffect");
            var prefab = Import(dir, "QuadEffect");

            var renderer = prefab.GetComponentsInChildren<Renderer>(true).SingleOrDefault();
            Assert.IsNotNull(renderer, "the layer keeps its Renderer");
            Assert.IsNotNull(renderer.sharedMaterial.GetTexture(Wc3LayerKeys.MainTex), "fallback texture");

            var log = AssetImporter.GetImportLog(path);
            Assert.IsNotNull(log, "import log");
            var warnings = log.logEntries.Where(e => (e.flags & ImportLogFlags.Warning) != 0).Select(e => e.message)
                .ToList();
            Assert.IsTrue(warnings.Any(w => w.Contains("Quad.png")),
                "warning names the missing PNG; got:\n" + string.Join("\n", warnings));
        }
    }
}
