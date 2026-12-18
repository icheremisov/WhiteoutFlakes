using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.VFX;
using Object = UnityEngine.Object;

namespace EffectKit.Editor
{
    public sealed class EffectImporter
    {
        internal const string Suffix = ".effect.json";
        internal const string Package = "Packages/com.icheremisov.effect-kit/";
        readonly string sourcePath;
        readonly string prefix;
        readonly Shader layerShader;
        readonly Color teamColor = new(1, 0.0118f, 0.0118f, 1);

        EffectImporter(string stem, string path)
        {
            sourcePath = path;
            prefix = stem;
            layerShader = AssetDatabase.LoadAssetAtPath<Shader>(Package + "Shaders/FxLayer.shader");
            if (layerShader == null)
                throw new InvalidOperationException($"{stem}: missing {LayerKeys.ShaderName} shader");
        }

        internal static bool IsLegacy(string path) =>
            path.StartsWith("Assets/", StringComparison.Ordinal) && path.EndsWith(Suffix, StringComparison.Ordinal);

        internal static bool IsSource(string path) =>
            path.StartsWith("Assets/", StringComparison.Ordinal) && !path.Split('/').Contains("..") &&
            !path.Contains('\\') && (IsLegacy(path) || EffectSource.HasData(path));

        public static string PrefabPath(string path)
        {
            if (!IsSource(path))
                throw new ArgumentException($"Expected an effect source under Assets, got '{path}'");
            return IsLegacy(path) ? path.Substring(0, path.Length - Suffix.Length) + ".prefab"
                : Path.ChangeExtension(path, ".prefab");
        }

        public static GameObject Build(string path)
        {
            if (EffectSource.IsModel(path))
                path = EffectPostprocessor.PackageOfModel(path) ??
                    throw new FileNotFoundException($"Export the effect again before rebuilding {path}.");
            var consumed = new Dictionary<string, string>();
            var root = Build(path, new HashSet<string>(StringComparer.OrdinalIgnoreCase),
                new HashSet<string>(StringComparer.OrdinalIgnoreCase), consumed);
            // Wait for the entire tree to save. A failed build or concurrent export must remain retryable.
            foreach (var pair in consumed)
            {
                if (File.Exists(pair.Key) && File.ReadAllText(pair.Key) == pair.Value &&
                    !AssetDatabase.DeleteAsset(pair.Key))
                    Debug.LogWarning($"Could not remove the completed effect transfer {pair.Key}");
            }
            return root;
        }

        static GameObject Build(string path, HashSet<string> visiting, HashSet<string> built,
            Dictionary<string, string> consumed)
        {
            var output = PrefabPath(path);
            if (built.Contains(path) || (visiting.Count > 0 && File.Exists(output)))
                return AssetDatabase.LoadAssetAtPath<GameObject>(output);
            if (!visiting.Add(path))
                throw new InvalidDataException($"Cyclic effect dependency at {path}");
            var stem = Path.ChangeExtension(output, null);
            var fbx = AssetDatabase.LoadAssetAtPath<GameObject>(stem + ".fbx");
            if (fbx == null)
                throw new FileNotFoundException($"Cannot build {path} without its imported FBX", stem + ".fbx");

            var existing = AssetDatabase.LoadAssetAtPath<GameObject>(output);
            if (File.Exists(output) && (existing == null || !existing.TryGetComponent<EffectPlayer>(out _)))
                throw new InvalidOperationException($"Refusing to overwrite an unrelated prefab at {output}");

            var text = EffectSource.Read(path);
            var fx = EffectJson.Parse(text);
            if (fx.temporary && IsLegacy(path))
            {
                EffectPostprocessor.EnsureModel(stem + ".fbx", fx);
                fbx = AssetDatabase.LoadAssetAtPath<GameObject>(stem + ".fbx");
                consumed.Add(path, text);
            }
            if (fx.schemaVersion < 1 || fx.schemaVersion > EffectJson.SupportedSchema)
                throw new InvalidDataException($"{path}: unsupported schema {fx.schemaVersion}");
            var dir = Path.GetDirectoryName(path)!.Replace('\\', '/');
            foreach (var child in fx.modelEmitters.Select(e => e.child).Concat(fx.events.Select(e => e.child)))
            {
                if (string.IsNullOrEmpty(child))
                    continue;
                var source = ProjectPath(dir, child);
                if (!IsSource(source))
                    throw new InvalidDataException($"Invalid child effect path in {path}: {child}");
                if (File.Exists(source))
                    Build(source, visiting, built, consumed);
                else if (fx.temporary && !File.Exists(PrefabPath(source)))
                    throw new FileNotFoundException($"Missing child effect for {path}", source);
            }

            var importer = new EffectImporter(stem, path);
            var scene = EditorSceneManager.NewPreviewScene();
            try
            {
                var root = (GameObject)Object.Instantiate(fbx, scene);
                root.name = Path.GetFileName(stem);
                importer.Populate(fx, dir, root);
                var prefab = PrefabUtility.SaveAsPrefabAsset(root, output);
                if (prefab == null)
                    throw new IOException($"Failed to save {output}");
                visiting.Remove(path);
                built.Add(path);
                return prefab;
            }
            finally
            {
                EditorSceneManager.ClosePreviewScene(scene);
            }
        }

