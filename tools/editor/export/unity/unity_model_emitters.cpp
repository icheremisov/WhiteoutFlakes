#include "unity_model_emitters.h"
#include "unity_nodes.h"
#include "unity_report.h"
#include "unity_visibility.h"

#include "io/mdx_animation.h"
#include "io/mdx_model_adapter.h"
#include "whiteout/flakes/pose_request.h"

#include <whiteout/models/mdx/mdx.h>

#include <algorithm>

namespace whiteout::flakes::tools::unity_export {

namespace {

namespace json = ::whiteout::models::gltf::json;

UnityCurve Constant(f32 v) {
    return {UnityKey{0.0f, v, 0.0f, 0.0f}};
}

/// A track on a global sequence plays on that clock and nowhere else.
bool OnGlobal(const mdx::Track<f32>& track, const std::vector<u32>& globals) {
    return track.isUsed && track.keyCount > 0 && track.globalSequenceId < globals.size();
}

enum class Scale { One, Length };

struct Param {
    UnityCurve UnityModelEmitterParamCurves::*curve;
    const mdx::Track<f32> mdx::ParticleEmitter::*track;
    f32 mdx::ParticleEmitter::*value;
    Scale scale;
};

// As `MdxModelAdapter::Evaluate` fills `PE1FrameState` and `ApplyPE1State` reads it.
constexpr Param kParams[] = {
    {&UnityModelEmitterParamCurves::rate, &mdx::ParticleEmitter::emissionRateTracks, &mdx::ParticleEmitter::emissionRate,
     Scale::One},
    {&UnityModelEmitterParamCurves::speed, &mdx::ParticleEmitter::speedTracks, &mdx::ParticleEmitter::initialVelocity,
     Scale::Length},
    {&UnityModelEmitterParamCurves::latitude, &mdx::ParticleEmitter::latitudeTracks, &mdx::ParticleEmitter::latitude,
     Scale::One},
    {&UnityModelEmitterParamCurves::longitude, &mdx::ParticleEmitter::longitudeTracks, &mdx::ParticleEmitter::longitude,
     Scale::One},
    {&UnityModelEmitterParamCurves::gravity, &mdx::ParticleEmitter::gravityTracks, &mdx::ParticleEmitter::gravity,
     Scale::Length},
    {&UnityModelEmitterParamCurves::lifeSpan, &mdx::ParticleEmitter::lifespanTracks, &mdx::ParticleEmitter::lifespan,
     Scale::One},
};

f32 ScaleOf(const Param& p, const UnitySpace& space) {
    return p.scale == Scale::Length ? space.unitScale : 1.0f;
}

f32 ModelEmitterVisibility(const renderer::model::FrameState& state, usize i) {
    return i < state.pe1States.size() ? state.pe1States[i].visibility : 0.0f;
}

json::Value ParamsJson(const UnityModelEmitterParamCurves& p) {
    json::Value out = json::Value::object();
    const std::pair<const char*, const UnityCurve*> named[] = {
        {"rate", &p.rate},         {"speed", &p.speed},     {"latitude", &p.latitude}, {"longitude", &p.longitude},
        {"gravity", &p.gravity},   {"lifeSpan", &p.lifeSpan}, {"visible", &p.visible},
    };
    for (const auto& [name, curve] : named)
        if (!curve->empty())
            out.set(name, CurveToJson(*curve));
    return out;
}

} // namespace

std::vector<UnityModelEmitter> BuildModelEmitters(const io::MdxModelAdapter& adapter, const UnityNodeTable& table,
                               const UnitySpace& space, UnityReport& report, const UnityExportOptions& options) {
    const mdx::Model& model = adapter.SourceModel();
    std::vector<UnityModelEmitter> out;
    if (model.particleEmitters.empty())
        return out;
    const std::vector<u32>& globals = model.globalSequences;

    for (const mdx::ParticleEmitter& pe : model.particleEmitters) {
        UnityModelEmitter e;
        e.name = pe.node.name;
        if (const auto found = table.byObjectId.find(pe.node.objectId); found != table.byObjectId.end())
            e.node = table.nodes[found->second].name;
        e.model = pe.spawnModelFileName;
        e.lifeSpan = pe.lifespan;
        e.globalSequences.resize(globals.size());
        // `ModelLoader::SetPE1Configs` registers no emitter for an empty path.
        if (e.model.empty())
            report.Add("model emitter", e.name, "no spawn model: the viewer spawns nothing, nor does Unity");
        out.push_back(std::move(e));
    }

    // Visibility as the emitters' (unity_emitters.cpp): per sequence, or on its one global sequence.
    std::vector<bool> onClip(out.size(), false);
    std::vector<u32> onGlobal(out.size(), kClipClock);
    for (usize i = 0; i < out.size(); ++i) {
        const mdx::ParticleEmitter& pe = model.particleEmitters[i];
        const std::vector<u32> clocks = VisibilityClocks(adapter, pe.node, pe.visibilityTracks);
        if (clocks.size() == 1 && clocks[0] != kClipClock)
            onGlobal[i] = clocks[0];
        else
            onClip[i] = !clocks.empty();
        if (clocks.size() > 1)
            report.Add("model emitter", out[i].name,
                       "visibility runs on more than one clock, approximated on the sequence clock");
    }
    const bool anyOnClip = std::find(onClip.begin(), onClip.end(), true) != onClip.end();
    const std::vector<UnityCurve> held =
        VisibleCurves(adapter, 0, 0, 0, true, std::vector<bool>(out.size(), true), ModelEmitterVisibility);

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
            anyOnClip ? VisibleCurves(adapter, static_cast<i32>(q), w.startMs, w.endMs, false, onClip, ModelEmitterVisibility)
                      : std::vector<UnityCurve>(out.size());
        for (usize i = 0; i < out.size(); ++i) {
            const mdx::ParticleEmitter& pe = model.particleEmitters[i];
            UnityModelEmitterParamCurves curves;
            for (const Param& p : kParams) {
                const mdx::Track<f32>& track = pe.*p.track;
                const f32 scale = ScaleOf(p, space);
                UnityCurve& curve = curves.*p.curve;
                if (!track.isUsed) {
                    curve = Constant(pe.*p.value * scale);
                } else if (OnGlobal(track, globals)) {
                    const io::TrackTime at = io::GlobalSequenceTime(track.globalSequenceId, globals, 0, 0, 0, 0);
                    curve = Constant(io::EvaluateTrackF32(track, at.time, at.start, at.end, 0.0f, false) * scale);
                } else if (zero) {
                    curve = Constant(io::EvaluateTrackF32(track, w.startMs, w.startMs, w.endMs, 0.0f, false) * scale);
                } else {
                    curve = BakeScalar(track, w, 0.0f, scale, false);
                }
            }
            curves.visible = onClip[i] ? std::move(visible[i]) : held[i];
            out[i].sequences.push_back(std::move(curves));
        }
    }

