using System;
using System.IO;
using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.VFX;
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
            Assert.AreEqual(4, Wc3Effects.Editor.Wc3EffectJson.SupportedSchema);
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
        class TrsDto
        {
            public float[] t, r, s;
        }

        [Serializable]
        class EmitterDto
        {
            public string name, node, template;
            public bool headOn, tailOn, xyQuad, squirt;
            public int rows, cols, priorityPlane;
            public float lifeSpan, tailLength, longitude, midTime;
            public float[] size, headLife, headDecay, tailLife, tailDecay;
            public TrsDto local;
        }

        [Serializable]
        class FxDto
        {
            public EmitterDto[] emitters;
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
            public float[] t, r;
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

        static VisualEffect[] Effects(GameObject root) => root.GetComponentsInChildren<VisualEffect>(true);

        static Vector3 V3(float[] v) => new(v[0], v[1], v[2]);

        // The emitter's GameObject: a direct child of its node, which may share its name.
        static Transform EmitterOf(Transform root, Wc3EffectData.Emitter e) => root.Find(e.path);

        [Test]
        public void EmittersBecomeVisualEffects()
        {
            var prefab = Import(Fixtures, "Pe2BlendEffect");
            var path = FxPath(Fixtures, "Pe2BlendEffect");
            var fx = ReadJson<FxDto>(path);
            Assert.AreEqual(5, fx.emitters.Length);
            Assert.AreEqual(5, Effects(prefab).Length, "one VisualEffect per emitter");
            var data = AssetDatabase.LoadAllAssetsAtPath(path).OfType<Wc3EffectData>().Single();
            Assert.AreEqual(5, data.emitters.Length);
            var background = data.gammaBackground;

            // Sequence 0 of the first emitter, as written: rate 10, speed 0.9375, visible 1 (a step).
            var live = data.emitters[0].sequences[0];
            AssertKeys(live.rate, new[] { new Vector4(0, 10, 0, 0) }, "rate");
            AssertKeys(live.speed, new[] { new Vector4(0, 0.9375f, 0, 0) }, "speed");
            AssertKeys(live.visible, new[] { new Vector4(0, 1, float.PositiveInfinity, float.PositiveInfinity) }, "visible");

            for (var i = 0; i < fx.emitters.Length; ++i)
            {
                var e = fx.emitters[i];
                var go = EmitterOf(prefab.transform, data.emitters[i]);
                Assert.IsNotNull(go, $"{e.name} path");
                Assert.AreEqual(e.name, go.name);
                Assert.AreEqual(e.node, go.parent.name, $"{e.name} hangs from its node");
                var vfx = go.GetComponent<VisualEffect>();
                Assert.IsNotNull(vfx, e.name);
                Assert.AreEqual(e.template, vfx.visualEffectAsset.name, $"{e.name} template");
                Assert.AreEqual(e.priorityPlane, go.GetComponent<VFXRenderer>().sortingOrder, $"{e.name} sortingOrder");

                Assert.AreEqual(new Vector2(e.cols, e.rows), vfx.GetVector2("Wc3FlipBook"), e.name);
                if (i == 0)
                {
                    // The first emitter's colours, as the exporter wrote them.
                    var want = new[]
                    {
                        new Vector4(1f, 0.498039216f, 0.247058824f, 0f),
                        new Vector4(0.298039198f, 0.709803939f, 0.898039222f, 1f),
                        new Vector4(0.0980392173f, 0.200000003f, 0.329411775f, 0.250980407f),
                    };
                    for (var k = 0; k < 3; ++k)
                        for (var c = 0; c < 4; ++c)
                            Assert.AreEqual(want[k][c], vfx.GetVector4($"Wc3Color{k}")[c], 1e-6f,
                                $"{e.name} Wc3Color{k}[{c}]");
                }
                // Every emitter's colours reach its own VisualEffect, not a neighbour's.
                var colors = new[] { data.emitters[i].color0, data.emitters[i].color1, data.emitters[i].color2 };
                for (var k = 0; k < 3; ++k)
                    Assert.AreEqual(colors[k], vfx.GetVector4($"Wc3Color{k}"), $"{e.name} Wc3Color{k} vs data");
                Assert.AreEqual(background, vfx.GetFloat("Wc3GammaB"), Eps, e.name + " Wc3GammaB");
                Assert.AreEqual(fx.unitScale, vfx.GetFloat("Wc3UnitScale"), 1e-9f, e.name + " Wc3UnitScale");
                Assert.AreEqual(!e.squirt, vfx.GetBool("Wc3AgeJitter"), e.name + " Wc3AgeJitter");
                Assert.AreEqual(e.squirt, data.emitters[i].squirt, e.name + " squirt");
                Assert.AreEqual(e.lifeSpan, data.emitters[i].lifeSpan, Eps, e.name + " data lifeSpan");
                Assert.AreEqual(V3(e.size), vfx.GetVector3("Wc3Size"), e.name + " size");
                Assert.AreEqual(V3(e.headLife), vfx.GetVector3("Wc3HeadLife"), e.name);
                Assert.AreEqual(V3(e.headDecay), vfx.GetVector3("Wc3HeadDecay"), e.name);
                Assert.AreEqual(V3(e.tailLife), vfx.GetVector3("Wc3TailLife"), e.name);
                Assert.AreEqual(V3(e.tailDecay), vfx.GetVector3("Wc3TailDecay"), e.name);
                Assert.AreEqual(e.midTime, vfx.GetFloat("Wc3MidTime"), Eps, e.name);
                Assert.AreEqual(e.lifeSpan, vfx.GetFloat("Wc3LifeSpan"), Eps, e.name);
                Assert.AreEqual(e.tailLength, vfx.GetFloat("Wc3TailLength"), Eps, e.name);
                Assert.AreEqual(e.longitude, vfx.GetFloat("Wc3Longitude"), Eps, e.name);
                Assert.AreEqual(e.headOn, vfx.GetBool("Wc3HeadOn"), e.name);
                Assert.AreEqual(e.tailOn, vfx.GetBool("Wc3TailOn"), e.name);
                Assert.AreEqual(e.xyQuad, vfx.GetBool("Wc3XYQuad"), e.name);
                Assert.AreEqual("Quad", vfx.GetTexture("Wc3Texture")?.name, e.name + " texture is the layers' PNG");

                var binder = go.GetComponent<Wc3EmitterBinder>();
                Assert.IsNotNull(binder, e.name);
                Assert.AreSame(data, binder.Data);
                Assert.AreEqual(i, binder.Index);
                Assert.AreEqual(3, data.emitters[i].sequences.Length, "one param set per sequence");
                Assert.AreEqual(0, data.emitters[i].globalSequences.Length);
                Assert.Greater(data.emitters[i].sequences[0].rate.length, 0);
                Assert.Greater(data.emitters[i].sequences[0].visible.length, 0);
            }
        }

        // [time, value, inTangent, outTangent] per key; an infinite tangent is a step.
        static void AssertKeys(AnimationCurve curve, Vector4[] want, string what)
        {
            Assert.AreEqual(want.Length, curve.length, what + " key count");
            for (var k = 0; k < want.Length; ++k)
            {
                var key = curve[k];
                Assert.AreEqual(want[k].x, key.time, Eps, $"{what}[{k}] time");
                Assert.AreEqual(want[k].y, key.value, Eps, $"{what}[{k}] value");
                if (float.IsInfinity(want[k].z))
                    Assert.IsTrue(float.IsPositiveInfinity(key.inTangent), $"{what}[{k}] inTangent");
                else
                    Assert.AreEqual(want[k].z, key.inTangent, 1e-3f, $"{what}[{k}] inTangent");
                if (float.IsInfinity(want[k].w))
                    Assert.IsTrue(float.IsPositiveInfinity(key.outTangent), $"{what}[{k}] outTangent");
                else
                    Assert.AreEqual(want[k].w, key.outTangent, 1e-3f, $"{what}[{k}] outTangent");
            }
        }

        static Matrix4x4 LocalTrs(TrsDto l) =>
            Matrix4x4.TRS(V3(l.t), new Quaternion(l.r[0], l.r[1], l.r[2], l.r[3]), V3(l.s));

        static void AssertMatrix(Matrix4x4 want, Matrix4x4 got, string what)
        {
            for (var r = 0; r < 4; ++r)
                for (var c = 0; c < 4; ++c)
                    Assert.AreEqual(want[r, c], got[r, c], Eps, $"{what} [{r},{c}]\nwant {want}\ngot {got}");
        }

        // The emitter's world matrix is its node's world matrix times TRS(local), whatever the node does.
        [Test]
        public void EmitterLocalTransform()
        {
            var prefab = Import(Fixtures, "Pe2BlendEffect");
            var path = FxPath(Fixtures, "Pe2BlendEffect");
            var fx = ReadJson<FxDto>(path);
            var expected = ReadJson<ExpectedDto>($"{Fixtures}/Pe2BlendEffect/expected.json");
            var data = AssetDatabase.LoadAllAssetsAtPath(path).OfType<Wc3EffectData>().Single();
            var instance = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
            try
            {
                for (var i = 0; i < fx.emitters.Length; ++i)
                {
                    var e = fx.emitters[i];
                    var n = expected.nodeWorld.Single(w => w.seq == 0 && w.time == 0 && w.node == e.node);
                    var nodeWorld = Matrix4x4.TRS(V3(n.t), new Quaternion(n.r[0], n.r[1], n.r[2], n.r[3]), Vector3.one);
                    var go = EmitterOf(instance.transform, data.emitters[i]);
                    AssertMatrix(nodeWorld * LocalTrs(e.local), go.localToWorldMatrix, e.name + " in the bind pose");
                }
            }
            finally
            {
                Object.DestroyImmediate(instance);
            }
        }

        [Test]
        public void EmitterLocalTransformFollowsARotatedScaledNode()
        {
            var dir = CopyFixture("Pe2BlendEffect");
            var path = FxPath(dir, "Pe2BlendEffect");
            var text = File.ReadAllText(path);
            var patched = System.Text.RegularExpressions.Regex.Replace(text,
                "\"local\":\\{\"t\":\\[0,0,0\\],(\"r\":\\[[^\\]]*\\]),\"s\":\\[1,1,1\\]\\}",
                "\"local\":{\"t\":[1,2,3],$1,\"s\":[2,1,0.5]}", System.Text.RegularExpressions.RegexOptions.None);
            Assert.AreNotEqual(text, patched, "the first emitter's local was patched");
            File.WriteAllText(path, patched);
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);

            var prefab = Import(dir, "Pe2BlendEffect");
            var fx = ReadJson<FxDto>(path);
            var data = AssetDatabase.LoadAllAssetsAtPath(path).OfType<Wc3EffectData>().Single();
            Assert.AreEqual(1f, fx.emitters[0].local.t[0]);
            var instance = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
            try
            {
                var go = EmitterOf(instance.transform, data.emitters[0]);
                var node = go.parent;
                node.rotation = Quaternion.Euler(10, 40, 70);
                node.localScale = Vector3.one * 1.5f;
                node.position = new Vector3(0.3f, -0.2f, 0.7f);
                AssertMatrix(node.localToWorldMatrix * LocalTrs(fx.emitters[0].local), go.localToWorldMatrix,
                    "emitter under a rotated, scaled node");
            }
            finally
            {
                Object.DestroyImmediate(instance);
            }
        }

        [Test]
        public void GlobalSequenceCurvesKeepTheirIndex()
        {
            var prefab = Import(Fixtures, "Pe2GlobalVisibilityEffect");
            var path = FxPath(Fixtures, "Pe2GlobalVisibilityEffect");
            var data = AssetDatabase.LoadAllAssetsAtPath(path).OfType<Wc3EffectData>().Single();
            Assert.AreEqual(2, data.globalSequences.Length);
            var inf = float.PositiveInfinity;
            var names = data.emitters.Select(e => e.name).ToArray();
            var blink = data.emitters[Array.IndexOf(names, "Blink")];
            var flicker = data.emitters[Array.IndexOf(names, "Flicker")];
            Assert.AreEqual(2, blink.globalSequences.Length);
            AssertKeys(blink.globalSequences[0].visible,
                new[] { new Vector4(0, 1, inf, inf), new Vector4(0.25f, 0, inf, inf), new Vector4(0.5f, 1, inf, inf) },
                "Blink GS0 visible");
            Assert.AreEqual(0, blink.globalSequences[1].visible.length, "Blink has nothing on GS1");
            AssertKeys(flicker.globalSequences[1].visible,
                new[] { new Vector4(0, 1, inf, inf), new Vector4(0.2f, 0, inf, inf), new Vector4(0.3f, 1, inf, inf) },
                "Flicker GS1 visible");
            Assert.AreEqual(0, flicker.globalSequences[0].visible.length, "Flicker has nothing on GS0");
            Assert.AreEqual(3, blink.sequences.Length, "per-sequence curves stay beside them");

            var animated = Import(Fixtures, "Pe2AnimatedEffect");
            var adata = AssetDatabase.LoadAllAssetsAtPath(FxPath(Fixtures, "Pe2AnimatedEffect"))
                .OfType<Wc3EffectData>().Single();
            var drift = adata.emitters.Single(e => e.name == "Drift");
            AssertKeys(drift.globalSequences[0].rate, new[]
            {
                new Vector4(0, 5, 42.857143f, 42.857143f),
                new Vector4(0.35f, 20, 42.857143f, -42.857143f),
                new Vector4(0.7f, 5, -42.857143f, -42.857143f),
            }, "Drift GS0 rate");
            Assert.IsNotNull(animated);
        }

        [Test]
        public void SquirtIsKept()
        {
            Import(Fixtures, "Pe2SquirtEffect");
            var data = AssetDatabase.LoadAllAssetsAtPath(FxPath(Fixtures, "Pe2SquirtEffect"))
                .OfType<Wc3EffectData>().Single();
            Assert.IsTrue(data.emitters.Single().squirt);
            Assert.AreEqual(1.2f, data.emitters.Single().lifeSpan, Eps);
        }

        [Test]
        public void SameNamedEmittersOnOneNodeStayApart()
        {
            var dir = CopyFixture("Pe2BlendEffect");
            var path = FxPath(dir, "Pe2BlendEffect");
            var text = File.ReadAllText(path);
            const string second = "\"name\":\"Additive\",\"node\":\"Additive\"";
            StringAssert.Contains(second, text);
            File.WriteAllText(path, text.Replace(second, "\"name\":\"Blend\",\"node\":\"Blend\""));
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
            var prefab = Import(dir, "Pe2BlendEffect");
            var data = AssetDatabase.LoadAllAssetsAtPath(path).OfType<Wc3EffectData>().Single();

            Assert.AreEqual("Blend", data.emitters[0].name);
            Assert.AreEqual("Blend_1", data.emitters[1].name);
            Assert.AreNotEqual(data.emitters[0].path, data.emitters[1].path);
            var a = prefab.transform.Find(data.emitters[0].path);
            var b = prefab.transform.Find(data.emitters[1].path);
            Assert.AreNotSame(a, b);
            Assert.AreEqual("PE2_Blend_World_128", a.GetComponent<VisualEffect>().visualEffectAsset.name);
            Assert.AreEqual("PE2_Additive_World_128", b.GetComponent<VisualEffect>().visualEffectAsset.name);
            var warnings = AssetImporter.GetImportLog(path).logEntries
                .Where(e => (e.flags & ImportLogFlags.Warning) != 0).Select(e => e.message).ToList();
            Assert.IsTrue(warnings.Any(w => w.Contains("renamed Blend_1")),
                "the rename is reported; got:\n" + string.Join("\n", warnings));
        }

        [Test]
        public void EmitterNamedLikeANodeChildStaysApart()
        {
            // Hang the emitter Blend from `root`, which already has the FBX node Blend as a child:
            // the emitter is renamed, so its path finds it and not the node.
            var dir = CopyFixture("Pe2BlendEffect");
            var path = FxPath(dir, "Pe2BlendEffect");
            var text = File.ReadAllText(path);
            const string was = "\"name\":\"Blend\",\"node\":\"Blend\"";
            StringAssert.Contains(was, text);
            File.WriteAllText(path, text.Replace(was, "\"name\":\"Blend\",\"node\":\"root\""));
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
            var prefab = Import(dir, "Pe2BlendEffect");
            var data = AssetDatabase.LoadAllAssetsAtPath(path).OfType<Wc3EffectData>().Single();

            var go = EmitterOf(prefab.transform, data.emitters[0]);
            Assert.IsNotNull(go);
            Assert.AreEqual("root", go.parent.name);
            Assert.AreEqual("Blend_1", go.name);
            Assert.IsNotNull(go.GetComponent<Wc3EmitterBinder>(), "the path finds the emitter, not the FBX node");
            var warnings = AssetImporter.GetImportLog(path).logEntries
                .Where(e => (e.flags & ImportLogFlags.Warning) != 0).Select(e => e.message).ToList();
            Assert.IsTrue(warnings.Any(w => w.Contains("renamed Blend_1")),
                "the rename is reported; got:\n" + string.Join("\n", warnings));
        }

        [Test]
        public void SchemaOneStillImports()
        {
            // A schema-1 document that carries an emitters array: the array is ignored.
            var dir = CopyFixture("Pe2BlendEffect");
            var path = FxPath(dir, "Pe2BlendEffect");
            var text = File.ReadAllText(path);
            StringAssert.Contains("\"emitters\":[{", text);
            StringAssert.Contains("\"schemaVersion\":3", text);
            File.WriteAllText(path, text.Replace("\"schemaVersion\":3", "\"schemaVersion\":1"));
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);

            var prefab = Import(dir, "Pe2BlendEffect");
            Assert.IsEmpty(Effects(prefab));
            Assert.IsEmpty(prefab.GetComponentsInChildren<Wc3EmitterBinder>(true));
            var data = AssetDatabase.LoadAllAssetsAtPath(path).OfType<Wc3EffectData>().Single();
            Assert.IsEmpty(data.emitters);
        }

        [Test]
        public void MissingTemplateWarns()
        {
            var dir = CopyFixture("Pe2BlendEffect");
            var path = FxPath(dir, "Pe2BlendEffect");
            var text = File.ReadAllText(path);
            StringAssert.Contains("PE2_Additive_World_128", text);
            File.WriteAllText(path, text.Replace("PE2_Additive_World_128", "PE2_Nope_World_128"));
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
            var prefab = Import(dir, "Pe2BlendEffect");

            Assert.AreEqual(4, Effects(prefab).Length, "the emitter with the missing template has no VisualEffect");
            var data = AssetDatabase.LoadAllAssetsAtPath(path).OfType<Wc3EffectData>().Single();
            Assert.AreEqual(5, data.emitters.Length, "its data stays");
            var go = EmitterOf(prefab.transform, data.emitters[1]);
            Assert.IsNotNull(go);
            Assert.IsNull(go.GetComponent<VisualEffect>());
            Assert.IsNotNull(go.GetComponent<Wc3EmitterBinder>());

            var log = AssetImporter.GetImportLog(path);
            var warnings = log.logEntries.Where(e => (e.flags & ImportLogFlags.Warning) != 0).Select(e => e.message)
                .ToList();
            Assert.IsTrue(warnings.Any(w => w.Contains("PE2_Nope_World_128")),
                "warning names the template; got:\n" + string.Join("\n", warnings));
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
