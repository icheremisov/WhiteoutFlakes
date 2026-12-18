#ifndef FX_TAIL_BATCH_UPDATE_INCLUDED
#define FX_TAIL_BATCH_UPDATE_INCLUDED

#define FX_SPRITE_NO_VFX_ATTRIBUTES
#include "Packages/com.icheremisov.effect-kit/Shaders/FxSprite.hlsl"

// Each source supplies three colour keys and one row of size keys plus midpoint.
void FxTailBatchUpdate(inout VFXAttributes attributes, float dt, float4x4 style0, float4x4 style1, float4x4 style2)
{
    attributes.age += dt;
    if (attributes.lifetime <= attributes.age)
        attributes.alive = false;
    attributes.position += attributes.velocity * dt;
    float id = attributes.texIndex;
    float4x4 style = id < 0.5 ? style0 : (id < 1.5 ? style1 : style2);
    float u = attributes.age / max(attributes.lifetime, 1e-6);
    float4 c = FxSpriteLifetime(u, style[0], style[1], style[2], style[3].w);
    attributes.color = c.rgb;
    attributes.alpha = c.a;
    attributes.size = FxSpriteSize(u, style[3].xyz, style[3].w);
}
#endif
