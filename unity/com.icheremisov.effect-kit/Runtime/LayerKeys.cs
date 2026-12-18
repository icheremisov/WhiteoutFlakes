using UnityEngine;
using UnityEngine.Rendering;

namespace EffectKit
{
    /// <summary>A layer's blend mode, numbered as the exporter's <c>gxAlpha</c> (the renderer's GxMatAlpha).</summary>
    public enum LayerBlend
    {
        Opaque = 0,
        AlphaKey = 1,
        Blend = 2,
        Add = 3,
        Modulate = 4,
        Modulate2X = 5,
    }

    /// <summary>Property and keyword names of the <c>EffectKit/Layer</c> shader.</summary>
    public static class LayerKeys
    {
        public const string ShaderName = "EffectKit/Layer";

        public static readonly int MainTex = Shader.PropertyToID("_MainTex");
        public static readonly int MainTexArray = Shader.PropertyToID("_MainTexArray");
        public static readonly int TexIndex = Shader.PropertyToID("_TexIndex");
        public static readonly int TeamColor = Shader.PropertyToID("_TeamColor");
        public static readonly int GeosetColor = Shader.PropertyToID("_GeosetColor");

        public static readonly int GeosetAlpha = Shader.PropertyToID("_GeosetAlpha");
        public static readonly int LayerAlpha = Shader.PropertyToID("_LayerAlpha");
        public static readonly int AlphaRef = Shader.PropertyToID("_AlphaRef");

        public static readonly int UvT = Shader.PropertyToID("_UvT");
        public static readonly int UvS = Shader.PropertyToID("_UvS");
        public static readonly int UvR = Shader.PropertyToID("_UvR");
        public static readonly int UvFlipV = Shader.PropertyToID("_UvFlipV");

        public static readonly int GxAlpha = Shader.PropertyToID("_GxAlpha");
        public static readonly int SrcBlend = Shader.PropertyToID("_SrcBlend");
        public static readonly int DstBlend = Shader.PropertyToID("_DstBlend");
        public static readonly int ZWrite = Shader.PropertyToID("_ZWrite");
        public static readonly int ZTest = Shader.PropertyToID("_ZTest");
        public static readonly int Cull = Shader.PropertyToID("_Cull");
        public static readonly int Unshaded = Shader.PropertyToID("_Unshaded");
        /// <summary>Gamma of the background an additive layer is fitted to (spec §6.10).</summary>
        public static readonly int B = Shader.PropertyToID("_B");

        public const string AdditiveEmu = "FX_ADDITIVE_EMU";
        public const string Mod2X = "FX_MOD2X";
        public const string TexArray = "FX_TEXARRAY";
        /// <summary>
        /// Tints the texture by <see cref="TeamColor"/>: only for a neutral replaceable (white swatch, grey glow),
        /// never for the exporter's PNGs, which have the player colour baked in.
        /// </summary>
        public const string Replaceable = "FX_REPLACEABLE";

        /// <summary>The exporter's default for <see cref="B"/>.</summary>
        public const float DefaultBackground = 0.16f;
        /// <summary>The alpha-key cutoff.</summary>
        public const float AlphaKeyRef = 192f / 255f;

        /// <summary>
        /// Sets <paramref name="m"/> up for <paramref name="mode"/> from the layer's own source blend state
        /// (the <c>.effect.json</c> srcBlend/dstBlend), with the linear stand-ins of spec §6.10: Add writes
        /// lin(B + s·a) − lin(B) under One One, Mod2X writes lin(2s) under DstColor Zero.
        /// </summary>
        public static void ApplyMode(Material m, LayerBlend mode, BlendMode src, BlendMode dst)
        {
            if (mode == LayerBlend.Add)
                (src, dst) = (BlendMode.One, BlendMode.One);
            else if (mode == LayerBlend.Modulate2X)
                (src, dst) = (BlendMode.DstColor, BlendMode.Zero);
            m.SetFloat(GxAlpha, (float)mode);
            m.SetFloat(SrcBlend, (float)src);
            m.SetFloat(DstBlend, (float)dst);
            SetKeyword(m, AdditiveEmu, mode == LayerBlend.Add);
            SetKeyword(m, Mod2X, mode == LayerBlend.Modulate2X);
        }

        static void SetKeyword(Material m, string keyword, bool on)
        {
            if (on)
                m.EnableKeyword(keyword);
            else
                m.DisableKeyword(keyword);
        }
    }
}
