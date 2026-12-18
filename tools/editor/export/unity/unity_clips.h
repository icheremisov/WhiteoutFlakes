#pragma once

// ============================================================================
// The clips of a Unity export: per sequence and per global sequence, each
// node's local T/R/S as Unity curves (spec §6.1-6.3). A node with a
// DontInherit flag is resampled from the renderer's world matrices, since
// Unity has no such flag.
// ============================================================================

#include "../export_options.h"
#include "unity_curves.h"

#include <whiteout/models/gltf/json.h>
#include <whiteout/models/mdx/types.h>
#include <whiteout/vector_types.h>

#include <array>
#include <string>
#include <vector>

namespace whiteout::mdx {
struct Model;
}

namespace whiteout::flakes::tools::unity_export {

struct UnityNodeTable;
struct UnitySpace;
class UnityReport;

/// One node's curves in a clip; an empty curve is a property the clip leaves alone.
struct NodeCurves {
    /// Index in `UnityNodeTable::nodes`.
    u32 node = 0;
    std::array<UnityCurve, 3> t;
    std::array<UnityCurve, 4> r;
    std::array<UnityCurve, 3> s;
};

struct UnityClip {
    std::string name;
    /// Seconds; a zero-length sequence is one 60 Hz frame long.
    f32 length = 0;
    bool loop = true;
    f32 rarity = 0;
    f32 moveSpeed = 0;
    std::vector<NodeCurves> nodes;
    /// The material curves of the clip, an array; filled by the layer export.
    ::whiteout::models::gltf::json::Value materials;
};

/// One clip per sequence `options.clips` keeps, in model order.
std::vector<UnityClip> BakeSequences(const mdx::Model& model, const UnityNodeTable& table,
                                     const UnitySpace& space, const UnityExportOptions& options,
                                     UnityReport& report);
/// One looping clip per global sequence, named `globalSequence_<k>`, holding the
/// nodes whose tracks run on it.
std::vector<UnityClip> BakeGlobalSequences(const mdx::Model& model, const UnityNodeTable& table,
                                           const UnitySpace& space, const UnityExportOptions& options,
                                           UnityReport& report);

/// A rotation track over @p window as Unity quaternion components (x, y, z, w):
/// sampled every `1 / rotationSampleHz` and at its keys, signs kept continuous,
/// linear tangents, thinned while the nlerp between the keys left stays within
/// `rotationToleranceDeg` of the track at every millisecond, and within what
/// moves a descendant @p lever metres off by no more than 1e-5 max(1, lever).
std::array<UnityCurve, 4> BakeRotation(const mdx::Track<Quaternion>& track, SeqWindow window,
                                       const UnityExportOptions& options, f64 lever = 0);

/// As BakeRotation, but the track's own quaternion, in no space of Unity's: a UV rotation.
std::array<UnityCurve, 4> BakeQuaternion(const mdx::Track<Quaternion>& track, SeqWindow window,
                                         const UnityExportOptions& options);

/// `sequences[k]` / `globalSequences[k]` of the `.effect.json`.
::whiteout::models::gltf::json::Value ClipToJson(const UnityClip& clip);

} // namespace whiteout::flakes::tools::unity_export
