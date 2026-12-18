#if UNITY_EDITOR
using System;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.TestTools;
using static EffectKit.Tests.RuntimeFixtures;
using Object = UnityEngine.Object;

namespace EffectKit.Tests
{
    // SpritePixelEffect's still particles, each a quad over the whole frame, read back from a float target and held
    // to the §6.10 emulation and to source's gamma blend, with the tolerances of GammaPixelTests (8-bit gamma steps).
    // SpriteOrientEffect's moving ones, seen from above, held to the renderer's XY-quad and tail geometry.
    public class ParticlePixelTests
    {
        const string Fx = "SpritePixelEffect";
        const float Step = 1f / 60;
        const int Size = 16;
        // Age in steps, the birth step included, nearest the middle of each cell's 0.125 s (cells 0-3 over 0-0.5 s).
        static readonly int[] CellSteps = { 4, 11, 19, 26 };
        // The second half of life: cell 3 (white), colour (0.8, 0.6, 0.4), alpha 128.
        const int LateSteps = 40;
        static readonly double[] Late = { 0.8, 0.6, 0.4 };
        const double LateAlpha = 128 / 255.0;

        Camera m_Camera;
        RenderTexture m_Target;
        Texture2D m_Readback;
        int m_Size;

        void Frame(int size)
        {
            Object.Destroy(m_Target);
            Object.Destroy(m_Readback);
            m_Size = size;
            m_Target = new RenderTexture(size, size, 24, GraphicsFormat.R16G16B16A16_SFloat);
            m_Readback = new Texture2D(size, size, TextureFormat.RGBAFloat, false, true);
            m_Camera.targetTexture = m_Target;
        }

        [SetUp]
        public void SetUp()
        {
            m_Camera = new GameObject("camera").AddComponent<Camera>();
            // 1 m in front of the pivots at source (0, 0, 200), looking along source +x.
            m_Camera.transform.position = new Vector3(0, 200f / 128, -1);
            m_Camera.fieldOfView = 60;
            m_Camera.clearFlags = CameraClearFlags.SolidColor;
            m_Camera.allowMSAA = false;
            m_Camera.allowHDR = true;
            Frame(Size);
        }

        // A failed assert skips Shoot's own Destroy: its player would draw into the next test.
        [UnityTearDown]
        public IEnumerator TearDown()
        {
            Object.Destroy(m_Camera.gameObject);
            Object.Destroy(m_Target);
            Object.Destroy(m_Readback);
            foreach (var player in Object.FindObjectsByType<EffectPlayer>(FindObjectsInactive.Include))
                Object.Destroy(player.gameObject);
            yield return null;
        }

        static double Lin(double g) => g <= 0.04045 ? g / 12.92 : Math.Pow((g + 0.055) / 1.055, 2.4);
        static double Gam(double l) => l <= 0.0031308 ? l * 12.92 : 1.055 * Math.Pow(l, 1 / 2.4) - 0.055;
        static double Gamma8(double linear) => Gam(Math.Clamp(linear, 0, 1)) * 255;
        static double B => Data(Fx).gammaBackground;

        /// <summary>The §6.10 emulation, linear and unclamped.</summary>
        static double Emulated(string mode, double s, double a, double d) => mode switch
        {
            "Modulate" => Lin(d) * Lin(s),
            "Mod2X" => Lin(d) * Lin(2 * s),
            "Additive" => Lin(d) + Lin(B + s * a) - Lin(B),
            "Blend" => Lin(d) * (1 - a) + Lin(s) * a,
            _ => Lin(s),
        };

        /// <summary>source's blend in gamma, 8-bit.</summary>
        static double ReferenceBlend(string mode, double s, double a, double d) => 255 * Math.Clamp(mode switch
        {
            "Modulate" => d * s,
            "Mod2X" => 2 * d * s,
            "Additive" => d + s * a,
            "Blend" => d * (1 - a) + s * a,
            _ => s,
        }, 0, 1);

        Color[] Capture()
        {
            m_Camera.Render();
            var active = RenderTexture.active;
            RenderTexture.active = m_Target;
            m_Readback.ReadPixels(new Rect(0, 0, m_Size, m_Size), 0, 0, false);
            RenderTexture.active = active;
            return m_Readback.GetPixels();
        }