    for (u32 k = 0; k < globals.size(); ++k) {
        const SeqWindow w{0, static_cast<i32>(globals[k])};
        const io::TrackTime at = io::GlobalSequenceTime(k, globals, 0, 0, 0, 0);
        std::vector<bool> bake(out.size());
        for (usize i = 0; i < out.size(); ++i)
            bake[i] = onGlobal[i] == k;
        if (std::find(bake.begin(), bake.end(), true) != bake.end()) {
            std::vector<UnityCurve> visible = VisibleCurves(adapter, 0, 0, w.endMs, true, bake, ModelEmitterVisibility);
            for (usize i = 0; i < out.size(); ++i)
                if (bake[i])
                    out[i].globalSequences[k].visible = std::move(visible[i]);
        }
        for (usize i = 0; i < out.size(); ++i) {
            const mdx::ParticleEmitter& pe = model.particleEmitters[i];
            for (const Param& p : kParams) {
                const mdx::Track<f32>& track = pe.*p.track;
                if (!OnGlobal(track, globals) || track.globalSequenceId != k)
                    continue;
                const f32 scale = ScaleOf(p, space);
                out[i].globalSequences[k].*p.curve =
                    globals[k] == 0 ? Constant(io::EvaluateTrackF32(track, at.time, at.start, at.end, 0.0f, false) * scale)
                                    : BakeScalar(track, w, 0.0f, scale, false);
            }
        }
    }
    return out;
}

json::Value ModelEmitterJson(const std::vector<UnityModelEmitter>& emitters) {
    json::Value out = json::Value::array();
    for (const UnityModelEmitter& e : emitters) {
        json::Value v = json::Value::object();
        v.set("name", json::Value::string(e.name));
        v.set("node", json::Value::string(e.node));
        v.set("model", json::Value::string(e.model));
        if (!e.child.empty())
            v.set("child", json::Value::string(e.child));
        v.set("lifeSpan", json::Value::number(e.lifeSpan));
        json::Value sequences = json::Value::array();
        for (const UnityModelEmitterParamCurves& clip : e.sequences)
            sequences.push(ParamsJson(clip));
        v.set("sequences", std::move(sequences));
        json::Value globalSequences = json::Value::array();
        for (const UnityModelEmitterParamCurves& clip : e.globalSequences)
            globalSequences.push(ParamsJson(clip));
        v.set("globalSequences", std::move(globalSequences));
        out.push(std::move(v));
    }
    return out;
}

} // namespace whiteout::flakes::tools::unity_export
