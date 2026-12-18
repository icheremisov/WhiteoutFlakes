using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace EffectKit.Tests
{
    /// <summary>
    /// <c>EffectKit/Layer</c> drawn over a flat background into a linear HDR target, read back as 8-bit gamma
    /// and held against the source renderer's gamma blend (the exporter's fixtures) and the spec §6.10 emulation.
    /// </summary>
    public class GammaPixelTests
    {
        const string Dir = "Assets/EffectFixtures/LayeredEffect/";
        const double B = LayerKeys.DefaultBackground;

        [Serializable] class Row { public string mode; public float background; public float[] s; public float a; public float[] expected8; }
        [Serializable] class Expected { public Row[] gamma; }
        [Serializable] class LayerEntry { public int geoset; public int material; public int layer; public string gxAlpha; }
        [Serializable] class Package { public LayerEntry[] layers; }

        class Errors { public double vsExpected, vsReference; }

        Shader shader;
        RenderTexture target;
        Texture2D readback;
        Mesh quad;
        Row[] rows;

        [OneTimeSetUp]
        public void SetUp()
        {
            shader = Shader.Find(LayerKeys.ShaderName);
            target = new RenderTexture(new RenderTextureDescriptor(1, 1, GraphicsFormat.R16G16B16A16_SFloat, 0));
            target.Create();
            readback = new Texture2D(1, 1, TextureFormat.RGBAFloat, false, true);
            quad = new Mesh
            {
                vertices = new[] { new Vector3(-1, -1, 0), new Vector3(-1, 1, 0), new Vector3(1, 1, 0), new Vector3(1, -1, 0) },
                uv = new[] { new Vector2(0, 0), new Vector2(0, 1), new Vector2(1, 1), new Vector2(1, 0) },
                triangles = new[] { 0, 1, 2, 0, 2, 3 },
            };
            var path = Dir + "expected.json";
            Assert.IsTrue(File.Exists(path), path + " is missing: regenerate the fixtures (unity_export_test \"[.fixtures]\")");
            rows = JsonUtility.FromJson<Expected>(File.ReadAllText(path)).gamma;
        }

        [OneTimeTearDown]
        public void TearDown()
        {
            UnityEngine.Object.DestroyImmediate(target);
            UnityEngine.Object.DestroyImmediate(readback);
            UnityEngine.Object.DestroyImmediate(quad);
        }

        static double Lin(double g) => g <= 0.04045 ? g / 12.92 : Math.Pow((g + 0.055) / 1.055, 2.4);
        static double Gam(double l) => l <= 0.0031308 ? l * 12.92 : 1.055 * Math.Pow(l, 1 / 2.4) - 0.055;
        static double Gamma8(float linear) => Gam(Math.Clamp(linear, 0, 1)) * 255;

        /// <summary>The §6.10 emulation as the exporter's estimator has it (unity_gamma.cpp), in 8-bit gamma.</summary>
        static double Emulated(LayerBlend mode, double s, double a, double d)
        {
            var l = mode switch
            {
                LayerBlend.Modulate => Lin(d) * Lin(s),
                LayerBlend.Modulate2X => Lin(d) * Lin(2 * s),
                LayerBlend.Add => Lin(d) + Lin(B + s * a) - Lin(B),
                LayerBlend.Blend => Lin(d) * (1 - a) + Lin(s) * a,
                _ => Lin(s),
            };
            return Gam(Math.Clamp(l, 0, 1)) * 255;
        }

        /// <summary>A 1×1 texture whose texel samples to the linear value of gamma <paramref name="rgb"/>.</summary>
        static Texture2D Solid(float[] rgb, float a)
        {
            var t = new Texture2D(1, 1, TextureFormat.RGBAFloat, false, true) { filterMode = FilterMode.Point };
            t.SetPixel(0, 0, new Color((float)Lin(rgb[0]), (float)Lin(rgb[1]), (float)Lin(rgb[2]), a));
            t.Apply();
            return t;
        }

        /// <summary>the source renderer's own blend state of <paramref name="mode"/>, as the <c>.effect.json</c> carries it.</summary>
        internal static (BlendMode src, BlendMode dst) FxBlend(LayerBlend mode) => mode switch
        {
            LayerBlend.Blend => (BlendMode.SrcAlpha, BlendMode.OneMinusSrcAlpha),
            LayerBlend.Add => (BlendMode.SrcAlpha, BlendMode.One),
            LayerBlend.Modulate => (BlendMode.DstColor, BlendMode.Zero),
            LayerBlend.Modulate2X => (BlendMode.DstColor, BlendMode.SrcColor),
            _ => (BlendMode.One, BlendMode.Zero),
        };

        /// <summary>A material of <paramref name="mode"/>, set up as the importer sets it up.</summary>
        Material Layer(LayerBlend mode, Texture texture, float alphaRef = 0)
        {
            Assert.IsNotNull(shader, LayerKeys.ShaderName + " shader is missing");
            var m = new Material(shader);
            var (src, dst) = FxBlend(mode);
            LayerKeys.ApplyMode(m, mode, src, dst);
            m.SetTexture(LayerKeys.MainTex, texture);
            m.SetFloat(LayerKeys.ZWrite, 0);
            m.SetFloat(LayerKeys.ZTest, (float)CompareFunction.Always);
            m.SetFloat(LayerKeys.Cull, (float)CullMode.Off);
            m.SetFloat(LayerKeys.Unshaded, 1);
            m.SetFloat(LayerKeys.B, (float)B);
            m.SetFloat(LayerKeys.AlphaRef, alphaRef);
            return m;
        }

        /// <summary>The linear pixel after clearing to gamma <paramref name="background"/> and drawing <paramref name="m"/>.</summary>
        Color Draw(Material m, float background)
        {
            using var cmd = new CommandBuffer { name = "Fx gamma pixel" };
            var d = (float)Lin(background);
            cmd.SetRenderTarget(target);
            cmd.ClearRenderTarget(false, true, new Color(d, d, d, 1));
            if (m != null)
            {
                cmd.SetViewProjectionMatrices(Matrix4x4.identity, Matrix4x4.identity);
                cmd.DrawMesh(quad, Matrix4x4.identity, m, 0, 0);
            }
            Graphics.ExecuteCommandBuffer(cmd);
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            readback.ReadPixels(new Rect(0, 0, 1, 1), 0, 0, false);
            RenderTexture.active = previous;
            return readback.GetPixel(0, 0);
        }

        /// <summary>Row <paramref name="row"/> drawn as <paramref name="mode"/>, in 8-bit gamma per channel.</summary>
        double[] Measure(LayerBlend mode, Row row, float alphaRef = 0)
        {
            var texture = Solid(row.s, row.a);
            var m = Layer(mode, texture, alphaRef);
            try
            {
                var c = Draw(m, row.background);
                return new[] { Gamma8(c.r), Gamma8(c.g), Gamma8(c.b) };
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(m);
                UnityEngine.Object.DestroyImmediate(texture);
            }
        }

        /// <summary>The fixture rows of <paramref name="mode"/>, with the largest error per background.</summary>
        SortedDictionary<float, Errors> Run(LayerBlend mode)
        {
            var errors = new SortedDictionary<float, Errors>();
            foreach (var row in rows.Where(r => r.mode == mode.ToString()))
            {
                var measured = Measure(mode, row);
                if (!errors.TryGetValue(row.background, out var e))
                    errors[row.background] = e = new Errors();
                for (var k = 0; k < 3; ++k)
                {
                    e.vsExpected = Math.Max(e.vsExpected, Math.Abs(measured[k] - row.expected8[k]));
                    e.vsReference = Math.Max(e.vsReference, Math.Abs(measured[k] - Emulated(mode, row.s[k], row.a, row.background)));
                }
            }
            Assert.IsNotEmpty(errors, "no fixture rows for " + mode);
            foreach (var (bg, e) in errors)
                TestContext.Out.WriteLine($"{mode} background {bg:0.00}: max |d| vs expected8 {e.vsExpected:0.00}, vs reference {e.vsReference:0.00}");
            return errors;
        }

        /// <summary>report.txt's maxAbs8 per background, for the layers of <paramref name="mode"/>.</summary>
        static Dictionary<double, double> ReportBound(LayerBlend mode)
        {
            var package = JsonUtility.FromJson<Package>(File.ReadAllText(Dir + "LayeredEffect.effect.json"));
            var bound = new Dictionary<double, double>();
            foreach (var line in File.ReadAllLines(Dir + "LayeredEffect_Report.txt"))
            {
                var head = Regex.Match(line, @"^layer geoset (\d+) material (\d+) layer (\d+):");
                if (!head.Success)
                    continue;
                var layer = package.layers.Single(l => l.geoset == int.Parse(head.Groups[1].Value) &&
                                                       l.material == int.Parse(head.Groups[2].Value) &&
                                                       l.layer == int.Parse(head.Groups[3].Value));
                if (layer.gxAlpha != mode.ToString())
                    continue;
                foreach (Match m in Regex.Matches(line, @"background ([\d.]+): ([\d.]+)/"))
                {
                    var bg = double.Parse(m.Groups[1].Value, System.Globalization.CultureInfo.InvariantCulture);
                    var max = double.Parse(m.Groups[2].Value, System.Globalization.CultureInfo.InvariantCulture);
                    bound[bg] = bound.TryGetValue(bg, out var b) ? Math.Max(b, max) : max;
                }
            }
            Assert.IsNotEmpty(bound, "report.txt has no line for a " + mode + " layer");
            return bound;
        }

        static void Check(List<string> failures, bool ok, string message)
        {
            if (!ok)
                failures.Add(message);
        }

        [Test]
        public void OpaqueMatchesFx()
        {
            var failures = new List<string>();
            foreach (var (bg, e) in Run(LayerBlend.Opaque))
            {
                Check(failures, e.vsReference <= 1, $"background {bg}: {e.vsReference:0.00} from the §6.10 reference");
                Check(failures, e.vsExpected <= 1, $"background {bg}: {e.vsExpected:0.00} from expected8");
            }
            Assert.IsEmpty(failures, string.Join("\n", failures));
        }

        // lin(d)·lin(s) is source's d·s only for a pure power curve; the sRGB toe's deviation
        // from expected8 is logged by Run, not bounded (spec §6.10).
        [TestCase(LayerBlend.Modulate)]
        [TestCase(LayerBlend.Modulate2X)]
        public void MultiplyModesMatchEmulation(LayerBlend mode)
        {
            var failures = new List<string>();
            foreach (var (bg, e) in Run(mode))
                Check(failures, e.vsReference <= 1, $"background {bg}: {e.vsReference:0.00} from the §6.10 reference");
            Assert.IsEmpty(failures, string.Join("\n", failures));
        }

        [TestCase(LayerBlend.Add)]
        [TestCase(LayerBlend.Blend)]
        public void BlendedModesWithinReport(LayerBlend mode)
        {
            var bound = ReportBound(mode);
            var failures = new List<string>();
            foreach (var (bg, e) in Run(mode))
            {
                Check(failures, e.vsReference <= 1, $"background {bg}: {e.vsReference:0.00} from the §6.10 reference");
                if (mode == LayerBlend.Add && Mathf.Approximately(bg, (float)B))
                    Check(failures, e.vsExpected <= 1, $"background {bg}: {e.vsExpected:0.00} from expected8 over B");
                // report.txt rounds the background to two places.
                if (bound.TryGetValue(Math.Round(bg, 2), out var max))
                    Check(failures, e.vsExpected <= max + 1, $"background {bg}: {e.vsExpected:0.00} from expected8, report {max:0.00}");
            }
            Assert.IsEmpty(failures, string.Join("\n", failures));
        }

        [Test]
        public void AlphaKeyCutsBelowRef()
        {
            const float alphaRef = LayerKeys.AlphaKeyRef;
            var failures = new List<string>();
            foreach (var row in rows.Where(r => r.mode == nameof(LayerBlend.Opaque)))
            {
                var measured = Measure(LayerBlend.AlphaKey, row, alphaRef);
                for (var k = 0; k < 3; ++k)
                {
                    var want = row.a >= alphaRef ? row.expected8[k] : row.background * 255.0;
                    Check(failures, Math.Abs(measured[k] - want) <= (row.a >= alphaRef ? 1 : 0.5),
                          $"background {row.background}, a {row.a}, channel {k}: {measured[k]:0.00}, want {want:0.00}");
                }
            }
            Assert.IsEmpty(failures, string.Join("\n", failures));
        }

        [Test]
        public void Mod2XNeedsHdr()
        {
            Assert.AreEqual(GraphicsFormat.R16G16B16A16_SFloat, target.graphicsFormat);
            var white = Solid(new[] { 1f, 1f, 1f }, 1);
            var m = Layer(LayerBlend.Modulate2X, white);
            var want = Lin(0.5) * Lin(2);
            Assert.Greater(want, 1.0);
            Assert.AreEqual(want, Draw(m, 0.5f).r, want * 2e-3, "Mod2X over 0.5 is kept above 1 until read");
            UnityEngine.Object.DestroyImmediate(m);
            UnityEngine.Object.DestroyImmediate(white);
        }

        [Test]
        public void ClearHoldsLinearBackground()
        {
            Assert.AreEqual(Lin(0.5), Draw(null, 0.5f).r, 1e-3);
        }

        [Test]
        public void SourceColorIsComputedInGamma()
        {
            var created = new List<UnityEngine.Object>();
            double[] Shot(Material m, float background)
            {
                created.Add(m);
                var c = Draw(m, background);
                return new[] { Gamma8(c.r), Gamma8(c.g), Gamma8(c.b) };
            }
            Texture2D Tex(Texture2D t)
            {
                created.Add(t);
                return t;
            }
            var failures = new List<string>();
            void Expect(string what, double[] got, double r, double g, double b)
            {
                var want = new[] { r * 255, g * 255, b * 255 };
                for (var k = 0; k < 3; ++k)
                    Check(failures, Math.Abs(got[k] - want[k]) <= 1, $"{what} channel {k}: {got[k]:0.00}, want {want[k]:0.00}");
            }

            // The geoset colour multiplies the texel as gamma values.
            var tinted = Layer(LayerBlend.Opaque, Tex(Solid(new[] { 0.5f, 0.5f, 0.5f }, 1)));
            tinted.SetColor(LayerKeys.GeosetColor, new Color(0.2f, 0.6f, 0.9f));
            Expect("geoset colour", Shot(tinted, 0), 0.1, 0.3, 0.45);

            // A replaceable texture is tinted by the team colour.
            var team = Layer(LayerBlend.Opaque, Tex(Solid(new[] { 1f, 1f, 1f }, 1)));
            team.EnableKeyword(LayerKeys.Replaceable);
            team.SetColor(LayerKeys.TeamColor, new Color(1f, 0.25f, 0f));
            Expect("team colour", Shot(team, 0), 1, 0.25, 0);

            // Modulate carries the combined alpha in red, the geoset colour dropped.
            var modulate = Layer(LayerBlend.Modulate, Tex(Solid(new[] { 1f, 1f, 1f }, 1)));
            modulate.SetFloat(LayerKeys.LayerAlpha, 0.5f);
            modulate.SetColor(LayerKeys.GeosetColor, new Color(0.2f, 0.6f, 0.9f));
            Expect("modulate alpha", Shot(modulate, 1), 0.5, 1, 1);

            // An 8-bit sRGB texture, as the importer sets textures up, reads back its own bytes.
            var bytes = Tex(new Texture2D(1, 1, TextureFormat.RGBA32, false, false) { filterMode = FilterMode.Point });
            bytes.SetPixels32(new[] { new Color32(51, 153, 230, 255) });
            bytes.Apply();
            Expect("srgb texture", Shot(Layer(LayerBlend.Opaque, bytes), 0), 51 / 255.0, 153 / 255.0, 230 / 255.0);

            foreach (var o in created)
                UnityEngine.Object.DestroyImmediate(o);
            Assert.IsEmpty(failures, string.Join("\n", failures));
        }
    }
}
