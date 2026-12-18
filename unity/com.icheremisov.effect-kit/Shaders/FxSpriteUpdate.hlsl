#ifndef FX_SPRITE_UPDATE_INCLUDED
#define FX_SPRITE_UPDATE_INCLUDED

// The sprite templates' Update blocks besides the source motion of FxSprite.hlsl.
// VFX Graph compiles every function of a block's file into the block's context, whose
// VFXAttributes holds only the attributes that context's blocks name; so each file holds
// the blocks of one context. A block may not call another `attributes` function either
// (the parser sees only the attributes a body names), so each one is whole.

#include "Packages/com.icheremisov.effect-kit/Shaders/FxSprite.hlsl"

// Update, first: the renderer ages a particle and kills it at its life span before it moves.
void FxSpriteAge(inout VFXAttributes attributes, float dt)
{
    attributes.age += dt;
    if (attributes.lifetime <= attributes.age)
        attributes.alive = false;
}

// Update, last: colour, alpha and full quad width at the life the frame draws.
void FxSpriteLook(inout VFXAttributes attributes, float4 color0, float4 color1, float4 color2, float3 size, float midTime)
{
    float u = attributes.lifetime > 0.0 ? attributes.age / attributes.lifetime : 0.0;
    float4 c = FxSpriteLifetime(u, color0, color1, color2, midTime);
    attributes.color = c.rgb;
    attributes.alpha = c.a;
    attributes.size = FxSpriteSize(u, size, midTime);
}

#endif
