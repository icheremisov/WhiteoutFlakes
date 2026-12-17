#pragma once

// ============================================================================
// Warcraft III blends in gamma space, a linear-space Unity project in linear.
// The importer emulates each blend mode in linear; this estimates how far that
// emulation lands from Warcraft III's result, in 8-bit gamma steps (spec §6.10).
// ============================================================================

#include <whiteout/common_types.h>

namespace whiteout::flakes::renderer::bls {
enum class GxMatAlpha : u8;
}

namespace whiteout::flakes::tools::unity_export {

/// The piecewise sRGB curve, as Unity's `Mathf.GammaToLinearSpace`.
f32 SrgbToLinear(f32 g);
/// The inverse of SrgbToLinear, as Unity's `Mathf.LinearToGammaSpace`.
f32 LinearToSrgb(f32 l);

struct GammaError {
    /// The largest difference over the grid, in 8-bit gamma units.
    f32 maxAbs8 = 0;
    /// The mean difference over the grid, in 8-bit gamma units.
    f32 mean8 = 0;
};

/// The emulation of @p mode against Warcraft III's gamma blend over a
/// background of gamma @p background, for source colour and alpha on a 1/32
/// grid of [0, 1]. An additive layer is fitted to @p fittedBackground
/// (`UnityExportOptions::gammaBackground`): exact over it, off elsewhere.
GammaError EstimateGammaError(renderer::bls::GxMatAlpha mode, f32 background, f32 fittedBackground = 0.16f);

} // namespace whiteout::flakes::tools::unity_export
