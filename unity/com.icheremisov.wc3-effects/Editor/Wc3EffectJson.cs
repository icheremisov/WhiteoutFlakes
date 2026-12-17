using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text;
using UnityEngine;

namespace Wc3Effects.Editor
{
    /// <summary>
    /// The <c>.wc3fx</c> document. JsonUtility cannot read its curve keys (nested arrays mixing numbers
    /// with "inf"), and Newtonsoft is not a dependency, so a small reader maps it by hand.
    /// </summary>
    public class Wc3EffectJson
    {
        public class Texture
        {
            /// <summary>Package-relative, e.g. <c>textures/Quad.png</c>; null when the exporter wrote none.</summary>
            public string png;
            public bool wrapU, wrapV;
            public int replaceable;
            public string source;
        }

        public class Node
        {
            public string name;
            public int parent;
            public string kind;
            public string billboard;
            public bool cameraAnchored;
        }

        public class Geoset
        {
            public string mesh;
            public bool skinned;
        }

        public class Curve
        {
            /// <summary>A node index for transform curves, a layer index for material curves.</summary>
            public int target;
            public string prop;
            /// <summary>[t, value, inTangent, outTangent]; an infinite tangent is a step.</summary>
            public Vector4[] keys;
        }

        public class Sequence
        {
            public string name;
            public float length;
            public bool loop;
            public float rarity;
            public float moveSpeed;
            public List<Curve> curves = new();
            public List<Curve> materialCurves = new();
        }

        public class LayerState
        {
            public string gxAlpha, srcBlend, dstBlend, zTest, cull;
            public float alphaRef;
            public bool zWrite, unshaded, unfogged;
        }

        public class Layer
        {
            public int geoset, material, layer, renderQueueOffset, filterMode;
            public LayerState state;
            public bool promotable;
            public LayerState promoted;
            public int texture;
            public int replaceable;
            public int[] textureIds;
            public float layerAlpha = 1, geosetAlpha = 1;
            public Color geosetColor = Color.white;
        }

        public class Camera
        {
            public string name;
            public Vector3 position, target;
            public float fovDiagonal;
            public float? fovVertical;
            public float near, far;
        }

        public float unitScale = 1;
        public bool uvFlipV;
        public float? gammaBackground;
        /// <summary>0 when the document carries none.</summary>
        public int schemaVersion;
        /// <summary>The newest <see cref="schemaVersion"/> this reader understands.</summary>
        public const int SupportedSchema = 1;
        public List<Texture> textures = new();
        public List<Node> nodes = new();
        public List<Geoset> geosets = new();
        public List<Sequence> sequences = new();
        public List<Sequence> globalSequences = new();
        public List<Layer> layers = new();
        public List<Camera> cameras = new();
        public List<string> report = new();

