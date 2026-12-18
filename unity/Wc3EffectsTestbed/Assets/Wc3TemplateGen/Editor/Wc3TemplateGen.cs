using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.Rendering.Universal.ShaderGraph;
using UnityEditor.Graphing;
using UnityEditor.ShaderGraph;
using UnityEditor.ShaderGraph.Drawing;
using UnityEditor.ShaderGraph.Internal;
using UnityEditor.VFX;
using UnityEditor.VFX.Block;
using UnityEditor.VFX.UI;
using UnityEngine;
using UnityEngine.VFX;

// Dev-time generator of the package's PE2 and ribbon VFX templates and their Wc3Particle Shader Graph.
// It builds both through the internal VFX Graph and Shader Graph editor API, which this
// assembly reaches by its name (a friend of both); nothing at import or run time uses it.
// A rerun writes every asset in place, so the GUIDs in their .meta files stay.
public static class Wc3TemplateGen
{
    const string Package = "Packages/com.icheremisov.wc3-effects";
    const string Pe2Hlsl = Package + "/Shaders/Wc3Pe2.hlsl";
    const string Pe2InitHlsl = Package + "/Shaders/Wc3Pe2Init.hlsl";
    const string Pe2UpdateHlsl = Package + "/Shaders/Wc3Pe2Update.hlsl";
    const string Pe2HeadHlsl = Package + "/Shaders/Wc3Pe2Head.hlsl";
    const string Pe2TailHlsl = Package + "/Shaders/Wc3Pe2Tail.hlsl";
    const string RibbonInitHlsl = Package + "/Shaders/Wc3RibbonInit.hlsl";
    const string RibbonUpdateHlsl = Package + "/Shaders/Wc3RibbonUpdate.hlsl";
    const string ParticleHlsl = Package + "/Shaders/Wc3Particle.hlsl";
    const string ParticleGraph = Package + "/Shaders/Wc3Particle.shadergraph";
    const string VfxFolder = Package + "/VFX";

    // The order is the Shader Graph's _Wc3Mode value.
    public static readonly string[] Modes = { "Blend", "Additive", "AlphaKey", "Modulate", "Mod2X" };
    public static readonly string[] Spaces = { "Local", "World" };
    public static readonly uint[] Tiers = { 128, 512, 2048, 8192 };

    public static string TemplatePath(string mode, string space, uint tier) =>
        $"{VfxFolder}/PE2_{mode}_{space}_{tier}.vfx";

    // A ribbon's blend as the exporter names it (GxAlphaName), and the _Wc3Mode each draws with:
    // Opaque draws as Blend on an opaque material, which keeps only the 4/255 clip (R18).
    public static readonly string[] RibbonModes = { "Opaque", "AlphaKey", "Blend", "Add", "Modulate", "Modulate2X" };
    static readonly int[] RibbonShaderModes = { 0, 2, 0, 1, 3, 4 };

    public static string RibbonTemplatePath(string mode, uint tier) => $"{VfxFolder}/Ribbon_{mode}_{tier}.vfx";

    [MenuItem("Wc3/Generate PE2 Templates")]
    public static void GenerateAll()
    {
        Generate(from m in Modes from s in Spaces from t in Tiers select (m, s, t));
    }

    [MenuItem("Wc3/Generate Ribbon Templates")]
    public static void GenerateRibbons()
    {
        Directory.CreateDirectory(FileUtil.GetPhysicalPath(VfxFolder));
        WriteParticleGraph();
        var sg = VFXShaderGraphHelpers.LoadShaderGraphAssetAtPath(ParticleGraph);
        if (sg == null)
            throw new InvalidOperationException($"{ParticleGraph} has no VFX target");
        var sgShader = AssetDatabase.LoadAssetAtPath<Shader>(ParticleGraph);
        for (var m = 0; m < RibbonModes.Length; ++m)
            foreach (var tier in Tiers)
                WriteRibbonTemplate(RibbonTemplatePath(RibbonModes[m], tier), RibbonModes[m], RibbonShaderModes[m], tier,
                    sg, sgShader);
        AssetDatabase.SaveAssets();
    }

