using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text;
using UnityEngine;

namespace EffectKit.Editor
{
    /// <summary>
    /// The <c>.effect.json</c> document. JsonUtility cannot read its curve keys (nested arrays mixing numbers
    /// with "inf"), and Newtonsoft is not a dependency, so a small reader maps it by hand.
    /// </summary>
    public class EffectJson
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

        /// <summary>One curve per live parameter; an empty array when the exporter wrote none.</summary>
        public class SpriteEmitterParams
        {
            public Vector4[] rate, speed, variation, latitude, gravity, width, length, visible;
        }

        public class SpriteEmitter
        {
            public string name, node, blend, template;
            public bool modelSpace, squirt, headOn, tailOn, xyQuad, sort, lineEmitter;
            public int texture, replaceable, rows, cols, priorityPlane, tier;
            public Vector3 localT, localS = Vector3.one;
            public Quaternion localR = Quaternion.identity;
            public float lifeSpan, tailLength, longitude, midTime;
            public Vector4[] color = new Vector4[3];
            public Vector3 size, headLife, headDecay, tailLife, tailDecay;
            public List<SpriteEmitterParams> sequences = new();
            public List<SpriteEmitterParams> globalSequences = new();
        }

        /// <summary>One curve per live parameter of a ribbon; an empty array when the exporter wrote none.</summary>
        public class RibbonParams
        {
            public Vector4[] above, below, alpha, colorR, colorG, colorB, slot, visible;
        }

        public class Ribbon
        {
            /// <summary><c>node</c> is the ribbon's own node; <c>mode</c> its blend as the exporter names it.</summary>
            public string name, node, mode, template;
            public int shaderMode, texture = -1, priorityPlane, rows = 1, cols = 1, tier;
            public float rate, lifeSpan, gravity;
            public List<RibbonParams> sequences = new();
            public List<RibbonParams> globalSequences = new();
        }

        /// <summary>One curve per live parameter of a model emitter (stage 4); an empty array when the exporter wrote none.</summary>
        public class ModelEmitterParams
        {
            public Vector4[] rate, speed, latitude, longitude, gravity, lifeSpan, visible;
        }

        /// <summary>A model emitter: <c>model</c> is the path the MDX names, <c>child</c> its package from this one, if exported.</summary>
        public class ModelEmitter
        {
            public string name, node, model, child;
            public float lifeSpan;
            public List<ModelEmitterParams> sequences = new();
            public List<ModelEmitterParams> globalSequences = new();
        }

        /// <summary>
        /// An event object: whole-ms keys per sequence, relative to its start, or <c>globalKeys</c> on global sequence
        /// <c>global</c> (-1 for none). <c>child</c> is an SPN's package from this one, if exported.
        /// </summary>
        public class Event
        {
            public string name, kind, id, node, model, child;
            public int global = -1;
            public List<int[]> sequences = new();
            public int[] globalKeys = Array.Empty<int>();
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
        internal bool temporary;
        /// <summary>The newest <see cref="schemaVersion"/> this reader understands.</summary>
        public const int SupportedSchema = 5;
        public List<Texture> textures = new();
        public List<Node> nodes = new();
        public List<Geoset> geosets = new();
        public List<Sequence> sequences = new();
        public List<Sequence> globalSequences = new();
        public List<Layer> layers = new();
        public class SpriteGroup
        {
            public int[] sources;
            public int peak;
        }

        public List<SpriteGroup> groups = new();
        public List<SpriteEmitter> spriteEmitters = new();
        public List<Ribbon> ribbons = new();
        public List<ModelEmitter> modelEmitters = new();
        public List<Event> events = new();
        public List<Camera> cameras = new();

