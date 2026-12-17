using UnityEngine;

namespace Wc3Effects
{
    /// <summary>A layer's blend mode, numbered as the exporter's <c>gxAlpha</c> (the renderer's GxMatAlpha).</summary>
    public enum Wc3GxAlpha
    {
        Opaque = 0,
        AlphaKey = 1,
        Blend = 2,
        Add = 3,
        Modulate = 4,
        Modulate2X = 5,
    }

    /// <summary>Property and keyword names of the <c>Wc3/Layer</c> shader.</summary>
    public static class Wc3LayerKeys
    {
        public const string ShaderName = "Wc3/Layer";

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

        public const string AdditiveEmu = "WC3_ADDITIVE_EMU";
        public const string Mod2X = "WC3_MOD2X";
        public const string TexArray = "WC3_TEXARRAY";
        public const string Replaceable = "WC3_REPLACEABLE";

        /// <summary>The exporter's default for <see cref="B"/>.</summary>
        public const float DefaultBackground = 0.16f;
        /// <summary>The alpha-key cutoff.</summary>
        public const float AlphaKeyRef = 192f / 255f;
    }
}