    static void Generate(IEnumerable<(string mode, string space, uint tier)> templates)
    {
        Directory.CreateDirectory(FileUtil.GetPhysicalPath(VfxFolder));
        WriteParticleGraph();
        var sg = VFXShaderGraphHelpers.LoadShaderGraphAssetAtPath(ParticleGraph);
        if (sg == null)
            throw new InvalidOperationException($"{ParticleGraph} has no VFX target");
        var sgShader = AssetDatabase.LoadAssetAtPath<Shader>(ParticleGraph);
        foreach (var (mode, space, tier) in templates)
            WriteTemplate(TemplatePath(mode, space, tier), Array.IndexOf(Modes, mode), space == "World", tier, sg, sgShader);
        AssetDatabase.SaveAssets();
    }

    // ---------------------------------------------------------------- Shader Graph

    static void WriteParticleGraph()
    {
        var graph = new GraphData();
        graph.AddContexts();

        var target = (UniversalTarget)Activator.CreateInstance(typeof(UniversalTarget));
        target.TrySetActiveSubTarget(typeof(UniversalUnlitSubTarget));
        // The blend state is each VFX output's material; the graph's own is the Blend mode.
        target.allowMaterialOverride = true;
        target.surfaceType = SurfaceType.Transparent;
        target.alphaMode = AlphaMode.Alpha;
        target.renderFace = RenderFace.Both;
        target.alphaClip = false;
        target.castShadows = false;
        typeof(UniversalTarget).GetField("m_SupportVFX", BindingFlags.Instance | BindingFlags.NonPublic)
            .SetValue(target, true);

        graph.InitializeOutputs(new Target[] { target }, new[]
        {
            BlockFields.VertexDescription.Position,
            BlockFields.VertexDescription.Normal,
            BlockFields.VertexDescription.Tangent,
            BlockFields.SurfaceDescription.BaseColor,
            BlockFields.SurfaceDescription.Alpha,
        });
        graph.path = "Shader Graphs";

        var inputs = new List<ShaderInput>();
        T Property<T>(T p, string name) where T : AbstractShaderProperty
        {
            graph.AddGraphInput(p);
            p.SetDisplayNameAndSanitizeForGraph(graph, name);
            p.SetReferenceNameAndSanitizeForGraph(graph, "_" + name);
            inputs.Add(p);
            return p;
        }

        var tex = Property(new Texture2DShaderProperty(), "Wc3MainTex");
        var rgb = Property(new Vector3ShaderProperty { value = Vector4.one }, "Wc3Rgb");
        var alpha = Property(new Vector1ShaderProperty { value = 1f }, "Wc3Alpha");
        var cell = Property(new Vector1ShaderProperty(), "Wc3Cell");
        var flip = Property(new Vector2ShaderProperty { value = Vector4.one }, "Wc3Flip");
        var gammaB = Property(new Vector1ShaderProperty(), "Wc3GammaB");
        var mode = Property(new Vector1ShaderProperty(), "Wc3Mode");
        graph.AddCategory(CategoryData.DefaultCategory(inputs));

        var fn = new CustomFunctionNode
        {
            sourceType = HlslSourceType.File,
            functionName = "Wc3ParticleFrag",
            functionSource = AssetDatabase.AssetPathToGUID(ParticleHlsl),
        };
        // Parameter order is slot order: inputs, then outputs.
        fn.AddSlot(new Texture2DInputMaterialSlot(0, "Tex", "Tex"));
        fn.AddSlot(new Vector2MaterialSlot(1, "UV", "UV", SlotType.Input, Vector2.zero));
        fn.AddSlot(new Vector3MaterialSlot(2, "Rgb", "Rgb", SlotType.Input, Vector3.one));
        fn.AddSlot(new Vector1MaterialSlot(3, "Alpha", "Alpha", SlotType.Input, 1f));
        fn.AddSlot(new Vector1MaterialSlot(4, "Cell", "Cell", SlotType.Input, 0f));
        fn.AddSlot(new Vector2MaterialSlot(5, "FlipBook", "FlipBook", SlotType.Input, Vector2.one));
        fn.AddSlot(new Vector1MaterialSlot(6, "GammaB", "GammaB", SlotType.Input, 0f));
        fn.AddSlot(new Vector1MaterialSlot(7, "Mode", "Mode", SlotType.Input, 0f));
        fn.AddSlot(new Vector3MaterialSlot(8, "Color", "Color", SlotType.Output, Vector3.zero));
        fn.AddSlot(new Vector1MaterialSlot(9, "AlphaOut", "Alpha", SlotType.Output, 0f));
        Place(fn, -400, 0);
        graph.AddNode(fn);

        var uv = new UVNode();
        Place(uv, -800, 0);
        graph.AddNode(uv);
        graph.Connect(uv.GetSlotReference(UVNode.OutputSlotId), fn.GetSlotReference(1));

        int slot = 0, row = 0;
        foreach (var p in new AbstractShaderProperty[] { tex, null, rgb, alpha, cell, flip, gammaB, mode })
        {
            if (p != null)
            {
                var node = new PropertyNode { property = p };
                Place(node, -800, 120 + 60 * row++);
                graph.AddNode(node);
                graph.Connect(node.GetSlotReference(PropertyNode.OutputSlotId), fn.GetSlotReference(slot));
            }
            slot++;
        }

        var blocks = graph.GetNodes<BlockNode>().ToList();
        graph.Connect(fn.GetSlotReference(8),
            blocks.First(b => b.descriptor == BlockFields.SurfaceDescription.BaseColor).GetSlotReference(0));
        graph.Connect(fn.GetSlotReference(9),
            blocks.First(b => b.descriptor == BlockFields.SurfaceDescription.Alpha).GetSlotReference(0));

        graph.ValidateGraph();
        FileUtilities.WriteShaderGraphToDisk(ParticleGraph, graph);
        AssetDatabase.ImportAsset(ParticleGraph, ImportAssetOptions.ForceUpdate | ImportAssetOptions.ForceSynchronousImport);
    }

