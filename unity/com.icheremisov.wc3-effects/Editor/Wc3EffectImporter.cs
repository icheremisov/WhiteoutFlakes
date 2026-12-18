using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.VFX;
using Object = UnityEngine.Object;

namespace Wc3Effects.Editor
{
    /// <summary>
    /// Builds the effect prefab of a WhiteoutFlakes Unity export from its <c>.wc3fx</c>, the FBX of the
    /// same name and the PNGs in <c>textures/</c>: one Renderer per WC3 layer, its materials, the clips.
    /// </summary>
    // Imported after the FBX and the PNGs, which it reads.
    [ScriptedImporter(7, "wc3fx", 1000)]
    public class Wc3EffectImporter : ScriptedImporter
    {
        // Team colour is baked into the exported PNGs and WC3_REPLACEABLE is never enabled on them, so
        // this reaches _TeamColor only; hidden until neutral swatches are exported.
        [HideInInspector] public Color teamColor = new(1, 0.0118f, 0.0118f, 1);
        [Tooltip("Use gammaBackground below instead of the value the export carries.")]
        public bool overrideGammaBackground;
        [Tooltip("The background gamma blending is emulated against (§6.10).")]
        public float gammaBackground = Wc3LayerKeys.DefaultBackground;
        public TextureImporterCompression textureCompression = TextureImporterCompression.Uncompressed;

        AssetImportContext ctx;
        readonly List<string> warnings = new();

        public override void OnImportAsset(AssetImportContext context)
        {
            ctx = context;
            warnings.Clear();
            flipbooks.Clear();
            try
            {
                Import();
            }
            finally
            {
                ctx = null;
            }
        }

        void Warn(string message)
        {
            warnings.Add(message);
            ctx.LogImportWarning(message);
        }