        Color Center(Color[] pixels) => pixels[m_Size / 2 * m_Size + m_Size / 2];

        /// <summary>
        /// Plays Stand with only the <paramref name="keep"/> emitters over <paramref name="background"/> (gamma) and
        /// renders once their particle is <paramref name="steps"/> steps old; <paramref name="times"/> gets the
        /// clock then.
        /// </summary>
        IEnumerator Shoot(string[] keep, float background, int steps, List<Color[]> result, string fx = Fx,
                          List<float> times = null)
        {
            m_Camera.backgroundColor = new Color(background, background, background, 1);
            var player = Spawn(fx);
            player.autoStand = false;
            var binders = player.GetComponentsInChildren<EmitterBinder>();
            Assert.AreEqual(Data(fx).spriteEmitters.Length, binders.Length, "emitters");
            var bursts = 0;
            foreach (var b in binders)
            {
                if (keep.Contains(b.Emitter.name))
                    b.Squirted += count => bursts += count;
                else
                    b.gameObject.SetActive(false);
            }
            player.Play("Stand");
            yield return null;
            var empty = Center(Capture());
            Assert.AreEqual(Lin(background), empty.r, 1e-3, "the cleared frame is not the background");

            var age = 0;
            var now = 0f;
            for (var k = 0; k < 120 && age < steps; k++)
            {
                now = (k + 1) * Step;
                player.Advance(Step);
                if (bursts > 0)
                    ++age;
                yield return null;
            }
            Assert.AreEqual(keep.Length, bursts, "one particle per emitter");
            Assert.AreEqual(steps, age, "the emitters never squirted");
            result.Add(Capture());
            times?.Add(now);
            Object.Destroy(player.gameObject);
        }

        static IEnumerable<string> Modes() => new[] { "Blend", "Additive", "Modulate", "Mod2X", "AlphaKey" };

        // The export's error bound for an emitter (report.txt, the blended modes as stage 1's layers), per background.
        static Dictionary<double, double> ReportBound(string emitter)
        {
            var bound = new Dictionary<double, double>();
            foreach (var line in File.ReadAllLines($"Assets/EffectFixtures/{Fx}/{Fx}_Report.txt"))
            {
                if (!line.StartsWith($"emitter {emitter}: gamma blend emulated"))
                    continue;
                foreach (Match m in Regex.Matches(line, @"background ([\d.]+): ([\d.]+)/"))
                    bound[double.Parse(m.Groups[1].Value, CultureInfo.InvariantCulture)] =
                        double.Parse(m.Groups[2].Value, CultureInfo.InvariantCulture);
            }
            return bound;
        }

        [UnityTest]
        public IEnumerator ParticleGammaPerBlendMode([ValueSource(nameof(Modes))] string mode)
        {
            var failures = new List<string>();
            var bound = ReportBound(mode);
            Assert.AreEqual(mode != "AlphaKey", bound.Count > 0, "report lines for " + mode);
            foreach (var bg in new[] { 0f, (float)B, 0.5f })
            {
                var shots = new List<Color[]>();
                if (mode == "AlphaKey")
                {
                    // Kept while alpha is over 192 (cell 0, red), cut once it falls to 128.
                    yield return Shoot(new[] { mode }, bg, CellSteps[0], shots);
                    yield return Shoot(new[] { mode }, bg, LateSteps, shots);
                    var kept = Center(shots[0]);
                    var red = 1 - 0.2 * CellSteps[0] * Step / 0.5;
                    var want = new[] { red * 255, 0, 0 };
                    var cut = Center(shots[1]);
                    for (var c = 0; c < 3; ++c)
                    {
                        if (Math.Abs(Gamma8(kept[c]) - want[c]) > 1)
                            failures.Add($"kept over {bg}, channel {c}: {Gamma8(kept[c]):0.00}, want {want[c]:0.00}");
                        if (Math.Abs(Gamma8(cut[c]) - bg * 255) > 0.5)
                            failures.Add($"cut over {bg}, channel {c}: {Gamma8(cut[c]):0.00}, want {bg * 255:0.00}");
                    }
                    continue;
                }

                yield return Shoot(new[] { mode }, bg, LateSteps, shots);
                var pixel = Center(shots[0]);
                for (var c = 0; c < 3; ++c)
                {
                    var measured = Gamma8(pixel[c]);
                    var emulated = Gamma8(Emulated(mode, Late[c], LateAlpha, bg));
                    var reference = ReferenceBlend(mode, Late[c], LateAlpha, bg);
                    TestContext.Out.WriteLine($"{mode} over {bg:0.00}, channel {c}: {measured:0.00}, emulated {emulated:0.00}, source {reference:0.00}");
                    if (Math.Abs(measured - emulated) > 1)
                        failures.Add($"over {bg}, channel {c}: {measured:0.00} from the §6.10 reference {emulated:0.00}");
                    var limit = mode == "Additive" && Mathf.Approximately(bg, (float)B) ? 1 : bound[Math.Round(bg, 2)] + 1;
                    if (Math.Abs(measured - reference) > limit)
                        failures.Add($"over {bg}, channel {c}: {measured:0.00} from source {reference:0.00}, limit {limit:0.00}");
                }
            }
            Assert.IsEmpty(failures, string.Join("\n", failures));
            LogAssert.NoUnexpectedReceived();
        }

