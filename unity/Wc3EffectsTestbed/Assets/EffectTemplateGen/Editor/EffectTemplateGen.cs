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

// Dev-time generator of the package's sprite and ribbon VFX templates and their FxParticle Shader Graph.
// It builds both through the internal VFX Graph and Shader Graph editor API, which this
// assembly reaches by its name (a friend of both); nothing at import or run time uses it.
// A rerun writes every asset in place, so the GUIDs in their .meta files stay.
public static class EffectTemplateGen
{
    const string Package = "Packages/com.icheremisov.effect-kit";
    const string SpriteHlsl = Package + "/Shaders/FxSprite.hlsl";
    const string SpriteInitHlsl = Package + "/Shaders/FxSpriteInit.hlsl";
    const string SpriteUpdateHlsl = Package + "/Shaders/FxSpriteUpdate.hlsl";
    const string SpriteHeadHlsl = Package + "/Shaders/FxSpriteHead.hlsl";
    const string SpriteTailHlsl = Package + "/Shaders/FxSpriteTail.hlsl";
    const string RibbonInitHlsl = Package + "/Shaders/FxRibbonInit.hlsl";
    const string RibbonUpdateHlsl = Package + "/Shaders/FxRibbonUpdate.hlsl";
    const string ParticleHlsl = Package + "/Shaders/FxParticle.hlsl";
    const string ParticleGraph = Package + "/Shaders/FxParticle.shadergraph";
    const string VfxFolder = Package + "/VFX";

    // The order is the Shader Graph's _FxMode value.
    public static readonly string[] Modes = { "Blend", "Additive", "AlphaKey", "Modulate", "Mod2X" };
    public static readonly string[] Spaces = { "Local", "World" };
    const uint Capacity = 128;

    public static string TemplatePath(string mode, string space, uint tier) =>
        $"{VfxFolder}/Sprite_{mode}_{space}_{tier}.vfx";

    // A ribbon's blend as the exporter names it (GxAlphaName), and the _FxMode each draws with:
    // Opaque draws as Blend on an opaque material, which keeps only the 4/255 clip (R18).
    public static readonly string[] RibbonModes = { "Opaque", "AlphaKey", "Blend", "Add", "Modulate", "Modulate2X" };
    static readonly int[] RibbonShaderModes = { 0, 2, 0, 1, 3, 4 };

    public static string RibbonTemplatePath(string mode, uint tier) => $"{VfxFolder}/Ribbon_{mode}_{tier}.vfx";

    [MenuItem("EffectKit/Generate Sprite Templates")]
    public static void GenerateAll()
    {
        Generate(from m in Modes from s in Spaces select (m, s, Capacity));
    }

    [MenuItem("EffectKit/Generate Sprite Batch Templates")]
    public static void GenerateSpriteBatches()
    {
        foreach (var layout in new[] { "Head", "Tail", "Dual" })
            WriteBatch(layout);
        AssetDatabase.SaveAssets();
    }

    static void WriteBatch(string layout)
    {
        var path = $"{VfxFolder}/Batch{layout}_Additive_World_{Capacity}.vfx";
        var sg = VFXShaderGraphHelpers.LoadShaderGraphAssetAtPath(ParticleGraph);
        var shader = AssetDatabase.LoadAssetAtPath<Shader>(ParticleGraph);
        File.WriteAllText(FileUtil.GetPhysicalPath(path), EmptyVfx);
        AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate | ImportAssetOptions.ForceSynchronousImport);
        var resource = VisualEffectResource.GetResourceAtPath(path);
        var graph = resource.GetGraph() ?? resource.CreateGraph();
        var b = new Builder { graph = graph };
        var spawn = Add<VFXBasicEvent>(graph, new Vector2(0, -600));
        spawn.SetSettingValue("eventName", "FxSpawn");
        var init = Add<VFXBasicInitialize>(graph, new Vector2(0, -300));
        spawn.LinkTo(init);
        init.GetData().SetSettingValue("capacity", Capacity);
        init.GetData().SetSettingValue("boundsMode", BoundsSettingMode.Automatic);
        init.space = VFXSpace.World;

