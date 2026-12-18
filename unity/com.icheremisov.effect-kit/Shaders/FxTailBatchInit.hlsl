#ifndef FX_TAIL_BATCH_INIT_INCLUDED
#define FX_TAIL_BATCH_INIT_INCLUDED

#define FX_SPRITE_NO_VFX_ATTRIBUTES
#include "Packages/com.icheremisov.effect-kit/Shaders/FxSprite.hlsl"

// Single-cell tails can keep the source channel in texIndex until the output block.
// Shape contains width, length, lifetime and tail length. Motion contains speed,
// variation, latitude and longitude. Only births read the current source transform.
void FxTailBatchBirth(inout VFXAttributes attributes, float dt,
                      float4x4 pose0, float4x4 pose1, float4x4 pose2,
                      float4 shape0, float4 shape1, float4 shape2,
                      float4 motion0, float4 motion1, float4 motion2)
{
    float id = attributes.texIndex;
    float4x4 pose = id < 0.5 ? pose0 : (id < 1.5 ? pose1 : pose2);
    float4 shape = id < 0.5 ? shape0 : (id < 1.5 ? shape1 : shape2);
    float4 motion = id < 0.5 ? motion0 : (id < 1.5 ? motion1 : motion2);
    float y = (VFXRAND - 0.5) * shape.y;
    float x = (VFXRAND - 0.5) * shape.x;
    float angle = motion.z * (2.0 * VFXRAND - 1.0);
    float azimuth = motion.w * (2.0 * VFXRAND - 1.0);
    float speed = motion.x * (1.0 + (2.0 * VFXRAND - 1.0) * motion.y);
    float radial = speed * sin(angle);
    float3 v = float3(radial * cos(azimuth), radial * sin(azimuth), speed * cos(angle));
    attributes.position = mul(pose, float4(SourceToUnity(float3(x, y, 0)), 1)).xyz;
    attributes.velocity = mul((float3x3)pose, SourceToUnity(v));
    attributes.lifetime = shape.z;
    attributes.scaleY = shape.w;
    attributes.age = dt * VFXRAND;
}
#endif