        public static Wc3EffectJson Parse(string text)
        {
            var root = Obj(new Reader(text).Document());
            var fx = new Wc3EffectJson
            {
                schemaVersion = Int(root, "schemaVersion"),
                unitScale = Num(root, "unitScale", 1),
                uvFlipV = Bool(root, "uvFlipV"),
                gammaBackground = root.TryGetValue("gammaBackground", out var g) ? (float)(double)g : null,
            };
            foreach (var o in Objs(root, "textures"))
                fx.textures.Add(new Texture
                {
                    png = Str(o, "png"),
                    wrapU = Bool(o, "wrapU"),
                    wrapV = Bool(o, "wrapV"),
                    replaceable = Int(o, "replaceable"),
                    source = Str(o, "source"),
                });
            foreach (var o in Objs(root, "nodes"))
            {
                var bb = o.TryGetValue("billboard", out var b) ? Obj(b) : new Dictionary<string, object>();
                fx.nodes.Add(new Node
                {
                    name = Str(o, "name"),
                    parent = Int(o, "parent", -1),
                    kind = Str(o, "kind"),
                    billboard = Str(bb, "mode") ?? "none",
                    cameraAnchored = Bool(bb, "cameraAnchored"),
                });
            }
            foreach (var o in Objs(root, "geosets"))
                fx.geosets.Add(new Geoset { mesh = Str(o, "mesh"), skinned = Bool(o, "skinned") });
            foreach (var o in Objs(root, "sequences"))
                fx.sequences.Add(ReadSequence(o));
            foreach (var o in Objs(root, "globalSequences"))
                fx.globalSequences.Add(ReadSequence(o));
            foreach (var o in Objs(root, "layers"))
            {
                var st = o.TryGetValue("static", out var s) ? Obj(s) : new Dictionary<string, object>();
                var color = Nums(st, "geosetColor");
                fx.layers.Add(new Layer
                {
                    geoset = Int(o, "geoset"),
                    material = Int(o, "material"),
                    layer = Int(o, "layer"),
                    renderQueueOffset = Int(o, "renderQueueOffset"),
                    filterMode = Int(o, "filterMode"),
                    state = ReadState(o),
                    promotable = Bool(o, "promotable"),
                    promoted = o.TryGetValue("promoted", out var p) ? ReadState(Obj(p)) : null,
                    texture = Int(o, "texture", -1),
                    replaceable = Int(o, "replaceable"),
                    textureIds = Nums(o, "textureIds").Select(v => (int)v).ToArray(),
                    layerAlpha = Num(st, "layerAlpha", 1),
                    geosetAlpha = Num(st, "geosetAlpha", 1),
                    geosetColor = color.Length >= 3 ? new Color(color[0], color[1], color[2], 1) : Color.white,
                });
            }
            foreach (var o in Objs(root, "cameras"))
                fx.cameras.Add(new Camera
                {
                    name = Str(o, "name"),
                    position = Vec3(o, "position"),
                    target = Vec3(o, "target"),
                    fovDiagonal = Num(o, "fovDiagonal"),
                    fovVertical = o.TryGetValue("fovVertical", out var fv) ? (float)(double)fv : null,
                    near = Num(o, "near"),
                    far = Num(o, "far"),
                });
            if (root.TryGetValue("report", out var r))
                fx.report.AddRange(Arr(r).OfType<string>());
            return fx;
        }

        static Sequence ReadSequence(Dictionary<string, object> o)
        {
            var seq = new Sequence
            {
                name = Str(o, "name"),
                length = Num(o, "length"),
                loop = Bool(o, "loop"),
                rarity = Num(o, "rarity"),
                moveSpeed = Num(o, "moveSpeed"),
            };
            foreach (var c in Objs(o, "curves"))
                seq.curves.Add(ReadCurve(c, "node"));
            foreach (var c in Objs(o, "materialCurves"))
                seq.materialCurves.Add(ReadCurve(c, "layer"));
            return seq;
        }

        static Curve ReadCurve(Dictionary<string, object> o, string target) =>
            new()
            {
                target = Int(o, target),
                prop = Str(o, "prop"),
                keys = o.TryGetValue("keys", out var k)
                    ? Arr(k).Select(key =>
                    {
                        var v = Arr(key);
                        return new Vector4(Key(v, 0), Key(v, 1), Key(v, 2), Key(v, 3));
                    }).ToArray()
                    : Array.Empty<Vector4>(),
            };

        static float Key(List<object> v, int i) =>
            i >= v.Count ? 0
            : v[i] switch
            {
                double d => (float)d,
                "inf" => float.PositiveInfinity,
                "-inf" => float.NegativeInfinity,
                _ => throw new FormatException($"bad curve key value '{v[i]}'"),
            };

        static LayerState ReadState(Dictionary<string, object> o) =>
            new()
            {
                gxAlpha = Str(o, "gxAlpha"),
                srcBlend = Str(o, "srcBlend"),
                dstBlend = Str(o, "dstBlend"),
                alphaRef = Num(o, "alphaRef"),
                zWrite = Bool(o, "zWrite"),
                zTest = Str(o, "zTest"),
                cull = Str(o, "cull"),
                unshaded = Bool(o, "unshaded"),
                unfogged = Bool(o, "unfogged"),
            };

        static Dictionary<string, object> Obj(object v) =>
            v as Dictionary<string, object> ?? throw new FormatException("expected an object");

        static List<object> Arr(object v) => v as List<object> ?? throw new FormatException("expected an array");

        static IEnumerable<Dictionary<string, object>> Objs(Dictionary<string, object> o, string key) =>
            o.TryGetValue(key, out var v) ? Arr(v).Select(Obj) : Enumerable.Empty<Dictionary<string, object>>();

