#pragma once

// ============================================================================
// The ParticleEmitter2 nodes of a Unity export (spec §6.5, §6.6): each one's
// static state as the renderer builds it (`DescFromWc3Config`) and its frame
// parameters as Unity curves per clip, as `MdxModelAdapter::Evaluate` plays
// them. Lengths are in Unity metres, the latitude in radians.
// ============================================================================

#include "../export_options.h"
#include "unity_curves.h"
#include "unity_space.h"

#include <whiteout/models/gltf/json.h>
#include <whiteout/vector_types.h>

#include <array>
#include <string>
#include <vector>

namespace whiteout::flakes::io {
class MdxModelAdapter;
}

namespace whiteout::flakes::tools::unity_export {

struct UnityNodeTable;
class UnityReport;

/// The frame parameters of one clip; an empty curve is one the clip leaves alone.
struct UnityEmitterParamCurves {
    UnityCurve rate, speed, variation, latitude, gravity, width, length, visible;
};

struct UnityEmitter {
    std::string name, node;          // node — the name in `UnityNodeTable`
    std::string blend;               // Blend | Additive | AlphaKey | Modulate | Mod2X
    bool modelSpace = false, squirt = false, headOn = true, tailOn = false, xyQuad = false, sort = false,
         lineEmitter = false;
    i32 texture = -1;
    i32 replaceable = 0;
    u32 rows = 1, cols = 1;
    i32 priorityPlane = 0;
    UnityTrs local;                  // the emission frame (`kPE2SpawnFrameRotation`) in the node's, in Unity space
    f32 lifeSpan = 0, tailLength = 0, longitude = 0, midTime = 0.5f;
    std::array<Vector4f, 3> color{}; // rgb in WC3 gamma after QuantColor, a = Quant8 / 255
    Vector3f size{0, 0, 0};          // the quad's full width at 0 / mid / 1: 2 * scale * unitScale
    Vector3f headLife{0, 0, 1}, headDecay{0, 0, 1}, tailLife{0, 0, 1}, tailDecay{0, 0, 1}; // start, end, repeat
    u32 tier = 128;
    /// One per clip `BakeSequences` writes, in its order.
    std::vector<UnityEmitterParamCurves> sequences;
    /// One per global sequence; only the parameters whose tracks run on it.
    std::vector<UnityEmitterParamCurves> globalSequences;
};

/// One entry per `particleEmitters2` of the adapter's model, in order. Each
/// clip of `options.clips` gets curves; a track on a global sequence goes to
/// that global sequence and holds a constant in the sequences. Emitters Unity
/// sorts but Warcraft III does not get a line in @p report, and so does each
/// Modulate / Mod2X emitter, for its gamma error. The tier is the rate's alone
/// until `AssignTiers` sets it from the reference.
std::vector<UnityEmitter> BuildEmitters(const io::MdxModelAdapter& adapter, const UnityNodeTable& table,
                                        const UnitySpace& space, UnityReport& report,
                                        const UnityExportOptions& options = {});

/// The particles a system must hold: 1.15 (the renderer's pool headroom) times
/// the larger of @p peak, the simulated one, and what the top rate keeps alive
/// plus, for a squirt emitter, its (int)rate burst.
f32 CapacityNeed(const UnityEmitter& emitter, u32 peak);

/// The capacity tiers of the sprite templates, smallest first.
inline constexpr u32 kCapacityTiers[] = {128u, 512u, 2048u, 8192u};

/// The smallest of `kCapacityTiers` that holds @p need; the largest above that.
u32 CapacityTier(f32 need);

/// `Sprite_<blend>_<Local|World>_<tier>`.
std::string EmitterTemplate(const UnityEmitter& emitter);

/// `emitters` of the `.effect.json`.
::whiteout::models::gltf::json::Value EmittersJson(const std::vector<UnityEmitter>& emitters);

} // namespace whiteout::flakes::tools::unity_export
