#ifndef WC3_PE2_TAIL_INCLUDED
#define WC3_PE2_TAIL_INCLUDED

// The PE2 templates' tail output block.
// VFX Graph compiles every function of a block's file into the block's context, whose
// VFXAttributes holds only the attributes that context's blocks name; so each file holds
// the blocks of one context. A block may not call another `attributes` function either
// (the parser sees only the attributes a body names), so each one is whole.

#include "Packages/com.icheremisov.wc3-effects/Shaders/Wc3Pe2.hlsl"

// Tail output, after Orient Along Velocity: a quad from the head back along -v*tailLength,
// the size wide, pivoted at its top edge so the head sits at the cell's top (v0).
void Wc3Pe2Tail(inout VFXAttributes attributes, bool on, float tailLength, float unitScale, float3 life,
                float3 decay, float midTime)
{
    float len = length(attributes.velocity) * tailLength;
    if (!on || len * len < Wc3Pe2Epsilon2(unitScale))
        attributes.alive = false;
    float u = attributes.lifetime > 0.0 ? attributes.age / attributes.lifetime : 0.0;
    attributes.texIndex = Wc3Pe2Cell(u, life, decay, midTime);
    attributes.scaleX = attributes.size;
    attributes.scaleY = len;
    attributes.size = 1.0;
    attributes.pivotY = 0.5;
}

#endif
