#pragma once

// ============================================================================
// The ParticleEmitter (model emitter) nodes of a Unity export (stage 4, R22-R26): particles
// that are models. Each emitter's static state and its frame parameters as Unity
// curves per clip, as `MdxModelAdapter::Evaluate` fills `pe1States`. Speed and
// gravity are in Unity metres, latitude and longitude raw (the renderer feeds
// them to `sin` / `cos` unconverted), the lifespan in seconds.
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

/// The frame parameters of one clip; an empty curve is one the clip leaves alone.
struct UnityModelEmitterParamCurves {
    UnityCurve rate, speed, latitude, longitude, gravity, lifeSpan, visible;
};

struct UnityModelEmitter {
    std::string name, node; // node — the name in `UnityNodeTable`
    std::string model;      // the MDX's spawn model path, as authored
    std::string child;      // the child package, relative to this one; empty when none was written
    f32 lifeSpan = 0;       // the static lifespan, seconds
    /// One per clip `BakeSequences` writes, in its order.
    std::vector<UnityModelEmitterParamCurves> sequences;
    /// One per global sequence; only the parameters whose tracks run on it.
    std::vector<UnityModelEmitterParamCurves> globalSequences;
};

/// One entry per `particleEmitters` of the adapter's model, in order, those with
/// no spawn model included (the renderer registers none for them; the importer
/// skips them, and the report says so). A track on a global sequence goes to that
/// global sequence and holds a constant in the sequences.
std::vector<UnityModelEmitter> BuildModelEmitters(const io::MdxModelAdapter& adapter, const UnityNodeTable& table,
                               const UnitySpace& space, UnityReport& report, const UnityExportOptions& options = {});

::whiteout::models::gltf::json::Value ModelEmitterJson(const std::vector<UnityModelEmitter>& emitters);

} // namespace whiteout::flakes::tools::unity_export