        void Import()
        {
            var fx = Wc3EffectJson.Parse(File.ReadAllText(ctx.assetPath));
            if (fx.schemaVersion > Wc3EffectJson.SupportedSchema)
            {
                ctx.LogImportError($"{ctx.assetPath}: schemaVersion {fx.schemaVersion} is newer than this package " +
                                   $"reads ({Wc3EffectJson.SupportedSchema}); update com.icheremisov.wc3-effects");
                return;
            }
            if (Shader.Find(Wc3LayerKeys.ShaderName) == null)
            {
                ctx.LogImportError($"{ctx.assetPath}: shader \"{Wc3LayerKeys.ShaderName}\" not found; " +
                                   "is the package's Shaders folder imported?");
                return;
            }
            var dir = Path.GetDirectoryName(ctx.assetPath)!.Replace('\\', '/');
            var name = Path.GetFileNameWithoutExtension(ctx.assetPath);

            var fbxPath = $"{dir}/{name}.fbx";
            ctx.DependsOnArtifact(fbxPath);
            var fbx = AssetDatabase.LoadAssetAtPath<GameObject>(fbxPath);
            if (fbx == null)
            {
                ctx.LogImportError($"{name}: {fbxPath} is missing or not imported");
                return;
            }

            var root = Object.Instantiate(fbx);
            root.name = name;

            var nodes = ResolveNodes(fx, root.transform);
            var textures = LoadTextures(fx, dir);
            var renderers = BuildLayerRenderers(fx, root.transform);
            var background = overrideGammaBackground
                ? gammaBackground
                : fx.gammaBackground ?? Wc3LayerKeys.DefaultBackground;

            var data = ScriptableObject.CreateInstance<Wc3EffectData>();
            data.name = name + "_data";
            data.unitScale = fx.unitScale;
            data.gammaBackground = background;

            var layers = new List<Wc3EffectData.Layer>();
            for (var j = 0; j < fx.layers.Count; ++j)
            {
                var layer = fx.layers[j];
                var renderer = renderers[j];
                if (renderer == null)
                {
                    layers.Add(new Wc3EffectData.Layer());
                    continue;
                }
                var flipbook = Flipbook(fx, layer, j, textures);
                var material = MakeMaterial(fx, layer, layer.state, $"L{j}", textures, flipbook, background);
                renderer.sharedMaterial = material;
                Material promoted = null;
                if (layer.promotable && layer.promoted != null)
                    promoted = MakeMaterial(fx, layer, layer.promoted, $"L{j}_promoted", textures, flipbook, background);
                layers.Add(new Wc3EffectData.Layer
                {
                    rendererPath = AnimationUtility.CalculateTransformPath(renderer.transform, root.transform),
                    material = material,
                    promoted = promoted,
                });
            }
            data.layers = layers.ToArray();

            var emitterBinders = new List<(Wc3EmitterBinder binder, int index)>();
            data.emitters = BuildEmitters(fx, nodes, textures, root.transform, background, emitterBinders);
            var ribbonSources = new List<(Wc3RibbonSource source, int index)>();
            data.ribbons = BuildRibbons(fx, nodes, textures, root.transform, background, ribbonSources);
            var spawners = new List<(Wc3ModelSpawner spawner, int index)>();
            data.pe1 = BuildPe1(fx, nodes, dir, root.transform, spawners);
            data.events = BuildEvents(fx, nodes, dir, root.transform);

            data.sequences = fx.sequences
                .Select((s, i) => MakeSequence(s, $"clip{i}", fx, nodes, renderers, root.transform)).ToArray();
            data.globalSequences = fx.globalSequences
                .Select((s, i) => MakeSequence(s, $"global{i}", fx, nodes, renderers, root.transform)).ToArray();

            var billboards = new List<Wc3EffectData.BillboardNode>();
            for (var k = 0; k < fx.nodes.Count; ++k)
            {
                var node = fx.nodes[k];
                // Camera-anchored alone still needs the component: its position tracks the camera.
                if (nodes[k] == null || (node.billboard == "none" && !node.cameraAnchored))
                    continue;
                if (!Enum.TryParse<Wc3BillboardMode>(node.billboard, true, out var mode))
                {
                    Warn($"node {node.name}: unknown billboard mode '{node.billboard}'");
                    continue;
                }
                var bb = nodes[k].gameObject.AddComponent<Wc3Billboard>();
                bb.mode = mode;
                bb.cameraAnchored = node.cameraAnchored;
                billboards.Add(new Wc3EffectData.BillboardNode
                {
                    path = AnimationUtility.CalculateTransformPath(nodes[k], root.transform),
                    mode = mode,
                    cameraAnchored = node.cameraAnchored,
                });
            }
            data.billboards = billboards.ToArray();

            data.cameras = fx.cameras.Select(c => new Wc3EffectData.CameraInfo
            {
                name = c.name,
                position = c.position,
                target = c.target,
                fovDiagonal = c.fovDiagonal,
                hasFovVertical = c.fovVertical.HasValue,
                fovVertical = c.fovVertical ?? 0,
                near = c.near,
                far = c.far,
            }).ToArray();

            foreach (var line in fx.report)
                ctx.LogImportWarning(line);
            data.report = fx.report.Concat(warnings).ToArray();

            var player = root.AddComponent<Wc3EffectPlayer>();
            var so = new SerializedObject(player);
            so.FindProperty("data").objectReferenceValue = data;
            so.ApplyModifiedPropertiesWithoutUndo();

            foreach (var (binder, index) in emitterBinders)
            {
                var bso = new SerializedObject(binder);
                bso.FindProperty("data").objectReferenceValue = data;
                bso.FindProperty("index").intValue = index;
                bso.ApplyModifiedPropertiesWithoutUndo();
            }
            foreach (var (source, index) in ribbonSources)
            {
                var rso = new SerializedObject(source);
                rso.FindProperty("data").objectReferenceValue = data;
                rso.FindProperty("index").intValue = index;
                rso.ApplyModifiedPropertiesWithoutUndo();
            }
            foreach (var (spawner, index) in spawners)
            {
                var mso = new SerializedObject(spawner);
                mso.FindProperty("data").objectReferenceValue = data;
                mso.FindProperty("index").intValue = index;
                mso.ApplyModifiedPropertiesWithoutUndo();
            }

            ctx.AddObjectToAsset("data", data);
            ctx.AddObjectToAsset("prefab", root);
            ctx.SetMainObject(root);
        }

        const string TemplateFolder = "Packages/com.icheremisov.wc3-effects/VFX/";

        static bool HasChild(Transform parent, string name)
        {
            for (var i = 0; i < parent.childCount; ++i)
                if (parent.GetChild(i).name == name)
                    return true;
            return false;
        }

