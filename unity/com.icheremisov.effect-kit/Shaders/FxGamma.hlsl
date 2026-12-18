#ifndef FX_GAMMA_INCLUDED
#define FX_GAMMA_INCLUDED

// the source renderer computes and blends gamma values; a Linear project blends linear
// ones. The source colour is made in gamma exactly as the source renderer makes it, and
// only the result goes linear, beside the blend state of spec §6.10.

// The piecewise sRGB curve, as Mathf.GammaToLinearSpace; the power arm runs on past 1.
float3 FxToLinear(float3 g)
{
    float3 hi = pow((max(g, 0) + 0.055) / 1.055, 2.4);
    return lerp(hi, g / 12.92, step(g, 0.04045));
}

// The inverse, as Mathf.LinearToGammaSpace.
float3 FxToGamma(float3 l)
{
    float3 hi = 1.055 * pow(max(l, 0), 1.0 / 2.4) - 0.055;
    return lerp(hi, l * 12.92, step(l, 0.0031308));
}

// The linear colour a layer or particle writes for gamma source colour `src` of alpha `a`:
//  Opaque, AlphaKey, Blend, Modulate — lin(src), under One Zero, SrcAlpha OneMinusSrcAlpha or DstColor Zero;
//  Add — lin(b + src·a) − lin(b) under One One, exact over a background of gamma b;
//  Modulate2X — lin(2·src) under DstColor Zero, above 1, so the target must be HDR.
float3 FxModeColor(float3 src, float a, float b, bool additive, bool mod2x)
{
    if (additive)
        return FxToLinear(b + src * a) - FxToLinear(b);
    if (mod2x)
        return FxToLinear(2 * src);
    return FxToLinear(src);
}

// A layer picks its mode by keyword (FX_ADDITIVE_EMU, FX_MOD2X).
float4 FxLayerOutput(float3 src, float a, float b)
{
#if defined(FX_ADDITIVE_EMU)
    return float4(FxModeColor(src, a, b, true, false), a);
#elif defined(FX_MOD2X)
    return float4(FxModeColor(src, a, b, false, true), a);
#else
    return float4(FxModeColor(src, a, b, false, false), a);
#endif
}

#endif