        [UnityTest]
        public IEnumerator Mod2XAboveOneNeedsHdr()
        {
            const float bg = 0.75f;
            var report = File.ReadAllLines($"Assets/EffectFixtures/{Fx}/{Fx}_Report.txt");
            Assert.IsTrue(report.Any(l => l.StartsWith("emitter Mod2X: gamma blend") && l.EndsWith("needs an HDR colour target (values > 1)")),
                          "report.txt should say Mod2X needs an HDR target");
            var shots = new List<Color[]>();
            yield return Shoot(new[] { "Mod2X" }, bg, LateSteps, shots);
            var pixel = Center(shots[0]);
            var want = Emulated("Mod2X", Late[0], LateAlpha, bg);
            Assert.Greater(want, 1.0);
            Assert.Greater(pixel.r, Lin(bg), "Mod2X over a bright background should brighten it");
            Assert.AreEqual(want, pixel.r, want * 2e-3, "Mod2X is kept above 1 until read");
        }

        [UnityTest]
        public IEnumerator FlipbookCellOrder()
        {
            // Cells 0-3 row by row from the image top: red, green, blue, white.
            var lit = new[] { new[] { true, false, false }, new[] { false, true, false }, new[] { false, false, true }, new[] { true, true, true } };
            var failures = new List<string>();
            for (var cell = 0; cell < 4; ++cell)
            {
                var shots = new List<Color[]>();
                yield return Shoot(new[] { "Blend" }, 0, CellSteps[cell], shots);
                var pixel = Center(shots[0]);
                var got = Enumerable.Range(0, 3).Select(c => Gamma8(pixel[c])).ToArray();
                for (var c = 0; c < 3; ++c)
                    if (lit[cell][c] ? got[c] < 50 : got[c] > 1)
                        failures.Add($"cell {cell} at {CellSteps[cell]} steps: rgb {got[0]:0.0} {got[1]:0.0} {got[2]:0.0}");
            }
            Assert.IsEmpty(failures, string.Join("\n", failures.Distinct()));
        }

        [UnityTest]
        public IEnumerator ZeroVelocityTailIsInvisible()
        {
            var bg = (float)B;
            foreach (var steps in new[] { CellSteps[0], LateSteps })
            {
                var shots = new List<Color[]>();
                yield return Shoot(new[] { "Tail" }, bg, steps, shots);
                for (var i = 0; i < shots[0].Length; ++i)
                {
                    var p = shots[0][i];
                    for (var c = 0; c < 3; ++c)
                    {
                        Assert.IsTrue(float.IsFinite(p[c]), $"{steps} steps: pixel {i} is {p[c]}");
                        Assert.AreEqual(bg * 255, Gamma8(p[c]), 0.5, $"{steps} steps: pixel {i}, channel {c}");
                    }
                }
            }
            LogAssert.NoUnexpectedReceived();
        }

