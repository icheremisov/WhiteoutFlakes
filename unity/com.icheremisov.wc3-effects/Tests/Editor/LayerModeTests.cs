using System;
using System.IO;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.Rendering;

namespace Wc3Effects.Tests
{
    /// <summary><see cref="Wc3LayerKeys.ApplyMode"/>: WC3's blend state in, the §6.10 blend state and keywords out.</summary>
    public class LayerModeTests
    {
        [Serializable] class LayerEntry { public string gxAlpha; public string srcBlend; public string dstBlend; }
        [Serializable] class Package { public LayerEntry[] layers; }

        [TestCase(Wc3GxAlpha.Opaque, BlendMode.One, BlendMode.Zero, false, false)]
        [TestCase(Wc3GxAlpha.AlphaKey, BlendMode.One, BlendMode.Zero, false, false)]
        [TestCase(Wc3GxAlpha.Blend, BlendMode.SrcAlpha, BlendMode.OneMinusSrcAlpha, false, false)]
        [TestCase(Wc3GxAlpha.Add, BlendMode.One, BlendMode.One, true, false)]
        [TestCase(Wc3GxAlpha.Modulate, BlendMode.DstColor, BlendMode.Zero, false, false)]
        [TestCase(Wc3GxAlpha.Modulate2X, BlendMode.DstColor, BlendMode.Zero, false, true)]
        public void ModeSetsBlendAndKeywords(Wc3GxAlpha mode, BlendMode src, BlendMode dst, bool additive, bool mod2X)
        {
            var shader = Shader.Find(Wc3LayerKeys.ShaderName);
            Assert.IsNotNull(shader, Wc3LayerKeys.ShaderName + " shader is missing");
            var m = new Material(shader);
            try
            {
                // Both keywords set beforehand, so a mode that needs neither has to clear them.
                m.EnableKeyword(Wc3LayerKeys.AdditiveEmu);
                m.EnableKeyword(Wc3LayerKeys.Mod2X);
                var (wc3Src, wc3Dst) = GammaPixelTests.Wc3Blend(mode);
                Wc3LayerKeys.ApplyMode(m, mode, wc3Src, wc3Dst);

                Assert.AreEqual((float)mode, m.GetFloat(Wc3LayerKeys.GxAlpha));
                Assert.AreEqual(src, (BlendMode)m.GetFloat(Wc3LayerKeys.SrcBlend));
                Assert.AreEqual(dst, (BlendMode)m.GetFloat(Wc3LayerKeys.DstBlend));
                Assert.AreEqual(additive, m.IsKeywordEnabled(Wc3LayerKeys.AdditiveEmu));
                Assert.AreEqual(mod2X, m.IsKeywordEnabled(Wc3LayerKeys.Mod2X));
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(m);
            }
        }

        [Test]
        public void FixtureBlendIsWc3s()
        {
            var path = "Assets/Wc3Fixtures/LayeredEffect/LayeredEffect.wc3fx";
            Assert.IsTrue(File.Exists(path), path + " is missing: regenerate the fixtures (unity_export_test \"[.fixtures]\")");
            foreach (var layer in JsonUtility.FromJson<Package>(File.ReadAllText(path)).layers)
            {
                var (src, dst) = GammaPixelTests.Wc3Blend(Enum.Parse<Wc3GxAlpha>(layer.gxAlpha));
                Assert.AreEqual(src.ToString(), layer.srcBlend, layer.gxAlpha);
                Assert.AreEqual(dst.ToString(), layer.dstBlend, layer.gxAlpha);
            }
        }
    }
}
