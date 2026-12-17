using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace Wc3Effects.Editor
{
    /// <summary>
    /// Import settings for the FBX and PNGs of an exported package: the FBX is in WC3 units and
    /// already Y-up, the PNGs are sRGB colour with the wrap the model asks for.
    /// </summary>
    public class Wc3PackagePostprocessor : AssetPostprocessor
    {
        public override uint GetVersion() => 1;

        /// <summary>The <c>.wc3fx</c> next to an FBX of the same name, or null.</summary>
        public static string PackageOfModel(string modelPath)
        {
            var fx = Path.ChangeExtension(modelPath, ".wc3fx");
            return File.Exists(fx) ? fx : null;
        }

        void OnPreprocessModel()
        {
            var fxPath = PackageOfModel(assetPath);
            if (fxPath == null)
                return;
            context.DependsOnSourceAsset(fxPath);
            var fx = TryParse(fxPath);
            if (fx == null)
                return;

            var importer = (ModelImporter)assetImporter;
            importer.useFileScale = false;
            importer.globalScale = fx.unitScale;
            importer.bakeAxisConversion = false;
            // A single top-level node would otherwise become the root and drop out of the node paths.
            importer.preserveHierarchy = true;
            importer.importAnimation = false;
            importer.materialImportMode = ModelImporterMaterialImportMode.None;
            importer.importCameras = false;
            importer.importLights = false;
            importer.animationType = ModelImporterAnimationType.Generic;
            importer.optimizeGameObjects = false;
        }

        void OnPreprocessTexture()
        {
            if (!assetPath.EndsWith(".png", StringComparison.OrdinalIgnoreCase))
                return;
            var textures = Path.GetDirectoryName(assetPath);
            if (!string.Equals(Path.GetFileName(textures), "textures", StringComparison.OrdinalIgnoreCase))
                return;
            var package = Path.GetDirectoryName(textures);
            var rel = "textures/" + Path.GetFileName(assetPath);
            foreach (var fxPath in Directory.GetFiles(package, "*.wc3fx"))
            {
                context.DependsOnSourceAsset(fxPath.Replace('\\', '/'));
                var fx = TryParse(fxPath);
                var entry = fx?.textures.FirstOrDefault(t =>
                    string.Equals(t.png, rel, StringComparison.OrdinalIgnoreCase));
                if (entry == null)
                    continue;

                var owner = AssetImporter.GetAtPath(fxPath.Replace('\\', '/')) as Wc3EffectImporter;
                var importer = (TextureImporter)assetImporter;
                importer.textureType = TextureImporterType.Default;
                importer.sRGBTexture = true;
                importer.alphaIsTransparency = false;
                importer.mipmapEnabled = true;
                importer.filterMode = FilterMode.Bilinear;
                importer.textureCompression =
                    owner != null ? owner.textureCompression : TextureImporterCompression.Uncompressed;
                importer.wrapModeU = entry.wrapU ? TextureWrapMode.Repeat : TextureWrapMode.Clamp;
                importer.wrapModeV = entry.wrapV ? TextureWrapMode.Repeat : TextureWrapMode.Clamp;
                return;
            }
        }

        static Wc3EffectJson TryParse(string fxPath)
        {
            try
            {
                return Wc3EffectJson.Parse(File.ReadAllText(fxPath));
            }
            catch (Exception e)
            {
                Debug.LogWarning($"{fxPath}: {e.Message}");
                return null;
            }
        }
    }
}
