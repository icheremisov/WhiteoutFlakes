#ifndef FX_BATCH_TAIL_INCLUDED
#define FX_BATCH_TAIL_INCLUDED
#define FX_SPRITE_NO_VFX_ATTRIBUTES
#include "Packages/com.icheremisov.effect-kit/Shaders/FxSprite.hlsl"

void FxBatchTail(inout VFXAttributes attributes, StructuredBuffer<float4> sources, float unitScale)
{
    uint slot = (uint)attributes.texIndex;
    uint flags = (uint)sources[slot + 9].z;
    float len = length(attributes.velocity) * sources[slot + 3].w;
    if ((flags & 2u) == 0 || len * len < FxSpriteEpsilon2(unitScale))
        attributes.alive = false;
    float u = attributes.age / max(attributes.lifetime, 1e-6);
    attributes.texIndex = FxSpriteCell(u, sources[slot + 12].xyz, sources[slot + 13].xyz, sources[slot + 8].w);
    attributes.scaleX = attributes.size;
    attributes.scaleY = len;
    attributes.size = 1;
    attributes.pivotY = 0.5;
}
#endif
