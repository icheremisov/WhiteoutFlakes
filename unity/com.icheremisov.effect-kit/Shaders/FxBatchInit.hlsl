#ifndef FX_BATCH_INIT_INCLUDED
#define FX_BATCH_INIT_INCLUDED
#define FX_SPRITE_NO_VFX_ATTRIBUTES
#include "Packages/com.icheremisov.effect-kit/Shaders/FxSprite.hlsl"

// SpriteBatch submits one contiguous range of births per emitter. The first
// exclusive end above spawnIndex selects its source, including empty ranges.
void FxBatchBirth(inout VFXAttributes attributes, StructuredBuffer<float4> sources, uint count, float dt)
{
    uint lo = 0, hi = count;
    while (lo < hi)
    {
        uint mid = (lo + hi) >> 1;
        if (attributes.spawnIndex < (uint)sources[mid * 14 + 9].x)
            hi = mid;
        else
            lo = mid + 1;
    }
    if (lo >= count)
    {
        attributes.alive = false;
        return;
    }
    uint slot = lo * 14;
    float4 shape = sources[slot + 3];
    float4 motion = sources[slot + 4];
    float y = (VFXRAND - 0.5) * shape.y;
    float x = (VFXRAND - 0.5) * shape.x;
    float angle = motion.z * (2.0 * VFXRAND - 1.0);
    float azimuth = motion.w * (2.0 * VFXRAND - 1.0);
    float speed = motion.x * (1.0 + (2.0 * VFXRAND - 1.0) * motion.y);
    float radial = speed * sin(angle);
    float3 v = float3(radial * cos(azimuth), radial * sin(azimuth), speed * cos(angle));
    float3x4 pose = float3x4(sources[slot], sources[slot + 1], sources[slot + 2]);
    attributes.position = mul(pose, float4(SourceToUnity(float3(x, y, 0)), 1));
    attributes.velocity = mul(pose, float4(SourceToUnity(v), 0));
    attributes.lifetime = shape.z;
    attributes.age = sources[slot + 9].w > 0 ? 0 : dt * VFXRAND;
    // The output block replaces the source offset with the actual flipbook cell.
    attributes.texIndex = (float)slot;
}
#endif
