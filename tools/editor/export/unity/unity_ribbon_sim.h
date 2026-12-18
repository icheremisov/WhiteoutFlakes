#pragma once

// ============================================================================
// The reference a Unity ribbon is checked against (stage 3 plan, Task 3): the
// model's ribbons run through the renderer's own `RibbonEmitter`, as the actor
// drives them, one clip at a time at `kRibbonTickRate` steps a second (R15).
// Its edge peaks size the strip tiers (R16) and feed the budget; with
// `UnityExportOptions::reference` the edges are also written out.
// ============================================================================

#include "../export_options.h"
#include "unity_ribbons.h"
#include "unity_space.h"

#include <whiteout/models/gltf/json.h>
#include <whiteout/vector_types.h>

#include <string>
#include <vector>

namespace whiteout::flakes::io {
class MdxModelAdapter;
}

namespace whiteout::flakes::tools::unity_export {

class UnityReport;

/// A ribbon's edges are sampled every this many steps.
inline constexpr u32 kRibbonSampleEvery = 6;

/// One ribbon's edges after one step, oldest first, in Unity metres, world space.
struct RibbonSample {
    f32 time = 0;       ///< Seconds from the clip's start: the state after the step that evaluated it.
    f32 visibility = 0; ///< The state's; the strip is drawn when it is above 0.
    std::vector<Vector3f> top, bot;
    std::vector<f32> age;
};

/// One ribbon over one clip.
struct RibbonReference {
    std::vector<u32> edges; ///< After each step (step k at time (k+1)·dt).
    std::vector<RibbonSample> samples;
    u32 peak = 0;
};

struct RibbonSequenceReference {
    std::string name;
    bool loop = false;
    std::vector<RibbonReference> ribbons; ///< In `BuildRibbons`' order.
    u32 peak = 0;                         ///< The most edges alive at once over all ribbons.
};

struct RibbonReferenceSet {
    f32 dt = 1.0f / kRibbonTickRate;
    std::vector<RibbonSequenceReference> sequences; ///< One per kept clip, in `BakeSequences`' order.
    std::vector<u32> peak;                          ///< Per ribbon, over the clips.
    u32 totalPeak = 0;
};

/// Runs every kept clip of @p options: a looping clip twice, any other once and
/// held at its end for the longest lifespan. Timed as the viewer and as
/// `SimulateReference`. Each clip starts from fresh ribbons.
RibbonReferenceSet SimulateRibbonReference(const io::MdxModelAdapter& adapter, const std::vector<UnityRibbon>& ribbons,
                                           const UnitySpace& space, const UnityExportOptions& options = {});

/// Each ribbon's tier from its simulated peak (`RibbonCapacityNeed`); a need above
/// the largest tier gets it and a line in @p report.
void AssignRibbonTiers(std::vector<UnityRibbon>& ribbons, const RibbonReferenceSet& reference, UnityReport& report);

/// The `ribbons` entry of the `.effect.json` budget and its line in @p report.
::whiteout::models::gltf::json::Value RibbonBudget(const std::vector<UnityRibbon>& ribbons,
                                                   const RibbonReferenceSet& reference, UnityReport& report);

/// The `ribbons` entry of `<model>.reference.json`.
::whiteout::models::gltf::json::Value RibbonReferenceJson(const RibbonReferenceSet& reference,
                                                          const std::vector<UnityRibbon>& ribbons);

} // namespace whiteout::flakes::tools::unity_export
