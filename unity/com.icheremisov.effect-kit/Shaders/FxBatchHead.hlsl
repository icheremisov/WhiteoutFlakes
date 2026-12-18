#ifndef FX_BATCH_HEAD_INCLUDED
#define FX_BATCH_HEAD_INCLUDED
#define FX_SPRITE_NO_VFX_ATTRIBUTES
#include "Packages/com.icheremisov.effect-kit/Shaders/FxSprite.hlsl"

void FxBatchHead(inout VFXAttributes attributes, StructuredBuffer<float4> sources, float unitScale)
{
    uint slot = (uint)attributes.texIndex;
    uint flags = (uint)sources[slot + 9].z;
    if ((flags & 1u) == 0)
        attributes.alive = false;
    float u = attributes.age / max(attributes.lifetime, 1e-6);
    attributes.texIndex = FxSpriteCell(u, sources[slot + 10].xyz, sources[slot + 11].xyz, sources[slot + 8].w);
    float2 v = attributes.velocity.xz;
    if ((flags & 4u) > 0 && dot(v, v) > FxSpriteEpsilon2(unitScale))
    {
        float2 n = normalize(v);
        attributes.axisX = float3(n.y, 0, -n.x);
        attributes.axisY = float3(n.x, 0, n.y);
        attributes.axisZ = float3(0, -1, 0);
    }
}
#endif
