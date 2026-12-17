using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

// Applies the render settings of the target game project (values, not files).
// Idempotent: reuses assets at the same paths and quality levels with the same names.
public static class TestbedSetup
{
    const string Dir = "Assets/Settings";

    struct Profile
    {
        public string Name;
        public int Msaa;
        public float RenderScale;
    }

    public static void Apply()
    {
        Directory.CreateDirectory(Dir);
        PlayerSettings.colorSpace = ColorSpace.Linear;

        var pc = Configure(new Profile { Name = "PC", Msaa = 4, RenderScale = 1f });
        var mobile = Configure(new Profile { Name = "Mobile", Msaa = 1, RenderScale = 0.8f });

        SetQualityLevels(pc, mobile);
        GraphicsSettings.defaultRenderPipeline = pc;

        AssetDatabase.SaveAssets();
        AssetDatabase.Refresh();
        Debug.Log("TestbedSetup.Apply done");
    }

    static UniversalRenderPipelineAsset Configure(Profile p)
    {
        var rendererPath = $"{Dir}/{p.Name}_Renderer.asset";
        var assetPath = $"{Dir}/{p.Name}_RPAsset.asset";

        var renderer = AssetDatabase.LoadAssetAtPath<UniversalRendererData>(rendererPath);
        if (renderer == null)
        {
            renderer = ScriptableObject.CreateInstance<UniversalRendererData>();
            AssetDatabase.CreateAsset(renderer, rendererPath);
        }

        var asset = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>(assetPath);
        if (asset == null)
        {
            asset = UniversalRenderPipelineAsset.Create(renderer);
            AssetDatabase.CreateAsset(asset, assetPath);
        }

        asset.supportsHDR = true;
        asset.hdrColorBufferPrecision = HDRColorBufferPrecision._32Bits;
        asset.msaaSampleCount = p.Msaa;
        asset.renderScale = p.RenderScale;
        asset.colorGradingMode = ColorGradingMode.LowDynamicRange;

        EditorUtility.SetDirty(renderer);
        EditorUtility.SetDirty(asset);
        return asset;
    }

    // QualitySettings has no public API to add a level, so the two levels
    // (PC, Mobile) are written through the serialized ProjectSettings asset.
    static void SetQualityLevels(UniversalRenderPipelineAsset pc, UniversalRenderPipelineAsset mobile)
    {
        var obj = AssetDatabase.LoadAllAssetsAtPath("ProjectSettings/QualitySettings.asset")[0];
        var so = new SerializedObject(obj);
        var levels = so.FindProperty("m_QualitySettings");

        int Find(string name)
        {
            for (int i = 0; i < levels.arraySize; i++)
                if (levels.GetArrayElementAtIndex(i).FindPropertyRelative("name").stringValue == name) return i;
            return -1;
        }

        EnsureLevel(levels, "PC", Find("PC"), pc);
        EnsureLevel(levels, "Mobile", Find("Mobile"), mobile);

        // keep exactly PC (0) and Mobile (1)
        for (int i = levels.arraySize - 1; i >= 0; i--)
        {
            var n = levels.GetArrayElementAtIndex(i).FindPropertyRelative("name").stringValue;
            if (n != "PC" && n != "Mobile") levels.DeleteArrayElementAtIndex(i);
        }
        if (levels.GetArrayElementAtIndex(0).FindPropertyRelative("name").stringValue != "PC")
            levels.MoveArrayElement(1, 0);

        var def = so.FindProperty("m_PerPlatformDefaultQuality");
        if (def != null)
            for (int i = 0; i < def.arraySize; i++)
                def.GetArrayElementAtIndex(i).FindPropertyRelative("second").intValue = 0;
        so.FindProperty("m_CurrentQuality").intValue = 0;
        so.ApplyModifiedPropertiesWithoutUndo();
        AssetDatabase.SaveAssets();
    }

    static void EnsureLevel(SerializedProperty levels, string name, int idx, UniversalRenderPipelineAsset asset)
    {
        if (idx < 0)
        {
            levels.InsertArrayElementAtIndex(levels.arraySize);
            idx = levels.arraySize - 1;
            levels.GetArrayElementAtIndex(idx).FindPropertyRelative("name").stringValue = name;
        }
        levels.GetArrayElementAtIndex(idx).FindPropertyRelative("customRenderPipeline").objectReferenceValue = asset;
    }
}
