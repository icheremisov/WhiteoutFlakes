using System;
using System.IO;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.Rendering;

namespace EffectKit.Tests
{
    /// <summary><see cref="LayerKeys.ApplyMode"/>: source's blend state in, the §6.10 blend state and keywords out.</summary>
    public class LayerModeTests
    {
        [Serializable] class LayerEntry { public string gxAlpha; public string srcBlend; public string dstBlend; }
        [Serializable] class Package { public LayerEntry[] layers; }

        [TestCase(LayerBlend.Opaque, BlendMode.One, BlendMode.Zero, false, false)]
        [TestCase(LayerBlend.AlphaKey, BlendMode.One, BlendMode.Zero, false, false)]
        [TestCase(LayerBlend.Blend, BlendMode.SrcAlpha, BlendMode.OneMinusSrcAlpha, false, false)]
        [TestCase(LayerBlend.Add, BlendMode.One, BlendMode.One, true, false)]
        [TestCase(LayerBlend.Modulate, BlendMode.DstColor, BlendMode.Zero, false, false)]
        [TestCase(LayerBlend.Modulate2X, BlendMode.DstColor, BlendMode.Zero, false, true)]
        public void ModeSetsBlendAndKeywords(LayerBlend mode, BlendMode src, BlendMode dst, bool additive, bool mod2X)
        {
            var shader = Shader.Find(LayerKeys.ShaderName);
            Assert.IsNotNull(shader, LayerKeys.ShaderName + " shader is missing");
            var m = new Material(shader);
            try
            {
                // Both keywords set beforehand, so a mode that needs neither has to clear them.
                m.EnableKeyword(LayerKeys.AdditiveEmu);
                m.EnableKeyword(LayerKeys.Mod2X);
                var (sourceBlend, destinationBlend) = GammaPixelTests.FxBlend(mode);
                LayerKeys.ApplyMode(m, mode, sourceBlend, destinationBlend);

                Assert.AreEqual((float)mode, m.GetFloat(LayerKeys.GxAlpha));
                Assert.AreEqual(src, (BlendMode)m.GetFloat(LayerKeys.SrcBlend));
                Assert.AreEqual(dst, (BlendMode)m.GetFloat(LayerKeys.DstBlend));
                Assert.AreEqual(additive, m.IsKeywordEnabled(LayerKeys.AdditiveEmu));
                Assert.AreEqual(mod2X, m.IsKeywordEnabled(LayerKeys.Mod2X));
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(m);
            }
        }

        [Test]
        public void FixtureBlendMatchesExport()
        {
            var path = "Assets/EffectFixtures/LayeredEffect/LayeredEffect.effect.json";
            Assert.IsTrue(File.Exists(path), path + " is missing: regenerate the fixtures (unity_export_test \"[.fixtures]\")");
            foreach (var layer in JsonUtility.FromJson<Package>(File.ReadAllText(path)).layers)
            {
                var (src, dst) = GammaPixelTests.FxBlend(Enum.Parse<LayerBlend>(layer.gxAlpha));
                Assert.AreEqual(src.ToString(), layer.srcBlend, layer.gxAlpha);
                Assert.AreEqual(dst.ToString(), layer.dstBlend, layer.gxAlpha);
            }
        }
    }
}