        public static EffectJson Parse(string text)
        {
            var root = Obj(new Reader(text).Document());
            var fx = new EffectJson
            {
                schemaVersion = Int(root, "schemaVersion"),
                temporary = Str(root, "generator") == "WhiteoutFlakes" && Bool(root, "temporary"),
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
            // Emitters arrived with schema 2; an older document that carries the key is not trusted on it.
            if (fx.schemaVersion >= 2)
                foreach (var o in Objs(root, fx.schemaVersion >= 5 ? "spriteEmitters" : "emitters"))
                {
                    var sprite = ReadSpriteEmitter(o);
                    if (fx.schemaVersion < 5 && sprite.template?.StartsWith("PE2_", StringComparison.Ordinal) == true)
                        sprite.template = "Sprite_" + sprite.template.Substring(4);
                    fx.spriteEmitters.Add(sprite);
                }
            if (root.TryGetValue("budget", out var rawBudget))
            {
                var budget = Obj(rawBudget);
                foreach (var group in Objs(budget, "groups"))
                    fx.groups.Add(new SpriteGroup
                    {
                        sources = Nums(group, "sources").Select(n => (int)n).ToArray(),
                        peak = Int(group, "peak"),
                    });
                // Older exports have one measured total. It only applies if all sources share a pool.
                if (fx.groups.Count == 0 && Int(budget, "peak") > 0)
                    fx.groups.Add(new SpriteGroup
                    {
                        sources = Enumerable.Range(0, fx.spriteEmitters.Count).ToArray(),
                        peak = Int(budget, "peak"),
                    });
            }
            // Ribbons arrived with schema 3.
            if (fx.schemaVersion >= 3)
                foreach (var o in Objs(root, "ribbons"))
                    fx.ribbons.Add(ReadRibbon(o));
            // model emitters and events arrived with schema 4.
            if (fx.schemaVersion >= 4)
            {
                foreach (var o in Objs(root, fx.schemaVersion >= 5 ? "modelEmitters" : "pe1"))
                    fx.modelEmitters.Add(ReadModelEmitter(o));
                foreach (var o in Objs(root, "events"))
                    fx.events.Add(ReadEvent(o));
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
            return fx;
        }

        static SpriteEmitter ReadSpriteEmitter(Dictionary<string, object> o)
        {
            var local = o.TryGetValue("local", out var l) ? Obj(l) : new Dictionary<string, object>();
            var r = Nums(local, "r");
            var e = new SpriteEmitter
            {
                name = Str(o, "name"),
                node = Str(o, "node"),
                blend = Str(o, "blend"),
                template = Str(o, "template"),
                modelSpace = Bool(o, "modelSpace"),
                squirt = Bool(o, "squirt"),
                headOn = Bool(o, "headOn"),
                tailOn = Bool(o, "tailOn"),
                xyQuad = Bool(o, "xyQuad"),
                sort = Bool(o, "sort"),
                lineEmitter = Bool(o, "lineEmitter"),
                texture = Int(o, "texture", -1),
                replaceable = Int(o, "replaceable"),
                rows = Int(o, "rows", 1),
                cols = Int(o, "cols", 1),
                priorityPlane = Int(o, "priorityPlane"),
                tier = Int(o, "tier"),
                localT = Vec3(local, "t"),
                localR = r.Length >= 4 ? new Quaternion(r[0], r[1], r[2], r[3]) : Quaternion.identity,
                localS = local.ContainsKey("s") ? Vec3(local, "s") : Vector3.one,
                lifeSpan = Num(o, "lifeSpan"),
                tailLength = Num(o, "tailLength"),
                longitude = Num(o, "longitude"),
                midTime = Num(o, "midTime"),
                size = Vec3(o, "size"),
                headLife = Vec3(o, "headLife"),
                headDecay = Vec3(o, "headDecay"),
                tailLife = Vec3(o, "tailLife"),
                tailDecay = Vec3(o, "tailDecay"),
            };
            if (o.TryGetValue("color", out var c))
            {
                var list = Arr(c);
                for (var i = 0; i < 3 && i < list.Count; ++i)
                {
                    var v = Arr(list[i]).Select(x => (float)(double)x).ToArray();
                    e.color[i] = v.Length >= 4 ? new Vector4(v[0], v[1], v[2], v[3]) : Vector4.zero;
                }
            }
            foreach (var p in Objs(o, "sequences"))
                e.sequences.Add(ReadParams(p));
            foreach (var p in Objs(o, "globalSequences"))
                e.globalSequences.Add(ReadParams(p));
            return e;
        }

        static SpriteEmitterParams ReadParams(Dictionary<string, object> o) =>
            new()
            {
                rate = ReadKeys(o, "rate"), speed = ReadKeys(o, "speed"), variation = ReadKeys(o, "variation"),
                latitude = ReadKeys(o, "latitude"), gravity = ReadKeys(o, "gravity"), width = ReadKeys(o, "width"),
                length = ReadKeys(o, "length"), visible = ReadKeys(o, "visible"),
            };

        static Ribbon ReadRibbon(Dictionary<string, object> o)
        {
            var r = new Ribbon
            {
                name = Str(o, "name"),
                node = Str(o, "node"),
                mode = Str(o, "mode"),
                template = Str(o, "template"),
                shaderMode = Int(o, "shaderMode"),
                texture = Int(o, "texture", -1),
                priorityPlane = Int(o, "priorityPlane"),
                rows = Int(o, "rows", 1),
                cols = Int(o, "cols", 1),
                tier = Int(o, "tier"),
                rate = Num(o, "rate"),
                lifeSpan = Num(o, "lifeSpan"),
                gravity = Num(o, "gravity"),
            };
            foreach (var p in Objs(o, "sequences"))
                r.sequences.Add(ReadRibbonParams(p));
            foreach (var p in Objs(o, "globalSequences"))
                r.globalSequences.Add(ReadRibbonParams(p));
            return r;
        }

        static RibbonParams ReadRibbonParams(Dictionary<string, object> o) =>
            new()
            {
                above = ReadKeys(o, "above"), below = ReadKeys(o, "below"), alpha = ReadKeys(o, "alpha"),
                colorR = ReadKeys(o, "colorR"), colorG = ReadKeys(o, "colorG"), colorB = ReadKeys(o, "colorB"),
                slot = ReadKeys(o, "slot"), visible = ReadKeys(o, "visible"),
            };

        static ModelEmitter ReadModelEmitter(Dictionary<string, object> o)
        {
            var e = new ModelEmitter
            {
                name = Str(o, "name"),
                node = Str(o, "node"),
                model = Str(o, "model"),
                child = Str(o, "child"),
                lifeSpan = Num(o, "lifeSpan"),
            };
            foreach (var p in Objs(o, "sequences"))
                e.sequences.Add(ReadModelEmitterParams(p));
            foreach (var p in Objs(o, "globalSequences"))
                e.globalSequences.Add(ReadModelEmitterParams(p));
            return e;
        }

        static ModelEmitterParams ReadModelEmitterParams(Dictionary<string, object> o) =>
            new()
            {
                rate = ReadKeys(o, "rate"), speed = ReadKeys(o, "speed"), latitude = ReadKeys(o, "latitude"),
                longitude = ReadKeys(o, "longitude"), gravity = ReadKeys(o, "gravity"),
                lifeSpan = ReadKeys(o, "lifeSpan"), visible = ReadKeys(o, "visible"),
            };

        static Event ReadEvent(Dictionary<string, object> o)
        {
            var e = new Event
            {
                name = Str(o, "name"),
                kind = Str(o, "kind"),
                id = Str(o, "id"),
                node = Str(o, "node"),
                model = Str(o, "model"),
                child = Str(o, "child"),
                global = Int(o, "global", -1),
                globalKeys = Nums(o, "globalKeys").Select(v => (int)v).ToArray(),
            };
            if (o.TryGetValue("sequences", out var s))
                foreach (var keys in Arr(s))
                    e.sequences.Add(Arr(keys).Select(v => (int)(double)v).ToArray());
            return e;
        }

        static Vector4[] ReadKeys(Dictionary<string, object> o, string key) =>
            o.TryGetValue(key, out var k)
                ? Arr(k).Select(x =>
                {
                    var v = Arr(x);
                    return new Vector4(Key(v, 0), Key(v, 1), Key(v, 2), Key(v, 3));
                }).ToArray()
                : Array.Empty<Vector4>();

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

            FormatException Error(string what) => new($"Effect JSON: {what} at offset {i}");
        }
    }
}