    static void Place(AbstractMaterialNode node, float x, float y)
    {
        var state = node.drawState;
        state.position = new Rect(x, y, 0, 0);
        state.expanded = true;
        node.drawState = state;
    }

    // ---------------------------------------------------------------- VFX Graph

    const string EmptyVfx =
@"%YAML 1.1
%TAG !u! tag:unity3d.com,2011:
--- !u!114 &114350483966674976
MonoBehaviour:
  m_Script: {fileID: 11500000, guid: 7d4c867f6b72b714dbb5fd1780afe208, type: 3}
--- !u!2058629511 &1
VisualEffectResource:
  m_Graph: {fileID: 114350483966674976}
";

    sealed class Builder
    {
        public VFXGraph graph;
        readonly Dictionary<string, VFXParameter> m_Exposed = new();
        readonly Dictionary<string, VFXOperator> m_Ops = new();

        public VFXParameter Exposed(string name, Type type, object value)
        {
            if (m_Exposed.TryGetValue(name, out var p))
                return p;
            p = ScriptableObject.CreateInstance<VFXParameter>();
            p.Init(type);
            p.SetSettingValue("m_ExposedName", name);
            p.SetSettingValue("m_Exposed", true);
            if (value != null)
                p.value = value;
            graph.AddChild(p);
            m_Exposed.Add(name, p);
            return p;
        }

        public void Link(string name, Type type, object value, VFXSlot to)
        {
            if (!Exposed(name, type, value).outputSlots[0].Link(to))
                throw new InvalidOperationException($"cannot link {name} to {to.name}");
        }

        VFXOperator BuiltIn(VFXDynamicBuiltInParameter.BuiltInFlag flag)
        {
            var key = "builtin:" + flag;
            if (!m_Ops.TryGetValue(key, out var op))
            {
                op = ScriptableObject.CreateInstance<VFXDynamicBuiltInParameter>();
                op.SetSettingValue("m_BuiltInParameters", flag);
                graph.AddChild(op);
                m_Ops.Add(key, op);
            }
            return op;
        }

        public void DeltaTime(VFXSlot to) => LinkOp(BuiltIn(VFXDynamicBuiltInParameter.BuiltInFlag.VfxDeltaTime), to);
        public void LocalToWorld(VFXSlot to) => LinkOp(BuiltIn(VFXDynamicBuiltInParameter.BuiltInFlag.LocalToWorld), to);

        public void Attribute(string attribute, VFXSlot to, Vector2 position)
        {
            var op = ScriptableObject.CreateInstance<VFXAttributeParameter>();
            op.SetSettingValue("attribute", attribute);
            op.SetSettingValue("location", VFXAttributeLocation.Current);
            op.position = position;
            graph.AddChild(op);
            LinkOp(op, to);
        }

        static void LinkOp(VFXOperator op, VFXSlot to)
        {
            if (!op.outputSlots[0].Link(to))
                throw new InvalidOperationException($"cannot link {op.name} to {to.name}");
        }

