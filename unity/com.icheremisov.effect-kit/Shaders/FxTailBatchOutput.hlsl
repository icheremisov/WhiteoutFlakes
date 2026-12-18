#ifndef FX_TAIL_BATCH_OUTPUT_INCLUDED
#define FX_TAIL_BATCH_OUTPUT_INCLUDED

#define FX_SPRITE_NO_VFX_ATTRIBUTES
#include "Packages/com.icheremisov.effect-kit/Shaders/FxSprite.hlsl"

void FxTailBatchOutput(inout VFXAttributes attributes, float unitScale)
{
    float len = length(attributes.velocity) * attributes.scaleY;
    if (len * len < FxSpriteEpsilon2(unitScale))
        attributes.alive = false;
    attributes.texIndex = 0;
    attributes.scaleX = attributes.size;
    attributes.scaleY = len;
    attributes.size = 1.0;
    attributes.pivotY = 0.5;
}
#endif
