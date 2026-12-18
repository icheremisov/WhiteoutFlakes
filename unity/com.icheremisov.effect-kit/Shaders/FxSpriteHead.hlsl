#ifndef FX_SPRITE_HEAD_INCLUDED
#define FX_SPRITE_HEAD_INCLUDED

// The sprite templates' head output block.
// VFX Graph compiles every function of a block's file into the block's context, whose
// VFXAttributes holds only the attributes that context's blocks name; so each file holds
// the blocks of one context. A block may not call another `attributes` function either
// (the parser sees only the attributes a body names), so each one is whole.

#include "Packages/com.icheremisov.effect-kit/Shaders/FxSprite.hlsl"

// Head output, after Orient Face Camera Plane. An XY quad lies in the source XY plane (Unity XZ),
// up along the velocity there, right = (vy, -vx) in source axes; with no such velocity it keeps
// facing the camera, as the renderer falls back to the camera basis.
void FxSpriteHead(inout VFXAttributes attributes, bool on, bool xyQuad, float unitScale, float3 life, float3 decay,
                float midTime)
{
    if (!on)
        attributes.alive = false;
    float u = attributes.lifetime > 0.0 ? attributes.age / attributes.lifetime : 0.0;
    attributes.texIndex = FxSpriteCell(u, life, decay, midTime);
    float2 v = attributes.velocity.xz;
    if (xyQuad && dot(v, v) > FxSpriteEpsilon2(unitScale))
    {
        float2 n = normalize(v);
        attributes.axisX = float3(n.y, 0.0, -n.x);
        attributes.axisY = float3(n.x, 0.0, n.y);
        attributes.axisZ = float3(0.0, -1.0, 0.0);
    }
}

#endif
