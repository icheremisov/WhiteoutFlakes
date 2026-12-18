using System;
using System.IO;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine.VFX;

namespace EffectKit.Editor
{
    internal static class EffectTemplates
    {
        const string Generated = "Assets/EffectKit.Generated";
        const string Folder = EffectImporter.Package + "VFX/";

        public static VisualEffectAsset Load(string template, int tier)
        {
            if (string.IsNullOrEmpty(template) || !Regex.IsMatch(template, @"\A[A-Za-z0-9_]+\z") ||
                tier is not (128 or 512 or 2048 or 8192) || !template.EndsWith("_" + tier, StringComparison.Ordinal))
                return null;

            var stem = template.Substring(0, template.LastIndexOf('_'));
            var source = Folder + stem + "_128.vfx";
            var graph = AssetDatabase.LoadAssetAtPath<VisualEffectAsset>(source);
            if (graph == null || tier == 128)
                return graph;

            // Capacity is compiled into the buffer layout. Patch only the single system in our own templates.
            var text = File.ReadAllText(FileUtil.GetPhysicalPath(source));
            text = Resize(text, "capacity", tier);
            if (stem.StartsWith("Ribbon_", StringComparison.Ordinal))
                text = Resize(text, "particlePerStripCount", tier);

            return Store(template, text);
        }

        public static VisualEffectAsset Batch(string layout, string blend, bool local, int capacity)
        {
            var space = local ? "Local" : "World";
            var template = $"Batch{layout}_{blend}_{space}_{capacity}";
            var source = $"{Folder}Batch{layout}_Additive_World_128.vfx";
            if (capacity == 128 && !local && blend == "Additive")
                return AssetDatabase.LoadAssetAtPath<VisualEffectAsset>(source);
            var text = File.ReadAllText(FileUtil.GetPhysicalPath(source));
            text = Resize(text, "capacity", capacity);
            if (local)
                text = ReplaceChecked(text, @"^  m_Space: 1(?=\r?$)", "  m_Space: 0", 1);
            if (blend != "Additive")
            {
                int mode = Array.IndexOf(SpriteLayout.Modes, blend);
                if (mode < 0)
                    throw new InvalidDataException($"Unknown sprite blend {blend}");
                // Transfer the complete URP material state from the existing single-emitter graph.
                // Guard every VFX 17.6 field instead of relying on property or object order.
                const string material = @"^        materialSettings:\r?\n(?:          [^\n]*\n)*?          renderQueue: \d+";
                var donor = File.ReadAllText(FileUtil.GetPhysicalPath($"{Folder}Sprite_{blend}_World_128.vfx"));
                var settings = Regex.Match(donor, material, RegexOptions.Multiline);
                if (!settings.Success)
                    throw new InvalidDataException($"Missing material for {blend}");
                var outputs = layout == "Dual" ? 2 : 1;
                text = ReplaceChecked(text, material, settings.Value, outputs);
                text = ReplaceChecked(text,
                    @"^      m_SerializableObject: 1(?=\r?\n    m_Space: -1\r?\n  m_Property:\r?\n    name: _FxMode\r?$)",
                    $"      m_SerializableObject: {mode}", outputs);
                text = ReplaceChecked(text, @"^  sort: 1(?=\r?$)", "  sort: 2", outputs);
            }
            return Store(template, text);
        }

        static string ReplaceChecked(string text, string pattern, string value, int count)
        {
            var regex = new Regex(pattern, RegexOptions.Multiline);
            if (regex.Matches(text).Count != count)
                throw new InvalidDataException($"Unexpected batch VFX graph layout for {pattern}");
            return regex.Replace(text, _ => value);
        }

        static VisualEffectAsset Store(string template, string text)
        {
            var path = $"{Generated}/{template}.vfx";
            if (!AssetDatabase.IsValidFolder(Generated))
                AssetDatabase.CreateFolder("Assets", Path.GetFileName(Generated));
            if (!File.Exists(path) || File.ReadAllText(path) != text)
            {
                File.WriteAllText(path, text);
                AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
            }
            return AssetDatabase.LoadAssetAtPath<VisualEffectAsset>(path)
                ?? throw new InvalidDataException($"Failed to import generated VFX graph {path}");
        }

        static string Resize(string text, string field, int tier)
        {
            var pattern = new Regex($@"(?m)^  {field}: 128(?=\r?$)");
            if (pattern.Matches(text).Count != 1)
                throw new InvalidDataException($"Expected one {field} setting in the VFX graph");
            return pattern.Replace(text, $"  {field}: {tier}");
        }
    }
}
