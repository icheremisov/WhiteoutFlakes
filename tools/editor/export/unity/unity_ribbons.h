#pragma once

// ============================================================================
// The RibbonEmitter nodes of a Unity export (spec §6.7, stage 3 plan): each
// one's static state as the renderer builds it (`GetRibbonConfigs`,
// `DescFromWc3Config`) and its frame state as Unity curves per clip, as
// `MdxModelAdapter::Evaluate` plays it. Lengths are in Unity metres.
// ============================================================================

#include "../export_options.h"
#include "unity_curves.h"
#include "unity_space.h"

#include <whiteout/models/gltf/json.h>

#include <string>
#include <vector>

namespace whiteout::flakes::io {
class MdxModelAdapter;
}

namespace whiteout::flakes::tools::unity_export {

struct UnityNodeTable;
class UnityReport;

/// The frame state of one clip; an empty curve is one the clip leaves alone.
struct UnityRibbonParamCurves {
    UnityCurve above, below, alpha, colorR, colorG, colorB, slot, visible;
};

struct UnityRibbon {
    std::string name, node;   // node — the name in `UnityNodeTable`
    /// The blend of material layer 0, as `GxAlphaName`: Opaque | AlphaKey | Blend | Add | Modulate | Modulate2X.
    std::string mode;
    /// `FxMode` of the FxParticle Shader Graph: 0 Blend (and Opaque), 1 Additive, 2 AlphaKey,
    /// 3 Modulate, 4 Mod2X.
    i32 shaderMode = 0;
    i32 texture = -1;
    i32 priorityPlane = 0;
    u32 rows = 1, cols = 1;
    f32 rate = 0;      ///< Edges per second.
    f32 lifeSpan = 0;  ///< What the simulation runs on: max(lifespan, kRibbonMinLifespan).
    f32 gravity = 0;   ///< Unity metres per second squared, positive falls.
    u32 tier = 128;
    /// One per clip `BakeSequences` writes, in its order.
    std::vector<UnityRibbonParamCurves> sequences;
    /// One per global sequence; only the parameters whose tracks run on it.
    std::vector<UnityRibbonParamCurves> globalSequences;
};

/// One entry per `ribbonEmitters` of the adapter's model, in order. Each clip of
/// `options.clips` gets curves; a track on a global sequence goes to that global
/// sequence and holds a constant in the sequences. A blended mode gets its gamma
/// line in @p report (R18), an Opaque one its alpha-clip line. The tier is the
/// rate's alone until `AssignRibbonTiers` sets it from the reference.
std::vector<UnityRibbon> BuildRibbons(const io::MdxModelAdapter& adapter, const UnityNodeTable& table,
                                      const UnitySpace& space, UnityReport& report,
                                      const UnityExportOptions& options = {});

/// Ticks a second the Unity source runs a ribbon at most (R15); the reference runs at it.
inline constexpr f32 kRibbonTickRate = 60.0f;

/// The particles a strip must hold (R16): 1.15 times the larger of @p peak, the
/// simulated edge count, and what the rate and the per-tick head keep alive.
f32 RibbonCapacityNeed(const UnityRibbon& ribbon, u32 peak);

/// `Ribbon_<mode>_<tier>`.
std::string RibbonTemplate(const UnityRibbon& ribbon);

/// `ribbons` of the `.effect.json`.
::whiteout::models::gltf::json::Value RibbonsJson(const std::vector<UnityRibbon>& ribbons);

} // namespace whiteout::flakes::tools::unity_export
