using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace EffectKit.Editor
{
    /// <summary>
    /// Import settings for the FBX and PNGs of an exported package: the FBX is in source units and
    /// already Y-up, the PNGs are sRGB colour with the wrap the model asks for.
    /// </summary>
    public class EffectPostprocessor : AssetPostprocessor
    {
        public override uint GetVersion() => 2;

        static void OnPostprocessAllAssets(string[] imported, string[] deleted, string[] moved, string[] previous)
        {
            foreach (var path in imported)
            {
                try
                {
                    if (!File.Exists(path) || !EffectImporter.IsSource(path) || File.Exists(EffectImporter.PrefabPath(path)))
                        continue;
                    if (EffectImporter.IsLegacy(path) && EffectSource.HasData(
                        Path.ChangeExtension(EffectImporter.PrefabPath(path), ".fbx")))
                        continue;
                    EffectImporter.Build(path);
                }
                catch (Exception error)
                {
                    Debug.LogError($"Could not build {path}: {error}");
                }
            }
        }

        /// <summary>Use embedded data first, then legacy sibling manifests.</summary>
        public static string PackageOfModel(string modelPath)
        {
            if (EffectSource.HasData(modelPath))
                return modelPath;
            var fx = Path.ChangeExtension(modelPath, ".effect.json");
            return File.Exists(fx) ? fx : null;
        }

        void OnPreprocessModel()
        {
            var fxPath = PackageOfModel(assetPath);
            if (fxPath == null)
                return;
            var fx = TryParse(fxPath);
            if (fx == null)
                return;
            if (fxPath != assetPath && !fx.temporary)
                context.DependsOnSourceAsset(fxPath);
            ConfigureModel((ModelImporter)assetImporter, fx);
        }

        // The editor can see the FBX before the exporter finishes writing its transfer.
        internal static void EnsureModel(string path, EffectJson fx)
        {
            var importer = (ModelImporter)AssetImporter.GetAtPath(path);
            var previous = EditorJsonUtility.ToJson(importer);
            ConfigureModel(importer, fx);
            if (previous != EditorJsonUtility.ToJson(importer))
                importer.SaveAndReimport();
        }

        static void ConfigureModel(ModelImporter importer, EffectJson fx)
        {
            importer.useFileScale = false;
            importer.globalScale = fx.unitScale;
            importer.bakeAxisConversion = false;
            // A single top-level node would otherwise become the root and drop out of the node paths.
            importer.preserveHierarchy = true;
            importer.importAnimation = false;
            importer.materialImportMode = ModelImporterMaterialImportMode.None;
            importer.importCameras = false;
            importer.importLights = false;
            // None strips skinning even with preserveHierarchy. EffectPlayer drives its own clips.
            importer.animationType = fx.schemaVersion < 5 || fx.geosets.Any(g => g.skinned)
                ? ModelImporterAnimationType.Generic : ModelImporterAnimationType.None;
            importer.avatarSetup = ModelImporterAvatarSetup.NoAvatar;
            importer.optimizeGameObjects = false;
        }

        void OnPreprocessTexture()
        {
            if (!assetPath.EndsWith(".png", StringComparison.OrdinalIgnoreCase))
                return;
            if (EffectSource.TrySampler(assetPath, out var wrap))
            {
                ApplySampler((wrap & 1) != 0, (wrap & 2) != 0);
                return;
            }
            var dir = Path.GetDirectoryName(assetPath);
            var name = Path.GetFileName(assetPath);
            var legacy = string.Equals(Path.GetFileName(dir), "textures", StringComparison.OrdinalIgnoreCase);
            var flat = name.IndexOf("_Texture_", StringComparison.OrdinalIgnoreCase) > 0;
            if (!legacy && !flat)
                return;
            foreach (var fxPath in Directory.GetFiles(flat ? dir : Path.GetDirectoryName(dir), "*.effect.json"))
            {
                if (flat)
                {
                    var stem = Path.GetFileName(fxPath).Substring(0, Path.GetFileName(fxPath).Length - EffectImporter.Suffix.Length);
                    if (!name.StartsWith(stem + "_Texture_", StringComparison.OrdinalIgnoreCase))
                        continue;
                }
                var rel = flat ? name : "textures/" + name;
                var fx = TryParse(fxPath);
                var entry = fx?.textures.FirstOrDefault(t =>
                    string.Equals(t.png, rel, StringComparison.OrdinalIgnoreCase));
                if (entry == null)
                    continue;

                context.DependsOnSourceAsset(fxPath.Replace('\\', '/'));
                ApplySampler(entry.wrapU, entry.wrapV);
                return;
            }
        }

        void ApplySampler(bool wrapU, bool wrapV)
        {
            var importer = (TextureImporter)assetImporter;
            importer.textureType = TextureImporterType.Default;
            importer.sRGBTexture = true;
            importer.alphaIsTransparency = false;
            importer.mipmapEnabled = true;
            importer.filterMode = FilterMode.Bilinear;
            importer.textureCompression = TextureImporterCompression.Uncompressed;
            importer.wrapModeU = wrapU ? TextureWrapMode.Repeat : TextureWrapMode.Clamp;
            importer.wrapModeV = wrapV ? TextureWrapMode.Repeat : TextureWrapMode.Clamp;
        }

        static EffectJson TryParse(string fxPath)
        {
            try
            {
                return EffectJson.Parse(EffectSource.Read(fxPath));
            }
            catch (Exception e)
            {
                Debug.LogWarning($"{fxPath}: {e.Message}");
                return null;
            }
        }
    }
}
