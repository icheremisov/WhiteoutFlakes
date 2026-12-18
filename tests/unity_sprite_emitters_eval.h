#pragma once

// What a sprite template evaluates per particle at age fraction u (FxSprite.hlsl),
// line for line, so the tests can hold the HLSL to the renderer: the WC3
// three-key curves with the 0.005 sampling bias, and the cell sweep.

#include "export/unity/unity_emitters.h"

#include <cmath>

namespace unity_fixtures {

using whiteout::f32;
using whiteout::i32;
using whiteout::Vector3f;
using whiteout::Vector4f;

/// The span of u (0 up to midTime, 1 after) and its biased fraction.
inline f32 SpriteSpan(f32 midTime, f32 u, i32& span) {
    f32 raw;
    if (u <= midTime) {
        span = 0;
        raw = midTime > 0.0f ? u / midTime : 0.0f;
    } else {
        span = 1;
        raw = 1.0f - midTime > 0.0f ? (u - midTime) / (1.0f - midTime) : 0.0f;
    }
    raw = raw < 0.0f ? 0.0f : (raw > 1.0f ? 1.0f : raw);
    return raw * 0.99f + 0.005f;
}

inline f32 SpriteLerp(f32 a, f32 b, f32 s) {
    return a + (b - a) * s;
}

/// rgb in WC3 gamma, a 0..1.
inline Vector4f SpriteLifetime(const whiteout::flakes::tools::unity_export::UnityEmitter& e, f32 u) {
    i32 k;
    const f32 s = SpriteSpan(e.midTime, u, k);
    const Vector4f& a = e.color[k];
    const Vector4f& b = e.color[k + 1];
    return {SpriteLerp(a.x, b.x, s), SpriteLerp(a.y, b.y, s), SpriteLerp(a.z, b.z, s), SpriteLerp(a.w, b.w, s)};
}

/// The quad's full width, Unity metres.
inline f32 SpriteSize(const whiteout::flakes::tools::unity_export::UnityEmitter& e, f32 u) {
    i32 k;
    const f32 s = SpriteSpan(e.midTime, u, k);
    const f32 keys[3] = {e.size.x, e.size.y, e.size.z};
    return SpriteLerp(keys[k], keys[k + 1], s);
}

/// @p life and @p decay are (start, end, repeat).
inline i32 SpriteCell(const Vector3f& life, const Vector3f& decay, f32 midTime, f32 u) {
    i32 k;
    const f32 s = SpriteSpan(midTime, u, k);
    const Vector3f& c = k == 0 ? life : decay;
    const i32 start = static_cast<i32>(c.x), end = static_cast<i32>(c.y), repeat = static_cast<i32>(c.z);
    const f32 r = repeat < 1 ? 1.0f : static_cast<f32>(repeat);
    const i32 initial = end >= start ? start : start + 1;
    const i32 delta = end >= start ? end - start + 1 : end - start - 1;
    const f32 t = r == 1.0f ? s : std::fmod(s * r, 1.0f);
    f32 value = static_cast<f32>(initial) + static_cast<f32>(delta) * t;
    if (value < 0.0f)
        value = 0.0f;
    i32 cell = static_cast<i32>(value);
    const i32 lo = start < end ? start : end, hi = start < end ? end : start;
    if (cell < lo)
        cell = lo;
    if (cell > hi)
        cell = hi;
    return cell;
}

} // namespace unity_fixtures
