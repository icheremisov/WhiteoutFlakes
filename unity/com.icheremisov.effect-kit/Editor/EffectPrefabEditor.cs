using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.VFX;
using Object = UnityEngine.Object;

namespace EffectKit.Editor
{
    /// <summary>Apply render settings on existing bound objects without importing the source document.</summary>
    public static class EffectPrefabEditor
    {
        internal static readonly string[] RibbonModes = { "Opaque", "AlphaKey", "Blend", "Add", "Modulate", "Modulate2X" };
        static readonly int[] ShaderModes = { 0, 2, 0, 1, 3, 4 };

        public static string PrefabPath(EffectData data)
        {
            const string legacy = "_Parts/Config.asset";
            var path = AssetDatabase.GetAssetPath(data);
            var suffix = path.EndsWith(legacy, StringComparison.Ordinal) ? legacy : "_Config.asset";
            return path.EndsWith(suffix, StringComparison.Ordinal)
                ? path.Substring(0, path.Length - suffix.Length) + ".prefab" : null;
        }

        public static void Apply(EffectData data)
        {
            var path = PrefabPath(data);
            if (!File.Exists(path))
                throw new InvalidOperationException("The config has no sibling prefab.");
            var root = PrefabUtility.LoadPrefabContents(path);
            var copy = Object.Instantiate(data);
            try
            {
                if (!root.TryGetComponent<EffectPlayer>(out var player) || player.Data != data)
                    throw new InvalidOperationException($"The player in {path} uses another config.");
                var binders = root.GetComponentsInChildren<EmitterBinder>(true).Where(b => b.Data == data)
                    .OrderBy(b => b.Index).ToArray();
                if (binders.Length != copy.spriteEmitters.Length || binders.Where((b, i) => b.Index != i).Any())
                    throw new InvalidOperationException("Sprite binding indices do not match the config.");
                for (var i = 0; i < binders.Length; ++i)
                {
                    var e = copy.spriteEmitters[i];
                    var binder = binders[i];
                    e.binding = binder.name;
                    if (!SpriteLayout.Modes.Contains(e.blend) || e.lifeSpan <= 0 || e.rows < 1 || e.cols < 1)
                        throw new InvalidOperationException($"Invalid sprite settings for {e.name}");
                    if (binder.TryGetComponent<VisualEffect>(out var old))
                    {
                        if (!e.texture && old.HasTexture("FxTexture"))
                            e.texture = EffectTextures.GetOverride(old);
                        Object.DestroyImmediate(old);
                    }
                }
                foreach (var batch in root.GetComponentsInChildren<SpriteBatch>(true))
                    if (batch.GetComponentInParent<EffectPlayer>() == player)
                        Object.DestroyImmediate(batch.gameObject);
                // Migrate the first-generation shared tail prefab on its first Apply.
                var legacy = new SerializedObject(player).FindProperty("tailBatch").objectReferenceValue as VisualEffect;
                if (legacy)
                {
                    foreach (var e in copy.spriteEmitters)
                        if (!e.texture)
                            e.texture = EffectTextures.GetOverride(legacy);
                    Object.DestroyImmediate(legacy.gameObject);
                }

                SpriteLayout.Build(root, copy, binders, null, message => Debug.LogWarning(message, data));
                foreach (var source in root.GetComponentsInChildren<RibbonSource>(true))
                {
                    if (source.Data != data)
                        continue;
                    var r = copy.ribbons[source.Index];
                    var vfx = source.GetComponent<VisualEffect>();
                    if (vfx == null)
                        continue;
                    var texture = EffectTextures.GetOverride(vfx);
                    r.template = $"Ribbon_{r.mode}_{r.tier}";
                    r.shaderMode = ShaderModes[Array.IndexOf(RibbonModes, r.mode)];
                    vfx.visualEffectAsset = EffectTemplates.Load(r.template, r.tier)
                        ?? throw new InvalidDataException($"Missing graph {r.template}");
                    if (texture)
                        vfx.SetTexture("FxTexture", texture);
                    vfx.SetVector2("FxFlipBook", new Vector2(r.rows, r.cols));
                    vfx.SetFloat("FxGammaB", copy.gammaBackground);
                    vfx.SetFloat("FxLife", Mathf.Max(r.lifeSpan, 0.25f));
                    vfx.SetFloat("FxGravity", r.gravity);
                    vfx.GetComponent<VFXRenderer>().sortingOrder = r.priorityPlane;
                }
                if (!PrefabUtility.SaveAsPrefabAsset(root, path))
                    throw new IOException($"Could not save {path}");
                data.spriteEmitters = copy.spriteEmitters;
                data.ribbons = copy.ribbons;
                EditorUtility.SetDirty(data);
                AssetDatabase.SaveAssetIfDirty(data);
            }
            finally
            {
                Object.DestroyImmediate(copy);
                PrefabUtility.UnloadPrefabContents(root);
            }
        }
    }
}
