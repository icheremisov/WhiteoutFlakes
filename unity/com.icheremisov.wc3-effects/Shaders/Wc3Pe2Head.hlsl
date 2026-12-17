#ifndef WC3_PE2_HEAD_INCLUDED
#define WC3_PE2_HEAD_INCLUDED

// The PE2 templates' head output block.
// VFX Graph compiles every function of a block's file into the block's context, whose
// VFXAttributes holds only the attributes that context's blocks name; so each file holds
// the blocks of one context. A block may not call another `attributes` function either
// (the parser sees only the attributes a body names), so each one is whole.

#include "Packages/com.icheremisov.wc3-effects/Shaders/Wc3Pe2.hlsl"

// Head output, after Orient Face Camera Plane. An XY quad lies in the WC3 XY plane (Unity XZ),
// up along the velocity there, right = (vy, -vx) in WC3 axes; with no such velocity it keeps
// facing the camera, as the renderer falls back to the camera basis.
void Wc3Pe2Head(inout VFXAttributes attributes, bool on, bool xyQuad, float unitScale, float3 life, float3 decay,
                float midTime)
{
    if (!on)
        attributes.alive = false;
    float u = attributes.lifetime > 0.0 ? attributes.age / attributes.lifetime : 0.0;
    attributes.texIndex = Wc3Pe2Cell(u, life, decay, midTime);
    float2 v = attributes.velocity.xz;
    if (xyQuad && dot(v, v) > Wc3Pe2Epsilon2(unitScale))
    {
        float2 n = normalize(v);
        attributes.axisX = float3(n.y, 0.0, -n.x);
        attributes.axisY = float3(n.x, 0.0, n.y);
        attributes.axisZ = float3(0.0, -1.0, 0.0);
    }
}

#endif
