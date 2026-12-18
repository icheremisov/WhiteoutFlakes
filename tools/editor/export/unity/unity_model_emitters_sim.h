#pragma once

// ============================================================================
// The reference a Unity export's model emitter spawners are checked against (stage 4 plan
// R23, R29): each model emitter of the model run through the renderer's own
// ChildModelEmitter, as the actor drives it, one clip at a time. Its peaks feed
// the budget; with `UnityExportOptions::reference` it is also written out, under
// `modelEmitters` of `<model>.reference.json`. The children themselves are not run here:
// each child package carries its own reference.
// ============================================================================

#include "../export_options.h"
#include "unity_particle_sim.h"
#include "unity_model_emitters.h"
#include "unity_space.h"

#include <whiteout/models/gltf/json.h>

#include <string>
#include <vector>

namespace whiteout::flakes::io {
class MdxModelAdapter;
}

namespace whiteout::flakes::tools::unity_export {

class UnityReport;

/// The most children one model emitter should keep alive before the report warns
/// (to be calibrated on real effects, status doc §2.7).
inline constexpr u32 kModelEmitterPeakWarning = 64;
/// The viewer's caps on a tree of child actors (`ChildActorHost`): no child
/// spawns past this depth, nor past this many in one root's tree.
inline constexpr u32 kModelEmitterDepthCap = 3;
inline constexpr u32 kModelEmitterInstanceCap = 256;

/// The children of one emitter at one step, pooled over the seeds: where they
/// are, in Unity metres, world space.
struct ModelEmitterSample {
    f32 time = 0; ///< Seconds from the clip's start: the state after the step that evaluated it.
    u32 count = 0;
    Vector3f centroid{0, 0, 0}, p5{0, 0, 0}, p95{0, 0, 0}; ///< Per axis.
    /// Seed 0 alone, the one a Unity player with seed 0 runs: its children and their mean position.
    u32 countSeed0 = 0;
    Vector3f centroidSeed0{0, 0, 0};
};

/// One model emitter over one clip, pooled over the seeds.
struct ModelEmitterReference {
    /// Children alive after each step (step k at time (k+1)·dt), over the seeds.
    std::vector<f32> aliveMean, aliveMin, aliveMax;
    /// Children alive after each step with seed 0 alone, which `ModelSpawner` repeats exactly.
    std::vector<u32> aliveSeed0;
    /// Every `kReferenceSampleEvery` steps, from the first.
    std::vector<ModelEmitterSample> samples;
    u32 peak = 0;
};

struct ModelEmitterSequenceReference {
    std::string name;
    bool loop = false;
    /// One per model emitter, in `BuildModelEmitters`'s order.
    std::vector<ModelEmitterReference> emitters;
};

struct ModelEmitterReferenceSet {
    u32 seeds = 0;
    f32 dt = 1.0f / 60.0f;
    std::vector<ModelEmitterSequenceReference> sequences;
    /// Seed 0 alone: per emitter, its most children over the clips...
    std::vector<u32> peak;
    /// ...and the most alive at once over all emitters.
    u32 totalPeak = 0;
};

/// As `SimulateReference`, for the model emitters: seeded as the loader seeds them,
/// `MixSeed(MixSeed(0x1234567, seed), 0x8000 + emitter)`. Emitters with no spawn
/// model run as well (the Unity spawner skips them; their counts are what the
/// viewer would spawn if it had a model).
ModelEmitterReferenceSet SimulateModelEmitterReference(const io::MdxModelAdapter& adapter, const std::vector<UnityModelEmitter>& emitters,
                                     const UnitySpace& space, u32 seeds, const UnityExportOptions& options = {});

/// What a child tree spawns at most: this package's own peak per emitter, each
/// times the instances of the child package it spawns (1 when none), the depth
/// below this package (1 when no emitter spawns a package with model emitters of its own).
struct ModelEmitterTree {
    u32 instances = 0;
    u32 depth = 0;
};

/// `modelEmitterBudget` of the `.effect.json` into @p doc and its lines into @p report: per
/// emitter its peak, the package's peak, and the tree of @p children
/// (`children[i]` is emitter i's child package's own tree, {0, 0} for none).
/// Returns this package's tree.
ModelEmitterTree ReportModelEmitterBudget(const std::vector<UnityModelEmitter>& emitters, const ModelEmitterReferenceSet& reference,
                        const std::vector<ModelEmitterTree>& children, UnityReport& report,
                        ::whiteout::models::gltf::json::Value& doc);

/// The `modelEmitters` member of `<model>.reference.json`.
::whiteout::models::gltf::json::Value ModelEmitterReferenceJson(const ModelEmitterReferenceSet& reference,
                                                        const std::vector<UnityModelEmitter>& emitters);

} // namespace whiteout::flakes::tools::unity_export
