#pragma once

// ============================================================================
// The mesh layers of a Unity export (spec §6.4): each geoset's material
// layers with the render state the renderer draws them with, their textures,
// and the material curves a clip plays on them.
// ============================================================================

#include "../export_options.h"
#include "unity_curves.h"

#include <whiteout/models/gltf/json.h>

#include <array>
#include <vector>

namespace whiteout::mdx {
struct Model;
}
namespace whiteout::flakes::renderer::model {
struct MaterialData;
}
namespace whiteout::flakes::renderer::bls {
enum class GxMatAlpha : u8;
}

namespace whiteout::flakes::tools::unity_export {

class UnityReport;

/// One entry of `layers`: a material layer as one geoset draws it.
struct LayerRef {
    u32 geoset = 0;
    u32 material = 0;
    u32 layer = 0;
};

/// Geoset by geoset, each material's layers in order; a geoset whose material
/// the model does not list has none.
std::vector<LayerRef> ListLayers(const mdx::Model& model);

/// The clip a material curve is cut from, in track time.
struct MaterialClip {
    /// The global sequence the clip plays, or -1 for a sequence's.
    i32 globalSequence = -1;
    SeqWindow window{0, 0};
    /// A zero-length clip: one key, the value at `zeroTime` of [zeroStart, zeroEnd].
    bool zero = false;
    i32 zeroTime = 0;
    i32 zeroStart = 0;
    i32 zeroEnd = 0;
};

/// `materialCurves` of a clip: every layer property whose track runs on the
/// clip's clock, as `{"layer", "prop", "keys"}`.
::whiteout::models::gltf::json::Value BakeMaterialCurves(const mdx::Model& model, const MaterialClip& clip,
                                                         const UnityExportOptions& options);

/// `layers` of the `.effect.json`. @p materials are the adapter's, for the flags the
/// renderer reads; layer j's `texture` indexes `textures`, which holds the
/// model's textures in order. Blend and Add layers get a gamma line in @p report.
::whiteout::models::gltf::json::Value LayersJson(const mdx::Model& model,
                                                 const std::vector<renderer::model::MaterialData>& materials,
                                                 const UnityExportOptions& options, UnityReport& report);

/// The `gxAlpha` name of a blend mode, as the `.effect.json` writes it.
const char* GxAlphaName(renderer::bls::GxMatAlpha alpha);

/// The colour of Warcraft III player @p player, red first; an unknown player is red.
std::array<u8, 3> PlayerColor(u32 player);

} // namespace whiteout::flakes::tools::unity_export