        // One child per PE2 emitter under its node: the template's VisualEffect, its static properties
        // and a binder. Without the template there is only the data (and a warning).
        Wc3EffectData.Emitter[] BuildEmitters(Wc3EffectJson fx, Transform[] nodes, Texture2D[] textures,
            Transform root, float background, List<(Wc3EmitterBinder, int)> binders)
        {
            var result = new Wc3EffectData.Emitter[fx.emitters.Count];
            for (var i = 0; i < fx.emitters.Count; ++i)
            {
                var e = fx.emitters[i];
                var nodeIndex = fx.nodes.FindIndex(n => n.name == e.node);
                var parent = nodeIndex >= 0 ? nodes[nodeIndex] : null;
                if (parent == null)
                {
                    Warn($"emitter {e.name}: node '{e.node}' is not in the FBX; it hangs from the root");
                    parent = root;
                }
                // An emitter whose name another child of the node already has (a second emitter, or an
                // FBX node or mesh) gets a numbered suffix, so its path finds it and not the other.
                var childName = e.name;
                for (var n = 1; HasChild(parent, childName); ++n)
                    childName = $"{e.name}_{n}";
                if (childName != e.name)
                    Warn($"emitter {e.name}: another object of that name hangs from '{parent.name}'; renamed {childName}");
                var go = new GameObject(childName);
                var t = go.transform;
                t.SetParent(parent, false);
                t.localPosition = e.localT;
                t.localRotation = e.localR;
                t.localScale = e.localS;

                var assetPath = TemplateFolder + e.template + ".vfx";
                ctx.DependsOnSourceAsset(assetPath);
                var asset = AssetDatabase.LoadAssetAtPath<VisualEffectAsset>(assetPath);
                if (asset == null)
                    Warn($"emitter {e.name}: VFX template {assetPath} not found; the emitter has no VisualEffect");
                else
                    SetUpEffect(go, asset, e, TextureFor(e.texture, textures, $"emitter {e.name}"), background,
                        fx.unitScale);

                var binder = go.AddComponent<Wc3EmitterBinder>();
                binders.Add((binder, i));

                result[i] = new Wc3EffectData.Emitter
                {
                    name = childName,
                    path = AnimationUtility.CalculateTransformPath(t, root),
                    template = e.template,
                    blend = e.blend,
                    modelSpace = e.modelSpace,
                    squirt = e.squirt,
                    headOn = e.headOn,
                    tailOn = e.tailOn,
                    xyQuad = e.xyQuad,
                    sort = e.sort,
                    lineEmitter = e.lineEmitter,
                    rows = e.rows,
                    cols = e.cols,
                    priorityPlane = e.priorityPlane,
                    tier = e.tier,
                    lifeSpan = e.lifeSpan,
                    tailLength = e.tailLength,
                    longitude = e.longitude,
                    midTime = e.midTime,
                    color0 = e.color[0],
                    color1 = e.color[1],
                    color2 = e.color[2],
                    size = e.size,
                    headLife = e.headLife,
                    headDecay = e.headDecay,
                    tailLife = e.tailLife,
                    tailDecay = e.tailDecay,
                    sequences = e.sequences.Select(MakeParams).ToArray(),
                    globalSequences = e.globalSequences.Select(MakeParams).ToArray(),
                };
            }
            return result;
        }

        // One child per ribbon under its own node, at the node's origin: the template's VisualEffect, its
        // static properties and a source. The trail is laid in world space, so the child only carries the
        // pose. Without the template there is only the data (and a warning).
        Wc3EffectData.Ribbon[] BuildRibbons(Wc3EffectJson fx, Transform[] nodes, Texture2D[] textures,
            Transform root, float background, List<(Wc3RibbonSource, int)> sources)
        {
            var result = new Wc3EffectData.Ribbon[fx.ribbons.Count];
            for (var i = 0; i < fx.ribbons.Count; ++i)
            {
                var r = fx.ribbons[i];
                var nodeIndex = fx.nodes.FindIndex(n => n.name == r.node);
                var parent = nodeIndex >= 0 ? nodes[nodeIndex] : null;
                if (parent == null)
                {
                    Warn($"ribbon {r.name}: node '{r.node}' is not in the FBX; it hangs from the root");
                    parent = root;
                }
                var childName = r.name;
                for (var n = 1; HasChild(parent, childName); ++n)
                    childName = $"{r.name}_{n}";
                if (childName != r.name)
                    Warn($"ribbon {r.name}: another object of that name hangs from '{parent.name}'; renamed {childName}");
                var go = new GameObject(childName);
                var t = go.transform;
                t.SetParent(parent, false);
                t.localPosition = Vector3.zero;
                t.localRotation = Quaternion.identity;
                t.localScale = Vector3.one;

                var assetPath = TemplateFolder + r.template + ".vfx";
                ctx.DependsOnSourceAsset(assetPath);
                var asset = AssetDatabase.LoadAssetAtPath<VisualEffectAsset>(assetPath);
                if (asset == null)
                    Warn($"ribbon {r.name}: VFX template {assetPath} not found; the ribbon has no VisualEffect");
                else
                    SetUpRibbon(go, asset, r, TextureFor(r.texture, textures, $"ribbon {r.name}"), background);

                var source = go.AddComponent<Wc3RibbonSource>();
                sources.Add((source, i));

                result[i] = new Wc3EffectData.Ribbon
                {
                    name = childName,
                    path = AnimationUtility.CalculateTransformPath(t, root),
                    template = r.template,
                    mode = r.mode,
                    shaderMode = r.shaderMode,
                    rows = r.rows,
                    cols = r.cols,
                    priorityPlane = r.priorityPlane,
                    tier = r.tier,
                    rate = r.rate,
                    lifeSpan = r.lifeSpan,
                    gravity = r.gravity,
                    sequences = r.sequences.Select(MakeRibbonParams).ToArray(),
                    globalSequences = r.globalSequences.Select(MakeRibbonParams).ToArray(),
                };
            }
            return result;
        }

