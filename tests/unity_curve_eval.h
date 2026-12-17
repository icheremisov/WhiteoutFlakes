#pragma once

// Test oracle: a Unity AnimationCurve evaluated as Unity does with weightedMode
// None, for holding baked curves to the renderer. Not part of any product target.

#include "export/unity/unity_curves.h"

#include <cmath>

namespace unity_fixtures {

/// Clamped before the first key and after the last; inside, a cubic Hermite on
/// outSlope(k0) and inSlope(k1), or k0's value when either slope is infinite.
inline whiteout::f32 EvalUnityCurve(const whiteout::flakes::tools::unity_export::UnityCurve& curve,
                                    whiteout::f32 t) {
    using whiteout::f32;
    if (curve.empty())
        return 0.0f;
    if (t <= curve.front().time)
        return curve.front().value;
    if (t >= curve.back().time)
        return curve.back().value;
    size_t i = 0;
    while (i + 2 < curve.size() && curve[i + 1].time <= t)
        ++i;
    const auto& k0 = curve[i];
    const auto& k1 = curve[i + 1];
    if (std::isinf(k0.outSlope) || std::isinf(k1.inSlope))
        return k0.value;
    const f32 dt = k1.time - k0.time;
    const f32 s = (t - k0.time) / dt;
    const f32 s2 = s * s;
    const f32 s3 = s2 * s;
    return (2 * s3 - 3 * s2 + 1) * k0.value + (s3 - 2 * s2 + s) * dt * k0.outSlope +
           (-2 * s3 + 3 * s2) * k1.value + (s3 - s2) * dt * k1.inSlope;
}

} // namespace unity_fixtures