        public void FinishNodes()
        {
            int i = 0;
            foreach (var p in m_Exposed.Values)
                p.CreateDefaultNode(new Vector2(-700, 60 * i++));
            int j = 0;
            foreach (var op in m_Ops.Values)
                op.position = new Vector2(-400, -200 - 80 * j++);
        }
    }

    static T Add<T>(VFXModel parent, Vector2 position = default) where T : VFXModel
    {
        var model = ScriptableObject.CreateInstance<T>();
        if (model is VFXSlotContainerModel<VFXGraph, VFXBlock> c)
            c.position = position;
        parent.AddChild(model);
        return model;
    }

    static CustomHLSL Hlsl(VFXContext context, string file, string function)
    {
        var block = ScriptableObject.CreateInstance<CustomHLSL>();
        block.SetSettingValue("m_ShaderFile", AssetDatabase.LoadAssetAtPath<ShaderInclude>(file));
        context.AddChild(block);
        var choice = (MultipleValuesChoice<string>)block.GetSettingValue("m_AvailableFunction");
        if (choice.values == null || !choice.values.Contains(function))
            throw new InvalidOperationException($"{file} has no block function {function}");
        choice.SetSelection(function);
        block.SetSettingValue("m_AvailableFunction", choice);
        block.SetSettingValue("m_BlockName", function);
        return block;
    }

    static VFXSlot In(VFXModel model, string name)
    {
        var slots = model switch
        {
            VFXBlock b => b.inputSlots,
            VFXContext c => c.inputSlots,
            _ => throw new ArgumentException(model.name),
        };
        return slots.FirstOrDefault(s => s.name == name)
            ?? throw new InvalidOperationException($"{model.name} has no slot {name} ({string.Join(", ", slots.Select(s => s.name))})");
    }

    static void WriteTemplate(string path, int mode, bool world, uint tier, ShaderGraphVfxAsset sg, Shader sgShader)
    {
        File.WriteAllText(FileUtil.GetPhysicalPath(path), EmptyVfx);
        AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate | ImportAssetOptions.ForceSynchronousImport);
        var resource = VisualEffectResource.GetResourceAtPath(path);
        var graph = resource.GetGraph() ?? resource.CreateGraph();
        var b = new Builder { graph = graph };

        // The contract's static properties first, in its order, so the inspector reads as the table.
        b.Exposed("Wc3Texture", typeof(Texture2D), null);
        b.Exposed("Wc3FlipBook", typeof(Vector2), Vector2.one);
        b.Exposed("Wc3Color0", typeof(Vector4), Vector4.one);
        b.Exposed("Wc3Color1", typeof(Vector4), Vector4.one);
        b.Exposed("Wc3Color2", typeof(Vector4), Vector4.one);
        b.Exposed("Wc3Size", typeof(Vector3), new Vector3(0.1f, 0.1f, 0.1f));
        b.Exposed("Wc3HeadLife", typeof(Vector3), Vector3.zero);
        b.Exposed("Wc3HeadDecay", typeof(Vector3), Vector3.zero);
        b.Exposed("Wc3TailLife", typeof(Vector3), Vector3.zero);
        b.Exposed("Wc3TailDecay", typeof(Vector3), Vector3.zero);
        b.Exposed("Wc3MidTime", typeof(float), 0.5f);
        b.Exposed("Wc3LifeSpan", typeof(float), 1f);
        b.Exposed("Wc3TailLength", typeof(float), 1f);
        b.Exposed("Wc3Longitude", typeof(float), 0f);
        b.Exposed("Wc3GammaB", typeof(float), 0f);
        b.Exposed("Wc3UnitScale", typeof(float), 1f / 128);
        b.Exposed("Wc3HeadOn", typeof(bool), true);
        b.Exposed("Wc3TailOn", typeof(bool), false);
        b.Exposed("Wc3XYQuad", typeof(bool), false);
        b.Exposed("Wc3AgeJitter", typeof(bool), false);
        b.Exposed("Wc3Rate", typeof(float), 10f);
        b.Exposed("Wc3Speed", typeof(float), 1f);
        b.Exposed("Wc3Variation", typeof(float), 0f);
        b.Exposed("Wc3Latitude", typeof(float), 0f);
        b.Exposed("Wc3Gravity", typeof(float), 0f);
        b.Exposed("Wc3Width", typeof(float), 0f);
        b.Exposed("Wc3Length", typeof(float), 0f);