        void SetUpRibbon(GameObject go, VisualEffectAsset asset, Wc3EffectJson.Ribbon r, Texture2D texture,
            float background)
        {
            var vfx = go.AddComponent<VisualEffect>();
            vfx.visualEffectAsset = asset;
            if (texture != null)
                vfx.SetTexture("Wc3Texture", texture);
            // The strip's u runs along its length, so the flip book goes as (rows, cols) (R17).
            vfx.SetVector2("Wc3FlipBook", new Vector2(r.rows, r.cols));
            vfx.SetFloat("Wc3GammaB", background);
            vfx.SetFloat("Wc3Life", Mathf.Max(r.lifeSpan, 0.25f));
            vfx.SetFloat("Wc3Gravity", r.gravity);

            if (go.TryGetComponent<VFXRenderer>(out var renderer))
                renderer.sortingOrder = r.priorityPlane;
            else
                Warn($"ribbon {r.name}: no VFXRenderer to carry priorityPlane {r.priorityPlane}");
        }

        /// <summary>
        /// The child packages this one names (PE1 and SPN, stage 4), as project paths: Unity imports them first, so
        /// their prefabs are there for <see cref="LoadChild"/>.
        /// </summary>
        static string[] GatherDependenciesFromSourceFile(string path)
        {
            try
            {
                var fx = Wc3EffectJson.Parse(File.ReadAllText(path));
                var dir = Path.GetDirectoryName(path)!.Replace('\\', '/');
                return fx.pe1.Select(e => e.child).Concat(fx.events.Select(e => e.child))
                    .Where(c => !string.IsNullOrEmpty(c)).Select(c => ProjectPath(dir, c)).Distinct().ToArray();
            }
            catch (Exception)
            {
                // A broken document fails in OnImportAsset, where the error has a context to go to.
                return Array.Empty<string>();
            }
        }

        /// <summary><paramref name="relative"/> (forward slashes, maybe <c>../</c>) from folder <paramref name="dir"/>, as a project path.</summary>
        internal static string ProjectPath(string dir, string relative)
        {
            var parts = new List<string>(dir.Replace('\\', '/').Split(new[] { '/' }, StringSplitOptions.RemoveEmptyEntries));
            foreach (var part in relative.Replace('\\', '/').Split(new[] { '/' }, StringSplitOptions.RemoveEmptyEntries))
            {
                if (part == ".")
                    continue;
                if (part == ".." && parts.Count > 0)
                    parts.RemoveAt(parts.Count - 1);
                else
                    parts.Add(part);
            }
            return string.Join("/", parts);
        }

        // The child package's prefab, imported before this one (GatherDependenciesFromSourceFile); null and a
        // warning when it is not there, and the particles or the event still run without it.
        GameObject LoadChild(string dir, string relative, string what)
        {
            if (string.IsNullOrEmpty(relative))
                return null;
            var path = ProjectPath(dir, relative);
            ctx.DependsOnArtifact(path);
            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(path);
            if (prefab == null)
                Warn($"{what}: child package {path} is missing or not imported; it spawns no model");
            else if (!prefab.TryGetComponent<Wc3EffectPlayer>(out _))
            {
                Warn($"{what}: {path} has no Wc3EffectPlayer; it spawns no model");
                prefab = null;
            }
            return prefab;
        }

        // One Wc3ModelSpawner per PE1 under its node, at the node's origin (the renderer emits from there); none for
        // a PE1 with no model, which the viewer skips too.
        Wc3EffectData.Pe1[] BuildPe1(Wc3EffectJson fx, Transform[] nodes, string dir, Transform root,
            List<(Wc3ModelSpawner, int)> spawners)
        {
            var result = new Wc3EffectData.Pe1[fx.pe1.Count];
            for (var i = 0; i < fx.pe1.Count; ++i)
            {
                var e = fx.pe1[i];
                result[i] = new Wc3EffectData.Pe1
                {
                    name = e.name,
                    path = "",
                    model = e.model ?? "",
                    lifeSpan = e.lifeSpan,
                    sequences = e.sequences.Select(MakePe1Params).ToArray(),
                    globalSequences = e.globalSequences.Select(MakePe1Params).ToArray(),
                };
                if (string.IsNullOrEmpty(e.model))
                    continue;
                var nodeIndex = fx.nodes.FindIndex(n => n.name == e.node);
                var parent = nodeIndex >= 0 ? nodes[nodeIndex] : null;
                if (parent == null)
                {
                    Warn($"pe1 {e.name}: node '{e.node}' is not in the FBX; it hangs from the root");
                    parent = root;
                }
                var childName = e.name;
                for (var n = 1; HasChild(parent, childName); ++n)
                    childName = $"{e.name}_{n}";
                if (childName != e.name)
                    Warn($"pe1 {e.name}: another object of that name hangs from '{parent.name}'; renamed {childName}");
                var go = new GameObject(childName);
                var t = go.transform;
                t.SetParent(parent, false);
                t.localPosition = Vector3.zero;
                t.localRotation = Quaternion.identity;
                t.localScale = Vector3.one;
                spawners.Add((go.AddComponent<Wc3ModelSpawner>(), i));
                result[i].path = AnimationUtility.CalculateTransformPath(t, root);
                result[i].child = LoadChild(dir, e.child, $"pe1 {e.name}");
            }
            return result;
        }

