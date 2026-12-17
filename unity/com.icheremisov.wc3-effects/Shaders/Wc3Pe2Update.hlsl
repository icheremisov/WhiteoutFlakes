#ifndef WC3_PE2_UPDATE_INCLUDED
#define WC3_PE2_UPDATE_INCLUDED

// The PE2 templates' Update blocks besides the WC3 motion of Wc3Pe2.hlsl.
// VFX Graph compiles every function of a block's file into the block's context, whose
// VFXAttributes holds only the attributes that context's blocks name; so each file holds
// the blocks of one context. A block may not call another `attributes` function either
// (the parser sees only the attributes a body names), so each one is whole.

#include "Packages/com.icheremisov.wc3-effects/Shaders/Wc3Pe2.hlsl"

// Update, first: the renderer ages a particle and kills it at its life span before it moves.
void Wc3Pe2Age(inout VFXAttributes attributes, float dt)
{
    attributes.age += dt;
    if (attributes.lifetime <= attributes.age)
        attributes.alive = false;
}

// Update, last: colour, alpha and full quad width at the life the frame draws.
void Wc3Pe2Look(inout VFXAttributes attributes, float4 color0, float4 color1, float4 color2, float3 size, float midTime)
{
    float u = attributes.lifetime > 0.0 ? attributes.age / attributes.lifetime : 0.0;
    float4 c = Wc3Pe2Lifetime(u, color0, color1, color2, midTime);
    attributes.color = c.rgb;
    attributes.alpha = c.a;
    attributes.size = Wc3Pe2Size(u, size, midTime);
}

#endif