        CustomHLSL SharedBlock(VFXContext context, string file, string name)
        {
            var block = Hlsl(context, Package + "/Shaders/FxBatch" + file + ".hlsl", "FxBatch" + name);
            b.Link("FxSources", typeof(GraphicsBuffer), null, In(block, "_sources"));
            return block;
        }

        var birth = SharedBlock(init, "Init", "Birth");
        b.Link("FxSourceCount", typeof(uint), 0u, In(birth, "_count"));
        b.DeltaTime(In(birth, "_dt"));
        var update = Add<VFXBasicUpdate>(graph, new Vector2(0, 300));
        init.LinkTo(update);
        update.SetSettingValue("integration", VFXBasicUpdate.VFXIntegrationMode.None);
        update.SetSettingValue("angularIntegration", VFXBasicUpdate.VFXIntegrationMode.None);
        update.SetSettingValue("ageParticles", false);
        update.SetSettingValue("reapParticles", false);
        b.DeltaTime(In(SharedBlock(update, "Update", "Update"), "_dt"));

        foreach (var kind in layout == "Dual" ? new[] { "Head", "Tail" } : new[] { layout })
        {
            var output = Output(b, update, new Vector2(kind == "Head" ? -300 : 300, 800), 1, sg, shader);
            output.SetSettingValue("sort", VFXAbstractParticleOutput.SortActivationMode.Off);
            var orient = ScriptableObject.CreateInstance<Orient>();
            orient.SetSettingValue("mode", kind == "Head" ? Orient.Mode.FaceCameraPlane : Orient.Mode.AlongVelocity);
            output.AddChild(orient);
            var block = SharedBlock(output, kind, kind);
            b.Link("FxUnitScale", typeof(float), 1f / 128, In(block, "_unitScale"));
        }
        b.FinishNodes();
        resource.WriteAssetWithSubAssets();
        AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate | ImportAssetOptions.ForceSynchronousImport);
    }

    [MenuItem("EffectKit/Generate Shared Tail Template")]
    public static void GenerateTailBatch()
    {
        const string path = VfxFolder + "/TailBatch_Additive_World_128.vfx";
        var sg = VFXShaderGraphHelpers.LoadShaderGraphAssetAtPath(ParticleGraph);
        var shader = AssetDatabase.LoadAssetAtPath<Shader>(ParticleGraph);
        File.WriteAllText(FileUtil.GetPhysicalPath(path), EmptyVfx);
        AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate | ImportAssetOptions.ForceSynchronousImport);
        var resource = VisualEffectResource.GetResourceAtPath(path);
        var graph = resource.GetGraph() ?? resource.CreateGraph();
        var b = new Builder { graph = graph };
        var init = Add<VFXBasicInitialize>(graph, new Vector2(0, -300));
        for (var i = 0; i < 3; i++)
        {
            var spawn = Add<VFXBasicSpawner>(graph, new Vector2((i - 1) * 400, -750));
            var rate = Add<VFXSpawnerConstantRate>(spawn);
            b.Link("FxRate" + i, typeof(float), 0f, rate.inputSlots[0]);
            var channel = ScriptableObject.CreateInstance<VFXSpawnerSetAttribute>();
            channel.SetSettingValue("attribute", "texIndex");
            spawn.AddChild(channel);
            channel.inputSlots[0].value = (float)i;
            spawn.LinkTo(init);
        }
        init.GetData().SetSettingValue("capacity", Capacity);
        init.GetData().SetSettingValue("boundsMode", BoundsSettingMode.Automatic);
        init.space = VFXSpace.World;
        var source = ScriptableObject.CreateInstance<SetAttribute>();
        source.SetSettingValue("attribute", "texIndex");
        source.SetSettingValue("Source", SetAttribute.ValueSource.Source);
        init.AddChild(source);
        var birth = Hlsl(init, Package + "/Shaders/FxTailBatchInit.hlsl", "FxTailBatchBirth");
        b.DeltaTime(In(birth, "_dt"));

        var update = Add<VFXBasicUpdate>(graph, new Vector2(0, 350));
        init.LinkTo(update);
        update.SetSettingValue("integration", VFXBasicUpdate.VFXIntegrationMode.None);
        update.SetSettingValue("angularIntegration", VFXBasicUpdate.VFXIntegrationMode.None);
        update.SetSettingValue("ageParticles", false);
        update.SetSettingValue("reapParticles", false);
        var look = Hlsl(update, Package + "/Shaders/FxTailBatchUpdate.hlsl", "FxTailBatchUpdate");
        b.DeltaTime(In(look, "_dt"));
        for (var i = 0; i < 3; i++)
        {
            b.Link("FxPose" + i, typeof(Matrix4x4), Matrix4x4.identity, In(birth, "_pose" + i));
            b.Link("FxShape" + i, typeof(Vector4), Vector4.one, In(birth, "_shape" + i));
            b.Link("FxMotion" + i, typeof(Vector4), Vector4.zero, In(birth, "_motion" + i));
            b.Link("FxStyle" + i, typeof(Matrix4x4), Matrix4x4.identity, In(look, "_style" + i));
        }

        var output = Output(b, update, new Vector2(0, 850), 1, sg, shader);
        output.SetSettingValue("sort", VFXAbstractParticleOutput.SortActivationMode.Off);
        var orient = ScriptableObject.CreateInstance<Orient>();
        orient.SetSettingValue("mode", Orient.Mode.AlongVelocity);
        output.AddChild(orient);
        var tail = Hlsl(output, Package + "/Shaders/FxTailBatchOutput.hlsl", "FxTailBatchOutput");
        b.Link("FxUnitScale", typeof(float), 1f / 128, In(tail, "_unitScale"));
        b.FinishNodes();
        resource.WriteAssetWithSubAssets();
        AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate | ImportAssetOptions.ForceSynchronousImport);
        AssetDatabase.SaveAssets();
    }

    [MenuItem("EffectKit/Generate Ribbon Templates")]
    public static void GenerateRibbons()
    {
        Directory.CreateDirectory(FileUtil.GetPhysicalPath(VfxFolder));
        WriteParticleGraph();
        var sg = VFXShaderGraphHelpers.LoadShaderGraphAssetAtPath(ParticleGraph);
        if (sg == null)
            throw new InvalidOperationException($"{ParticleGraph} has no VFX target");
        var sgShader = AssetDatabase.LoadAssetAtPath<Shader>(ParticleGraph);
        for (var m = 0; m < RibbonModes.Length; ++m)
            WriteRibbonTemplate(RibbonTemplatePath(RibbonModes[m], Capacity), RibbonModes[m], RibbonShaderModes[m],
                Capacity, sg, sgShader);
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

        var tex = Property(new Texture2DShaderProperty(), "FxMainTex");
        var rgb = Property(new Vector3ShaderProperty { value = Vector4.one }, "FxRgb");
        var alpha = Property(new Vector1ShaderProperty { value = 1f }, "FxAlpha");
        var cell = Property(new Vector1ShaderProperty(), "FxCell");
        var flip = Property(new Vector2ShaderProperty { value = Vector4.one }, "FxFlip");
        var gammaB = Property(new Vector1ShaderProperty(), "FxGammaB");
        var mode = Property(new Vector1ShaderProperty(), "FxMode");
        graph.AddCategory(CategoryData.DefaultCategory(inputs));

        var fn = new CustomFunctionNode
        {
            sourceType = HlslSourceType.File,
            functionName = "FxParticleFrag",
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

        ConnectWorldPosition(graph, fn);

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

    static void ConnectWorldPosition(GraphData graph, CustomFunctionNode fn)
    {
        fn.AddSlot(new Vector3MaterialSlot(10, "World Position", "positionWS", SlotType.Input, Vector3.zero));
        var position = new PositionNode();
        Place(position, -800, 600);
        graph.AddNode(position);
        graph.Connect(position.GetSlotReference(0), fn.GetSlotReference(10));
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
        b.Exposed("FxTexture", typeof(Texture2D), null);
        b.Exposed("FxFlipBook", typeof(Vector2), Vector2.one);
        b.Exposed("FxColor0", typeof(Vector4), Vector4.one);
        b.Exposed("FxColor1", typeof(Vector4), Vector4.one);
        b.Exposed("FxColor2", typeof(Vector4), Vector4.one);
        b.Exposed("FxSize", typeof(Vector3), new Vector3(0.1f, 0.1f, 0.1f));
        b.Exposed("FxHeadLife", typeof(Vector3), Vector3.zero);
        b.Exposed("FxHeadDecay", typeof(Vector3), Vector3.zero);
        b.Exposed("FxTailLife", typeof(Vector3), Vector3.zero);
        b.Exposed("FxTailDecay", typeof(Vector3), Vector3.zero);
        b.Exposed("FxMidTime", typeof(float), 0.5f);
        b.Exposed("FxLifeSpan", typeof(float), 1f);
        b.Exposed("FxTailLength", typeof(float), 1f);
        b.Exposed("FxLongitude", typeof(float), 0f);
        b.Exposed("FxGammaB", typeof(float), 0f);
        b.Exposed("FxUnitScale", typeof(float), 1f / 128);
        b.Exposed("FxHeadOn", typeof(bool), true);
        b.Exposed("FxTailOn", typeof(bool), false);
        b.Exposed("FxXYQuad", typeof(bool), false);
        b.Exposed("FxAgeJitter", typeof(bool), false);
        b.Exposed("FxRate", typeof(float), 10f);
        b.Exposed("FxSpeed", typeof(float), 1f);
        b.Exposed("FxVariation", typeof(float), 0f);
        b.Exposed("FxLatitude", typeof(float), 0f);
        b.Exposed("FxGravity", typeof(float), 0f);
        b.Exposed("FxWidth", typeof(float), 0f);
        b.Exposed("FxLength", typeof(float), 0f);

        // Spawn: the live rate, and the squirt event straight into Initialize with its spawnCount.
        var spawner = Add<VFXBasicSpawner>(graph, new Vector2(0, -600));
        var rate = Add<VFXSpawnerConstantRate>(spawner);
        b.Link("FxRate", typeof(float), null, rate.inputSlots[0]);

        var squirt = Add<VFXBasicEvent>(graph, new Vector2(400, -600));
        squirt.SetSettingValue("eventName", "FxSquirt");

        // Initialize: capacity tier, space, and the source birth in the component's space.
        var init = Add<VFXBasicInitialize>(graph, new Vector2(0, -300));
        spawner.LinkTo(init);
        squirt.LinkTo(init);
        var data = init.GetData();
        data.SetSettingValue("capacity", tier);
        data.SetSettingValue("boundsMode", BoundsSettingMode.Automatic);
        init.space = world ? VFXSpace.World : VFXSpace.Local;

        var birth = Hlsl(init, SpriteHlsl, "FxSpriteBirth");
        b.Link("FxSpeed", typeof(float), null, In(birth, "_speed"));
        b.Link("FxVariation", typeof(float), null, In(birth, "_variation"));
        b.Link("FxLatitude", typeof(float), null, In(birth, "_latitude"));
        b.Link("FxLongitude", typeof(float), null, In(birth, "_longitude"));
        b.Link("FxWidth", typeof(float), null, In(birth, "_width"));
        b.Link("FxLength", typeof(float), null, In(birth, "_length"));
        b.Link("FxAgeJitter", typeof(bool), null, In(birth, "_ageJitter"));
        b.DeltaTime(In(birth, "_dt"));
        if (world)
            b.LocalToWorld(In(Hlsl(init, SpriteInitHlsl, "FxSpriteToWorld"), "_localToWorld"));

        var lifetime = ScriptableObject.CreateInstance<SetAttribute>();
        lifetime.SetSettingValue("attribute", "lifetime");
        init.AddChild(lifetime);
        b.Link("FxLifeSpan", typeof(float), null, lifetime.inputSlots[0]);

        // Update: age, death at the life span, then motion, as the renderer orders them;
        // VFX's own aging, reaping and Euler step are off.
        var update = Add<VFXBasicUpdate>(graph, new Vector2(0, 200));
        init.LinkTo(update);
        update.SetSettingValue("integration", VFXBasicUpdate.VFXIntegrationMode.None);
        update.SetSettingValue("angularIntegration", VFXBasicUpdate.VFXIntegrationMode.None);
        update.SetSettingValue("ageParticles", false);
        update.SetSettingValue("reapParticles", false);
        b.DeltaTime(In(Hlsl(update, SpriteUpdateHlsl, "FxSpriteAge"), "_dt"));
        var integrate = Hlsl(update, SpriteHlsl, "FxSpriteIntegrate");
        b.Link("FxGravity", typeof(float), null, In(integrate, "_gravity"));
        b.DeltaTime(In(integrate, "_dt"));
        var look = Hlsl(update, SpriteUpdateHlsl, "FxSpriteLook");
        b.Link("FxColor0", typeof(Vector4), null, In(look, "_color0"));
        b.Link("FxColor1", typeof(Vector4), null, In(look, "_color1"));
        b.Link("FxColor2", typeof(Vector4), null, In(look, "_color2"));
        b.Link("FxSize", typeof(Vector3), null, In(look, "_size"));
        b.Link("FxMidTime", typeof(float), null, In(look, "_midTime"));

        // Head and tail: one Shader Graph quad each, always sorted by camera distance (ruling R2).
        var head = Output(b, update, new Vector2(-300, 700), mode, sg, sgShader);
        var headOrient = ScriptableObject.CreateInstance<Orient>();
        headOrient.SetSettingValue("mode", Orient.Mode.FaceCameraPlane);
        head.AddChild(headOrient);
        var headBlock = Hlsl(head, SpriteHeadHlsl, "FxSpriteHead");
        b.Link("FxHeadOn", typeof(bool), null, In(headBlock, "_on"));
        b.Link("FxXYQuad", typeof(bool), null, In(headBlock, "_xyQuad"));
        b.Link("FxUnitScale", typeof(float), null, In(headBlock, "_unitScale"));
        b.Link("FxHeadLife", typeof(Vector3), null, In(headBlock, "_life"));
        b.Link("FxHeadDecay", typeof(Vector3), null, In(headBlock, "_decay"));
        b.Link("FxMidTime", typeof(float), null, In(headBlock, "_midTime"));

        var tail = Output(b, update, new Vector2(300, 700), mode, sg, sgShader);
        var tailOrient = ScriptableObject.CreateInstance<Orient>();
        tailOrient.SetSettingValue("mode", Orient.Mode.AlongVelocity);
        tail.AddChild(tailOrient);
        var tailBlock = Hlsl(tail, SpriteTailHlsl, "FxSpriteTail");
        b.Link("FxTailOn", typeof(bool), null, In(tailBlock, "_on"));
        b.Link("FxTailLength", typeof(float), null, In(tailBlock, "_tailLength"));
        b.Link("FxUnitScale", typeof(float), null, In(tailBlock, "_unitScale"));
        b.Link("FxTailLife", typeof(Vector3), null, In(tailBlock, "_life"));
        b.Link("FxTailDecay", typeof(Vector3), null, In(tailBlock, "_decay"));
        b.Link("FxMidTime", typeof(float), null, In(tailBlock, "_midTime"));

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
        material.SetFloat("_FxMode", mode);
        // URP's inspector would set this from _Surface; unset, every output stays in the shader's Geometry queue.
        material.renderQueue = (int)(mode == 2 ? UnityEngine.Rendering.RenderQueue.Geometry : UnityEngine.Rendering.RenderQueue.Transparent);
        ((VFXMaterialSerializedSettings)output.GetSettingValue("materialSettings")).SyncFromMaterial(material);
        UnityEngine.Object.DestroyImmediate(material);
        output.Invalidate(VFXModel.InvalidationCause.kSettingChanged);

        In(output, "_FxMode").value = (float)mode;
        b.Link("FxTexture", typeof(Texture2D), null, In(output, "_FxMainTex"));
        b.Link("FxFlipBook", typeof(Vector2), null, In(output, "_FxFlip"));
        b.Link("FxGammaB", typeof(float), null, In(output, "_FxGammaB"));
        b.Attribute("color", In(output, "_FxRgb"), position + new Vector2(-250, 0));
        b.Attribute("alpha", In(output, "_FxAlpha"), position + new Vector2(-250, 60));
        b.Attribute("texIndex", In(output, "_FxCell"), position + new Vector2(-250, 120));
        return output;
    }

    // ---------------------------------------------------------------- Ribbon templates

    // One strip in world space: FxEmit spawns a tick's edges (FxRibbonInit), Update retires and moves the
    // older ones (FxRibbonUpdate), and the strip output draws each edge's span with the FxParticle graph,
    // u = age / life from texIndex. Everything per tick comes from RibbonSource as properties.
    static void WriteRibbonTemplate(string path, string modeName, int mode, uint tier, ShaderGraphVfxAsset sg,
        Shader sgShader)
    {
        File.WriteAllText(FileUtil.GetPhysicalPath(path), EmptyVfx);
        AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate | ImportAssetOptions.ForceSynchronousImport);
        var resource = VisualEffectResource.GetResourceAtPath(path);
        var graph = resource.GetGraph() ?? resource.CreateGraph();
        var b = new Builder { graph = graph };

        // The contract: static properties (the importer's), then the live ones (RibbonSource's).
        b.Exposed("FxTexture", typeof(Texture2D), null);
        b.Exposed("FxFlipBook", typeof(Vector2), Vector2.one);
        b.Exposed("FxGammaB", typeof(float), 0f);
        b.Exposed("FxLife", typeof(float), 1f);
        b.Exposed("FxGravity", typeof(float), 0f);
        foreach (var name in new[] { "FxPrevPos", "FxCurrPos" })
            b.Exposed(name, typeof(Vector3), Vector3.zero);
        foreach (var name in new[] { "FxPrevDir", "FxCurrDir" })
            b.Exposed(name, typeof(Vector3), Vector3.up);
        foreach (var name in new[] { "FxPrevUp", "FxCurrUp" })
            b.Exposed(name, typeof(Vector3), Vector3.left);
        b.Exposed("FxAbove", typeof(float), 0f);
        b.Exposed("FxBelow", typeof(float), 0f);
        b.Exposed("FxDt", typeof(float), 0f);
        b.Exposed("FxCarryAtEntry", typeof(float), 0f);
        b.Exposed("FxOoSpan", typeof(float), 1f);
        b.Exposed("FxCount", typeof(int), 0);
        b.Exposed("FxStep", typeof(float), 0f);
        b.Exposed("FxEpoch", typeof(float), 0f);
        b.Exposed("FxRgb", typeof(Vector3), Vector3.one);
        b.Exposed("FxAlpha", typeof(float), 1f);
        b.Exposed("FxCell", typeof(float), 0f);

        var emit = Add<VFXBasicEvent>(graph, new Vector2(0, -600));
        emit.SetSettingValue("eventName", "FxEmit");

        // Initialize: one strip of tier edges, in world space.
        var init = Add<VFXBasicInitialize>(graph, new Vector2(0, -300));
        emit.LinkTo(init);
        var data = init.GetData();
        data.SetSettingValue("dataType", VFXDataParticle.DataType.ParticleStrip);
        data.SetSettingValue("stripCapacity", 1u);
        data.SetSettingValue("particlePerStripCount", tier);
        data.SetSettingValue("boundsMode", BoundsSettingMode.Automatic);
        init.space = VFXSpace.World;

        var lay = Hlsl(init, RibbonInitHlsl, "FxRibbonInit");
        b.Link("FxPrevPos", typeof(Vector3), null, In(lay, "_prevPos"));
        b.Link("FxCurrPos", typeof(Vector3), null, In(lay, "_currPos"));
        b.Link("FxPrevDir", typeof(Vector3), null, In(lay, "_prevDir"));
        b.Link("FxCurrDir", typeof(Vector3), null, In(lay, "_currDir"));
        b.Link("FxPrevUp", typeof(Vector3), null, In(lay, "_prevUp"));
        b.Link("FxCurrUp", typeof(Vector3), null, In(lay, "_currUp"));
        b.Link("FxAbove", typeof(float), null, In(lay, "_above"));
        b.Link("FxBelow", typeof(float), null, In(lay, "_below"));
        b.Link("FxDt", typeof(float), null, In(lay, "_dt"));
        b.Link("FxCarryAtEntry", typeof(float), null, In(lay, "_carryAtEntry"));
        b.Link("FxOoSpan", typeof(float), null, In(lay, "_ooSpan"));
        b.Link("FxCount", typeof(int), null, In(lay, "_count"));
        b.Link("FxGravity", typeof(float), null, In(lay, "_gravity"));
        b.Link("FxLife", typeof(float), null, In(lay, "_life"));
        b.Link("FxStep", typeof(float), null, In(lay, "_step"));
        b.Link("FxEpoch", typeof(float), null, In(lay, "_epoch"));

        // Update: VFX's own aging, reaping and Euler step are off; the block retires and moves.
        var update = Add<VFXBasicUpdate>(graph, new Vector2(0, 200));
        init.LinkTo(update);
        update.SetSettingValue("integration", VFXBasicUpdate.VFXIntegrationMode.None);
        update.SetSettingValue("angularIntegration", VFXBasicUpdate.VFXIntegrationMode.None);
        update.SetSettingValue("ageParticles", false);
        update.SetSettingValue("reapParticles", false);
        var move = Hlsl(update, RibbonUpdateHlsl, "FxRibbonUpdate");
        b.Link("FxDt", typeof(float), null, In(move, "_dt"));
        b.Link("FxGravity", typeof(float), null, In(move, "_gravity"));
        b.Link("FxLife", typeof(float), null, In(move, "_life"));
        b.Link("FxStep", typeof(float), null, In(move, "_step"));
        b.Link("FxEpoch", typeof(float), null, In(move, "_epoch"));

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
        material.SetFloat("_FxMode", mode);
        material.renderQueue = (int)(opaque ? UnityEngine.Rendering.RenderQueue.Geometry : UnityEngine.Rendering.RenderQueue.Transparent);
        ((VFXMaterialSerializedSettings)output.GetSettingValue("materialSettings")).SyncFromMaterial(material);
        UnityEngine.Object.DestroyImmediate(material);
        output.Invalidate(VFXModel.InvalidationCause.kSettingChanged);

        b.Attribute("texIndex", In(output, "texCoord"), position + new Vector2(-250, -60));
        In(output, "_FxMode").value = (float)mode;
        b.Link("FxTexture", typeof(Texture2D), null, In(output, "_FxMainTex"));
        b.Link("FxFlipBook", typeof(Vector2), null, In(output, "_FxFlip"));
        b.Link("FxGammaB", typeof(float), null, In(output, "_FxGammaB"));
        b.Link("FxRgb", typeof(Vector3), null, In(output, "_FxRgb"));
        b.Link("FxAlpha", typeof(float), null, In(output, "_FxAlpha"));
        b.Link("FxCell", typeof(float), null, In(output, "_FxCell"));
        return output;
    }
}
