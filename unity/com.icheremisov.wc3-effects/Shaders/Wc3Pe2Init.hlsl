#ifndef WC3_PE2_INIT_INCLUDED
#define WC3_PE2_INIT_INCLUDED

// The PE2 templates' Initialize blocks besides the WC3 birth of Wc3Pe2.hlsl.
// VFX Graph compiles every function of a block's file into the block's context, whose
// VFXAttributes holds only the attributes that context's blocks name; so each file holds
// the blocks of one context. A block may not call another `attributes` function either
// (the parser sees only the attributes a body names), so each one is whole.

#include "Packages/com.icheremisov.wc3-effects/Shaders/Wc3Pe2.hlsl"

// Initialize, World systems: the birth is made in the component's space and carried to
// world once, as a model-space emitter's particle leaves it. A block has no space of its own.
void Wc3Pe2ToWorld(inout VFXAttributes attributes, float4x4 localToWorld)
{
    attributes.position = mul(localToWorld, float4(attributes.position, 1.0)).xyz;
    attributes.velocity = mul((float3x3)localToWorld, attributes.velocity);
}

#endif
