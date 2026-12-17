#pragma once

// ============================================================================
// Warcraft III tracks as Unity AnimationCurve keys, one curve per component.
// The curves play what `io::EvaluateTrack*` plays at every millisecond of the
// window: its keys, the wrap across the window's edge, the extrapolation
// before the first key and the jump onto it (spec §6.3).
// ============================================================================

#include <whiteout/models/gltf/json.h>
#include <whiteout/models/mdx/types.h>
#include <whiteout/vector_types.h>

#include <array>
#include <functional>
#include <vector>

namespace whiteout::flakes::tools::unity_export {

/// A Unity keyframe, weightedMode None. An infinite slope on either side of a
/// span holds the left key's value over it, as Unity's constant tangent does.
struct UnityKey {
    /// Seconds from the start of the clip.
    f32 time;
    f32 value;
    f32 inSlope;
    f32 outSlope;
};
using UnityCurve = std::vector<UnityKey>;

/// The sequence (or global sequence) a curve is cut from, in track time.
struct SeqWindow {
    i32 startMs;
    i32 endMs;
};

/// @p defaultValue is what Warcraft III plays when no key lies in the window.
/// Values and slopes are multiplied by @p scale. @p stepped holds each key
/// whatever the interpolation, as the renderer reads a squirt rate.
UnityCurve BakeScalar(const mdx::Track<f32>& track, SeqWindow window, f32 defaultValue,
                      f32 scale = 1.0f, bool stepped = false);
/// @p map takes a Warcraft III value to Unity's (`ToUnityPosition`, `ToUnityScale`, BGR -> RGB);
/// it must be affine, since slopes go through it too.
std::array<UnityCurve, 3> BakeVector(const mdx::Track<Vector3f>& track, SeqWindow window,
                                     Vector3f defaultValue,
                                     const std::function<Vector3f(Vector3f)>& map);
/// An integer track holds its lower key whatever its interpolation: constant tangents.
UnityCurve BakeStep(const mdx::Track<u32>& track, SeqWindow window, u32 defaultValue);

/// The keys as `[[time, value, inSlope, outSlope], ...]`. JSON has no infinity,
/// so a constant tangent's slope is the string "inf" (or "-inf").
::whiteout::models::gltf::json::Value CurveToJson(const UnityCurve& curve);

} // namespace whiteout::flakes::tools::unity_export
