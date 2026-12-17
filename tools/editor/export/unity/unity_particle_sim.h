#pragma once

// ============================================================================
// The reference a Unity export is checked against (spec §6.6, §6.11): the
// model's PE2 emitters run through the renderer's own particle system, as the
// actor drives them, one clip at a time. Its peaks size the capacity tiers and
// feed the budget; with `UnityExportOptions::reference` it is also written out.
// ============================================================================

#include "../export_options.h"
#include "unity_emitters.h"
#include "unity_space.h"
#include "whiteout/flakes/types.h"

#include <whiteout/models/gltf/json.h>
#include <whiteout/vector_types.h>

#include <array>
#include <string>
#include <vector>

namespace whiteout::flakes::io {
class MdxModelAdapter;
}

namespace whiteout::flakes::tools::unity_export {

class UnityReport;

/// Age bins of a sample: particle age over its lifespan, in tenths.
inline constexpr usize kReferenceAgeBins = 10;
/// A sample is taken every this many steps.
inline constexpr u32 kReferenceSampleEvery = 6;

/// The particles of one emitter at one step, pooled over the seeds. Positions
/// are in Unity metres, world space.
struct ReferenceSample {
    f32 time = 0;   ///< Seconds from the clip's start.
    u32 count = 0;  ///< Over all seeds.
    Vector3f centroid{0, 0, 0}, p5{0, 0, 0}, p95{0, 0, 0}; ///< Per axis.
    std::array<u32, kReferenceAgeBins> binCount{};
    /// Means over each bin: the quad's full width (Unity metres), the curves' colour and alpha.
    std::array<f32, kReferenceAgeBins> size{}, alpha{};
    std::array<Vector3f, kReferenceAgeBins> color{};
};

/// One emitter over one clip.
struct EmitterReference {
    /// Live particles after each step, over the seeds.
    std::vector<f32> aliveMean, aliveMin, aliveMax;
    /// Seconds from the clip's start of each burst that emitted particles (seed 0).
    std::vector<f32> squirtTimes;
    /// Every `kReferenceSampleEvery` steps, from the first.
    std::vector<ReferenceSample> samples;
    u32 peak = 0; ///< The largest `aliveMax`.
};

struct SequenceReference {
    std::string name;
    bool loop = false;
    /// One per emitter, in `BuildEmitters`' order.
    std::vector<EmitterReference> emitters;
    /// The most particles alive at once over all emitters (each seed's worst).
    u32 peak = 0;
};

struct ReferenceSet {
    u32 seeds = 0;
    f32 dt = 1.0f / 60.0f;
    /// One per clip `BakeSequences` writes, in its order.
    std::vector<SequenceReference> sequences;
    /// Per emitter, the largest over the clips.
    std::vector<u32> peak;
    /// The largest of the clips' peaks.
    u32 totalPeak = 0;
};

/// Runs every kept clip of @p options for @p seeds seeds at 60 steps a second:
/// a looping clip twice, any other once and held at its end for the longest
/// lifespan. Each clip starts from fresh emitters, seeded as the renderer
/// seeds a model's (`MixSeed(MixSeed(0x1234567, seed), emitter)`).
ReferenceSet SimulateReference(const io::MdxModelAdapter& adapter, const std::vector<UnityEmitter>& emitters,
                               const UnitySpace& space, u32 seeds, const UnityExportOptions& options = {});

/// Each emitter's tier from its simulated peak (`CapacityNeed`); a need above
/// the largest tier gets 8192 and a line in @p report.
void AssignTiers(std::vector<UnityEmitter>& emitters, const ReferenceSet& reference, UnityReport& report);

/// `budget` of the `.wc3fx` into @p doc and its lines into @p report: peaks,
/// systems, outputs (a head and a tail count apart), tiers and the emitters'
/// texture memory, from @p textureBytes by model texture index.
void ReportBudget(const std::vector<UnityEmitter>& emitters, const ReferenceSet& reference,
                  const std::vector<u64>& textureBytes, UnityReport& report,
                  ::whiteout::models::gltf::json::Value& doc);

/// The `<model>.reference.json` document.
::whiteout::models::gltf::json::Value ReferenceJson(const ReferenceSet& reference,
                                                     const std::vector<UnityEmitter>& emitters);

} // namespace whiteout::flakes::tools::unity_export