        static Wc3EffectData.Pe1Params MakePe1Params(Wc3EffectJson.Pe1Params p) =>
            new()
            {
                rate = MakeCurve(p.rate, null), speed = MakeCurve(p.speed, null),
                latitude = MakeCurve(p.latitude, null), longitude = MakeCurve(p.longitude, null),
                gravity = MakeCurve(p.gravity, null), lifeSpan = MakeCurve(p.lifeSpan, null),
                visible = MakeCurve(p.visible, null),
            };

        // The events, their nodes as paths for the player to find; an SPN's child package as its prefab (R27, R28).
        Wc3EffectData.Event[] BuildEvents(Wc3EffectJson fx, Transform[] nodes, string dir, Transform root)
        {
            var result = new Wc3EffectData.Event[fx.events.Count];
            for (var i = 0; i < fx.events.Count; ++i)
            {
                var e = fx.events[i];
                var nodeIndex = fx.nodes.FindIndex(n => n.name == e.node);
                var node = nodeIndex >= 0 ? nodes[nodeIndex] : null;
                if (node == null)
                    Warn($"event {e.name}: node '{e.node}' is not in the FBX; it fires at the root");
                result[i] = new Wc3EffectData.Event
                {
                    name = e.name,
                    kind = e.kind ?? "unknown",
                    id = e.id ?? "",
                    path = node != null ? AnimationUtility.CalculateTransformPath(node, root) : "",
                    global = e.global,
                    sequences = e.sequences.Select(k => new Wc3EffectData.EventKeys { ms = k }).ToArray(),
                    globalKeys = e.globalKeys,
                    model = e.model ?? "",
                    child = e.kind == "SPN" ? LoadChild(dir, e.child, $"event {e.name}") : null,
                };
            }
            return result;
        }

        static Wc3EffectData.RibbonParams MakeRibbonParams(Wc3EffectJson.RibbonParams p) =>
            new()
            {
                above = MakeCurve(p.above, null), below = MakeCurve(p.below, null),
                alpha = MakeCurve(p.alpha, null), colorR = MakeCurve(p.colorR, null),
                colorG = MakeCurve(p.colorG, null), colorB = MakeCurve(p.colorB, null),
                slot = MakeCurve(p.slot, null), visible = MakeCurve(p.visible, null),
            };

        void SetUpEffect(GameObject go, VisualEffectAsset asset, Wc3EffectJson.Emitter e, Texture2D texture,
            float background, float unitScale)
        {
            var vfx = go.AddComponent<VisualEffect>();
            vfx.visualEffectAsset = asset;
            // The graph's output reads the texture from this exposed property.
            if (texture != null)
                vfx.SetTexture("Wc3Texture", texture);
            vfx.SetVector2("Wc3FlipBook", new Vector2(e.cols, e.rows));
            vfx.SetVector4("Wc3Color0", e.color[0]);
            vfx.SetVector4("Wc3Color1", e.color[1]);
            vfx.SetVector4("Wc3Color2", e.color[2]);
            vfx.SetVector3("Wc3Size", e.size);
            vfx.SetFloat("Wc3MidTime", e.midTime);
            vfx.SetVector3("Wc3HeadLife", e.headLife);
            vfx.SetVector3("Wc3HeadDecay", e.headDecay);
            vfx.SetVector3("Wc3TailLife", e.tailLife);
            vfx.SetVector3("Wc3TailDecay", e.tailDecay);
            vfx.SetFloat("Wc3LifeSpan", e.lifeSpan);
            vfx.SetFloat("Wc3TailLength", e.tailLength);
            vfx.SetFloat("Wc3Longitude", e.longitude);
            vfx.SetFloat("Wc3GammaB", background);
            vfx.SetFloat("Wc3UnitScale", unitScale);
            vfx.SetBool("Wc3HeadOn", e.headOn);
            vfx.SetBool("Wc3TailOn", e.tailOn);
            vfx.SetBool("Wc3XYQuad", e.xyQuad);
            // WC3 births a rate particle at a random point inside the frame (age = dt * rand), a squirt's at age 0.
            vfx.SetBool("Wc3AgeJitter", !e.squirt);

            if (go.TryGetComponent<VFXRenderer>(out var renderer))
                renderer.sortingOrder = e.priorityPlane;
            else
                Warn($"emitter {e.name}: no VFXRenderer to carry priorityPlane {e.priorityPlane}");
        }

