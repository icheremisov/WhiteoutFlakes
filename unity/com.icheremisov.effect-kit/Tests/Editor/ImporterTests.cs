using System;
using System.IO;
using System.Linq;
using NUnit.Framework;
using UnityEngine.TestTools;
using System.Text.RegularExpressions;
using UnityEditor;
using EffectKit.Editor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.VFX;
using Object = UnityEngine.Object;

namespace EffectKit.Tests
{
    public class ImporterTests
    {
        [Test]
        public void SchemaVersionIsRead()
        {
            Assert.AreEqual(0, EffectKit.Editor.EffectJson.Parse("{}").schemaVersion);
            Assert.AreEqual(2, EffectKit.Editor.EffectJson.Parse("{\"schemaVersion\": 2}").schemaVersion);
            Assert.AreEqual(5, EffectKit.Editor.EffectJson.SupportedSchema);
        }

        const string Fixtures = "Assets/EffectFixtures";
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
            public EmitterDto[] spriteEmitters;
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

        static string FxPath(string dir, string name) => $"{dir}/{name}/{name}.effect.json";

        static GameObject Import(string dir, string name)
        {
            var prefab = EffectImporter.Build(FxPath(dir, name));
            Assert.IsNotNull(prefab, $"{name}.effect.json imported no prefab");
            return prefab;
        }

        static T ReadJson<T>(string path) => JsonUtility.FromJson<T>(File.ReadAllText(path));

        // A copy of a fixture folder (without .meta) under a fresh temp folder in Assets/.
        string CopyFixture(string name)
        {
            tmp = "Assets/FxTmp_" + Guid.NewGuid().ToString("N").Substring(0, 8);
            var src = Path.Combine(Fixtures, name);
            foreach (var file in Directory.GetFiles(src, "*", SearchOption.AllDirectories))
            {
                if (file.EndsWith(".meta", StringComparison.Ordinal) || file.EndsWith(".prefab") ||
                    file.EndsWith(".mat") || file.EndsWith(".asset") || file.EndsWith(".anim") || file.Contains("_Parts"))
                    continue;
                var dst = Path.Combine(tmp, name.TrimEnd('~'), Path.GetRelativePath(src, file));
                Directory.CreateDirectory(Path.GetDirectoryName(dst));
                File.Copy(file, dst);
            }
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
            return tmp;
        }

        internal static Transform Find(Transform root, string name)
        {
            var player = root.GetComponent<EffectPlayer>();
            var path = AssetDatabase.GetAssetPath(player.Data).Replace("_Config.asset", ".effect.json");
            var nodes = EffectJson.Parse(File.ReadAllText(path)).nodes;
            return player.NodeAt(nodes.FindIndex(n => n.name == name));
        }

        static void ExpectBlend(Material actual, string gxAlpha, string src, string dst, string what)
        {
            var reference = new Material(Shader.Find(LayerKeys.ShaderName));
            try
            {
                LayerKeys.ApplyMode(reference, Enum.Parse<LayerBlend>(gxAlpha), Enum.Parse<BlendMode>(src),
                    Enum.Parse<BlendMode>(dst));
                Assert.AreEqual(reference.GetFloat(LayerKeys.SrcBlend), actual.GetFloat(LayerKeys.SrcBlend),
                    $"{what} _SrcBlend");
                Assert.AreEqual(reference.GetFloat(LayerKeys.DstBlend), actual.GetFloat(LayerKeys.DstBlend),
                    $"{what} _DstBlend");
            }
            finally
            {
                Object.DestroyImmediate(reference);
            }
        }

        static void ExpectDepth(Material m, bool zWrite, string zTest, string cull, string what)
        {
            Assert.AreEqual(zWrite ? 1f : 0f, m.GetFloat(LayerKeys.ZWrite), $"{what} _ZWrite");
            Assert.AreEqual((float)Enum.Parse<CompareFunction>(zTest), m.GetFloat(LayerKeys.ZTest), $"{what} _ZTest");
            Assert.AreEqual((float)Enum.Parse<CullMode>(cull), m.GetFloat(LayerKeys.Cull), $"{what} _Cull");
        }

