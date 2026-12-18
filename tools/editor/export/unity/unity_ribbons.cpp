#include "unity_ribbons.h"
#include "unity_emitters.h"
#include "unity_gamma.h"
#include "unity_materials.h"
#include "unity_nodes.h"
#include "unity_report.h"
#include "unity_visibility.h"

#include "io/mdx_animation.h"
#include "io/mdx_model_adapter.h"
#include "renderer/bls/bls_mat_params.h"
#include "renderer/ribbon/ribbon_desc.h"
#include "renderer/ribbon/ribbon_emitter.h"

#include <whiteout/models/mdx/mdx.h>

#include <algorithm>
#include <cmath>

namespace whiteout::flakes::tools::unity_export {

namespace {

namespace json = ::whiteout::models::gltf::json;
namespace bls = ::whiteout::flakes::renderer::bls;
namespace ribbon = ::whiteout::flakes::renderer::ribbon;

UnityCurve Constant(f32 v) {
    return {UnityKey{0.0f, v, 0.0f, 0.0f}};
}

i32 ShaderMode(bls::GxMatAlpha alpha) {
    switch (alpha) {
    case bls::GxMatAlpha::Add:
        return 1;
    case bls::GxMatAlpha::AlphaKey:
        return 2;
    case bls::GxMatAlpha::Modulate:
        return 3;
    case bls::GxMatAlpha::Modulate2X:
        return 4;
    default:
        return 0;
    }
}

bool OnGlobal(u32 globalSequenceId, bool used, u32 keys, const std::vector<u32>& globals) {
    return used && keys > 0 && globalSequenceId < globals.size();
}

f32 RibbonVisibility(const renderer::model::FrameState& state, usize i) {
    return i < state.ribbonStates.size() ? state.ribbonStates[i].visibility : 0.0f;
}

/// A keyed colour is stored blue first (mdx_model_adapter.cpp `evalColour`).
Vector3f FromBgr(Vector3f bgr) {
    return {bgr.z, bgr.y, bgr.x};
}

/// Fills the curves of @p ribbon on @p w, or, on global sequence @p global, only those
/// whose tracks run on it. @p zeroAt is the time a zero-length window holds.
void BakeCurves(const mdx::RibbonEmitter& rb, const UnitySpace& space, const std::vector<u32>& globals, SeqWindow w,
                bool zero, u32 global, UnityRibbonParamCurves& out) {
    const bool onClip = global == kClipClock;
    const auto scalar = [&](const mdx::Track<f32>& track, f32 staticValue, f32 scale, UnityCurve& curve) {
        const bool g = OnGlobal(track.globalSequenceId, track.isUsed, track.keyCount, globals);
        if (onClip) {
            if (!track.isUsed) {
                curve = Constant(staticValue * scale);
            } else if (g) {
                // The global sequence plays it; the clip holds where that starts.
                const io::TrackTime at = io::GlobalSequenceTime(track.globalSequenceId, globals, 0, 0, 0, 0);
                curve = Constant(io::EvaluateTrackF32(track, at.time, at.start, at.end, 0.0f) * scale);
            } else if (zero) {
                curve = Constant(io::EvaluateTrackF32(track, w.startMs, w.startMs, w.endMs, 0.0f) * scale);
            } else {
                curve = BakeScalar(track, w, 0.0f, scale);
            }
        } else if (g && track.globalSequenceId == global) {
            const io::TrackTime at = io::GlobalSequenceTime(global, globals, 0, 0, 0, 0);
            curve = globals[global] == 0 ? Constant(io::EvaluateTrackF32(track, at.time, at.start, at.end, 0.0f) * scale)
                                         : BakeScalar(track, w, 0.0f, scale);
        }
    };
    scalar(rb.heightAboveTracks, rb.heightAbove, space.unitScale, out.above);
    scalar(rb.heightBelowTracks, rb.heightBelow, space.unitScale, out.below);
    scalar(rb.alphaTracks, rb.alpha, 1.0f, out.alpha);

    // Colour: the static value is red first, the keys blue first; an unkeyed clip plays black.
    {
        const mdx::Track<Vector3f>& track = rb.colorTracks;
        const bool g = OnGlobal(track.globalSequenceId, track.isUsed, track.keyCount, globals);
        std::array<UnityCurve, 3> rgb;
        bool set = true;
        const Vector3f black{0, 0, 0};
        if (onClip) {
            if (!track.isUsed) {
                rgb = {Constant(rb.color.x), Constant(rb.color.y), Constant(rb.color.z)};
            } else if (g || zero) {
                io::TrackTime at{w.startMs, w.startMs, w.endMs};
                if (g)
                    at = io::GlobalSequenceTime(track.globalSequenceId, globals, 0, 0, 0, 0);
                const Vector3f c = FromBgr(io::EvaluateTrackVec3(track, at.time, at.start, at.end, black));
                rgb = {Constant(c.x), Constant(c.y), Constant(c.z)};
            } else {
                rgb = BakeVector(track, w, black, FromBgr);
            }
        } else if (g && track.globalSequenceId == global) {
            if (globals[global] == 0) {
                const io::TrackTime at = io::GlobalSequenceTime(global, globals, 0, 0, 0, 0);
                const Vector3f c = FromBgr(io::EvaluateTrackVec3(track, at.time, at.start, at.end, black));
                rgb = {Constant(c.x), Constant(c.y), Constant(c.z)};
            } else {
                rgb = BakeVector(track, w, black, FromBgr);
            }
        } else {
            set = false;
        }
        if (set) {
            out.colorR = std::move(rgb[0]);
            out.colorG = std::move(rgb[1]);
            out.colorB = std::move(rgb[2]);
        }
    }

    // Slot: an integer track, held; an unkeyed clip plays slot 0.
    {
        const mdx::Track<u32>& track = rb.textureSlotTracks;
        const bool g = OnGlobal(track.globalSequenceId, track.isUsed, track.keyCount, globals);
        const auto at = [&](io::TrackTime t) {
            return Constant(static_cast<f32>(io::EvaluateTrackU32(track, t.time, t.start, t.end, 0u)));
        };
        if (onClip) {
            if (!track.isUsed)
                out.slot = Constant(static_cast<f32>(rb.textureSlot));
            else if (g)
                out.slot = at(io::GlobalSequenceTime(track.globalSequenceId, globals, 0, 0, 0, 0));
            else if (zero)
                out.slot = at({w.startMs, w.startMs, w.endMs});
            else
                out.slot = BakeStep(track, w, 0u);
        } else if (g && track.globalSequenceId == global) {
            out.slot = globals[global] == 0 ? at(io::GlobalSequenceTime(global, globals, 0, 0, 0, 0))
                                            : BakeStep(track, w, 0u);
        }
    }
}

json::Value ParamsJson(const UnityRibbonParamCurves& p) {
    json::Value out = json::Value::object();
    const std::pair<const char*, const UnityCurve*> named[] = {
        {"above", &p.above},   {"below", &p.below},   {"alpha", &p.alpha}, {"colorR", &p.colorR},
        {"colorG", &p.colorG}, {"colorB", &p.colorB}, {"slot", &p.slot},   {"visible", &p.visible},
    };
    for (const auto& [name, curve] : named)
        if (!curve->empty())
            out.set(name, CurveToJson(*curve));
    return out;
}

} // namespace

std::vector<UnityRibbon> BuildRibbons(const io::MdxModelAdapter& adapter, const UnityNodeTable& table,
                                      const UnitySpace& space, UnityReport& report,
                                      const UnityExportOptions& options) {
    const mdx::Model& model = adapter.SourceModel();
    std::vector<UnityRibbon> out;
    if (model.ribbonEmitters.empty())
        return out;
    const std::vector<RibbonEmitterConfig> configs = const_cast<io::MdxModelAdapter&>(adapter).GetRibbonConfigs();
    const std::vector<u32>& globals = model.globalSequences;

    for (usize i = 0; i < model.ribbonEmitters.size(); ++i) {
        const mdx::RibbonEmitter& rb = model.ribbonEmitters[i];
        const RibbonEmitterConfig& cfg = configs[i];
        UnityRibbon r;
        r.name = rb.node.name;
        if (const auto found = table.byObjectId.find(rb.node.objectId); found != table.byObjectId.end())
            r.node = table.nodes[found->second].name;
        // As the viewer draws a ribbon (render_pipeline.cpp): the layer's blend, always unlit.
        const bls::GxMatAlpha alpha = bls::FromMdxLayer(cfg.filterMode, 0, bls::GxShaderID::SD).alpha;
        r.mode = GxAlphaName(alpha);
        r.shaderMode = ShaderMode(alpha);
        if (alpha >= bls::GxMatAlpha::Blend && alpha <= bls::GxMatAlpha::Modulate2X)
            report.Add("ribbon", r.name, GammaReportLine(alpha, options.gammaBackground));
        else if (alpha == bls::GxMatAlpha::Opaque)
            report.Add("ribbon", r.name, "opaque, drawn with an alpha clip at 4/255 in Unity");
        r.texture = cfg.textureId;
        r.priorityPlane = cfg.priorityPlane;
        r.rows = static_cast<u32>(std::max(cfg.rows, 1));
        r.cols = static_cast<u32>(std::max(cfg.cols, 1));
        const ribbon::RibbonDesc desc = ribbon::DescFromWc3Config(cfg);
        r.rate = desc.edgesPerSecond;
        // The lifespan the simulation runs on: the record's, floored.
        r.lifeSpan = ribbon::RibbonEmitter(desc).SimLifespan();
        r.gravity = -static_cast<f32>(desc.behavior.gravitySign) * desc.gravity * space.unitScale;
        r.globalSequences.resize(globals.size());
        out.push_back(std::move(r));
    }

    std::vector<bool> onClip(out.size(), false);
    std::vector<u32> onGlobal(out.size(), kClipClock);
    for (usize i = 0; i < out.size(); ++i) {
        const mdx::RibbonEmitter& rb = model.ribbonEmitters[i];
        const std::vector<u32> clocks = VisibilityClocks(adapter, rb.node, rb.visibilityTracks);
        if (clocks.size() == 1 && clocks[0] != kClipClock)
            onGlobal[i] = clocks[0];
        else
            onClip[i] = !clocks.empty();
        if (clocks.size() > 1)
            report.Add("ribbon", out[i].name,
                       "visibility runs on more than one clock, approximated on the sequence clock");
    }
    const bool anyOnClip = std::find(onClip.begin(), onClip.end(), true) != onClip.end();
    const std::vector<UnityCurve> held =
        VisibleCurves(adapter, 0, 0, 0, true, std::vector<bool>(out.size(), true), RibbonVisibility);

    for (u32 q = 0; q < model.sequences.size(); ++q) {
        bool keep = true;
        for (const ClipPick& pick : options.clips)
            if (pick.clip == q)
                keep = pick.keep;
        if (!keep)
            continue;
        const mdx::Sequence& seq = model.sequences[q];
        SeqWindow w{static_cast<i32>(seq.intervalStart), static_cast<i32>(seq.intervalEnd)};
        const bool zero = w.endMs <= w.startMs;
        if (zero)
            w.endMs = w.startMs;
        std::vector<UnityCurve> visible =
            anyOnClip ? VisibleCurves(adapter, static_cast<i32>(q), w.startMs, w.endMs, false, onClip, RibbonVisibility)
                      : std::vector<UnityCurve>(out.size());
        for (usize i = 0; i < out.size(); ++i) {
            UnityRibbonParamCurves curves;
            BakeCurves(model.ribbonEmitters[i], space, globals, w, zero, kClipClock, curves);
            curves.visible = onClip[i] ? std::move(visible[i]) : held[i];
            out[i].sequences.push_back(std::move(curves));
        }
    }

    for (u32 k = 0; k < globals.size(); ++k) {
        const SeqWindow w{0, static_cast<i32>(globals[k])};
        std::vector<bool> bake(out.size());
        for (usize i = 0; i < out.size(); ++i)
            bake[i] = onGlobal[i] == k;
        if (std::find(bake.begin(), bake.end(), true) != bake.end()) {
            std::vector<UnityCurve> visible = VisibleCurves(adapter, 0, 0, w.endMs, true, bake, RibbonVisibility);
            for (usize i = 0; i < out.size(); ++i)
                if (bake[i])
                    out[i].globalSequences[k].visible = std::move(visible[i]);
        }
        for (usize i = 0; i < out.size(); ++i)
            BakeCurves(model.ribbonEmitters[i], space, globals, w, false, k, out[i].globalSequences[k]);
    }

    for (UnityRibbon& r : out)
        r.tier = CapacityTier(RibbonCapacityNeed(r, 0));
    return out;
}

f32 RibbonCapacityNeed(const UnityRibbon& ribbon, u32 peak) {
    // The rate's edges and one head a tick over a lifespan, and the two a tick can add at its edges.
    const f32 stream = (ribbon.rate + kRibbonTickRate) * ribbon.lifeSpan + 2.0f;
    return 1.15f * std::max(static_cast<f32>(peak), stream);
}

std::string RibbonTemplate(const UnityRibbon& ribbon) {
    return "Ribbon_" + ribbon.mode + "_" + std::to_string(ribbon.tier);
}

json::Value RibbonsJson(const std::vector<UnityRibbon>& ribbons) {
    json::Value out = json::Value::array();
    for (const UnityRibbon& r : ribbons) {
        json::Value v = json::Value::object();
        v.set("name", json::Value::string(r.name));
        v.set("node", json::Value::string(r.node));
        v.set("mode", json::Value::string(r.mode));
        v.set("shaderMode", json::Value::number(r.shaderMode));
        v.set("template", json::Value::string(RibbonTemplate(r)));
        v.set("texture", json::Value::number(r.texture));
        v.set("priorityPlane", json::Value::number(r.priorityPlane));
        v.set("rows", json::Value::number(r.rows));
        v.set("cols", json::Value::number(r.cols));
        v.set("rate", json::Value::number(r.rate));
        v.set("lifeSpan", json::Value::number(r.lifeSpan));
        v.set("gravity", json::Value::number(r.gravity));
        v.set("tier", json::Value::number(r.tier));
        json::Value sequences = json::Value::array();
        for (const UnityRibbonParamCurves& clip : r.sequences)
            sequences.push(ParamsJson(clip));
        v.set("sequences", std::move(sequences));
        json::Value globalSequences = json::Value::array();
        for (const UnityRibbonParamCurves& clip : r.globalSequences)
            globalSequences.push(ParamsJson(clip));
        v.set("globalSequences", std::move(globalSequences));
        out.push(std::move(v));
    }
    return out;
}

} // namespace whiteout::flakes::tools::unity_export