        // Spawn: the live rate, and the squirt event straight into Initialize with its spawnCount.
        var spawner = Add<VFXBasicSpawner>(graph, new Vector2(0, -600));
        var rate = Add<VFXSpawnerConstantRate>(spawner);
        b.Link("Wc3Rate", typeof(float), null, rate.inputSlots[0]);

        var squirt = Add<VFXBasicEvent>(graph, new Vector2(400, -600));
        squirt.SetSettingValue("eventName", "Wc3Squirt");

        // Initialize: capacity tier, space, and the WC3 birth in the component's space.
        var init = Add<VFXBasicInitialize>(graph, new Vector2(0, -300));
        spawner.LinkTo(init);
        squirt.LinkTo(init);
        var data = init.GetData();
        data.SetSettingValue("capacity", tier);
        data.SetSettingValue("boundsMode", BoundsSettingMode.Automatic);
        init.space = world ? VFXSpace.World : VFXSpace.Local;

        var birth = Hlsl(init, Pe2Hlsl, "Wc3Pe2Birth");
        b.Link("Wc3Speed", typeof(float), null, In(birth, "_speed"));
        b.Link("Wc3Variation", typeof(float), null, In(birth, "_variation"));
        b.Link("Wc3Latitude", typeof(float), null, In(birth, "_latitude"));
        b.Link("Wc3Longitude", typeof(float), null, In(birth, "_longitude"));
        b.Link("Wc3Width", typeof(float), null, In(birth, "_width"));
        b.Link("Wc3Length", typeof(float), null, In(birth, "_length"));
        b.Link("Wc3AgeJitter", typeof(bool), null, In(birth, "_ageJitter"));
        b.DeltaTime(In(birth, "_dt"));
        if (world)
            b.LocalToWorld(In(Hlsl(init, Pe2InitHlsl, "Wc3Pe2ToWorld"), "_localToWorld"));

        var lifetime = ScriptableObject.CreateInstance<SetAttribute>();
        lifetime.SetSettingValue("attribute", "lifetime");
        init.AddChild(lifetime);
        b.Link("Wc3LifeSpan", typeof(float), null, lifetime.inputSlots[0]);

        // Update: age, death at the life span, then motion, as the renderer orders them;
        // VFX's own aging, reaping and Euler step are off.
        var update = Add<VFXBasicUpdate>(graph, new Vector2(0, 200));
        init.LinkTo(update);
        update.SetSettingValue("integration", VFXBasicUpdate.VFXIntegrationMode.None);
        update.SetSettingValue("angularIntegration", VFXBasicUpdate.VFXIntegrationMode.None);
        update.SetSettingValue("ageParticles", false);
        update.SetSettingValue("reapParticles", false);
        b.DeltaTime(In(Hlsl(update, Pe2UpdateHlsl, "Wc3Pe2Age"), "_dt"));
        var integrate = Hlsl(update, Pe2Hlsl, "Wc3Pe2Integrate");
        b.Link("Wc3Gravity", typeof(float), null, In(integrate, "_gravity"));
        b.DeltaTime(In(integrate, "_dt"));
        var look = Hlsl(update, Pe2UpdateHlsl, "Wc3Pe2Look");
        b.Link("Wc3Color0", typeof(Vector4), null, In(look, "_color0"));
        b.Link("Wc3Color1", typeof(Vector4), null, In(look, "_color1"));
        b.Link("Wc3Color2", typeof(Vector4), null, In(look, "_color2"));
        b.Link("Wc3Size", typeof(Vector3), null, In(look, "_size"));
        b.Link("Wc3MidTime", typeof(float), null, In(look, "_midTime"));

        // Head and tail: one Shader Graph quad each, always sorted by camera distance (ruling R2).
        var head = Output(b, update, new Vector2(-300, 700), mode, sg, sgShader);
        var headOrient = ScriptableObject.CreateInstance<Orient>();
        headOrient.SetSettingValue("mode", Orient.Mode.FaceCameraPlane);
        head.AddChild(headOrient);
        var headBlock = Hlsl(head, Pe2HeadHlsl, "Wc3Pe2Head");
        b.Link("Wc3HeadOn", typeof(bool), null, In(headBlock, "_on"));
        b.Link("Wc3XYQuad", typeof(bool), null, In(headBlock, "_xyQuad"));
        b.Link("Wc3UnitScale", typeof(float), null, In(headBlock, "_unitScale"));
        b.Link("Wc3HeadLife", typeof(Vector3), null, In(headBlock, "_life"));
        b.Link("Wc3HeadDecay", typeof(Vector3), null, In(headBlock, "_decay"));
        b.Link("Wc3MidTime", typeof(float), null, In(headBlock, "_midTime"));

