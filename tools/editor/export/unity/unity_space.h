#pragma once

// ============================================================================
// Warcraft III -> Unity space: Z-up right-handed to Y-up left-handed. The basis
// (x, y, z) -> (-y, z, x) is a reflection (det -1), so a quaternion's vector
// part, a pseudovector, maps by -M*v.
// ============================================================================

#include <whiteout/vector_types.h>

namespace whiteout::flakes::tools::unity_export {

struct UnitySpace {
    /// Unity metres per Warcraft III unit; take it from `UnityExportOptions`.
    f32 unitScale;
};

/// (x, y, z) -> (-y, z, x) * unitScale.
Vector3f ToUnityPosition(const UnitySpace& space, const Vector3f& wc3);
/// (x, y, z) -> (-y, z, x), unscaled.
Vector3f ToUnityDirection(const Vector3f& wc3);
/// (x, y, z, w) -> (y, -z, -x, w).
Quaternion ToUnityRotation(const Quaternion& wc3);
/// (x, y, z) -> (y, z, x).
Vector3f ToUnityScale(const Vector3f& wc3);

struct UnityTrs {
    Vector3f t{0, 0, 0};
    Quaternion r{0, 0, 0, 1};
    Vector3f s{1, 1, 1};
    /// Norm of what the polar decomposition could not put into `s`, for the report.
    f32 shear = 0;
};

/// A node's local matrix (row-vector convention, translation in row 3) as a
/// Unity TRS. A negative determinant folds into the scale of the first axis.
UnityTrs DecomposeToUnity(const UnitySpace& space, const Matrix44f& wc3Local);

} // namespace whiteout::flakes::tools::unity_export