        T Save<T>(string file, T value, string legacyFile = null) where T : Object
        {
            var path = $"{prefix}_{file}";
            value.name = Path.GetFileNameWithoutExtension(path);
            var legacy = $"{prefix}_Parts/{legacyFile ?? file}";
            if (File.Exists(legacy) && AssetDatabase.LoadAssetAtPath<T>(legacy) != null)
            {
                if (File.Exists(path))
                    throw new IOException($"Both {path} and {legacy} exist. Resolve the conflict before rebuilding.");
                var error = AssetDatabase.MoveAsset(legacy, path);
                if (!string.IsNullOrEmpty(error))
                    throw new IOException(error);
            }
            else if (File.Exists(path) && !File.Exists(prefix + ".prefab"))
                throw new IOException($"Refusing to overwrite an existing asset at {path}");
            var existing = AssetDatabase.LoadAssetAtPath<T>(path);
            if (existing == null)
            {
                if (File.Exists(path))
                    throw new IOException($"Cannot replace {path} with {typeof(T).Name}");
                AssetDatabase.CreateAsset(value, path);
                return value;
            }

            EditorUtility.CopySerialized(value, existing);
            Object.DestroyImmediate(value);
            EditorUtility.SetDirty(existing);
            AssetDatabase.SaveAssetIfDirty(existing);
            return existing;
        }

        void Warn(string message)
        {
            Debug.LogWarning($"{prefix}: {message}");
        }