        [UnityTest]
        public IEnumerator AlphaKeyWritesDepth()
        {
            // AlphaKey's kept particle in front of Additive's: the opaque one alone shows. Compared in linear,
            // unclamped, so an Additive drawn over it cannot hide in a channel already at 1.
            var alone = new List<Color[]>();
            yield return Shoot(new[] { "AlphaKey" }, 0, CellSteps[0], alone);
            var both = new List<Color[]>();
            yield return Shoot(new[] { "AlphaKey", "Additive" }, 0, CellSteps[0], both);
            var behind = new List<Color[]>();
            yield return Shoot(new[] { "Additive" }, 0, CellSteps[0], behind);
            Assert.Greater(Center(behind[0]).r, 0.1f, "Additive alone should show");
            for (var c = 0; c < 3; ++c)
                Assert.AreEqual(Center(alone[0])[c], Center(both[0])[c], 1e-3f, $"channel {c}");
        }

        [UnityTest]
        public IEnumerator AdditiveOverAlphaKeyBehind()
        {
            // Seen from the far side AlphaKey's particle is behind Additive's: source draws the opaque list first,
            // so Additive adds over it.
            m_Camera.transform.SetPositionAndRotation(new Vector3(0, 200f / 128, 1), Quaternion.Euler(0, 180, 0));
            var alone = new List<Color[]>();
            yield return Shoot(new[] { "AlphaKey" }, 0, CellSteps[0], alone);
            var both = new List<Color[]>();
            yield return Shoot(new[] { "AlphaKey", "Additive" }, 0, CellSteps[0], both);
            var front = new List<Color[]>();
            yield return Shoot(new[] { "Additive" }, 0, CellSteps[0], front);
            Assert.Greater(Center(front[0]).r, 0.1f, "Additive alone should show");
            for (var c = 0; c < 3; ++c)
                Assert.AreEqual(Center(alone[0])[c] + Center(front[0])[c], Center(both[0])[c], 2e-3f, $"channel {c}");
            LogAssert.NoUnexpectedReceived();
        }

        const string OrientFx = "SpriteOrientEffect";
        // SpriteOrientEffect's sizes in source units, a pixel each from TopDown: the heads' full width, the tail's
        // half width and its length factor.
        const float HeadWidth = 32, TailHalf = 4, TailLength = 1.5f;
        const int OrientSteps = 20;

        [Serializable]
        class Reference { public SequenceReference[] sequences; }

        [Serializable]
        class SequenceReference { public string name; public EmitterReference[] emitters; }

        [Serializable]
        class EmitterReference { public string name; public Sample[] samples; }

        [Serializable]
        class Sample { public float time; public int count; public float[] centroid; }

        // Straight down on the pivots, source (100, 0, 50); up the frame is Unity +z, a pixel is a source unit.
        void TopDown()
        {
            Frame(128);
            m_Camera.orthographic = true;
            m_Camera.orthographicSize = 0.5f;
            m_Camera.transform.SetPositionAndRotation(new Vector3(0, 5, 100f / 128), Quaternion.Euler(90, 0, 0));
        }

        // The viewer's particle at `time` and its velocity, from the first life's samples (no gravity: a line).
        static (Vector3 at, Vector3 velocity) Viewer(string emitter, float time)
        {
            var reference = JsonUtility.FromJson<Reference>(File.ReadAllText($"Assets/EffectFixtures/{OrientFx}/{OrientFx}.reference.json"));
            var life = reference.sequences.Single(s => s.name == "Stand").emitters.Single(e => e.name == emitter)
                .samples.SkipWhile(s => s.count == 0).TakeWhile(s => s.count == 8).ToArray();
            Assert.GreaterOrEqual(life.Length, 5, emitter + ": too few reference samples");
            Vector3 V(Sample s) => new(s.centroid[0], s.centroid[1], s.centroid[2]);
            var first = life.First();
            var velocity = (V(life.Last()) - V(first)) / (life.Last().time - first.time);
            return (V(first) + velocity * (time - first.time), velocity);
        }

        Color[] m_Shot;

        Color PixelAt(Vector3 world)
        {
            var p = m_Camera.WorldToScreenPoint(world);
            return m_Shot[(int)p.y * m_Size + (int)p.x];
        }

        static double[] Rgb8(Color c) => new[] { Gamma8(c.r), Gamma8(c.g), Gamma8(c.b) };

