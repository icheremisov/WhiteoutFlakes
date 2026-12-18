using System;
using System.Collections.Generic;
using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.VFX;

namespace EffectKit.Tests
{
    public class TemplateTests
    {
        static readonly string[] Modes = { "Blend", "Additive", "AlphaKey", "Modulate", "Mod2X" };
        static readonly string[] Spaces = { "Local", "World" };
        const int Capacity = 128;

        static IEnumerable<string> Paths =>
            from m in Modes from s in Spaces
            select $"Packages/com.icheremisov.effect-kit/VFX/Sprite_{m}_{s}_{Capacity}.vfx";

        static readonly (string name, Type type)[] Contract =
        {
            ("FxTexture", typeof(Texture2D)),
            ("FxFlipBook", typeof(Vector2)),
            ("FxColor0", typeof(Vector4)), ("FxColor1", typeof(Vector4)), ("FxColor2", typeof(Vector4)),
            ("FxSize", typeof(Vector3)), ("FxHeadLife", typeof(Vector3)), ("FxHeadDecay", typeof(Vector3)),
            ("FxTailLife", typeof(Vector3)), ("FxTailDecay", typeof(Vector3)),
            ("FxMidTime", typeof(float)), ("FxLifeSpan", typeof(float)), ("FxTailLength", typeof(float)),
            ("FxLongitude", typeof(float)), ("FxGammaB", typeof(float)), ("FxUnitScale", typeof(float)),
            ("FxHeadOn", typeof(bool)), ("FxTailOn", typeof(bool)), ("FxXYQuad", typeof(bool)),
            ("FxAgeJitter", typeof(bool)),
            ("FxRate", typeof(float)), ("FxSpeed", typeof(float)), ("FxVariation", typeof(float)),
            ("FxLatitude", typeof(float)), ("FxGravity", typeof(float)), ("FxWidth", typeof(float)),
            ("FxLength", typeof(float)),
        };

        static VisualEffectAsset Load(string path)
        {
            var asset = AssetDatabase.LoadAssetAtPath<VisualEffectAsset>(path);
            Assert.IsNotNull(asset, path + " is missing");
            return asset;
        }

        [Test]
        public void EveryTemplateExists()
        {
            var missing = Paths.Where(p => AssetDatabase.LoadAssetAtPath<VisualEffectAsset>(p) == null).ToList();
            Assert.IsEmpty(missing, "missing templates:\n" + string.Join("\n", missing));
        }

        [Test]
        public void TemplatesExposeTheContract()
        {
            var exposed = new List<VFXExposedProperty>();
            foreach (var path in Paths)
            {
                exposed.Clear();
                var asset = Load(path);
                asset.GetExposedProperties(exposed);
                foreach (var (name, type) in Contract)
                {
                    var p = exposed.FirstOrDefault(e => e.name == name);
                    Assert.IsNotNull(p.name, $"{path} does not expose {name}");
                    // The asset reports every texture as Texture; its dimension tells a 2D one.
                    if (type == typeof(Texture2D))
                    {
                        Assert.AreEqual(typeof(Texture), p.type, $"{path}: {name}");
                        Assert.AreEqual(TextureDimension.Tex2D,
                            asset.GetTextureDimension(Shader.PropertyToID(name)), $"{path}: {name}");
                    }
                    else
                        Assert.AreEqual(type, p.type, $"{path}: {name}");
                }
            }
        }

        [Test]
        public void TemplatesHaveSquirtEvent()
        {
            var events = new List<string>();
            foreach (var path in Paths)
            {
                events.Clear();
                Load(path).GetEvents(events);
                CollectionAssert.Contains(events, "FxSquirt", path);
            }
        }

        // The graph's shape, read off the template's YAML: a regeneration that drops a setting
        // still imports and spawns.
        [Test]
        public void TemplatesKeepTheirSettings()
        {
            foreach (var m in Modes)
            foreach (var s in Spaces)
            {
                var path = $"Packages/com.icheremisov.effect-kit/VFX/Sprite_{m}_{s}_{Capacity}.vfx";
                var yaml = System.IO.File.ReadAllText(FileUtil.GetPhysicalPath(path));
                var lines = yaml.Split('\n').Select(l => l.TrimEnd('\r')).ToList();
                void Has(string line, int times = 1) =>
                    Assert.AreEqual(times, lines.Count(l => l == line), $"{path}: \"{line}\"");
                Has($"  capacity: {Capacity}");
                Has($"  m_Space: {(s == "World" ? 1 : 0)}");
                Has("  sort: 2", 2);
                Has("  integration: 1");
                Has("  ageParticles: 0");
            }
        }

        // URP's blend factors per mode, as the import sets up each output's material from the
        // template's _Surface/_Blend: Modulate and Mod2X are URP's Multiply (DstColor, Zero).
        static (BlendMode src, BlendMode dst, int zWrite) Expected(string mode) => mode switch
        {
            "Blend" => (BlendMode.SrcAlpha, BlendMode.OneMinusSrcAlpha, 0),
            "Additive" => (BlendMode.SrcAlpha, BlendMode.One, 0),
            "AlphaKey" => (BlendMode.One, BlendMode.Zero, 1),
            _ => (BlendMode.DstColor, BlendMode.Zero, 0),
        };

        [Test]
        public void TemplatesBlendByMode()
        {
            foreach (var mode in Modes)
            foreach (var path in Paths.Where(p => p.Contains($"/Sprite_{mode}_")))
            {
                var materials = AssetDatabase.LoadAllAssetsAtPath(path).OfType<Material>().ToList();
                Assert.IsNotEmpty(materials, path + " has no output material");
                var (src, dst, zWrite) = Expected(mode);
                foreach (var m in materials)
                {
                    var where = $"{path} {m.name}";
                    Assert.AreEqual((float)src, m.GetFloat("_SrcBlend"), where + " _SrcBlend");
                    Assert.AreEqual((float)dst, m.GetFloat("_DstBlend"), where + " _DstBlend");
                    Assert.AreEqual(zWrite, (int)m.GetFloat("_ZWrite"), where + " _ZWrite");
                    Assert.AreEqual((float)CullMode.Off, m.GetFloat("_Cull"), where + " two-sided");
                }
            }
        }

