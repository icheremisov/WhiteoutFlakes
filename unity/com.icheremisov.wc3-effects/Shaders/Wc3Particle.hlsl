#ifndef WC3_PARTICLE_INCLUDED
#define WC3_PARTICLE_INCLUDED

// The fragment of the Wc3Particle Shader Graph (a Custom Function node, file mode).
// The source colour is made in WC3 gamma, as Wc3Layer.shader makes it, and only the
// result goes linear; the blend state is the material's (Allow Material Override).
//
// mode: 0 Blend, 1 Additive, 2 AlphaKey, 3 Modulate, 4 Mod2X.

#include "Packages/com.icheremisov.wc3-effects/Shaders/Wc3Gamma.hlsl"

void Wc3ParticleFrag_float(UnityTexture2D tex, float2 uv, float3 rgb, float alpha, float cell, float2 flipBook,
                           float gammaB, float mode, out float3 Color, out float Alpha)
{
    // WC3 cells run row by row from the image top; the quad's top edge is the cell's top.
    float cols = max(flipBook.x, 1.0);
    float rows = max(flipBook.y, 1.0);
    float c = floor(cell + 0.5);
    float row = floor((c + 0.5) / cols);
    float col = c - row * cols;
    float2 st = float2((col + uv.x) / cols, 1.0 - (row + 1.0 - uv.y) / rows);

    float4 t = SAMPLE_TEXTURE2D(tex.tex, tex.samplerstate, st);
    t.rgb = Wc3ToGamma(t.rgb);
    float4 src = float4(rgb, alpha) * t;

    clip(src.a - (mode == 2.0 ? 192.0 / 255.0 : 4.0 / 255.0));

    // Additive, Modulate and Mod2X write alpha 1: the material's Additive is SrcAlpha One and
    // its Multiply is lerp(1, c, a), so the colour alone must carry the mode.
    Color = Wc3ModeColor(src.rgb, src.a, gammaB, mode == 1.0, mode == 4.0);
    Alpha = mode == 1.0 || mode >= 3.0 ? 1.0 : src.a;
}

#endif