        static string Text(double[] rgb) => $"{rgb[0]:0} {rgb[1]:0} {rgb[2]:0}";

        static IEnumerable<string> XYQuads() => new[] { "Fast", "Slow" };

        [UnityTest]
        public IEnumerator XYQuadFollowsVelocity([ValueSource(nameof(XYQuads))] string emitter)
        {
            TopDown();
            var shots = new List<Color[]>();
            var times = new List<float>();
            yield return Shoot(new[] { emitter }, 0, OrientSteps, shots, OrientFx, times);
            m_Shot = shots[0];
            var (head, velocity) = Viewer(emitter, times[0]);
            Assert.AreEqual(0, velocity.y, 1e-6, "the fixture's velocity lies in the source XY plane");
            // The renderer's XY quad: up along the velocity, right = (vy, -vx) in source axes; texture top-left at
            // -right +up (its vc table).
            var up = velocity.normalized;
            var right = new Vector3(up.z, 0, -up.x);
            var w = HeadWidth / 128;
            var failures = new List<string>();
            var quadrants = new[]
            {
                (-1, 1, "red", new[] { true, false, false }), (1, 1, "green", new[] { false, true, false }),
                (-1, -1, "blue", new[] { false, false, true }), (1, -1, "white", new[] { true, true, true }),
            };
            foreach (var (r, u, name, lit) in quadrants)
            {
                var rgb = Rgb8(PixelAt(head + 0.25f * w * (r * right + u * up)));
                for (var c = 0; c < 3; ++c)
                    if (lit[c] ? rgb[c] < 200 : rgb[c] > 30)
                        failures.Add($"quadrant ({r}, {u}) should be {name}: rgb {Text(rgb)}");
            }
            // The corners of a quad facing the camera lie outside the turned one.
            foreach (var (x, z) in new[] { (-1, -1), (-1, 1), (1, -1), (1, 1) })
            {
                var rgb = Rgb8(PixelAt(head + 0.45f * w * new Vector3(x, 0, z)));
                if (rgb.Max() > 30)
                    failures.Add($"frame corner ({x}, {z}) is lit: rgb {Text(rgb)}");
            }
            Assert.IsEmpty(failures, $"{emitter}, velocity {velocity.ToString("G4")} m/s:\n" + string.Join("\n", failures.Distinct()));
            LogAssert.NoUnexpectedReceived();
        }

        [UnityTest]
        public IEnumerator TailFollowsVelocity()
        {
            TopDown();
            var shots = new List<Color[]>();
            var times = new List<float>();
            yield return Shoot(new[] { "Tail" }, 0, OrientSteps, shots, OrientFx, times);
            m_Shot = shots[0];
            var (head, velocity) = Viewer("Tail", times[0]);
            // The renderer's tail: from the head back along -v * tailLength, 2 * size wide.
            var back = -velocity.normalized;
            var side = new Vector3(back.z, 0, -back.x);
            var length = velocity.magnitude * TailLength;
            var px = 1f / 128;
            Assert.Greater(length, 40 * px, "the tail should be long enough to measure");
            var failures = new List<string>();
            foreach (var f in new[] { 0.15f, 0.5f, 0.85f })
            {
                var rgb = Rgb8(PixelAt(head + back * (f * length)));
                if (rgb.Max() < 100)
                    failures.Add($"{f:0.00} of the way back is dark: rgb {Text(rgb)}");
            }
            var dark = new (string, Vector3)[]
            {
                ("ahead of the head", head - back * (4 * px)),
                ("past the end", head + back * (length + 4 * px)),
                ("beside, left", head + back * (0.5f * length) - side * ((TailHalf + 4) * px)),
                ("beside, right", head + back * (0.5f * length) + side * ((TailHalf + 4) * px)),
            };
            foreach (var (name, at) in dark)
            {
                var rgb = Rgb8(PixelAt(at));
                if (rgb.Max() > 30)
                    failures.Add($"{name} is lit: rgb {Text(rgb)}");
            }
            Assert.IsEmpty(failures, $"velocity {velocity.ToString("G4")} m/s, length {length:0.0000} m:\n" + string.Join("\n", failures));
            LogAssert.NoUnexpectedReceived();
        }
    }
}
#endif
