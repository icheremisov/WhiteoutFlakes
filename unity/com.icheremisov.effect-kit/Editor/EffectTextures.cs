using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using UnityEditor;
using UnityEngine;
using UnityEngine.VFX;

namespace EffectKit.Editor
{
    /// <summary>Reuse project textures by GUID. Remaps belong to the source's .meta, never to the player.</summary>
    public static class EffectTextures
    {
        const string Menu = "Assets/Effect Kit/Share Textures...";

        [MenuItem(Menu, true)]
        static bool CanShare() => !EditorApplication.isPlayingOrWillChangePlaymode &&
            Selection.assetGUIDs.Select(AssetDatabase.GUIDToAssetPath).Any(EffectImporter.IsLegacy);

        [MenuItem(Menu)]
        static void ChooseFolder()
        {
            var sources = Selection.assetGUIDs.Select(AssetDatabase.GUIDToAssetPath)
                .Where(EffectImporter.IsLegacy).OrderBy(p => p, StringComparer.Ordinal).ToArray();
            var folder = EditorUtility.OpenFolderPanel("Shared effect textures", Application.dataPath, "");
            if (string.IsNullOrEmpty(folder))
                return;
            var duplicates = Share(sources, FileUtil.GetProjectRelativePath(folder));
            if (duplicates.Count > 0)
                Debug.Log("Effect Kit linked shared textures. Local copies may have other users and were kept:\n" +
                    string.Join("\n", duplicates));
        }

        static AssetImporter.SourceAssetIdentifier Key(string png) =>
            new(typeof(Texture2D), "EffectKit/" + png);

        static string Fingerprint(string path)
        {
            using var hash = SHA256.Create();
            using var file = File.OpenRead(path);
            return Convert.ToBase64String(hash.ComputeHash(file));
        }

        static bool SameSettings(string path, string other)
        {
            var first = AssetImporter.GetAtPath(path) as TextureImporter;
            var second = AssetImporter.GetAtPath(other) as TextureImporter;
            // Compare the whole importer, including compression and per-platform overrides.
            return first != null && second != null && EditorJsonUtility.ToJson(first) == EditorJsonUtility.ToJson(second);
        }

        internal static Texture2D Resolve(EffectJson.Texture entry, string local,
            Dictionary<AssetImporter.SourceAssetIdentifier, UnityEngine.Object> remaps)
        {
            if (string.IsNullOrEmpty(entry.png))
                return null;
            var original = local != null ? AssetDatabase.LoadAssetAtPath<Texture2D>(local) : null;
            if (!remaps.TryGetValue(Key(entry.png), out var mapped) || mapped is not Texture2D shared || !shared)
                return original;

            var path = AssetDatabase.GetAssetPath(shared);
            if (original && original != shared)
            {
                // A later export can change the pixels or the import settings without changing the name.
                if (!SameSettings(local, path) || Fingerprint(local) != Fingerprint(path))
                    return original;
            }
            if (shared.wrapModeU != (entry.wrapU ? TextureWrapMode.Repeat : TextureWrapMode.Clamp) ||
                shared.wrapModeV != (entry.wrapV ? TextureWrapMode.Repeat : TextureWrapMode.Clamp))
                return original;
            return shared;
        }