        void Populate(EffectJson fx, string dir, GameObject root)
        {
            var nodes = ResolveNodes(fx, root.transform);
            var textures = LoadTextures(fx, dir);
            var renderers = BuildLayerRenderers(fx, root.transform);
            NameHierarchy(fx, root.transform, nodes, renderers);
            var background = fx.gammaBackground ?? LayerKeys.DefaultBackground;

            var data = ScriptableObject.CreateInstance<EffectData>();
            data.unitScale = fx.unitScale;
            data.gammaBackground = background;

            var layers = new List<EffectData.Layer>();
            for (var j = 0; j < fx.layers.Count; ++j)
            {
                var layer = fx.layers[j];
                var renderer = renderers[j];
                if (renderer == null)
                {
                    layers.Add(new EffectData.Layer());
                    continue;
                }
                var flipbook = Flipbook(fx, layer, j, textures);
                var material = MakeMaterial(fx, layer, layer.state, j, false, textures, flipbook, background);
                renderer.sharedMaterial = material;
                Material promoted = null;
                if (layer.promotable && layer.promoted != null)
                    promoted = MakeMaterial(fx, layer, layer.promoted, j, true, textures, flipbook, background);
                layers.Add(new EffectData.Layer
                {
                    binding = renderer.name,
                    material = material,
                    promoted = promoted,
                });
            }
            data.layers = layers.ToArray();

            var emitterBinders = new List<(EmitterBinder binder, int index)>();
            data.spriteEmitters = BuildSpriteEmitters(fx, nodes, textures, root.transform,
                emitterBinders);
            var ribbonSources = new List<(RibbonSource source, int index)>();
            data.ribbons = BuildRibbons(fx, nodes, textures, root.transform, background, ribbonSources);
            var spawners = new List<(ModelSpawner spawner, int index)>();
            data.modelEmitters = BuildModelEmitters(fx, nodes, dir, root.transform, spawners);
            data.events = BuildEvents(fx, nodes, dir);

            data.sequences = fx.sequences
                .Select((s, i) => MakeSequence(s, i, false, fx, nodes, renderers, root.transform)).ToArray();
            data.globalSequences = fx.globalSequences
                .Select((s, i) => MakeSequence(s, i, true, fx, nodes, renderers, root.transform)).ToArray();

            var billboards = new List<EffectData.BillboardNode>();
            for (var k = 0; k < fx.nodes.Count; ++k)
            {
                var node = fx.nodes[k];
                // Camera-anchored alone still needs the component: its position tracks the camera.
                if (nodes[k] == null || (node.billboard == "none" && !node.cameraAnchored))
                    continue;
                if (!Enum.TryParse<EffectBillboardMode>(node.billboard, true, out var mode))
                {
                    Warn($"node {node.name}: unknown billboard mode '{node.billboard}'");
                    continue;
                }
                var bb = nodes[k].gameObject.AddComponent<EffectBillboard>();
                bb.mode = mode;
                bb.cameraAnchored = node.cameraAnchored;
                billboards.Add(new EffectData.BillboardNode
                {
                    binding = nodes[k].name,
                    mode = mode,
                    cameraAnchored = node.cameraAnchored,
                });
            }
            data.billboards = billboards.ToArray();

            data.cameras = fx.cameras.Select(c => new EffectData.CameraInfo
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

            SpriteLayout.Build(root, data, emitterBinders.Select(pair => pair.binder).ToArray(), fx, Warn);
            data = Save("Config.asset", data);

            var player = root.AddComponent<EffectPlayer>();
            Bind(player, data);
            using (var serialized = new SerializedObject(player))
            {
                SetReferences(serialized.FindProperty("nodes"), nodes);
                SetReferences(serialized.FindProperty("layerRenderers"), renderers);
                serialized.ApplyModifiedPropertiesWithoutUndo();
            }
            foreach (var (binder, index) in emitterBinders)
                Bind(binder, data, index);
            foreach (var (source, index) in ribbonSources)
                Bind(source, data, index);
            foreach (var (spawner, index) in spawners)
                Bind(spawner, data, index);
        }

        static void Bind(Component component, EffectData data, int index = -1)
        {
            using var serialized = new SerializedObject(component);
            serialized.FindProperty("data").objectReferenceValue = data;
            if (index >= 0)
                serialized.FindProperty("index").intValue = index;
            serialized.ApplyModifiedPropertiesWithoutUndo();
        }

        static void SetReferences(SerializedProperty array, Object[] values)
        {
            array.arraySize = values.Length;
            for (var i = 0; i < values.Length; ++i)
                array.GetArrayElementAtIndex(i).objectReferenceValue = values[i];
        }

        // Resolve FBX names once. Rename before baking curves, never after: AnimationClip uses relative paths.
        static void NameHierarchy(EffectJson fx, Transform root, Transform[] nodes, Renderer[] renderers)
        {
            var roles = new Dictionary<Transform, string>();
            var counts = new Dictionary<string, int>();
            for (var i = 0; i < nodes.Length; i++)
            {
                if (nodes[i] == null)
                    continue;
                roles[nodes[i]] = fx.nodes[i].kind switch
                {
                    "bone" => "Bone",
                    "light" => "Light",
                    "emitter" when fx.ribbons.Any(r => r.node == fx.nodes[i].name) => "RibbonAnchor",
                    "emitter" when fx.modelEmitters.Any(m => m.node == fx.nodes[i].name) => "ModelAnchor",
                    "emitter" => "SpriteAnchor",
                    "ribbon" => "RibbonAnchor",
                    "event" => "Event",
                    "helper" => "Pivot",
                    _ => "Node",
                };
            }
            foreach (var t in root.GetComponentsInChildren<Transform>(true))
            {
                if (t == root || renderers.Any(r => r != null && r.transform == t))
                    continue;
                if (!roles.TryGetValue(t, out var role))
                    role = "Rig";
                counts.TryGetValue(role, out int n);
                counts[role] = n + 1;
                t.name = $"{role}_{n + 1:00}";
            }
        }

        // Keep source transforms and binders even when the GPU particle pool is shared.
        EffectData.SpriteEmitter[] BuildSpriteEmitters(EffectJson fx, Transform[] nodes, Texture2D[] textures,
            Transform root, List<(EmitterBinder, int)> binders)
        {
            var result = new EffectData.SpriteEmitter[fx.spriteEmitters.Count];
            for (var i = 0; i < fx.spriteEmitters.Count; ++i)
            {
                var e = fx.spriteEmitters[i];
                var nodeIndex = fx.nodes.FindIndex(n => n.name == e.node);
                var parent = nodeIndex >= 0 ? nodes[nodeIndex] : null;
                if (parent == null)
                {
                    Warn($"emitter {e.name}: node '{e.node}' is not in the FBX; it hangs from the root");
                    parent = root;
                }
                var childName = $"Sprite_{i + 1:00}";
                var go = new GameObject(childName);
                var t = go.transform;
                t.SetParent(parent, false);
                t.localPosition = e.localT;
                t.localRotation = e.localR;
                t.localScale = e.localS;

                var binder = go.AddComponent<EmitterBinder>();
                binders.Add((binder, i));

                result[i] = new EffectData.SpriteEmitter
                {
                    name = e.name,
                    binding = t.name,
                    template = e.template,
                    texture = TextureFor(e.texture, textures, $"emitter {e.name}"),
                    replaceable = e.replaceable,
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
        EffectData.Ribbon[] BuildRibbons(EffectJson fx, Transform[] nodes, Texture2D[] textures,
            Transform root, float background, List<(RibbonSource, int)> sources)
        {
            var result = new EffectData.Ribbon[fx.ribbons.Count];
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
                var childName = $"Ribbon_{i + 1:00}";
                var go = new GameObject(childName);
                var t = go.transform;
                t.SetParent(parent, false);
                t.localPosition = Vector3.zero;
                t.localRotation = Quaternion.identity;
                t.localScale = Vector3.one;

                var asset = EffectTemplates.Load(r.template, r.tier);
                if (asset == null)
                    Warn($"ribbon {r.name}: VFX template {r.template} not found; the ribbon has no VisualEffect");
                else
                    SetUpRibbon(go, asset, r, TextureFor(r.texture, textures, $"ribbon {r.name}"), background);

                var source = go.AddComponent<RibbonSource>();
                sources.Add((source, i));

                result[i] = new EffectData.Ribbon
                {
                    name = r.name,
                    binding = t.name,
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

        void SetUpRibbon(GameObject go, VisualEffectAsset asset, EffectJson.Ribbon r, Texture2D texture,
            float background)
        {
            var vfx = go.AddComponent<VisualEffect>();
            vfx.visualEffectAsset = asset;
            if (texture != null)
                vfx.SetTexture("FxTexture", texture);
            // The strip's u runs along its length, so the flip book goes as (rows, cols) (R17).
            vfx.SetVector2("FxFlipBook", new Vector2(r.rows, r.cols));
            vfx.SetFloat("FxGammaB", background);
            vfx.SetFloat("FxLife", Mathf.Max(r.lifeSpan, 0.25f));
            vfx.SetFloat("FxGravity", r.gravity);

            if (go.TryGetComponent<VFXRenderer>(out var renderer))
                renderer.sortingOrder = r.priorityPlane;
            else
                Warn($"ribbon {r.name}: no VFXRenderer to carry priorityPlane {r.priorityPlane}");
        }

        public static string ProjectPath(string dir, string relative)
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

        // The child package's prefab, built before this one; null and a
        // warning when it is not there, and the particles or the event still run without it.
        GameObject LoadChild(string dir, string relative, string what)
        {
            if (string.IsNullOrEmpty(relative))
                return null;
            var path = PrefabPath(ProjectPath(dir, relative));
            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(path);
            if (prefab == null)
                Warn($"{what}: child package {path} is missing or not imported; it spawns no model");
            else if (!prefab.TryGetComponent<EffectPlayer>(out _))
            {
                Warn($"{what}: {path} has no EffectPlayer; it spawns no model");
                prefab = null;
            }
            return prefab;
        }

        // One ModelSpawner per model emitter under its node, at the node's origin (the renderer emits from there); none for
        // a model emitter with no model, which the viewer skips too.
        EffectData.ModelEmitter[] BuildModelEmitters(EffectJson fx, Transform[] nodes, string dir, Transform root,
            List<(ModelSpawner, int)> spawners)
        {
            var result = new EffectData.ModelEmitter[fx.modelEmitters.Count];
            for (var i = 0; i < fx.modelEmitters.Count; ++i)
            {
                var e = fx.modelEmitters[i];
                result[i] = new EffectData.ModelEmitter
                {
                    name = e.name,
                    binding = "",
                    model = e.model ?? "",
                    lifeSpan = e.lifeSpan,
                    sequences = e.sequences.Select(MakeModelEmitterParams).ToArray(),
                    globalSequences = e.globalSequences.Select(MakeModelEmitterParams).ToArray(),
                };
                if (string.IsNullOrEmpty(e.model))
                    continue;
                var nodeIndex = fx.nodes.FindIndex(n => n.name == e.node);
                var parent = nodeIndex >= 0 ? nodes[nodeIndex] : null;
                if (parent == null)
                {
                    Warn($"model emitter {e.name}: node '{e.node}' is not in the FBX; it hangs from the root");
                    parent = root;
                }
                var childName = $"Model_{i + 1:00}";
                var go = new GameObject(childName);
                var t = go.transform;
                t.SetParent(parent, false);
                t.localPosition = Vector3.zero;
                t.localRotation = Quaternion.identity;
                t.localScale = Vector3.one;
                spawners.Add((go.AddComponent<ModelSpawner>(), i));
                result[i].binding = t.name;
                result[i].child = LoadChild(dir, e.child, $"model emitter {e.name}");
            }
            return result;
        }

        static EffectData.ModelEmitterParams MakeModelEmitterParams(EffectJson.ModelEmitterParams p) =>
            new()
            {
                rate = MakeCurve(p.rate, null), speed = MakeCurve(p.speed, null),
                latitude = MakeCurve(p.latitude, null), longitude = MakeCurve(p.longitude, null),
                gravity = MakeCurve(p.gravity, null), lifeSpan = MakeCurve(p.lifeSpan, null),
                visible = MakeCurve(p.visible, null),
            };

        // Events reference the same indexed transforms as the animation curves.
        EffectData.Event[] BuildEvents(EffectJson fx, Transform[] nodes, string dir)
        {
            var result = new EffectData.Event[fx.events.Count];
            var counters = new Dictionary<EffectEventType, int>();
            for (var i = 0; i < fx.events.Count; ++i)
            {
                var e = fx.events[i];
                var nodeIndex = fx.nodes.FindIndex(n => n.name == e.node);
                var node = nodeIndex >= 0 ? nodes[nodeIndex] : null;
                if (node == null)
                    Warn($"event {e.name}: node '{e.node}' is not in the FBX; it fires at the root");
                var type = EffectEvent.ParseType(e.kind);
                counters.TryGetValue(type, out int ordinal);
                counters[type] = ++ordinal;
                result[i] = new EffectData.Event
                {
                    name = $"{type}_{ordinal:00}",
                    kind = e.kind ?? "unknown",
                    id = e.id ?? "",
                    binding = node != null ? node.name : "",
                    nodeIndex = nodeIndex,
                    global = e.global,
                    sequences = e.sequences.Select(k => new EffectData.EventKeys { ms = k }).ToArray(),
                    globalKeys = e.globalKeys,
                    model = e.model ?? "",
                    child = e.kind == "SPN" ? LoadChild(dir, e.child, $"event {e.name}") : null,
                };
            }
            return result;
        }

        static EffectData.RibbonParams MakeRibbonParams(EffectJson.RibbonParams p) =>
            new()
            {
                above = MakeCurve(p.above, null), below = MakeCurve(p.below, null),
                alpha = MakeCurve(p.alpha, null), colorR = MakeCurve(p.colorR, null),
                colorG = MakeCurve(p.colorG, null), colorB = MakeCurve(p.colorB, null),
                slot = MakeCurve(p.slot, null), visible = MakeCurve(p.visible, null),
            };

        static EffectData.SpriteEmitterParams MakeParams(EffectJson.SpriteEmitterParams p) =>
            new()
            {
                rate = MakeCurve(p.rate, null), speed = MakeCurve(p.speed, null),
                variation = MakeCurve(p.variation, null), latitude = MakeCurve(p.latitude, null),
                gravity = MakeCurve(p.gravity, null), width = MakeCurve(p.width, null),
                length = MakeCurve(p.length, null), visible = MakeCurve(p.visible, null),
            };

        // The transform of each JSON node, found under its parent's so a repeated name resolves.
        Transform[] ResolveNodes(EffectJson fx, Transform root)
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
        Renderer[] BuildLayerRenderers(EffectJson fx, Transform root)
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

                var go = new GameObject($"Layer_{j + 1:00}");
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
        Texture2D[] LoadTextures(EffectJson fx, string dir)
        {
            var remaps = AssetImporter.GetAtPath(sourcePath).GetExternalObjectMap();
            var result = new Texture2D[fx.textures.Count];
            Texture2D fallback = null;
            for (var i = 0; i < fx.textures.Count; ++i)
            {
                var tex = fx.textures[i];
                var label = tex.png ?? tex.source;
                if (tex.replaceable > 2)
                    Warn($"texture {i}: replaceable ID {tex.replaceable} is not exported; a white texture stands in");
                var path = string.IsNullOrEmpty(tex.png) ? null : ProjectPath(dir, tex.png);
                if (path != null && (!path.StartsWith("Assets/", StringComparison.Ordinal) ||
                    !path.EndsWith(".png", StringComparison.OrdinalIgnoreCase) || path.Split('/').Contains("..")))
                    throw new InvalidDataException($"Invalid texture path in {sourcePath}: {tex.png}");
                result[i] = EffectTextures.Resolve(tex, path, remaps);
                if (result[i] != null)
                    continue;
                if (fx.temporary && path != null)
                    throw new FileNotFoundException($"Missing exported texture for {sourcePath}", path);
                if (tex.replaceable <= 2)
                    Warn($"texture {i}: {label} is missing; a white texture stands in");
                if (fallback == null)
                {
                    fallback = new Texture2D(4, 4, TextureFormat.RGBA32, false) { name = "MissingTexture" };
                    fallback.SetPixels32(Enumerable.Repeat(new Color32(255, 255, 255, 255), 16).ToArray());
                    fallback.Apply();
                    fallback = Save("MissingTexture.asset", fallback);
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
        Texture2DArray Flipbook(EffectJson fx, EffectJson.Layer layer, int j, Texture2D[] textures)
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
                array = Save(array.name + ".asset", array);
                return flipbooks[key] = array;
            }
            finally
            {
                foreach (var t in decoded)
                    Object.DestroyImmediate(t);
            }
        }

        Material MakeMaterial(EffectJson fx, EffectJson.Layer layer, EffectJson.LayerState state,
            int index, bool promoted, Texture2D[] textures, Texture2DArray flipbook, float background)
        {
            var id = $"Layer_{index + 1:00}" + (promoted ? "_Promoted" : "");
            var m = new Material(layerShader);
            var mode = Parse(state.gxAlpha, LayerBlend.Opaque, id);
            LayerKeys.ApplyMode(m, mode, Parse(state.srcBlend, BlendMode.One, id),
                Parse(state.dstBlend, BlendMode.Zero, id));
            m.SetFloat(LayerKeys.ZWrite, state.zWrite ? 1 : 0);
            m.SetFloat(LayerKeys.ZTest, (float)Parse(state.zTest, CompareFunction.LessEqual, id));
            m.SetFloat(LayerKeys.Cull, (float)Parse(state.cull, CullMode.Back, id));
            m.SetFloat(LayerKeys.AlphaRef, state.alphaRef);
            m.SetFloat(LayerKeys.Unshaded, state.unshaded ? 1 : 0);
            m.SetFloat(LayerKeys.UvFlipV, fx.uvFlipV ? 1 : 0);
            m.SetFloat(LayerKeys.B, background);
            // Team colour reaches the shader only through _TeamColor; the exported PNGs are already tinted.
            m.SetColor(LayerKeys.TeamColor, teamColor);
            m.SetColor(LayerKeys.GeosetColor, layer.geosetColor);
            m.SetFloat(LayerKeys.GeosetAlpha, layer.geosetAlpha);
            m.SetFloat(LayerKeys.LayerAlpha, layer.layerAlpha);

            var main = TextureFor(layer.texture, textures, id);
            if (main != null)
                m.SetTexture(LayerKeys.MainTex, main);
            if (flipbook != null)
            {
                m.SetTexture(LayerKeys.MainTexArray, flipbook);
                m.SetFloat(LayerKeys.TexIndex, Math.Max(0, Array.IndexOf(layer.textureIds, layer.texture)));
                m.EnableKeyword(LayerKeys.TexArray);
            }

            // source draws its opaque list first, each list in the export's order.
            var opaque = mode is LayerBlend.Opaque or LayerBlend.AlphaKey;
            m.renderQueue = (opaque ? (int)RenderQueue.Geometry : (int)RenderQueue.Transparent) + layer.renderQueueOffset;

            return Save(id + ".mat", m, $"L{index}" + (promoted ? "_promoted.mat" : ".mat"));
        }

        T Parse<T>(string value, T fallback, string what) where T : struct, Enum
        {
            if (Enum.TryParse<T>(value, out var result))
                return result;
            Warn($"{what}: unknown {typeof(T).Name} '{value}', using {fallback}");
            return fallback;
        }

        EffectData.Sequence MakeSequence(EffectJson.Sequence seq, int index, bool global, EffectJson fx,
            Transform[] nodes, Renderer[] renderers, Transform root)
        {
            var clip = new AnimationClip();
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
            clip = Save(global ? $"Global_{index + 1:00}.anim" : $"Clip_{index + 1:00}.anim", clip,
                global ? $"global{index}.anim" : $"clip{index}.anim");

            return new EffectData.Sequence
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