        [Test]
        public void Build_TemporaryInputs_RemovesTransfersAndPreservesEditsUntilRebuild()
        {
            var dir = CopyFixture("Transfer~") + "/Transfer";
            Texture2D shared = null;
            foreach (var name in new[] { "First", "Second" })
            {
                var stem = $"{dir}/{name}/{name}";
                var transfer = stem + ".effect.json";
                Assert.IsFalse(File.Exists(transfer));
                Assert.IsFalse(File.Exists(transfer + ".meta"));
                var root = AssetDatabase.LoadAssetAtPath<GameObject>(stem + ".prefab");
                Assert.IsNotNull(root, "Initial import must build the prefab");
                var prefabGuid = AssetDatabase.AssetPathToGUID(stem + ".prefab");
                var data = root.GetComponent<EffectPlayer>().Data;
                var texture = data.spriteEmitters[0].texture;
                Assert.AreEqual(dir + "/Textures/Quad.png", AssetDatabase.GetAssetPath(texture));
                if (shared != null)
                    Assert.AreSame(shared, texture);
                shared = texture;
                Assert.AreEqual(TextureWrapMode.Clamp, texture.wrapModeU);
                Assert.AreEqual(TextureWrapMode.Clamp, texture.wrapModeV);
                Assert.IsTrue(data.spriteEmitters.All(e => e.texture == texture));
                var model = (ModelImporter)AssetImporter.GetAtPath(stem + ".fbx");
                Assert.IsFalse(model.importAnimation);
                Assert.IsFalse(model.useFileScale);
                Assert.AreEqual(data.unitScale, model.globalScale);
                Assert.Throws<FileNotFoundException>(() => EffectImporter.Build(stem + ".fbx"));
                data.gammaBackground = 0.42f;
                EditorUtility.SetDirty(data);
                AssetDatabase.SaveAssetIfDirty(data);
                File.Copy($"{Fixtures}/Transfer~/{name}/{name}.effect.json", transfer);
                AssetDatabase.ImportAsset(transfer, ImportAssetOptions.ForceSynchronousImport);
                Assert.AreEqual(0.42f, data.gammaBackground);
                Assert.IsTrue(File.Exists(transfer));
                var rebuilt = EffectImporter.Build(stem + ".fbx");
                Assert.AreNotEqual(0.42f, rebuilt.GetComponent<EffectPlayer>().Data.gammaBackground);
                Assert.IsFalse(File.Exists(transfer));
                Assert.IsFalse(File.Exists(transfer + ".meta"));
                Assert.AreSame(texture, rebuilt.GetComponent<EffectPlayer>().Data.spriteEmitters[0].texture);
                Assert.AreEqual(prefabGuid, AssetDatabase.AssetPathToGUID(stem + ".prefab"));
            }
        }

        [Test]
        public void Build_FailedTransfer_KeepsInputForRetry()
        {
            var stem = CopyFixture("Transfer~") + "/Transfer/First/First";
            var transfer = stem + ".effect.json";
            var source = $"{Fixtures}/Transfer~/First/First.effect.json";
            File.WriteAllText(transfer, File.ReadAllText(source).Replace("Quad.png", "Absent.png"));
            AssetDatabase.ImportAsset(transfer, ImportAssetOptions.ForceSynchronousImport);
            Assert.Throws<FileNotFoundException>(() => EffectImporter.Build(transfer));
            Assert.IsTrue(File.Exists(transfer));
            Assert.IsTrue(File.Exists(transfer + ".meta"));
        }

        [Test]
        public void Share_ExistingTexture_RelinksAllReferencesAndRebuildsAfterMove()
        {
            const string name = "SpriteBlendEffect";
            var dir = CopyFixture(name);
            var path = FxPath(dir, name);
            var shared = AssetDatabase.GUIDToAssetPath(AssetDatabase.CreateFolder(dir, "Shared"));
            var original = $"{dir}/{name}/{name}_Texture_Quad.png";
            var target = shared + "/OtherName.png";
            Assert.IsTrue(AssetDatabase.CopyAsset(original, target));
            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(EffectImporter.PrefabPath(path));
            var data = prefab.GetComponent<EffectPlayer>().Data;
            var custom = new Vector4(0.9f, 0.5f, 0.2f, 0.1f);
            data.spriteEmitters[0].color0 = custom;
            EditorUtility.SetDirty(data);
            AssetDatabase.SaveAssetIfDirty(data);

            CollectionAssert.AreEqual(new[] { original }, EffectTextures.Share(new[] { path }, shared));
            var textureGuid = AssetDatabase.AssetPathToGUID(target);
            Assert.AreEqual(custom, data.spriteEmitters[0].color0);
            AssertLinks(prefab);
            Assert.IsTrue(AssetDatabase.DeleteAsset(original));
            Assert.IsEmpty(AssetDatabase.MoveAsset(target, shared + "/Moved.png"));
            AssertLinks(EffectImporter.Build(path));

            void AssertLinks(GameObject root)
            {
                var config = root.GetComponent<EffectPlayer>().Data;
                string GuidOf(Texture texture) => AssetDatabase.AssetPathToGUID(AssetDatabase.GetAssetPath(texture));
                Assert.IsTrue(config.spriteEmitters.All(e => GuidOf(e.texture) == textureGuid));
                Assert.AreEqual(textureGuid, GuidOf(config.layers[0].material.GetTexture(LayerKeys.MainTex)));
                foreach (var vfx in root.GetComponentsInChildren<VisualEffect>(true))
                {
                    var value = EffectTextures.GetOverride(vfx);
                    Assert.AreEqual(textureGuid, GuidOf(value),
                        $"{vfx.name}: {value} at {AssetDatabase.GetAssetPath(value)}");
                }
            }
        }