        static string Str(Dictionary<string, object> o, string key) => o.TryGetValue(key, out var v) ? v as string : null;

        static float Num(Dictionary<string, object> o, string key, float fallback = 0) =>
            o.TryGetValue(key, out var v) && v is double d ? (float)d : fallback;

        static int Int(Dictionary<string, object> o, string key, int fallback = 0) =>
            o.TryGetValue(key, out var v) && v is double d ? (int)d : fallback;

        static bool Bool(Dictionary<string, object> o, string key) => o.TryGetValue(key, out var v) && v is true;

        static float[] Nums(Dictionary<string, object> o, string key) =>
            o.TryGetValue(key, out var v) ? Arr(v).Select(x => (float)(double)x).ToArray() : Array.Empty<float>();

        static Vector3 Vec3(Dictionary<string, object> o, string key)
        {
            var v = Nums(o, key);
            return v.Length >= 3 ? new Vector3(v[0], v[1], v[2]) : Vector3.zero;
        }

        /// <summary>Plain JSON to Dictionary / List / double / string / bool / null.</summary>
        class Reader
        {
            readonly string s;
            int i;

            public Reader(string text) => s = text;

            public object Document()
            {
                var v = Value();
                Skip();
                if (i != s.Length)
                    throw Error("trailing characters");
                return v;
            }

            object Value()
            {
                Skip();
                if (i >= s.Length)
                    throw Error("unexpected end");
                switch (s[i])
                {
                    case '{':
                        return Object();
                    case '[':
                        return Array();
                    case '"':
                        return String();
                    case 't':
                        Literal("true");
                        return true;
                    case 'f':
                        Literal("false");
                        return false;
                    case 'n':
                        Literal("null");
                        return null;
                    default:
                        return Number();
                }
            }

            Dictionary<string, object> Object()
            {
                var o = new Dictionary<string, object>();
                ++i;
                Skip();
                if (Peek('}'))
                    return o;
                while (true)
                {
                    Skip();
                    var key = String();
                    Skip();
                    Expect(':');
                    o[key] = Value();
                    Skip();
                    if (Peek('}'))
                        return o;
                    Expect(',');
                }
            }

            List<object> Array()
            {
                var a = new List<object>();
                ++i;
                Skip();
                if (Peek(']'))
                    return a;
                while (true)
                {
                    a.Add(Value());
                    Skip();
                    if (Peek(']'))
                        return a;
                    Expect(',');
                }
            }

            string String()
            {
                Expect('"');
                var sb = new StringBuilder();
                while (true)
                {
                    if (i >= s.Length)
                        throw Error("unterminated string");
                    var c = s[i++];
                    if (c == '"')
                        return sb.ToString();
                    if (c != '\\')
                    {
                        sb.Append(c);
                        continue;
                    }
                    var e = s[i++];
                    switch (e)
                    {
                        case 'n': sb.Append('\n'); break;
                        case 't': sb.Append('\t'); break;
                        case 'r': sb.Append('\r'); break;
                        case 'b': sb.Append('\b'); break;
                        case 'f': sb.Append('\f'); break;
                        case 'u':
                            sb.Append((char)int.Parse(s.Substring(i, 4), NumberStyles.HexNumber));
                            i += 4;
                            break;
                        default: sb.Append(e); break;
                    }
                }
            }

            double Number()
            {
                var start = i;
                while (i < s.Length && "+-0123456789.eE".IndexOf(s[i]) >= 0)
                    ++i;
                if (start == i)
                    throw Error($"unexpected '{s[i]}'");
                return double.Parse(s.AsSpan(start, i - start), NumberStyles.Float, CultureInfo.InvariantCulture);
            }

            void Literal(string word)
            {
                if (string.CompareOrdinal(s, i, word, 0, word.Length) != 0)
                    throw Error($"expected {word}");
                i += word.Length;
            }

            bool Peek(char c)
            {
                if (i < s.Length && s[i] == c)
                {
                    ++i;
                    return true;
                }
                return false;
            }

            void Expect(char c)
            {
                if (!Peek(c))
                    throw Error($"expected '{c}'");
            }

            void Skip()
            {
                while (i < s.Length && char.IsWhiteSpace(s[i]))
                    ++i;
            }

            FormatException Error(string what) => new($"wc3fx JSON: {what} at offset {i}");
        }
    }
}