        /// <summary>Move unique exports, link identical PNGs, return local duplicates for reference review.</summary>
        public static IReadOnlyList<string> Share(IEnumerable<string> sources, string folder)
        {
            if (!folder.StartsWith("Assets/", StringComparison.Ordinal) || !AssetDatabase.IsValidFolder(folder))
                throw new ArgumentException("Select a texture folder under Assets.", nameof(folder));
            var paths = sources.Distinct().ToArray();
            if (EditorApplication.isPlayingOrWillChangePlaymode)
                throw new InvalidOperationException("Exit Play Mode before sharing effect textures.");
            var candidates = new Dictionary<string, List<string>>();
            var duplicates = new HashSet<string>();
            List<string> Matches(string path)
            {
                var hash = Fingerprint(path);
                if (!candidates.TryGetValue(hash, out var list))
                    candidates.Add(hash, list = new List<string>());
                return list;
            }

            foreach (var path in AssetDatabase.FindAssets("t:Texture2D", new[] { folder })
                .Select(AssetDatabase.GUIDToAssetPath).OrderBy(p => p, StringComparer.Ordinal))
                if (path.EndsWith(".png", StringComparison.OrdinalIgnoreCase) && File.Exists(path))
                    Matches(path).Add(path);

            foreach (var source in paths)
            {
                var prefab = EffectImporter.PrefabPath(source);
                var player = AssetDatabase.LoadAssetAtPath<GameObject>(prefab)?.GetComponent<EffectPlayer>();
                if (player == null || !player.Data || EffectPrefabEditor.PrefabPath(player.Data) != prefab)
                    throw new InvalidOperationException($"Build {source} before sharing its textures.");
                var entries = EffectJson.Parse(File.ReadAllText(source)).textures;
                var dir = Path.GetDirectoryName(source).Replace('\\', '/') + "/";
                var prefix = Path.GetFileNameWithoutExtension(prefab) + "_Texture_";
                var replacements = new Dictionary<Texture, Texture2D>();
                var links = new Dictionary<string, Texture2D>();
                foreach (var entry in entries)
                {
                    var png = entry.png;
                    if (string.IsNullOrEmpty(png) || !png.StartsWith(prefix, StringComparison.Ordinal) ||
                        !png.EndsWith(".png", StringComparison.OrdinalIgnoreCase) ||
                        png.Contains("/") || png.Contains("\\") || links.ContainsKey(png))
                        continue;
                    var local = dir + png;
                    if (!File.Exists(local))
                        continue;
                    var texture = AssetDatabase.LoadAssetAtPath<Texture2D>(local);
                    if (!texture)
                        continue;
                    var matches = Matches(local);
                    var match = matches.FirstOrDefault(other => SameSettings(local, other));
                    if (match == null)
                    {
                        match = AssetDatabase.GenerateUniqueAssetPath(folder + "/" + png.Substring(prefix.Length));
                        var error = AssetDatabase.MoveAsset(local, match);
                        if (!string.IsNullOrEmpty(error))
                            throw new IOException(error);
                        matches.Add(match);
                    }
                    var shared = AssetDatabase.LoadAssetAtPath<Texture2D>(match);
                    if (!shared)
                        throw new IOException("Could not load " + match);
                    links.Add(png, shared);
                    if (texture != shared)
                    {
                        replacements[texture] = shared;
                        duplicates.Add(local);
                    }
                }
                if (links.Count == 0)
                    continue;
                var importer = AssetImporter.GetAtPath(source);
                foreach (var pair in links)
                    importer.AddRemap(Key(pair.Key), pair.Value);
                importer.SaveAndReimport();
                if (replacements.Count > 0)
                    Relink(prefab, replacements);
            }
            return duplicates.ToArray();
        }

        // Unity 6000.6 may dereference a stale native texture if GetTexture is called on an
        // uninstantiated prefab after reimport. Read the persisted VFX 17.6 override directly.
        public static Texture2D GetOverride(VisualEffect effect)
        {
            using var serialized = new SerializedObject(effect);
            var objects = serialized.FindProperty("m_PropertySheet.m_NamedObject.m_Array")
                ?? throw new InvalidDataException("Unsupported VFX property sheet layout.");
            for (int i = 0; i < objects.arraySize; i++)
            {
                var element = objects.GetArrayElementAtIndex(i);
                if (element.FindPropertyRelative("m_Name").stringValue == "FxTexture" &&
                    element.FindPropertyRelative("m_Overridden").boolValue)
                    return element.FindPropertyRelative("m_Value").objectReferenceValue as Texture2D;
            }
            return null;
        }

        // Change only the references the builder owns. A full rebuild would reset hand-edited clips and colours.
        static void Relink(string path, Dictionary<Texture, Texture2D> replacements)
        {
            var root = PrefabUtility.LoadPrefabContents(path);
            try
            {
                var data = root.GetComponent<EffectPlayer>().Data;
                foreach (var e in data.spriteEmitters)
                    if (e.texture && replacements.TryGetValue(e.texture, out var texture))
                        e.texture = texture;
                foreach (var layer in data.layers)
                {
                    UpdateMaterial(layer.material);
                    UpdateMaterial(layer.promoted);
                }
                EditorUtility.SetDirty(data);
                AssetDatabase.SaveAssetIfDirty(data);
                bool changed = false;
                foreach (var vfx in root.GetComponentsInChildren<VisualEffect>(true))
                {
                    if (vfx.GetComponentInParent<EffectPlayer>()?.Data != data ||
                        !vfx.visualEffectAsset || !vfx.HasTexture("FxTexture"))
                        continue;
                    var previous = GetOverride(vfx);
                    if (!previous || !replacements.TryGetValue(previous, out var next))
                        continue;
                    vfx.SetTexture("FxTexture", next);
                    changed = true;
                }
                if (changed && !PrefabUtility.SaveAsPrefabAsset(root, path))
                    throw new IOException($"Could not save {path}");
            }
            finally
            {
                PrefabUtility.UnloadPrefabContents(root);
            }

            void UpdateMaterial(Material material)
            {
                if (!material || !material.HasProperty(LayerKeys.MainTex))
                    return;
                var original = material.GetTexture(LayerKeys.MainTex);
                if (!original || !replacements.TryGetValue(original, out var texture))
                    return;
                material.SetTexture(LayerKeys.MainTex, texture);
                EditorUtility.SetDirty(material);
                AssetDatabase.SaveAssetIfDirty(material);
            }
        }
    }
}