        // ------------------------------------------------------------ Ribbon templates (stage 3)

        static readonly string[] RibbonModes = { "Opaque", "AlphaKey", "Blend", "Add", "Modulate", "Modulate2X" };

        static IEnumerable<string> RibbonPaths =>
            from m in RibbonModes
            select $"Packages/com.icheremisov.effect-kit/VFX/Ribbon_{m}_{Capacity}.vfx";

        // What the importer sets and what RibbonSource sets every tick.
        static readonly (string name, Type type)[] RibbonContract =
        {
            ("FxTexture", typeof(Texture2D)), ("FxFlipBook", typeof(Vector2)), ("FxGammaB", typeof(float)),
            ("FxLife", typeof(float)), ("FxGravity", typeof(float)),
            ("FxPrevPos", typeof(Vector3)), ("FxCurrPos", typeof(Vector3)), ("FxPrevDir", typeof(Vector3)),
            ("FxCurrDir", typeof(Vector3)), ("FxPrevUp", typeof(Vector3)), ("FxCurrUp", typeof(Vector3)),
            ("FxAbove", typeof(float)), ("FxBelow", typeof(float)), ("FxDt", typeof(float)),
            ("FxCarryAtEntry", typeof(float)), ("FxOoSpan", typeof(float)), ("FxCount", typeof(int)),
            ("FxStep", typeof(float)), ("FxEpoch", typeof(float)),
            ("FxRgb", typeof(Vector3)), ("FxAlpha", typeof(float)), ("FxCell", typeof(float)),
        };

        [Test]
        public void EveryRibbonTemplateExists()
        {
            var missing = RibbonPaths.Where(p => AssetDatabase.LoadAssetAtPath<VisualEffectAsset>(p) == null).ToList();
            Assert.IsEmpty(missing, "missing templates (EffectKit/Generate Ribbon Templates):\n" + string.Join("\n", missing));
        }

        [Test]
        public void RibbonTemplatesExposeTheContract()
        {
            var exposed = new List<VFXExposedProperty>();
            var events = new List<string>();
            foreach (var path in RibbonPaths)
            {
                exposed.Clear();
                var asset = Load(path);
                asset.GetExposedProperties(exposed);
                foreach (var (name, type) in RibbonContract)
                {
                    var p = exposed.FirstOrDefault(e => e.name == name);
                    Assert.IsNotNull(p.name, $"{path} does not expose {name}");
                    Assert.AreEqual(type == typeof(Texture2D) ? typeof(Texture) : type, p.type, $"{path}: {name}");
                }
                events.Clear();
                asset.GetEvents(events);
                CollectionAssert.Contains(events, "FxEmit", path);
            }
        }

        // The strip's shape, read off the YAML: one strip of tier edges, custom u, no VFX aging.
        [Test]
        public void RibbonTemplatesKeepTheirSettings()
        {
            foreach (var m in RibbonModes)
            {
                var path = $"Packages/com.icheremisov.effect-kit/VFX/Ribbon_{m}_{Capacity}.vfx";
                var yaml = System.IO.File.ReadAllText(FileUtil.GetPhysicalPath(path));
                var lines = yaml.Split('\n').Select(l => l.TrimEnd('\r')).ToList();
                void Has(string line, int times = 1) =>
                    Assert.AreEqual(times, lines.Count(l => l == line), $"{path}: \"{line}\"");
                Has("  dataType: 1");
                Has("  stripCapacity: 1");
                Has($"  particlePerStripCount: {Capacity}");
                Has("  m_Space: 1");
                Has("  integration: 1");
                Has("  ageParticles: 0");
                Assert.IsTrue(lines.Any(l => l.Trim() == "tilingMode: 2"), $"{path}: custom tiling");
            }
        }

        static (BlendMode src, BlendMode dst, int zWrite) ExpectedRibbon(string mode) => mode switch
        {
            "Blend" => (BlendMode.SrcAlpha, BlendMode.OneMinusSrcAlpha, 0),
            "Add" => (BlendMode.SrcAlpha, BlendMode.One, 0),
            "Opaque" or "AlphaKey" => (BlendMode.One, BlendMode.Zero, 1),
            _ => (BlendMode.DstColor, BlendMode.Zero, 0),
        };

        [Test]
        public void RibbonTemplatesBlendByMode()
        {
            foreach (var mode in RibbonModes)
            foreach (var path in RibbonPaths.Where(p => p.Contains($"/Ribbon_{mode}_")))
            {
                var materials = AssetDatabase.LoadAllAssetsAtPath(path).OfType<Material>().ToList();
                Assert.IsNotEmpty(materials, path + " has no output material");
                var (src, dst, zWrite) = ExpectedRibbon(mode);
                foreach (var m in materials)
                {
                    var where = $"{path} {m.name}";
                    Assert.AreEqual((float)src, m.GetFloat("_SrcBlend"), where + " _SrcBlend");
                    Assert.AreEqual((float)dst, m.GetFloat("_DstBlend"), where + " _DstBlend");
                    Assert.AreEqual(zWrite, (int)m.GetFloat("_ZWrite"), where + " _ZWrite");
                    Assert.AreEqual((float)CullMode.Off, m.GetFloat("_Cull"), where + " two-sided");
                }
            }
        }
    }
}