        [Test]
        public void Share_IncompatibleSampler_PreservesBothGuidsOnNameCollision()
        {
            const string name = "QuadEffect";
            var dir = CopyFixture(name);
            var path = FxPath(dir, name);
            var shared = AssetDatabase.GUIDToAssetPath(AssetDatabase.CreateFolder(dir, "Shared"));
            var original = $"{dir}/{name}/{name}_Texture_Quad.png";
            var target = shared + "/Quad.png";
            var guid = AssetDatabase.AssetPathToGUID(original);
            Assert.IsTrue(AssetDatabase.CopyAsset(original, target));
            var other = AssetDatabase.AssetPathToGUID(target);
            var importer = (TextureImporter)AssetImporter.GetAtPath(target);
            importer.wrapModeU = TextureWrapMode.Repeat;
            importer.SaveAndReimport();
            Assert.IsEmpty(EffectTextures.Share(new[] { path }, shared));
            var moved = AssetDatabase.GUIDToAssetPath(guid);
            StringAssert.StartsWith(shared + "/", moved);
            Assert.AreNotEqual(target, moved);
            Assert.AreEqual(other, AssetDatabase.AssetPathToGUID(target));
            var config = EffectImporter.Build(path).GetComponent<EffectPlayer>().Data;
            Assert.AreEqual(moved, AssetDatabase.GetAssetPath(config.layers[0].material.GetTexture(LayerKeys.MainTex)));
        }

        [Test]
        public void Import_SkinnedEffect_PreservesWeightsWithoutAvatarOrEmbeddedClips()
        {
            var dir = CopyFixture("QuadEffect");
            var model = $"{dir}/QuadEffect/QuadEffect.fbx";
            var importer = (ModelImporter)AssetImporter.GetAtPath(model);
            var mesh = AssetDatabase.LoadAssetAtPath<GameObject>(model).GetComponentInChildren<SkinnedMeshRenderer>();
            Assert.IsNotNull(mesh);
            Assert.IsNotEmpty(mesh.bones);
            Assert.AreEqual(mesh.bones.Length, mesh.sharedMesh.bindposeCount);
            Assert.IsTrue(mesh.bones.All(t => t));
            Assert.IsFalse(importer.importAnimation);
            Assert.IsFalse(AssetDatabase.LoadAllAssetsAtPath(model).Any(a => a is Avatar || a is AnimationClip));
        }

        [Test]
        public void PrefabStructure()
        {
            var prefab = Import(Fixtures, "LayeredEffect");
            var path = FxPath(Fixtures, "LayeredEffect");
            var fx = ReadJson<FxDto>(path);

            var renderers = prefab.GetComponentsInChildren<Renderer>(true);
            Assert.AreEqual(fx.layers.Length, renderers.Length, "one Renderer per layer");
            var names = prefab.GetComponentsInChildren<Transform>(true).Select(t => t.name).ToArray();
            CollectionAssert.AllItemsAreUnique(names, "generated names must resolve without a path");

            var data = prefab.GetComponent<EffectPlayer>().Data;
            Assert.IsNotNull(data, "EffectData asset");
            Assert.IsNull(new SerializedObject(data).FindProperty("report"));
            var stem = path.Substring(0, path.Length - ".effect.json".Length);
            Assert.AreEqual(stem + "_Config.asset", AssetDatabase.GetAssetPath(data));
            foreach (var dep in AssetDatabase.GetDependencies(stem + ".prefab"))
                if (dep.StartsWith(Path.GetDirectoryName(path).Replace('\\', '/') + "/", StringComparison.Ordinal))
                    StringAssert.StartsWith(stem, dep);
            Assert.AreEqual(fx.layers.Length, data.layers.Length);

            for (var j = 0; j < fx.layers.Length; ++j)
            {
                var layer = fx.layers[j];
                var renderer = renderers.SingleOrDefault(r => r.name == $"Layer_{j + 1:00}");
                Assert.IsNotNull(renderer, $"renderer of layer {j}");
                var m = renderer.sharedMaterial;
                Assert.IsNotNull(m, $"layer {j} material");
                Assert.AreEqual(LayerKeys.ShaderName, m.shader.name, $"layer {j} shader");
                Assert.AreSame(m, data.layers[j].material, $"layer {j} data material");
                Assert.AreEqual(renderer.name, data.layers[j].binding,
                    $"layer {j} renderer binding");
                ExpectBlend(m, layer.gxAlpha, layer.srcBlend, layer.dstBlend, $"layer {j}");
                ExpectDepth(m, layer.zWrite, layer.zTest, layer.cull, $"layer {j}");
                Assert.IsFalse(m.IsKeywordEnabled(LayerKeys.Replaceable), $"layer {j} never REPLACEABLE");

                if (!layer.promotable)
                {
                    Assert.IsNull(data.layers[j].promoted, $"layer {j} has no promoted variant");
                    continue;
                }
                var p = data.layers[j].promoted;
                Assert.IsNotNull(p, $"layer {j} promoted variant");
                Assert.AreEqual(LayerKeys.ShaderName, p.shader.name);
                Assert.IsTrue(AssetDatabase.IsMainAsset(p), $"layer {j} promoted is a material asset");
                ExpectBlend(p, layer.promoted.gxAlpha, layer.promoted.srcBlend, layer.promoted.dstBlend,
                    $"layer {j} promoted");
                ExpectDepth(p, layer.promoted.zWrite, layer.promoted.zTest, layer.promoted.cull, $"layer {j} promoted");
            }

            var expectedClips = fx.sequences.Select(s => s.name).Concat(fx.globalSequences.Select(s => s.name));
            var clips = data.sequences.Concat(data.globalSequences).Select(c => c.clip).ToArray();
            Assert.IsTrue(clips.All(c => AssetDatabase.GetAssetPath(c).EndsWith(".anim")));
            Assert.IsTrue(clips.All(c => c.name == Path.GetFileNameWithoutExtension(AssetDatabase.GetAssetPath(c))));
            CollectionAssert.AreEquivalent(expectedClips, data.sequences.Concat(data.globalSequences).Select(c => c.name));
            CollectionAssert.AreEqual(fx.sequences.Select(s => s.name), data.sequences.Select(s => s.name));
            Assert.IsNotNull(prefab.GetComponent<EffectPlayer>(), "EffectPlayer on the root");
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

                var glow = Find(instance.transform, "Glow").GetComponent<EffectBillboard>();
                Assert.IsNotNull(glow);
                Assert.AreEqual(EffectBillboardMode.Full, glow.mode);
                Assert.AreEqual(EffectBillboardMode.LockZ, Find(instance.transform, "Spin").GetComponent<EffectBillboard>().mode);
                Assert.IsNull(Find(instance.transform, "Arm").GetComponent<EffectBillboard>());
            }
            finally
            {
                Object.DestroyImmediate(instance);
            }
        }