        static Wc3EffectData.EmitterParams MakeParams(Wc3EffectJson.EmitterParams p) =>
            new()
            {
                rate = MakeCurve(p.rate, null), speed = MakeCurve(p.speed, null),
                variation = MakeCurve(p.variation, null), latitude = MakeCurve(p.latitude, null),
                gravity = MakeCurve(p.gravity, null), width = MakeCurve(p.width, null),
                length = MakeCurve(p.length, null), visible = MakeCurve(p.visible, null),
            };

        // The transform of each JSON node, found under its parent's so a repeated name resolves.
        Transform[] ResolveNodes(Wc3EffectJson fx, Transform root)
        {
            var found = new Transform[fx.nodes.Count];
            for (var k = 0; k < fx.nodes.Count; ++k)
            {
                var node = fx.nodes[k];
                var parent = node.parent >= 0 && node.parent < k ? found[node.parent] : null;
                found[k] = parent != null
                    ? FindBelow(parent, node.name)
                    : root.GetComponentsInChildren<Transform>(true)
                        .FirstOrDefault(t => t != root && t.name == node.name);
                if (found[k] == null)
                    Warn($"node {node.name}: not in the FBX; its curves are skipped");
            }
            return found;
        }

        static Transform FindBelow(Transform parent, string name)
        {
            foreach (Transform child in parent)
                if (child.name == name)
                    return child;
            return parent.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t != parent && t.name == name);
        }

        // One Renderer per layer, sharing its geoset's mesh and bones; the FBX's own renderers go.
        Renderer[] BuildLayerRenderers(Wc3EffectJson fx, Transform root)
        {
            var sources = root.GetComponentsInChildren<Renderer>(true);
            var result = new Renderer[fx.layers.Count];
            for (var j = 0; j < fx.layers.Count; ++j)
            {
                var layer = fx.layers[j];
                var mesh = layer.geoset < fx.geosets.Count ? fx.geosets[layer.geoset].mesh : null;
                var src = sources.FirstOrDefault(r => r.name == mesh) ??
                          sources.FirstOrDefault(r => SharedMesh(r) != null && SharedMesh(r).name == mesh);
                if (src == null)
                {
                    Warn($"layer {j}: geoset mesh '{mesh}' is not in the FBX; the layer is skipped");
                    continue;
                }

                var go = new GameObject($"L{j}_{mesh}");
                var t = go.transform;
                t.SetParent(src.transform.parent, false);
                t.localPosition = src.transform.localPosition;
                t.localRotation = src.transform.localRotation;
                t.localScale = src.transform.localScale;
                if (src is SkinnedMeshRenderer skinned)
                {
                    var r = go.AddComponent<SkinnedMeshRenderer>();
                    r.sharedMesh = skinned.sharedMesh;
                    r.bones = skinned.bones;
                    r.rootBone = skinned.rootBone;
                    r.localBounds = skinned.localBounds;
                    r.quality = skinned.quality;
                    result[j] = r;
                }
                else
                {
                    go.AddComponent<MeshFilter>().sharedMesh = SharedMesh(src);
                    result[j] = go.AddComponent<MeshRenderer>();
                }
                result[j].shadowCastingMode = ShadowCastingMode.Off;
                result[j].receiveShadows = false;
            }

            foreach (var src in sources)
            {
                if (src.transform.childCount == 0)
                {
                    Object.DestroyImmediate(src.gameObject);
                    continue;
                }
                var hasFilter = src.TryGetComponent<MeshFilter>(out var filter);
                Object.DestroyImmediate(src);
                if (hasFilter)
                    Object.DestroyImmediate(filter);
            }
            return result;
        }

        static Mesh SharedMesh(Renderer r) =>
            r is SkinnedMeshRenderer s ? s.sharedMesh
            : r.TryGetComponent<MeshFilter>(out var f) ? f.sharedMesh
            : null;

        // Texture i of the export, or a white stand-in with a warning when it has no PNG.
        Texture2D[] LoadTextures(Wc3EffectJson fx, string dir)
        {
            // The export writes "textures/", the folder on disk may be "Textures/".
            var pngs = new Dictionary<string, string>();
            foreach (var p in Directory.GetFiles(dir, "*.png", SearchOption.AllDirectories))
                pngs.TryAdd(p.Replace('\\', '/').Substring(dir.Length + 1).ToLowerInvariant(), p.Replace('\\', '/'));
            var result = new Texture2D[fx.textures.Count];
            Texture2D fallback = null;
            for (var i = 0; i < fx.textures.Count; ++i)
            {
                var tex = fx.textures[i];
                var label = tex.png ?? tex.source;
                if (tex.replaceable > 2)
                    Warn($"texture {i}: replaceable ID {tex.replaceable} is not exported; a white texture stands in");
                if (tex.png != null && pngs.TryGetValue(tex.png.ToLowerInvariant(), out var path))
                {
                    ctx.DependsOnArtifact(path);
                    result[i] = AssetDatabase.LoadAssetAtPath<Texture2D>(path);
                }
                else if (tex.png != null)
                {
                    // Reimports once the PNG appears.
                    ctx.DependsOnArtifact($"{dir}/{tex.png}");
                }
                if (result[i] != null)
                    continue;
                if (tex.replaceable <= 2)
                    Warn($"texture {i}: {label} is missing; a white texture stands in");
                if (fallback == null)
                {
                    fallback = new Texture2D(4, 4, TextureFormat.RGBA32, false) { name = "MissingTexture" };
                    fallback.SetPixels32(Enumerable.Repeat(new Color32(255, 255, 255, 255), 16).ToArray());
                    fallback.Apply();
                    ctx.AddObjectToAsset("missingTexture", fallback);
                }
                result[i] = fallback;
            }
            return result;
        }

