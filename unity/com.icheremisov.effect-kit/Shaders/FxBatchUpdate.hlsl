#ifndef FX_BATCH_UPDATE_INCLUDED
#define FX_BATCH_UPDATE_INCLUDED
#define FX_SPRITE_NO_VFX_ATTRIBUTES
#include "Packages/com.icheremisov.effect-kit/Shaders/FxSprite.hlsl"

void FxBatchUpdate(inout VFXAttributes attributes, StructuredBuffer<float4> sources, float dt)
{
    attributes.age += dt;
    if (attributes.lifetime <= attributes.age)
        attributes.alive = false;
    uint slot = (uint)attributes.texIndex;
    float3 gravity = float3(0, -sources[slot + 9].y, 0);
    attributes.position += attributes.velocity * dt + 0.5 * gravity * dt * dt;
    attributes.velocity += gravity * dt;
    float4 size = sources[slot + 8];
    float u = attributes.age / max(attributes.lifetime, 1e-6);
    float4 c = FxSpriteLifetime(u, sources[slot + 5], sources[slot + 6], sources[slot + 7], size.w);
    attributes.color = c.rgb;
    attributes.alpha = c.a;
    attributes.size = FxSpriteSize(u, size.xyz, size.w);
}
#endif
