#ifndef WC3_GAMMA_INCLUDED
#define WC3_GAMMA_INCLUDED

// Warcraft III computes and blends gamma values; a Linear project blends linear
// ones. The source colour is made in gamma exactly as Warcraft III makes it, and
// only the result goes linear, beside the blend state of spec §6.10.

// The piecewise sRGB curve, as Mathf.GammaToLinearSpace; the power arm runs on past 1.
float3 Wc3ToLinear(float3 g)
{
    float3 hi = pow((max(g, 0) + 0.055) / 1.055, 2.4);
    return lerp(hi, g / 12.92, step(g, 0.04045));
}

// The inverse, as Mathf.LinearToGammaSpace.
float3 Wc3ToGamma(float3 l)
{
    float3 hi = 1.055 * pow(max(l, 0), 1.0 / 2.4) - 0.055;
    return lerp(hi, l * 12.92, step(l, 0.0031308));
}

// The linear colour a layer or particle writes for gamma source colour `src` of alpha `a`:
//  Opaque, AlphaKey, Blend, Modulate — lin(src), under One Zero, SrcAlpha OneMinusSrcAlpha or DstColor Zero;
//  Add — lin(b + src·a) − lin(b) under One One, exact over a background of gamma b;
//  Modulate2X — lin(2·src) under DstColor Zero, above 1, so the target must be HDR.
float3 Wc3ModeColor(float3 src, float a, float b, bool additive, bool mod2x)
{
    if (additive)
        return Wc3ToLinear(b + src * a) - Wc3ToLinear(b);
    if (mod2x)
        return Wc3ToLinear(2 * src);
    return Wc3ToLinear(src);
}

// A layer picks its mode by keyword (WC3_ADDITIVE_EMU, WC3_MOD2X).
float4 Wc3LayerOutput(float3 src, float a, float b)
{
#if defined(WC3_ADDITIVE_EMU)
    return float4(Wc3ModeColor(src, a, b, true, false), a);
#elif defined(WC3_MOD2X)
    return float4(Wc3ModeColor(src, a, b, false, true), a);
#else
    return float4(Wc3ModeColor(src, a, b, false, false), a);
#endif
}

#endif
