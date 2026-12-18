#ifndef FX_SPRITE_INCLUDED
#define FX_SPRITE_INCLUDED

// sprite particle emitters on VFX Graph (Custom HLSL blocks) and Shader Graph
// (Custom Function nodes). The mirror of this file is tests/unity_sprite_emitters_eval.h,
// which the tests hold to the renderer; keep the two line for line.
//
//  FxSpriteLifetime / Size / Cell  <- SpriteSpan, SpriteLifetime, SpriteSize, SpriteCell (the source three-key
//                                   curves, sampled with the 0.99*raw + 0.005 bias)
//  FxSpriteBirth                   <- PlaneShape::Sample + ConeVelocity (particle_shape.cpp),
//                                   the source birth in Emitter2::CreateParticle
//  FxSpriteIntegrate               <- IntegrateFx (particle_motion.h)
//
// Lengths arrive in Unity metres, so no 1/128 here. Birth is made in source axes and
// converted once, by SourceToUnity.
//
// Birth and Integrate take the VFX attributes; define FX_SPRITE_NO_VFX_ATTRIBUTES
// before including from a Shader Graph Custom Function, where VFXAttributes does
// not exist.

// source (x right, y forward, z up) to Unity (x right, y up, z forward), the one axis conversion.
#ifndef FX_TO_UNITY_DEFINED
#define FX_TO_UNITY_DEFINED
/// Hidden
float3 SourceToUnity(float3 v)
{
    return float3(-v.y, v.z, v.x);
}
#endif

// The renderer's 1e-6 bound on squared lengths is in source units; here lengths are in metres.
/// Hidden
float FxSpriteEpsilon2(float unitScale)
{
    return 1e-6 * unitScale * unitScale;
}

// The span of u (0 up to midTime, 1 after) and its biased fraction.
/// Hidden
float FxSpriteSpan(float mid, float u, out int span)
{
    float raw;
    if (u <= mid)
    {
        span = 0;
        raw = mid > 0.0 ? u / mid : 0.0;
    }
    else
    {
        span = 1;
        raw = 1.0 - mid > 0.0 ? (u - mid) / (1.0 - mid) : 0.0;
    }
    raw = raw < 0.0 ? 0.0 : (raw > 1.0 ? 1.0 : raw);
    return raw * 0.99 + 0.005;
}

// rgb in source gamma, a 0..1; c0, c1, c2 are the three keys.
float4 FxSpriteLifetime(float u, float4 c0, float4 c1, float4 c2, float mid)
{
    int k;
    float s = FxSpriteSpan(mid, u, k);
    float4 a = k == 0 ? c0 : c1;
    float4 b = k == 0 ? c1 : c2;
    return a + (b - a) * s;
}

// The quad's full width, Unity metres; s holds the three keys.
float FxSpriteSize(float u, float3 s, float mid)
{
    int k;
    float f = FxSpriteSpan(mid, u, k);
    float a = k == 0 ? s.x : s.y;
    float b = k == 0 ? s.y : s.z;
    return a + (b - a) * f;
}

// life and decay are (start, end, repeat); the cell is integral, returned as float.
float FxSpriteCell(float u, float3 life, float3 decay, float mid)
{
    int k;
    float s = FxSpriteSpan(mid, u, k);
    float3 c = k == 0 ? life : decay;
    int start = (int)c.x, end = (int)c.y, repeat = (int)c.z;
    float r = repeat < 1 ? 1.0 : (float)repeat;
    int initial = end >= start ? start : start + 1;
    int delta = end >= start ? end - start + 1 : end - start - 1;
    float t = r == 1.0 ? s : fmod(s * r, 1.0);
    float value = (float)initial + (float)delta * t;
    if (value < 0.0)
        value = 0.0;
    int cell = (int)value;
    int lo = start < end ? start : end, hi = start < end ? end : start;
    if (cell < lo)
        cell = lo;
    if (cell > hi)
        cell = hi;
    return (float)cell;
}

#ifndef FX_SPRITE_NO_VFX_ATTRIBUTES

// A context whose blocks never draw a random has no seed; there the birth is left out.
#ifdef VFX_USE_SEED_CURRENT
// The source birth: a point on the width x length plane, a cone velocity, and a sub-step age.
// The parameter is named `attributes` because VFXRAND expands to Rand(attributes.seed).
// VFXRAND is [0,1); the renderer's reals_ draw is [-1,1]. dt is the frame's step: VFX
// Graph's deltaTime is not documented as visible to a Custom HLSL block, so it comes in.
// No kinematic offset: the renderer moves a newborn by a full dt in the same step.
void FxSpriteBirth(inout VFXAttributes attributes, float speed, float variation, float latitude, float longitude,
                 float width, float length, bool ageJitter, float dt)
{
    float heightTerm = (VFXRAND * 2.0 - 1.0) * length * 0.5;
    float widthTerm = (VFXRAND * 2.0 - 1.0) * width * 0.5;
    float3 pos = float3(widthTerm, heightTerm, 0.0);

    float rotY = latitude * (VFXRAND * 2.0 - 1.0);
    float rotZ = longitude * (VFXRAND * 2.0 - 1.0);
    float sp = speed * (1.0 + (VFXRAND * 2.0 - 1.0) * variation);

    // ConeVelocity: the speed enters before the longitude factor.
    float vx = sp * sin(rotY);
    float vz = sp * cos(rotY);
    float vy = vx * sin(rotZ);
    vx = vx * cos(rotZ);

    attributes.position = SourceToUnity(pos);
    attributes.velocity = SourceToUnity(float3(vx, vy, vz));
    attributes.age = ageJitter ? dt * VFXRAND : 0.0;
}
#endif

// Semi-implicit Euler with the quadratic position term; source gravity pulls along -Z, which is
// Unity -Y, in the system's space.
void FxSpriteIntegrate(inout VFXAttributes attributes, float gravity, float dt)
{
    float3 g = float3(0.0, -gravity, 0.0);
    attributes.position += attributes.velocity * dt + 0.5 * g * dt * dt;
    attributes.velocity += g * dt;
}

#endif

#endif