        static VisualEffect[] Effects(GameObject root) => root.GetComponentsInChildren<VisualEffect>(true);

        static Vector3 V3(float[] v) => new(v[0], v[1], v[2]);

        // The emitter's GameObject: a direct child of its node, which may share its name.
        static Transform EmitterOf(Transform root, EffectData.SpriteEmitter e) =>
            root.GetComponentsInChildren<EmitterBinder>(true).Single(b => b.Emitter == e).transform;

        [Test]
        public void EmittersBecomeVisualEffects()
        {
            var prefab = Import(Fixtures, "SpriteBlendEffect");
            var path = FxPath(Fixtures, "SpriteBlendEffect");
            var fx = ReadJson<FxDto>(path);
            Assert.AreEqual(5, fx.spriteEmitters.Length);
            Assert.AreEqual(5, Effects(prefab).Length, "one VisualEffect per emitter");
            var data = prefab.GetComponent<EffectPlayer>().Data;
            Assert.AreEqual(5, data.spriteEmitters.Length);
            var background = data.gammaBackground;

            // Sequence 0 of the first emitter, as written: rate 10, speed 0.9375, visible 1 (a step).
            var live = data.spriteEmitters[0].sequences[0];
            AssertKeys(live.rate, new[] { new Vector4(0, 10, 0, 0) }, "rate");
            AssertKeys(live.speed, new[] { new Vector4(0, 0.9375f, 0, 0) }, "speed");
            AssertKeys(live.visible, new[] { new Vector4(0, 1, float.PositiveInfinity, float.PositiveInfinity) }, "visible");

            for (var i = 0; i < fx.spriteEmitters.Length; ++i)
            {
                var e = fx.spriteEmitters[i];
                var go = EmitterOf(prefab.transform, data.spriteEmitters[i]);
                Assert.IsNotNull(go, $"{e.name} path");
                Assert.AreEqual($"Sprite_{i + 1:00}", go.name);
                Assert.AreEqual(Find(prefab.transform, e.node), go.parent, $"{e.name} hangs from its node");
                var vfx = go.GetComponent<VisualEffect>();
                Assert.IsNotNull(vfx, e.name);
                Assert.AreEqual(e.template, vfx.visualEffectAsset.name, $"{e.name} template");
                Assert.AreEqual(e.priorityPlane, go.GetComponent<VFXRenderer>().sortingOrder, $"{e.name} sortingOrder");

                Assert.AreEqual(new Vector2(e.cols, e.rows), vfx.GetVector2("FxFlipBook"), e.name);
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
                            Assert.AreEqual(want[k][c], vfx.GetVector4($"FxColor{k}")[c], 1e-6f,
                                $"{e.name} FxColor{k}[{c}]");
                }
                // Every emitter's colours reach its own VisualEffect, not a neighbour's.
                var colors = new[] { data.spriteEmitters[i].color0, data.spriteEmitters[i].color1, data.spriteEmitters[i].color2 };
                for (var k = 0; k < 3; ++k)
                    Assert.AreEqual(colors[k], vfx.GetVector4($"FxColor{k}"), $"{e.name} FxColor{k} vs data");
                Assert.AreEqual(background, vfx.GetFloat("FxGammaB"), Eps, e.name + " FxGammaB");
                Assert.AreEqual(fx.unitScale, vfx.GetFloat("FxUnitScale"), 1e-9f, e.name + " FxUnitScale");
                Assert.AreEqual(!e.squirt, vfx.GetBool("FxAgeJitter"), e.name + " FxAgeJitter");
                Assert.AreEqual(e.squirt, data.spriteEmitters[i].squirt, e.name + " squirt");
                Assert.AreEqual(e.lifeSpan, data.spriteEmitters[i].lifeSpan, Eps, e.name + " data lifeSpan");
                Assert.AreEqual(V3(e.size), vfx.GetVector3("FxSize"), e.name + " size");
                Assert.AreEqual(V3(e.headLife), vfx.GetVector3("FxHeadLife"), e.name);
                Assert.AreEqual(V3(e.headDecay), vfx.GetVector3("FxHeadDecay"), e.name);
                Assert.AreEqual(V3(e.tailLife), vfx.GetVector3("FxTailLife"), e.name);
                Assert.AreEqual(V3(e.tailDecay), vfx.GetVector3("FxTailDecay"), e.name);
                Assert.AreEqual(e.midTime, vfx.GetFloat("FxMidTime"), Eps, e.name);
                Assert.AreEqual(e.lifeSpan, vfx.GetFloat("FxLifeSpan"), Eps, e.name);
                Assert.AreEqual(e.tailLength, vfx.GetFloat("FxTailLength"), Eps, e.name);
                Assert.AreEqual(e.longitude, vfx.GetFloat("FxLongitude"), Eps, e.name);
                Assert.AreEqual(e.headOn, vfx.GetBool("FxHeadOn"), e.name);
                Assert.AreEqual(e.tailOn, vfx.GetBool("FxTailOn"), e.name);
                Assert.AreEqual(e.xyQuad, vfx.GetBool("FxXYQuad"), e.name);
                Assert.AreEqual("SpriteBlendEffect_Texture_Quad", EffectTextures.GetOverride(vfx)?.name, e.name + " texture is the layers' PNG");

                var binder = go.GetComponent<EmitterBinder>();
                Assert.IsNotNull(binder, e.name);
                Assert.AreSame(data, binder.Data);
                Assert.AreEqual(i, binder.Index);
                Assert.AreEqual(3, data.spriteEmitters[i].sequences.Length, "one param set per sequence");
                Assert.AreEqual(0, data.spriteEmitters[i].globalSequences.Length);
                Assert.Greater(data.spriteEmitters[i].sequences[0].rate.length, 0);
                Assert.Greater(data.spriteEmitters[i].sequences[0].visible.length, 0);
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
            var prefab = Import(Fixtures, "SpriteBlendEffect");
            var path = FxPath(Fixtures, "SpriteBlendEffect");
            var fx = ReadJson<FxDto>(path);
            var expected = ReadJson<ExpectedDto>($"{Fixtures}/SpriteBlendEffect/expected.json");
            var data = prefab.GetComponent<EffectPlayer>().Data;
            var instance = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
            try
            {
                for (var i = 0; i < fx.spriteEmitters.Length; ++i)
                {
                    var e = fx.spriteEmitters[i];
                    var n = expected.nodeWorld.Single(w => w.seq == 0 && w.time == 0 && w.node == e.node);
                    var nodeWorld = Matrix4x4.TRS(V3(n.t), new Quaternion(n.r[0], n.r[1], n.r[2], n.r[3]), Vector3.one);
                    var go = EmitterOf(instance.transform, data.spriteEmitters[i]);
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
            var dir = CopyFixture("SpriteBlendEffect");
            var path = FxPath(dir, "SpriteBlendEffect");
            var text = File.ReadAllText(path);
            var patched = System.Text.RegularExpressions.Regex.Replace(text,
                "\"local\":\\{\"t\":\\[0,0,0\\],(\"r\":\\[[^\\]]*\\]),\"s\":\\[1,1,1\\]\\}",
                "\"local\":{\"t\":[1,2,3],$1,\"s\":[2,1,0.5]}", System.Text.RegularExpressions.RegexOptions.None);
            Assert.AreNotEqual(text, patched, "the first emitter's local was patched");
            File.WriteAllText(path, patched);
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);

            var prefab = Import(dir, "SpriteBlendEffect");
            var fx = ReadJson<FxDto>(path);
            var data = prefab.GetComponent<EffectPlayer>().Data;
            Assert.AreEqual(1f, fx.spriteEmitters[0].local.t[0]);
            var instance = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
            try
            {
                var go = EmitterOf(instance.transform, data.spriteEmitters[0]);
                var node = go.parent;
                node.rotation = Quaternion.Euler(10, 40, 70);
                node.localScale = Vector3.one * 1.5f;
                node.position = new Vector3(0.3f, -0.2f, 0.7f);
                AssertMatrix(node.localToWorldMatrix * LocalTrs(fx.spriteEmitters[0].local), go.localToWorldMatrix,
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
            var prefab = Import(Fixtures, "SpriteGlobalVisibilityEffect");
            var path = FxPath(Fixtures, "SpriteGlobalVisibilityEffect");
            var data = prefab.GetComponent<EffectPlayer>().Data;
            Assert.AreEqual(2, data.globalSequences.Length);
            var inf = float.PositiveInfinity;
            var names = data.spriteEmitters.Select(e => e.name).ToArray();
            var blink = data.spriteEmitters[Array.IndexOf(names, "Blink")];
            var flicker = data.spriteEmitters[Array.IndexOf(names, "Flicker")];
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

            var animated = Import(Fixtures, "SpriteAnimatedEffect");
            var adata = animated.GetComponent<EffectPlayer>().Data;
            var drift = adata.spriteEmitters.Single(e => e.name == "Drift");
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
            var data = Import(Fixtures, "SpriteSquirtEffect").GetComponent<EffectPlayer>().Data;
            Assert.IsTrue(data.spriteEmitters.Single().squirt);
            Assert.AreEqual(1.2f, data.spriteEmitters.Single().lifeSpan, Eps);
        }

        [Test]
        public void SameNamedEmittersOnOneNodeStayApart()
        {
            var dir = CopyFixture("SpriteBlendEffect");
            var path = FxPath(dir, "SpriteBlendEffect");
            var text = File.ReadAllText(path);
            const string second = "\"name\":\"Additive\",\"node\":\"Additive\"";
            StringAssert.Contains(second, text);
            File.WriteAllText(path, text.Replace(second, "\"name\":\"Blend\",\"node\":\"Blend\""));
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
            var prefab = Import(dir, "SpriteBlendEffect");
            var data = prefab.GetComponent<EffectPlayer>().Data;

            Assert.AreEqual("Blend", data.spriteEmitters[0].name);
            Assert.AreEqual("Blend", data.spriteEmitters[1].name);
            Assert.AreNotEqual(data.spriteEmitters[0].binding, data.spriteEmitters[1].binding);
            var a = EmitterOf(prefab.transform, data.spriteEmitters[0]);
            var b = EmitterOf(prefab.transform, data.spriteEmitters[1]);
            Assert.AreNotSame(a, b);
            Assert.AreEqual("Sprite_Blend_World_128", a.GetComponent<VisualEffect>().visualEffectAsset.name);
            Assert.AreEqual("Sprite_Additive_World_128", b.GetComponent<VisualEffect>().visualEffectAsset.name);
            Assert.IsFalse(data.spriteEmitters[0].binding.Contains("/"));
        }

        [Test]
        public void EmitterNamedLikeANodeChildStaysApart()
        {
            // Hang the emitter Blend from `root`, which already has the FBX node Blend as a child:
            // the generated binding must identify the emitter independently of its source name.
            var dir = CopyFixture("SpriteBlendEffect");
            var path = FxPath(dir, "SpriteBlendEffect");
            var text = File.ReadAllText(path);
            const string was = "\"name\":\"Blend\",\"node\":\"Blend\"";
            StringAssert.Contains(was, text);
            File.WriteAllText(path, text.Replace(was, "\"name\":\"Blend\",\"node\":\"root\""));
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
            var prefab = Import(dir, "SpriteBlendEffect");
            var data = prefab.GetComponent<EffectPlayer>().Data;

            var go = EmitterOf(prefab.transform, data.spriteEmitters[0]);
            Assert.IsNotNull(go);
            Assert.AreSame(Find(prefab.transform, "root"), go.parent);
            Assert.AreEqual("Sprite_01", go.name);
            Assert.IsNotNull(go.GetComponent<EmitterBinder>(), "the path finds the emitter, not the FBX node");
            Assert.IsFalse(data.spriteEmitters[0].binding.Contains("/"));
        }

        [Test]
        public void SchemaOneStillImports()
        {
            // A schema-1 document that carries an emitters array: the array is ignored.
            var dir = CopyFixture("SpriteBlendEffect");
            var path = FxPath(dir, "SpriteBlendEffect");
            var text = File.ReadAllText(path);
            StringAssert.Contains("\"spriteEmitters\":[{", text);
            StringAssert.Contains("\"schemaVersion\":5", text);
            File.WriteAllText(path, text.Replace("\"schemaVersion\":5", "\"schemaVersion\":1"));
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);

            var prefab = Import(dir, "SpriteBlendEffect");
            Assert.IsEmpty(Effects(prefab));
            Assert.IsEmpty(prefab.GetComponentsInChildren<EmitterBinder>(true));
            var data = prefab.GetComponent<EffectPlayer>().Data;
            Assert.IsEmpty(data.spriteEmitters);
        }

        [TestCase("SpriteBlendEffect", "Sprite_Additive_World", 512)]
        [TestCase("RibbonEffect", "Ribbon_Add", 2048)]
        [TestCase("SpriteBlendEffect", "Sprite_Blend_World", 8192)]
        public void Import_LargerCapacity_CreatesAndReusesGraph(string name, string template, int capacity)
        {
            var dir = CopyFixture(name);
            var path = FxPath(dir, name);
            var target = $"{template}_{capacity}";
            var text = File.ReadAllText(path);
            StringAssert.Contains(template + "_128", text);
            var start = text.IndexOf(template + "_128", StringComparison.Ordinal);
            var tier = text.IndexOf("\"tier\":128", start, StringComparison.Ordinal);
            Assert.Greater(tier, start);
            var updated = text.Remove(tier, 10).Insert(tier, $"\"tier\":{capacity}");
            File.WriteAllText(path, updated.Replace(template + "_128", target));
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);

            VisualEffectAsset Graph()
            {
                var prefab = EffectImporter.Build(path);
                return Effects(prefab).Select(v => v.visualEffectAsset).Single(v => v != null && v.name == target);
            }

            var graph = Graph();
            var graphPath = AssetDatabase.GetAssetPath(graph);
            var guid = AssetDatabase.AssetPathToGUID(graphPath);
            var lines = File.ReadAllLines(graphPath);
            CollectionAssert.Contains(lines, $"  capacity: {capacity}");
            if (template.StartsWith("Ribbon_", StringComparison.Ordinal))
                CollectionAssert.Contains(lines, $"  particlePerStripCount: {capacity}");
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);
            Assert.AreEqual(guid, AssetDatabase.AssetPathToGUID(AssetDatabase.GetAssetPath(Graph())));
        }

