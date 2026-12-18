#pragma once

// ============================================================================
// When an emitter or a ribbon shows (spec §6.5, §6.7): the clocks its
// visibility runs on and `visibility > 0` as held curves, read from
// `MdxModelAdapter::Evaluate` rather than from a copy of its formulas.
// ============================================================================

#include "unity_curves.h"

#include "whiteout/flakes/types.h"

#include <whiteout/models/mdx/types.h>

#include <limits>
#include <vector>

namespace whiteout::flakes::io {
class MdxModelAdapter;
}
namespace whiteout::flakes::renderer::model {
struct FrameState;
}

namespace whiteout::flakes::tools::unity_export {

/// The clock of a track on no global sequence: the sequence playing.
inline constexpr u32 kClipClock = std::numeric_limits<u32>::max();

/// The clocks a node's `visibility` runs on: its own visibility track's and those
/// of the geoset alphas gating its bone ancestors (`boneGateGeoset_`,
/// mdx_model_adapter.cpp).
std::vector<u32> VisibilityClocks(const io::MdxModelAdapter& adapter, const mdx::Node& node,
                                  const mdx::Track<f32>& visibility);

/// The visibility of item @p i of a frame state.
using VisibilityOf = f32 (*)(const renderer::model::FrameState& state, usize i);

/// `visibility > 0` of the @p bake items at each millisecond of [from, to], as
/// held curves; on @p globalClock the global sequences run from 0, as the player runs them.
std::vector<UnityCurve> VisibleCurves(const io::MdxModelAdapter& adapter, i32 sequence, i32 from, i32 to,
                                      bool globalClock, const std::vector<bool>& bake, VisibilityOf visibilityOf);

} // namespace whiteout::flakes::tools::unity_export