        // Texture i of the export as LoadTextures resolved it (the white stand-in included), for layers and emitters.
        Texture2D TextureFor(int index, Texture2D[] textures, string what)
        {
            if (index >= 0 && index < textures.Length)
                return textures[index];
            Warn($"{what}: texture {index} is unknown");
            return null;
        }

        readonly Dictionary<string, Texture2DArray> flipbooks = new();

        // A Texture2DArray of a layer's textureIds, when it switches textures and they all match in size.
        Texture2DArray Flipbook(Wc3EffectJson fx, Wc3EffectJson.Layer layer, int j, Texture2D[] textures)
        {
            if (layer.textureIds == null || layer.textureIds.Length < 2)
                return null;
            var key = string.Join(",", layer.textureIds);
            if (flipbooks.TryGetValue(key, out var cached))
                return cached;

            var decoded = new List<Texture2D>();
            try
            {
                foreach (var id in layer.textureIds)
                {
                    var png = id >= 0 && id < fx.textures.Count ? fx.textures[id].png : null;
                    var path = png != null && id < textures.Length && textures[id] != null
                        ? AssetDatabase.GetAssetPath(textures[id])
                        : null;
                    if (string.IsNullOrEmpty(path) || !path.EndsWith(".png", StringComparison.OrdinalIgnoreCase))
                    {
                        Warn($"layer {j}: flipbook texture {id} is missing; the layer shows one texture");
                        return flipbooks[key] = null;
                    }
                    var t = new Texture2D(2, 2, TextureFormat.RGBA32, true, false);
                    t.LoadImage(File.ReadAllBytes(path));
                    decoded.Add(t);
                }
                var w = decoded[0].width;
                var h = decoded[0].height;
                if (decoded.Any(t => t.width != w || t.height != h))
                {
                    Warn($"layer {j}: flipbook textures differ in size; the layer shows one texture");
                    return flipbooks[key] = null;
                }

                var first = fx.textures[layer.textureIds[0]];
                var array = new Texture2DArray(w, h, decoded.Count, TextureFormat.RGBA32, true, false)
                {
                    name = $"Flipbook_{key.Replace(',', '_')}",
                    filterMode = FilterMode.Bilinear,
                    wrapModeU = first.wrapU ? TextureWrapMode.Repeat : TextureWrapMode.Clamp,
                    wrapModeV = first.wrapV ? TextureWrapMode.Repeat : TextureWrapMode.Clamp,
                };
                for (var s = 0; s < decoded.Count; ++s)
                {
                    decoded[s].Apply(true);
                    for (var mip = 0; mip < array.mipmapCount; ++mip)
                        array.SetPixels32(decoded[s].GetPixels32(mip), s, mip);
                }
                array.Apply(false);
                ctx.AddObjectToAsset(array.name, array);
                return flipbooks[key] = array;
            }
            finally
            {
                foreach (var t in decoded)
                    Object.DestroyImmediate(t);
            }
        }