        [Test]
        public void MissingTemplateWarns()
        {
            var dir = CopyFixture("SpriteBlendEffect");
            var path = FxPath(dir, "SpriteBlendEffect");
            var text = File.ReadAllText(path);
            StringAssert.Contains("Sprite_Additive_World_128", text);
            File.WriteAllText(path, text.Replace("Sprite_Additive_World_128", "Sprite_Nope_World_128"));
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
            LogAssert.Expect(LogType.Warning, new Regex("Sprite_Nope_World_128"));
            var prefab = Import(dir, "SpriteBlendEffect");

            Assert.AreEqual(4, Effects(prefab).Length, "the emitter with the missing template has no VisualEffect");
            var data = prefab.GetComponent<EffectPlayer>().Data;
            Assert.AreEqual(5, data.spriteEmitters.Length, "its data stays");
            var go = EmitterOf(prefab.transform, data.spriteEmitters[1]);
            Assert.IsNotNull(go);
            Assert.IsNull(go.GetComponent<VisualEffect>());
            Assert.IsNotNull(go.GetComponent<EmitterBinder>());

        }

        [Test]
        public void Import_ExistingPrefab_PreservesManualEditsUntilRebuild()
        {
            var dir = CopyFixture("QuadEffect");
            var path = FxPath(dir, "QuadEffect");
            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(EffectImporter.PrefabPath(path));
            var material = prefab.GetComponentInChildren<Renderer>().sharedMaterial;
            var original = material.renderQueue;
            material.renderQueue = original + 5;
            EditorUtility.SetDirty(material);
            AssetDatabase.SaveAssetIfDirty(material);
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);
            Assert.AreEqual(original + 5, material.renderQueue);
            EffectImporter.Build(path);
            Assert.AreEqual(original, material.renderQueue);
        }

        [Test]
        public void Build_LegacyParts_KeepsConfigMaterialAndClipGuids()
        {
            const string name = "QuadEffect";
            var dir = CopyFixture(name);
            var stem = $"{dir}/{name}/{name}";
            var old = stem + "_Parts";
            AssetDatabase.CreateFolder($"{dir}/{name}", name + "_Parts");
            var parts = new[]
            {
                ("Config.asset", "Config.asset"), ("Layer_01.mat", "L0.mat"), ("Clip_01.anim", "clip0.anim")
            };
            var guids = parts.Select(part => AssetDatabase.AssetPathToGUID(stem + "_" + part.Item1)).ToArray();
            foreach (var (file, legacy) in parts)
                Assert.IsEmpty(AssetDatabase.MoveAsset(stem + "_" + file, old + "/" + legacy));
            var prefab = Import(dir, name);
            var config = prefab.GetComponent<EffectPlayer>().Data;
            Assert.AreEqual(stem + ".prefab", EffectPrefabEditor.PrefabPath(config));
            CollectionAssert.AreEqual(guids,
                parts.Select(part => AssetDatabase.AssetPathToGUID(stem + "_" + part.Item1)));
        }

        [Test]
        public void Build_WithoutManifest_PreservesPrefabAndNativeReferences()
        {
            const string name = "LayeredEffect";
            var dir = CopyFixture(name);
            var path = FxPath(dir, name);
            var output = EffectImporter.PrefabPath(path);
            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(output);
            Assert.AreEqual(PrefabAssetType.Regular, PrefabUtility.GetPrefabAssetType(prefab));
            var data = prefab.GetComponent<EffectPlayer>().Data;
            var material = data.layers.First(l => l.material != null).material;
            var clip = data.sequences.First().clip;
            string GuidOf(Object obj) => AssetDatabase.AssetPathToGUID(AssetDatabase.GetAssetPath(obj));
            var guids = new[] { GuidOf(prefab), GuidOf(data), GuidOf(material), GuidOf(clip) };
            StringAssert.EndsWith(".mat", AssetDatabase.GetAssetPath(material));
            StringAssert.EndsWith(".asset", AssetDatabase.GetAssetPath(data));
            StringAssert.EndsWith(".anim", AssetDatabase.GetAssetPath(clip));
            EffectImporter.Build(path);
            Assert.IsTrue(AssetDatabase.DeleteAsset(path));
            AssetDatabase.ImportAsset(output, ImportAssetOptions.ForceUpdate);
            prefab = AssetDatabase.LoadAssetAtPath<GameObject>(output);
            data = prefab.GetComponent<EffectPlayer>().Data;
            CollectionAssert.AreEqual(guids, new[] { GuidOf(prefab), GuidOf(data),
                GuidOf(data.layers.First(l => l.material != null).material), GuidOf(data.sequences.First().clip) });
            Assert.IsFalse(AssetDatabase.GetDependencies(output).Any(d => d.EndsWith(".json")));
        }

        [Test]
        public void Build_UpdatedSource_RebuildsWithNewScale()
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

            var prefab = EffectImporter.Build(path);
            Assert.IsNotNull(prefab);
            var after = Find(prefab.transform, "Base").localPosition;
            for (var c = 0; c < 3; ++c)
                Assert.AreEqual(before[c] * 2, after[c], Eps, $"Base after rescale {after} vs {before}");
            var data = prefab.GetComponent<EffectPlayer>().Data;
            Assert.AreEqual(0.015625f, data.unitScale);
        }

        [Test]
        public void MissingTextureFallsBackWithWarning()
        {
            var dir = CopyFixture("QuadEffect");
            AssetDatabase.DeleteAsset($"{dir}/QuadEffect/QuadEffect_Texture_Quad.png");
            var path = FxPath(dir, "QuadEffect");
            LogAssert.Expect(LogType.Warning, new Regex("QuadEffect_Texture_Quad"));
            var prefab = Import(dir, "QuadEffect");

            var renderer = prefab.GetComponentsInChildren<Renderer>(true).SingleOrDefault();
            Assert.IsNotNull(renderer, "the layer keeps its Renderer");
            Assert.IsNotNull(renderer.sharedMaterial.GetTexture(LayerKeys.MainTex), "fallback texture");

        }

        [TestCase("Blend", false, "Head", 36)]
        [TestCase("Additive", true, "Dual", 36)]
        [TestCase("Modulate", false, "Tail", 36)]
        [TestCase("Mod2X", false, "Dual", 36)]
        [TestCase("AlphaKey", false, "Head", 36)]
        public void Import_NonAdjacentSources_ShareAResizedSystem(string mode, bool local, string layout, int capacity)
        {
            var dir = CopyFixture("QuadEffect");
            var path = FxPath(dir, "QuadEffect");
            const string sprite = @"{""node"":""root"",""name"":""SourceN"",""template"":""Sprite_Additive_World_128"",
                ""blend"":""MODE"",""texture"":0,""tier"":128,""headOn"":HEAD,""tailOn"":TAIL,""lifeSpan"":1,
                ""modelSpace"":LOCAL,""priorityPlane"":PLANE,""squirt"":BURST,
                ""sequences"":[{""rate"":[[0,5,0,0]],""gravity"":[[0,1,0,0]]}]}";
            var sources = Enumerable.Range(0, 6).Select(i => sprite.Replace("SourceN", "Source" + i)
                .Replace("MODE", mode).Replace("LOCAL", local ? "true" : "false")
                .Replace("HEAD", layout == "Tail" ? "false" : "true")
                .Replace("TAIL", layout == "Head" ? "false" : "true")
                .Replace("PLANE", i == 1 ? "1" : "0").Replace("BURST", i == 3 ? "true" : "false"));
            var json = File.ReadAllText(path).Replace("\"spriteEmitters\":[]",
                "\"spriteEmitters\":[" + string.Join(",", sources) + "]");
            File.WriteAllText(path, json);
            var prefab = Import(dir, "QuadEffect");
            var batch = prefab.GetComponentsInChildren<SpriteBatch>(true).Single();
            Assert.AreEqual(5, batch.SourceCount);
            Assert.AreEqual(2, Effects(prefab).Length);
            var graph = batch.GetComponent<VisualEffect>();
            Assert.AreEqual($"Batch{layout}_{mode}_{(local ? "Local" : "World")}_{capacity}", graph.visualEffectAsset.name);
            var systems = new System.Collections.Generic.List<string>();
            graph.GetParticleSystemNames(systems);
            Assert.AreEqual(1, systems.Count);
            Assert.IsTrue(graph.HasUInt("FxSourceCount"));
            Assert.AreEqual("Sprite_Additive_World_128", prefab.GetComponent<EffectPlayer>().Data.spriteEmitters[1].template);
        }

        [Test]
        public void Apply_ChangedColorAndBlend_PreservesBindingsAndRegroupsWithoutJson()
        {
            const string name = "SpriteGlobalVisibilityEffect";
            var dir = CopyFixture(name);
            var prefab = Import(dir, name);
            var path = AssetDatabase.GetAssetPath(prefab);
            var data = prefab.GetComponent<EffectPlayer>().Data;
            Assert.AreEqual(1, Effects(prefab).Length);
            var inspector = UnityEditor.Editor.CreateEditor(data);
            Assert.IsInstanceOf<EffectDataEditor>(inspector);
            Object.DestroyImmediate(inspector);
            AssetDatabase.DeleteAsset(FxPath(dir, name));
            var color = new Vector4(0.15f, 0.4f, 0.75f, 0.35f);
            data.spriteEmitters[0].color1 = color;
            data.spriteEmitters[0].blend = "Additive";
            EffectPrefabEditor.Apply(data);
            prefab = AssetDatabase.LoadAssetAtPath<GameObject>(path);
            Assert.AreEqual(2, Effects(prefab).Length);
            var first = EmitterOf(prefab.transform, data.spriteEmitters[0]).GetComponent<VisualEffect>();
            Assert.AreEqual(color, first.GetVector4("FxColor1"));
            Assert.AreEqual("Sprite_Additive_World_128", first.visualEffectAsset.name);
            data.spriteEmitters[0].blend = "Blend";
            EffectPrefabEditor.Apply(data);
            prefab = AssetDatabase.LoadAssetAtPath<GameObject>(path);
            Assert.AreEqual(1, Effects(prefab).Length);
            Assert.AreEqual(color, prefab.GetComponent<EffectPlayer>().Data.spriteEmitters[0].color1);
            Assert.AreEqual(3, prefab.GetComponentInChildren<SpriteBatch>().SourceCount);
        }
    }
}