        var tail = Output(b, update, new Vector2(300, 700), mode, sg, sgShader);
        var tailOrient = ScriptableObject.CreateInstance<Orient>();
        tailOrient.SetSettingValue("mode", Orient.Mode.AlongVelocity);
        tail.AddChild(tailOrient);
        var tailBlock = Hlsl(tail, Pe2TailHlsl, "Wc3Pe2Tail");
        b.Link("Wc3TailOn", typeof(bool), null, In(tailBlock, "_on"));
        b.Link("Wc3TailLength", typeof(float), null, In(tailBlock, "_tailLength"));
        b.Link("Wc3UnitScale", typeof(float), null, In(tailBlock, "_unitScale"));
        b.Link("Wc3TailLife", typeof(Vector3), null, In(tailBlock, "_life"));
        b.Link("Wc3TailDecay", typeof(Vector3), null, In(tailBlock, "_decay"));
        b.Link("Wc3MidTime", typeof(float), null, In(tailBlock, "_midTime"));

        b.FinishNodes();
        resource.WriteAssetWithSubAssets();
        AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate | ImportAssetOptions.ForceSynchronousImport);
    }

    static VFXComposedParticleOutput Output(Builder b, VFXBasicUpdate update, Vector2 position, int mode,
        ShaderGraphVfxAsset sg, Shader sgShader)
    {
        var output = ScriptableObject.CreateInstance<VFXComposedParticleOutput>();
        output.SetSettingValue("m_Topology", new ParticleTopologyPlanarPrimitive(VFXPrimitiveType.Quad));
        output.position = position;
        b.graph.AddChild(output);
        update.LinkTo(output);
        output.SetSettingValue("shaderGraph", sg);
        output.SetSettingValue("sort", VFXAbstractParticleOutput.SortActivationMode.On);
        output.SetSettingValue("sortMode", VFXSortingUtility.SortCriteria.DistanceToCamera);

        // The blend state per mode, through the graph's material override (URP _Surface/_Blend).
        var material = new Material(sgShader);
        material.SetFloat("_Surface", mode == 2 ? 0f : 1f);
        material.SetFloat("_Blend", mode switch { 1 => 2f, 3 or 4 => 3f, _ => 0f });
        material.SetFloat("_AlphaClip", 0f);
        material.SetFloat("_Cull", 0f);
        material.SetFloat("_ZWriteControl", 0f);
        material.SetFloat("_CastShadows", 0f);
        material.SetFloat("_Wc3Mode", mode);
        // URP's inspector would set this from _Surface; unset, every output stays in the shader's Geometry queue.
        material.renderQueue = (int)(mode == 2 ? UnityEngine.Rendering.RenderQueue.Geometry : UnityEngine.Rendering.RenderQueue.Transparent);
        ((VFXMaterialSerializedSettings)output.GetSettingValue("materialSettings")).SyncFromMaterial(material);
        UnityEngine.Object.DestroyImmediate(material);
        output.Invalidate(VFXModel.InvalidationCause.kSettingChanged);

        In(output, "_Wc3Mode").value = (float)mode;
        b.Link("Wc3Texture", typeof(Texture2D), null, In(output, "_Wc3MainTex"));
        b.Link("Wc3FlipBook", typeof(Vector2), null, In(output, "_Wc3Flip"));
        b.Link("Wc3GammaB", typeof(float), null, In(output, "_Wc3GammaB"));
        b.Attribute("color", In(output, "_Wc3Rgb"), position + new Vector2(-250, 0));
        b.Attribute("alpha", In(output, "_Wc3Alpha"), position + new Vector2(-250, 60));
        b.Attribute("texIndex", In(output, "_Wc3Cell"), position + new Vector2(-250, 120));
        return output;
    }

    // ---------------------------------------------------------------- Ribbon templates

    // One strip in world space: Wc3Emit spawns a tick's edges (Wc3RibbonInit), Update retires and moves the
    // older ones (Wc3RibbonUpdate), and the strip output draws each edge's span with the Wc3Particle graph,
    // u = age / life from texIndex. Everything per tick comes from Wc3RibbonSource as properties.
    static void WriteRibbonTemplate(string path, string modeName, int mode, uint tier, ShaderGraphVfxAsset sg,
        Shader sgShader)
    {
        File.WriteAllText(FileUtil.GetPhysicalPath(path), EmptyVfx);
        AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate | ImportAssetOptions.ForceSynchronousImport);
        var resource = VisualEffectResource.GetResourceAtPath(path);
        var graph = resource.GetGraph() ?? resource.CreateGraph();
        var b = new Builder { graph = graph };

        // The contract: static properties (the importer's), then the live ones (Wc3RibbonSource's).
        b.Exposed("Wc3Texture", typeof(Texture2D), null);
        b.Exposed("Wc3FlipBook", typeof(Vector2), Vector2.one);
        b.Exposed("Wc3GammaB", typeof(float), 0f);
        b.Exposed("Wc3Life", typeof(float), 1f);
        b.Exposed("Wc3Gravity", typeof(float), 0f);
        foreach (var name in new[] { "Wc3PrevPos", "Wc3CurrPos" })
            b.Exposed(name, typeof(Vector3), Vector3.zero);
        foreach (var name in new[] { "Wc3PrevDir", "Wc3CurrDir" })
            b.Exposed(name, typeof(Vector3), Vector3.up);
        foreach (var name in new[] { "Wc3PrevUp", "Wc3CurrUp" })
            b.Exposed(name, typeof(Vector3), Vector3.left);
        b.Exposed("Wc3Above", typeof(float), 0f);
        b.Exposed("Wc3Below", typeof(float), 0f);
        b.Exposed("Wc3Dt", typeof(float), 0f);
        b.Exposed("Wc3CarryAtEntry", typeof(float), 0f);
        b.Exposed("Wc3OoSpan", typeof(float), 1f);
        b.Exposed("Wc3Count", typeof(int), 0);
        b.Exposed("Wc3Step", typeof(float), 0f);
        b.Exposed("Wc3Epoch", typeof(float), 0f);
        b.Exposed("Wc3Rgb", typeof(Vector3), Vector3.one);
        b.Exposed("Wc3Alpha", typeof(float), 1f);
        b.Exposed("Wc3Cell", typeof(float), 0f);

        var emit = Add<VFXBasicEvent>(graph, new Vector2(0, -600));
        emit.SetSettingValue("eventName", "Wc3Emit");

        // Initialize: one strip of tier edges, in world space.
        var init = Add<VFXBasicInitialize>(graph, new Vector2(0, -300));
        emit.LinkTo(init);
        var data = init.GetData();
        data.SetSettingValue("dataType", VFXDataParticle.DataType.ParticleStrip);
        data.SetSettingValue("stripCapacity", 1u);
        data.SetSettingValue("particlePerStripCount", tier);
        data.SetSettingValue("boundsMode", BoundsSettingMode.Automatic);
        init.space = VFXSpace.World;

        var lay = Hlsl(init, RibbonInitHlsl, "Wc3RibbonInit");
        b.Link("Wc3PrevPos", typeof(Vector3), null, In(lay, "_prevPos"));
        b.Link("Wc3CurrPos", typeof(Vector3), null, In(lay, "_currPos"));
        b.Link("Wc3PrevDir", typeof(Vector3), null, In(lay, "_prevDir"));
        b.Link("Wc3CurrDir", typeof(Vector3), null, In(lay, "_currDir"));
        b.Link("Wc3PrevUp", typeof(Vector3), null, In(lay, "_prevUp"));
        b.Link("Wc3CurrUp", typeof(Vector3), null, In(lay, "_currUp"));
        b.Link("Wc3Above", typeof(float), null, In(lay, "_above"));
        b.Link("Wc3Below", typeof(float), null, In(lay, "_below"));
        b.Link("Wc3Dt", typeof(float), null, In(lay, "_dt"));
        b.Link("Wc3CarryAtEntry", typeof(float), null, In(lay, "_carryAtEntry"));
        b.Link("Wc3OoSpan", typeof(float), null, In(lay, "_ooSpan"));
        b.Link("Wc3Count", typeof(int), null, In(lay, "_count"));
        b.Link("Wc3Gravity", typeof(float), null, In(lay, "_gravity"));
        b.Link("Wc3Life", typeof(float), null, In(lay, "_life"));
        b.Link("Wc3Step", typeof(float), null, In(lay, "_step"));
        b.Link("Wc3Epoch", typeof(float), null, In(lay, "_epoch"));

        // Update: VFX's own aging, reaping and Euler step are off; the block retires and moves.
        var update = Add<VFXBasicUpdate>(graph, new Vector2(0, 200));
        init.LinkTo(update);
        update.SetSettingValue("integration", VFXBasicUpdate.VFXIntegrationMode.None);
        update.SetSettingValue("angularIntegration", VFXBasicUpdate.VFXIntegrationMode.None);
        update.SetSettingValue("ageParticles", false);
        update.SetSettingValue("reapParticles", false);
        var move = Hlsl(update, RibbonUpdateHlsl, "Wc3RibbonUpdate");
        b.Link("Wc3Dt", typeof(float), null, In(move, "_dt"));
        b.Link("Wc3Gravity", typeof(float), null, In(move, "_gravity"));
        b.Link("Wc3Life", typeof(float), null, In(move, "_life"));
        b.Link("Wc3Step", typeof(float), null, In(move, "_step"));
        b.Link("Wc3Epoch", typeof(float), null, In(move, "_epoch"));

        StripOutput(b, update, new Vector2(0, 700), modeName, mode, sg, sgShader);

        b.FinishNodes();
        resource.WriteAssetWithSubAssets();
        AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate | ImportAssetOptions.ForceSynchronousImport);
    }

    static VFXComposedParticleStripOutput StripOutput(Builder b, VFXBasicUpdate update, Vector2 position,
        string modeName, int mode, ShaderGraphVfxAsset sg, Shader sgShader)
    {
        var output = ScriptableObject.CreateInstance<VFXComposedParticleStripOutput>();
        // A quad per edge pair; u along the strip is ours (texCoord), v runs bottom (0) to top (1).
        var topology = new ParticleTopologyQuadStrip();
        typeof(ParticleTopologyQuadStrip).GetField("tilingMode", BindingFlags.Instance | BindingFlags.NonPublic)
            .SetValue(topology, VFXAbstractParticleOutput.StripTilingMode.Custom);
        output.SetSettingValue("m_Topology", topology);
        output.position = position;
        b.graph.AddChild(output);
        update.LinkTo(output);
        output.SetSettingValue("shaderGraph", sg);

        var opaque = modeName == "Opaque" || modeName == "AlphaKey";
        var material = new Material(sgShader);
        material.SetFloat("_Surface", opaque ? 0f : 1f);
        material.SetFloat("_Blend", mode switch { 1 => 2f, 3 or 4 => 3f, _ => 0f });
        material.SetFloat("_AlphaClip", 0f);
        material.SetFloat("_Cull", 0f);
        material.SetFloat("_ZWriteControl", 0f);
        material.SetFloat("_CastShadows", 0f);
        material.SetFloat("_Wc3Mode", mode);
        material.renderQueue = (int)(opaque ? UnityEngine.Rendering.RenderQueue.Geometry : UnityEngine.Rendering.RenderQueue.Transparent);
        ((VFXMaterialSerializedSettings)output.GetSettingValue("materialSettings")).SyncFromMaterial(material);
        UnityEngine.Object.DestroyImmediate(material);
        output.Invalidate(VFXModel.InvalidationCause.kSettingChanged);

        b.Attribute("texIndex", In(output, "texCoord"), position + new Vector2(-250, -60));
        In(output, "_Wc3Mode").value = (float)mode;
        b.Link("Wc3Texture", typeof(Texture2D), null, In(output, "_Wc3MainTex"));
        b.Link("Wc3FlipBook", typeof(Vector2), null, In(output, "_Wc3Flip"));
        b.Link("Wc3GammaB", typeof(float), null, In(output, "_Wc3GammaB"));
        b.Link("Wc3Rgb", typeof(Vector3), null, In(output, "_Wc3Rgb"));
        b.Link("Wc3Alpha", typeof(float), null, In(output, "_Wc3Alpha"));
        b.Link("Wc3Cell", typeof(float), null, In(output, "_Wc3Cell"));
        return output;
    }
}
