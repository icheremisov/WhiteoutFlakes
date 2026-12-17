using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Wc3Effects.Tests
{
    public class SmokeTests
    {
        const string Dir = "Assets/Settings/";

        static UniversalRenderPipelineAsset Load(string name)
        {
            var a = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>(Dir + name + "_RPAsset.asset");
            Assert.IsNotNull(a, Dir + name + "_RPAsset.asset is missing");
            return a;
        }

        static void CheckAsset(string name, int msaa, float scale)
        {
            var a = Load(name);
            Assert.IsTrue(a.supportsHDR, name + " supportsHDR");
            Assert.AreEqual(HDRColorBufferPrecision._32Bits, a.hdrColorBufferPrecision, name + " hdrColorBufferPrecision");
            Assert.AreEqual(msaa, a.msaaSampleCount, name + " msaaSampleCount");
            Assert.AreEqual(scale, a.renderScale, name + " renderScale");
            Assert.AreEqual(ColorGradingMode.LowDynamicRange, a.colorGradingMode, name + " colorGradingMode");

            var renderer = AssetDatabase.LoadAssetAtPath<UniversalRendererData>(Dir + name + "_Renderer.asset");
            Assert.IsNotNull(renderer, name + " renderer is missing");
            var list = new SerializedObject(a).FindProperty("m_RendererDataList");
            Assert.AreEqual(1, list.arraySize, name + " renderer count");
            Assert.AreSame(renderer, list.GetArrayElementAtIndex(0).objectReferenceValue, name + " uses its own renderer");
        }

        [Test]
        public void ColorSpaceAndPipeline()
        {
            Assert.AreEqual(ColorSpace.Linear, PlayerSettings.colorSpace);

            var pc = Load("PC");
            var mobile = Load("Mobile");
            Assert.AreSame(pc, GraphicsSettings.defaultRenderPipeline, "default pipeline is the PC asset");
            Assert.IsTrue(((UniversalRenderPipelineAsset)GraphicsSettings.defaultRenderPipeline).supportsHDR);

            CheckAsset("PC", 4, 1f);
            CheckAsset("Mobile", 1, 0.8f);

            CollectionAssert.AreEqual(new[] { "PC", "Mobile" }, QualitySettings.names);
            Assert.AreSame(pc, QualitySettings.GetRenderPipelineAssetAt(0), "PC level pipeline");
            Assert.AreSame(mobile, QualitySettings.GetRenderPipelineAssetAt(1), "Mobile level pipeline");
        }
    }
}
