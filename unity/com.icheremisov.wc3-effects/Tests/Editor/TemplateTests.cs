using System;
using System.Collections.Generic;
using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.VFX;

namespace Wc3Effects.Tests
{
    public class TemplateTests
    {
        static readonly string[] Modes = { "Blend", "Additive", "AlphaKey", "Modulate", "Mod2X" };
        static readonly string[] Spaces = { "Local", "World" };
        static readonly int[] Tiers = { 128, 512, 2048, 8192 };

        static IEnumerable<string> Paths =>
            from m in Modes from s in Spaces from t in Tiers
            select $"Packages/com.icheremisov.wc3-effects/VFX/PE2_{m}_{s}_{t}.vfx";

        static readonly (string name, Type type)[] Contract =
        {
            ("Wc3Texture", typeof(Texture2D)),
            ("Wc3FlipBook", typeof(Vector2)),
            ("Wc3Color0", typeof(Vector4)), ("Wc3Color1", typeof(Vector4)), ("Wc3Color2", typeof(Vector4)),
            ("Wc3Size", typeof(Vector3)), ("Wc3HeadLife", typeof(Vector3)), ("Wc3HeadDecay", typeof(Vector3)),
            ("Wc3TailLife", typeof(Vector3)), ("Wc3TailDecay", typeof(Vector3)),
            ("Wc3MidTime", typeof(float)), ("Wc3LifeSpan", typeof(float)), ("Wc3TailLength", typeof(float)),
            ("Wc3Longitude", typeof(float)), ("Wc3GammaB", typeof(float)), ("Wc3UnitScale", typeof(float)),
            ("Wc3HeadOn", typeof(bool)), ("Wc3TailOn", typeof(bool)), ("Wc3XYQuad", typeof(bool)),
            ("Wc3AgeJitter", typeof(bool)),
            ("Wc3Rate", typeof(float)), ("Wc3Speed", typeof(float)), ("Wc3Variation", typeof(float)),
            ("Wc3Latitude", typeof(float)), ("Wc3Gravity", typeof(float)), ("Wc3Width", typeof(float)),
            ("Wc3Length", typeof(float)),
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
                CollectionAssert.Contains(events, "Wc3Squirt", path);
            }
        }

        // The graph's shape, read off the template's YAML: a regeneration that drops a setting
        // still imports and spawns.
        [Test]
        public void TemplatesKeepTheirSettings()
        {
            foreach (var m in Modes)
            foreach (var s in Spaces)
            foreach (var t in Tiers)
            {
                var path = $"Packages/com.icheremisov.wc3-effects/VFX/PE2_{m}_{s}_{t}.vfx";
                var yaml = System.IO.File.ReadAllText(FileUtil.GetPhysicalPath(path));
                var lines = yaml.Split('\n').Select(l => l.TrimEnd('\r')).ToList();
                void Has(string line, int times = 1) =>
                    Assert.AreEqual(times, lines.Count(l => l == line), $"{path}: \"{line}\"");
                Has($"  capacity: {t}");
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
            foreach (var path in Paths.Where(p => p.Contains($"/PE2_{mode}_")))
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
            from m in RibbonModes from t in Tiers
            select $"Packages/com.icheremisov.wc3-effects/VFX/Ribbon_{m}_{t}.vfx";

        // What the importer sets and what Wc3RibbonSource sets every tick.
        static readonly (string name, Type type)[] RibbonContract =
        {
            ("Wc3Texture", typeof(Texture2D)), ("Wc3FlipBook", typeof(Vector2)), ("Wc3GammaB", typeof(float)),
            ("Wc3Life", typeof(float)), ("Wc3Gravity", typeof(float)),
            ("Wc3PrevPos", typeof(Vector3)), ("Wc3CurrPos", typeof(Vector3)), ("Wc3PrevDir", typeof(Vector3)),
            ("Wc3CurrDir", typeof(Vector3)), ("Wc3PrevUp", typeof(Vector3)), ("Wc3CurrUp", typeof(Vector3)),
            ("Wc3Above", typeof(float)), ("Wc3Below", typeof(float)), ("Wc3Dt", typeof(float)),
            ("Wc3CarryAtEntry", typeof(float)), ("Wc3OoSpan", typeof(float)), ("Wc3Count", typeof(int)),
            ("Wc3Step", typeof(float)), ("Wc3Epoch", typeof(float)),
            ("Wc3Rgb", typeof(Vector3)), ("Wc3Alpha", typeof(float)), ("Wc3Cell", typeof(float)),
        };

        [Test]
        public void EveryRibbonTemplateExists()
        {
            var missing = RibbonPaths.Where(p => AssetDatabase.LoadAssetAtPath<VisualEffectAsset>(p) == null).ToList();
            Assert.IsEmpty(missing, "missing templates (Wc3/Generate Ribbon Templates):\n" + string.Join("\n", missing));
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
                CollectionAssert.Contains(events, "Wc3Emit", path);
            }
        }

        // The strip's shape, read off the YAML: one strip of tier edges, custom u, no VFX aging.
        [Test]
        public void RibbonTemplatesKeepTheirSettings()
        {
            foreach (var m in RibbonModes)
            foreach (var t in Tiers)
            {
                var path = $"Packages/com.icheremisov.wc3-effects/VFX/Ribbon_{m}_{t}.vfx";
                var yaml = System.IO.File.ReadAllText(FileUtil.GetPhysicalPath(path));
                var lines = yaml.Split('\n').Select(l => l.TrimEnd('\r')).ToList();
                void Has(string line, int times = 1) =>
                    Assert.AreEqual(times, lines.Count(l => l == line), $"{path}: \"{line}\"");
                Has("  dataType: 1");
                Has("  stripCapacity: 1");
                Has($"  particlePerStripCount: {t}");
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