        Material MakeMaterial(Wc3EffectJson fx, Wc3EffectJson.Layer layer, Wc3EffectJson.LayerState state,
            string id, Texture2D[] textures, Texture2DArray flipbook, float background)
        {
            var m = new Material(Shader.Find(Wc3LayerKeys.ShaderName)) { name = id };
            var mode = Parse(state.gxAlpha, Wc3GxAlpha.Opaque, id);
            Wc3LayerKeys.ApplyMode(m, mode, Parse(state.srcBlend, BlendMode.One, id),
                Parse(state.dstBlend, BlendMode.Zero, id));
            m.SetFloat(Wc3LayerKeys.ZWrite, state.zWrite ? 1 : 0);
            m.SetFloat(Wc3LayerKeys.ZTest, (float)Parse(state.zTest, CompareFunction.LessEqual, id));
            m.SetFloat(Wc3LayerKeys.Cull, (float)Parse(state.cull, CullMode.Back, id));
            m.SetFloat(Wc3LayerKeys.AlphaRef, state.alphaRef);
            m.SetFloat(Wc3LayerKeys.Unshaded, state.unshaded ? 1 : 0);
            m.SetFloat(Wc3LayerKeys.UvFlipV, fx.uvFlipV ? 1 : 0);
            m.SetFloat(Wc3LayerKeys.B, background);
            // Team colour reaches the shader only through _TeamColor; the exported PNGs are already tinted.
            m.SetColor(Wc3LayerKeys.TeamColor, teamColor);
            m.SetColor(Wc3LayerKeys.GeosetColor, layer.geosetColor);
            m.SetFloat(Wc3LayerKeys.GeosetAlpha, layer.geosetAlpha);
            m.SetFloat(Wc3LayerKeys.LayerAlpha, layer.layerAlpha);

            var main = TextureFor(layer.texture, textures, id);
            if (main != null)
                m.SetTexture(Wc3LayerKeys.MainTex, main);
            if (flipbook != null)
            {
                m.SetTexture(Wc3LayerKeys.MainTexArray, flipbook);
                m.SetFloat(Wc3LayerKeys.TexIndex, Math.Max(0, Array.IndexOf(layer.textureIds, layer.texture)));
                m.EnableKeyword(Wc3LayerKeys.TexArray);
            }

            // WC3 draws its opaque list first, each list in the export's order.
            var opaque = mode is Wc3GxAlpha.Opaque or Wc3GxAlpha.AlphaKey;
            m.renderQueue = (opaque ? (int)RenderQueue.Geometry : (int)RenderQueue.Transparent) + layer.renderQueueOffset;

            ctx.AddObjectToAsset(id, m);
            return m;
        }

        T Parse<T>(string value, T fallback, string what) where T : struct, Enum
        {
            if (Enum.TryParse<T>(value, out var result))
                return result;
            Warn($"{what}: unknown {typeof(T).Name} '{value}', using {fallback}");
            return fallback;
        }

        Wc3EffectData.Sequence MakeSequence(Wc3EffectJson.Sequence seq, string id, Wc3EffectJson fx,
            Transform[] nodes, Renderer[] renderers, Transform root)
        {
            var clip = new AnimationClip { name = seq.name };
            foreach (var c in seq.curves)
            {
                if (c.target < 0 || c.target >= nodes.Length || nodes[c.target] == null)
                    continue;
                var path = AnimationUtility.CalculateTransformPath(nodes[c.target], root);
                var prop = "m_" + char.ToUpperInvariant(c.prop[0]) + c.prop.Substring(1);
                AnimationUtility.SetEditorCurve(clip, EditorCurveBinding.FloatCurve(path, typeof(Transform), prop),
                    MakeCurve(c.keys, null));
            }
            foreach (var c in seq.materialCurves)
            {
                if (c.target < 0 || c.target >= renderers.Length || renderers[c.target] == null)
                    continue;
                var r = renderers[c.target];
                Func<float, float> map = null;
                if (c.prop == "_TexIndex")
                {
                    // The export keys texture IDs; the array is indexed by position in textureIds.
                    var ids = fx.layers[c.target].textureIds;
                    map = v => Math.Max(0, Array.IndexOf(ids, (int)Math.Round(v)));
                }
                var binding = EditorCurveBinding.FloatCurve(AnimationUtility.CalculateTransformPath(r.transform, root),
                    r.GetType(), "material." + c.prop);
                AnimationUtility.SetEditorCurve(clip, binding, MakeCurve(c.keys, map));
            }

            var settings = AnimationUtility.GetAnimationClipSettings(clip);
            settings.loopTime = seq.loop;
            AnimationUtility.SetAnimationClipSettings(clip, settings);
            ctx.AddObjectToAsset(id, clip);

            return new Wc3EffectData.Sequence
            {
                name = seq.name,
                length = seq.length,
                loop = seq.loop,
                rarity = seq.rarity,
                moveSpeed = seq.moveSpeed,
                clip = clip,
            };
        }

        // Keys as exported: tangents are kept, an infinite one is a step.
        static AnimationCurve MakeCurve(Vector4[] keys, Func<float, float> map)
        {
            var curve = new AnimationCurve(keys.Select(k =>
                new Keyframe(k.x, map != null ? map(k.y) : k.y, map != null ? float.PositiveInfinity : k.z,
                    map != null ? float.PositiveInfinity : k.w)).ToArray());
            for (var i = 0; i < curve.length; ++i)
            {
                var k = curve[i];
                AnimationUtility.SetKeyBroken(curve, i, true);
                AnimationUtility.SetKeyLeftTangentMode(curve, i,
                    float.IsInfinity(k.inTangent) ? AnimationUtility.TangentMode.Constant : AnimationUtility.TangentMode.Free);
                AnimationUtility.SetKeyRightTangentMode(curve, i,
                    float.IsInfinity(k.outTangent) ? AnimationUtility.TangentMode.Constant : AnimationUtility.TangentMode.Free);
            }
            return curve;
        }
    }
}
