using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Wc3Effects.Tests
{
    public class SmokeTests
    {
        [Test]
        public void ColorSpaceAndPipeline()
        {
            Assert.AreEqual(ColorSpace.Linear, PlayerSettings.colorSpace);

            var pc = GraphicsSettings.defaultRenderPipeline as UniversalRenderPipelineAsset;
            Assert.IsNotNull(pc, "default render pipeline is not a URP asset");
            Assert.IsTrue(pc.supportsHDR);

            var mobile = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>("Assets/Settings/Mobile_RPAsset.asset");
            Assert.IsNotNull(mobile, "Assets/Settings/Mobile_RPAsset.asset is missing");
            Assert.AreEqual(0.8f, mobile.renderScale);
        }
    }
}
