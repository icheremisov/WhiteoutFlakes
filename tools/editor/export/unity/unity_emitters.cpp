#include "unity_emitters.h"
#include "unity_gamma.h"
#include "unity_nodes.h"
#include "unity_report.h"

#include "io/mdx_animation.h"
#include "io/mdx_model_adapter.h"
#include "renderer/bls/bls_mat_params.h"
#include "renderer/particle/base/particle_constants.h"
#include "renderer/particle/base/particle_curve.h"
#include "renderer/particle/base/particle_squirt.h"
#include "renderer/particle/output/particle_material.h"
#include "renderer/particle/particle_adapters.h"
#include "whiteout/flakes/pose_request.h"

#include <whiteout/models/mdx/mdx.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

namespace whiteout::flakes::tools::unity_export {

namespace {

namespace json = ::whiteout::models::gltf::json;
namespace particle = ::whiteout::flakes::renderer::particle;
namespace bls = ::whiteout::flakes::renderer::bls;

constexpr f32 kStep = std::numeric_limits<f32>::infinity();
constexpr f32 kDegToRad = 3.14159265358979323846f / 180.0f;

/// The renderer's `kPE2SpawnFrameRotation` (mdx_model_adapter.cpp).
constexpr f32 kSpawnFrameAngle = 1.5707963267948966f;

const char* BlendName(particle::FilterMode mode) {
    switch (mode) {
    case particle::FilterMode::Additive:
        return "Additive";
    case particle::FilterMode::Modulate:
        return "Modulate";
    case particle::FilterMode::Modulate2X:
        return "Mod2X";
    case particle::FilterMode::AlphaKey:
        return "AlphaKey";
    default:
        return "Blend";
    }
}

UnityCurve Constant(f32 v) {
    return {UnityKey{0.0f, v, 0.0f, 0.0f}};
}

/// The start, mid and end keys of a WC3 three-key curve, read through the curve
/// itself with its sampling bias off.
///
/// MDX allows a middle time outside [0, 1]. Then the curve's middle key sits outside
/// the life and only one segment is ever sampled (mid to end below 0, start to mid
/// above 1), so the middle key is read inside that segment, at 0.5, and extended
/// back to its time; the template's span split reaches the same segment.
template <typename T>
std::array<T, 3> Keys(particle::ParticleCurve<T> curve, f32 midTime) {
    using particle::CurveAdd;
    using particle::CurveMul;
    curve.SetBias(0.0f);
    const T start = curve.Evaluate(0.0f);
    const T end = curve.Evaluate(1.0f);
    const T half = curve.Evaluate(0.5f);
    if (midTime < 0.0f) {
        // half = mid + (end - mid) * f
        const f32 f = (0.5f - midTime) / (1.0f - midTime);
        return {start, CurveMul(CurveAdd(half, CurveMul(end, -f)), 1.0f / (1.0f - f)), end};
    }
    if (midTime > 1.0f) {
        // half = start + (mid - start) * (0.5 / midTime)
        return {start, CurveAdd(start, CurveMul(CurveAdd(half, CurveMul(start, -1.0f)), midTime / 0.5f)), end};
    }
    f32 mid = midTime;
    if (mid <= 0.0f)
        mid = std::numeric_limits<f32>::denorm_min();
    else if (mid >= 1.0f)
        mid = std::nextafter(1.0f, 0.0f);
    return {curve.Evaluate(0.0f), curve.Evaluate(mid), curve.Evaluate(1.0f)};
}

/// A track on a global sequence plays on that clock and nowhere else.
bool OnGlobal(const mdx::Track<f32>& track, const std::vector<u32>& globals) {
    return track.isUsed && track.keyCount > 0 && track.globalSequenceId < globals.size();
}

struct Param {
    UnityCurve UnityEmitterParamCurves::*curve;
    const mdx::Track<f32> mdx::ParticleEmitter2::*track;
    f32 mdx::ParticleEmitter2::*value;
};

constexpr Param kParams[] = {
    {&UnityEmitterParamCurves::rate, &mdx::ParticleEmitter2::emissionRateTracks, &mdx::ParticleEmitter2::emissionRate},
    {&UnityEmitterParamCurves::speed, &mdx::ParticleEmitter2::speedTracks, &mdx::ParticleEmitter2::speed},
    {&UnityEmitterParamCurves::variation, &mdx::ParticleEmitter2::variationTracks, &mdx::ParticleEmitter2::variation},
    {&UnityEmitterParamCurves::latitude, &mdx::ParticleEmitter2::latitudeTracks, &mdx::ParticleEmitter2::latitude},
    {&UnityEmitterParamCurves::gravity, &mdx::ParticleEmitter2::gravityTracks, &mdx::ParticleEmitter2::gravity},
    {&UnityEmitterParamCurves::width, &mdx::ParticleEmitter2::widthTracks, &mdx::ParticleEmitter2::width},
    {&UnityEmitterParamCurves::length, &mdx::ParticleEmitter2::lengthTracks, &mdx::ParticleEmitter2::length},
};

f32 ParamScale(const Param& p, const UnitySpace& space) {
    if (p.curve == &UnityEmitterParamCurves::rate || p.curve == &UnityEmitterParamCurves::variation)
        return 1.0f;
    if (p.curve == &UnityEmitterParamCurves::latitude)
        return kDegToRad;
    return space.unitScale;
}

constexpr u32 kClipClock = std::numeric_limits<u32>::max();

template <typename T>
void AddClock(std::vector<u32>& clocks, const mdx::Track<T>& track, const std::vector<u32>& globals) {
    if (!track.isUsed || track.keyCount == 0)
        return;
    const u32 clock = track.globalSequenceId < globals.size() ? track.globalSequenceId : kClipClock;
    if (std::find(clocks.begin(), clocks.end(), clock) == clocks.end())
        clocks.push_back(clock);
}

/// The clocks an emitter's `visibility` runs on: its visibility track's and those of
/// the geoset alphas gating its bone ancestors (`boneGateGeoset_`, mdx_model_adapter.cpp).
std::vector<u32> VisibilityClocks(const io::MdxModelAdapter& adapter, const mdx::ParticleEmitter2& pe) {
    const mdx::Model& model = adapter.SourceModel();
    std::vector<u32> clocks;
    AddClock(clocks, pe.visibilityTracks, model.globalSequences);
    const auto& nodes = adapter.Hierarchy().Nodes();
    for (i32 n = adapter.Hierarchy().ObjectIdToNodeIndex(static_cast<i32>(pe.node.objectId)); n >= 0;
         n = nodes[static_cast<usize>(n)].parentIdx) {
        const io::HierarchyNode& node = nodes[static_cast<usize>(n)];
        if (node.source != io::HierarchyNode::Source::Bone)
            continue;
        const mdx::Bone& bone = model.bones[static_cast<usize>(node.sourceIndex)];
        if (bone.geosetId == mdx::Bone::MULTIPLE_GEOSETS || bone.geosetAnimationId >= model.geosetAnimations.size())
            continue;
        const u32 geoset = model.geosetAnimations[bone.geosetAnimationId].geosetId;
        if (geoset >= model.geosets.size())
            continue;
        // The last animation of the geoset sets its alpha.
        for (auto ga = model.geosetAnimations.rbegin(); ga != model.geosetAnimations.rend(); ++ga)
            if (ga->geosetId == geoset) {
                AddClock(clocks, ga->alphaTracks, model.globalSequences);
                break;
            }
    }
    return clocks;
}

/// `visibility > 0` of the @p bake emitters at each millisecond of [from, to], as
/// held curves; on @p globalClock the global sequences run from 0, as the player runs them.
std::vector<UnityCurve> VisibleCurves(const io::MdxModelAdapter& adapter, i32 sequence, i32 from, i32 to,
                                      bool globalClock, const std::vector<bool>& bake) {
    std::vector<UnityCurve> curves(bake.size());
    for (i32 ms = from; ms <= to; ++ms) {
        const ClipRef ref{sequence, globalClock ? 0 : ms};
        PoseRequest request = PoseRequest::OneClip(ref);
        if (globalClock) {
            request.globalTimeMs = ms;
            request.holdGlobalEnd = true;
        }
        const auto states = adapter.Evaluate(request).particleStates;
        const f32 time = static_cast<f32>(ms - from) / 1000.0f;
        for (usize i = 0; i < bake.size(); ++i) {
            if (!bake[i])
                continue;
            const f32 v = i < states.size() && states[i].visibility > 0.0f ? 1.0f : 0.0f;
            if (curves[i].empty() || curves[i].back().value != v)
                curves[i].push_back({time, v, kStep, kStep});
        }
    }
    return curves;
}

json::Value Vec(std::initializer_list<f32> values) {
    json::Value out = json::Value::array();
    for (const f32 v : values)
        out.push(json::Value::number(v));
    return out;
}

json::Value Vec3(const Vector3f& v) {
    return Vec({v.x, v.y, v.z});
}

// The most particles a squirt emitter's bursts keep alive at once in one clip: SquirtEdge's
// bursts of (int)rate along the held rate keys, a looping clip twice over.
u32 SquirtPeak(const UnityCurve& rate, f32 length, bool loop, f32 lifeSpan) {
    std::vector<std::pair<f32, u32>> bursts;
    particle::SquirtEdgeState edge;
    for (u32 pass = 0; pass < (loop ? 2u : 1u); ++pass)
        for (const UnityKey& key : rate)
            if (particle::SquirtEdge(key.value, edge) && key.value >= 1.0f)
                bursts.emplace_back(static_cast<f32>(pass) * length + key.time,
                                    static_cast<u32>(key.value));
    u32 peak = 0;
    for (usize j = 0; j < bursts.size(); ++j) {
        u32 alive = 0;
        for (usize k = 0; k <= j; ++k)
            if (bursts[j].first - bursts[k].first < lifeSpan)
                alive += bursts[k].second;
        peak = std::max(peak, alive);
    }
    return peak;
}

json::Value ParamsJson(const UnityEmitterParamCurves& p) {
    json::Value out = json::Value::object();
    const std::pair<const char*, const UnityCurve*> named[] = {
        {"rate", &p.rate},       {"speed", &p.speed},     {"variation", &p.variation}, {"latitude", &p.latitude},
        {"gravity", &p.gravity}, {"width", &p.width},     {"length", &p.length},       {"visible", &p.visible},
    };
    for (const auto& [name, curve] : named)
        if (!curve->empty())
            out.set(name, CurveToJson(*curve));
    return out;
}

} // namespace

std::vector<UnityEmitter> BuildEmitters(const io::MdxModelAdapter& adapter, const UnityNodeTable& table,
                                        const UnitySpace& space, UnityReport& report,
                                        const UnityExportOptions& options) {
    const mdx::Model& model = adapter.SourceModel();
    std::vector<UnityEmitter> out;
    if (model.particleEmitters2.empty())
        return out;
    const std::vector<ParticleEmitterConfig> configs =
        const_cast<io::MdxModelAdapter&>(adapter).GetParticleConfigs();
    const std::vector<u32>& globals = model.globalSequences;
    const UnityTrs local = DecomposeToUnity(space, Matrix44f::rotation_z(kSpawnFrameAngle));

    for (usize i = 0; i < model.particleEmitters2.size(); ++i) {
        const mdx::ParticleEmitter2& pe = model.particleEmitters2[i];
        const ParticleEmitterConfig& cfg = configs[i];
        const std::shared_ptr<const particle::EmitterDesc> desc = particle::DescFromWc3Config(cfg);
        UnityEmitter e;
        e.name = pe.node.name;
        if (const auto found = table.byObjectId.find(pe.node.objectId); found != table.byObjectId.end())
            e.node = table.nodes[found->second].name;
        e.blend = BlendName(desc->material.filterMode);
        // As stage 1's layers: every blended mode carries its gamma error.
        if (const bls::GxMatAlpha alpha = bls::FromParticleDesc(desc->material, bls::GxShaderID::SD).alpha;
            alpha >= bls::GxMatAlpha::Blend && alpha <= bls::GxMatAlpha::Modulate2X)
            report.Add("emitter", e.name, GammaReportLine(alpha, options.gammaBackground));
        e.modelSpace = desc->modelSpace;
        e.squirt = cfg.squirt;
        e.headOn = desc->hasHead;
        e.tailOn = desc->hasTail;
        e.xyQuad = desc->xyQuads;
        e.sort = desc->sortZ;
        e.lineEmitter = cfg.lineEmitter;
        e.texture = desc->material.textureId;
        e.replaceable = desc->material.replaceableId;
        e.rows = desc->sheet.rows;
        e.cols = desc->sheet.cols;
        e.priorityPlane = desc->priorityPlane;
        e.local = local;
        e.lifeSpan = desc->lifeSpan;
        e.tailLength = desc->tailLength;
        e.longitude = desc->longitude;
        e.midTime = cfg.midTime;
        const auto rgb = Keys(desc->curves.color, cfg.midTime);
        const auto alpha = Keys(desc->curves.alpha, cfg.midTime);
        const auto size = Keys(desc->curves.size, cfg.midTime);
        for (usize k = 0; k < 3; ++k)
            e.color[k] = {rgb[k].x, rgb[k].y, rgb[k].z, alpha[k]};
        // `size` is the quad's half extent (the corner offset, particle_geometry.cpp).
        e.size = {2.0f * size[0].x * space.unitScale, 2.0f * size[1].x * space.unitScale,
                  2.0f * size[2].x * space.unitScale};
        const auto cells = [](i32 start, i32 end, i32 repeat) {
            return Vector3f{static_cast<f32>(start), static_cast<f32>(end), static_cast<f32>(repeat)};
        };
        e.headLife = cells(cfg.headLifeStart, cfg.headLifeEnd, cfg.headLifeRepeat);
        e.headDecay = cells(cfg.headDecayStart, cfg.headDecayEnd, cfg.headDecayRepeat);
        e.tailLife = cells(cfg.tailLifeStart, cfg.tailLifeEnd, cfg.tailLifeRepeat);
        e.tailDecay = cells(cfg.tailDecayStart, cfg.tailDecayEnd, cfg.tailDecayRepeat);
        e.globalSequences.resize(globals.size());
        out.push_back(std::move(e));
    }

    // Visibility baked per sequence (any part on the sequence clock, or on more than one
    // clock) or on its one global sequence; the rest is constant, read once.
    std::vector<bool> onClip(out.size(), false);
    std::vector<u32> onGlobal(out.size(), kClipClock);
    for (usize i = 0; i < out.size(); ++i) {
        const std::vector<u32> clocks = VisibilityClocks(adapter, model.particleEmitters2[i]);
        if (clocks.size() == 1 && clocks[0] != kClipClock)
            onGlobal[i] = clocks[0];
        else
            onClip[i] = !clocks.empty();
        if (clocks.size() > 1)
            report.Add("emitter", out[i].name,
                       "visibility runs on more than one clock, approximated on the sequence clock");
    }
    const bool anyOnClip = std::find(onClip.begin(), onClip.end(), true) != onClip.end();
    const std::vector<UnityCurve> held = VisibleCurves(adapter, 0, 0, 0, true, std::vector<bool>(out.size(), true));
    std::vector<u32> squirtPeak(out.size(), 0);

    // The kept sequences, in `BakeSequences`' order.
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
            anyOnClip ? VisibleCurves(adapter, static_cast<i32>(q), w.startMs, w.endMs, false, onClip)
                      : std::vector<UnityCurve>(out.size());
        for (usize i = 0; i < out.size(); ++i) {
            const mdx::ParticleEmitter2& pe = model.particleEmitters2[i];
            UnityEmitterParamCurves curves;
            for (const Param& p : kParams) {
                const mdx::Track<f32>& track = pe.*p.track;
                const f32 scale = ParamScale(p, space);
                const bool stepped = out[i].squirt && p.curve == &UnityEmitterParamCurves::rate;
                UnityCurve& curve = curves.*p.curve;
                if (!track.isUsed) {
                    curve = Constant(pe.*p.value * scale);
                } else if (OnGlobal(track, globals)) {
                    // The global sequence plays it; the clip holds where that starts.
                    const io::TrackTime at = io::GlobalSequenceTime(track.globalSequenceId, globals, 0, 0, 0, 0);
                    curve = Constant(io::EvaluateTrackF32(track, at.time, at.start, at.end, 0.0f, stepped) * scale);
                } else if (zero) {
                    curve = Constant(io::EvaluateTrackF32(track, w.startMs, w.startMs, w.endMs, 0.0f, stepped) * scale);
                } else {
                    curve = BakeScalar(track, w, 0.0f, scale, stepped);
                }
            }
            curves.visible = onClip[i] ? std::move(visible[i]) : held[i];
            if (out[i].squirt && !zero)
                squirtPeak[i] =
                    std::max(squirtPeak[i],
                             SquirtPeak(curves.rate, (w.endMs - w.startMs) / 1000.0f,
                                        !mdx::hasFlag(seq.flags, mdx::Sequence::Flag::NonLooping),
                                        out[i].lifeSpan));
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
            std::vector<UnityCurve> visible = VisibleCurves(adapter, 0, 0, w.endMs, true, bake);
            for (usize i = 0; i < out.size(); ++i)
                if (bake[i])
                    out[i].globalSequences[k].visible = std::move(visible[i]);
        }
        for (usize i = 0; i < out.size(); ++i) {
            const mdx::ParticleEmitter2& pe = model.particleEmitters2[i];
            for (const Param& p : kParams) {
                const mdx::Track<f32>& track = pe.*p.track;
                if (!OnGlobal(track, globals) || track.globalSequenceId != k)
                    continue;
                const f32 scale = ParamScale(p, space);
                const bool stepped = out[i].squirt && p.curve == &UnityEmitterParamCurves::rate;
                out[i].globalSequences[k].*p.curve =
                    globals[k] == 0
                        ? Constant(io::EvaluateTrackF32(track, at.time, at.start, at.end, 0.0f, stepped) * scale)
                        : BakeScalar(track, w, 0.0f, scale, stepped);
            }
        }
    }

    for (usize i = 0; i < out.size(); ++i) {
        UnityEmitter& e = out[i];
        e.tier = CapacityTier(CapacityNeed(e, 0));
        // The viewer sizes its pool from the rate (Emitter2::Sync) and drops a burst's particles
        // past it.
        f32 maxRate = 0.0f;
        for (const UnityEmitterParamCurves& clip : e.sequences)
            for (const UnityKey& key : clip.rate)
                maxRate = std::max(maxRate, key.value);
        const u32 pool = static_cast<u32>(particle::kPoolHeadroom * maxRate * e.lifeSpan);
        if (squirtPeak[i] > pool)
            report.Add("emitter", e.name,
                       "squirt bursts keep " + std::to_string(squirtPeak[i]) +
                           " alive, over the viewer's particle pool of " + std::to_string(pool) +
                           ": Unity emits every burst in full");
        if (!e.sort && e.blend == "Blend")
            report.Add("emitter", e.name, "sorted by distance in Unity, unsorted in Warcraft III");
    }
    return out;
}

f32 CapacityNeed(const UnityEmitter& emitter, u32 peak) {
    f32 maxRate = 0.0f;
    const auto scan = [&](const std::vector<UnityEmitterParamCurves>& clips) {
        for (const UnityEmitterParamCurves& clip : clips)
            for (const UnityKey& key : clip.rate)
                maxRate = std::max(maxRate, key.value);
    };
    scan(emitter.sequences);
    scan(emitter.globalSequences);
    // A stream keeps rate * lifeSpan alive; a squirt adds a burst of (int)rate on top.
    const f32 stream = maxRate * emitter.lifeSpan + (emitter.squirt ? std::floor(maxRate) : 0.0f);
    return 1.15f * std::max(static_cast<f32>(peak), stream);
}

u32 CapacityTier(f32 need) {
    for (const u32 tier : kCapacityTiers)
        if (need <= static_cast<f32>(tier))
            return tier;
    return std::end(kCapacityTiers)[-1];
}

std::string EmitterTemplate(const UnityEmitter& emitter) {
    return "PE2_" + emitter.blend + (emitter.modelSpace ? "_Local_" : "_World_") + std::to_string(emitter.tier);
}

json::Value EmittersJson(const std::vector<UnityEmitter>& emitters) {
    json::Value out = json::Value::array();
    for (const UnityEmitter& e : emitters) {
        json::Value v = json::Value::object();
        v.set("name", json::Value::string(e.name));
        v.set("node", json::Value::string(e.node));
        v.set("blend", json::Value::string(e.blend));
        v.set("template", json::Value::string(EmitterTemplate(e)));
        v.set("modelSpace", json::Value::boolean(e.modelSpace));
        v.set("squirt", json::Value::boolean(e.squirt));
        v.set("headOn", json::Value::boolean(e.headOn));
        v.set("tailOn", json::Value::boolean(e.tailOn));
        v.set("xyQuad", json::Value::boolean(e.xyQuad));
        v.set("sort", json::Value::boolean(e.sort));
        v.set("lineEmitter", json::Value::boolean(e.lineEmitter));
        v.set("texture", json::Value::number(e.texture));
        v.set("replaceable", json::Value::number(e.replaceable));
        v.set("rows", json::Value::number(e.rows));
        v.set("cols", json::Value::number(e.cols));
        v.set("priorityPlane", json::Value::number(e.priorityPlane));
        json::Value local = json::Value::object();
        local.set("t", Vec3(e.local.t));
        local.set("r", Vec({e.local.r.x, e.local.r.y, e.local.r.z, e.local.r.w}));
        local.set("s", Vec3(e.local.s));
        v.set("local", std::move(local));
        v.set("lifeSpan", json::Value::number(e.lifeSpan));
        v.set("tailLength", json::Value::number(e.tailLength));
        v.set("longitude", json::Value::number(e.longitude));
        v.set("midTime", json::Value::number(e.midTime));
        json::Value color = json::Value::array();
        for (const Vector4f& c : e.color)
            color.push(Vec({c.x, c.y, c.z, c.w}));
        v.set("color", std::move(color));
        v.set("size", Vec3(e.size));
        v.set("headLife", Vec3(e.headLife));
        v.set("headDecay", Vec3(e.headDecay));
        v.set("tailLife", Vec3(e.tailLife));
        v.set("tailDecay", Vec3(e.tailDecay));
        v.set("tier", json::Value::number(e.tier));
        json::Value sequences = json::Value::array();
        for (const UnityEmitterParamCurves& clip : e.sequences)
            sequences.push(ParamsJson(clip));
        v.set("sequences", std::move(sequences));
        json::Value globalSequences = json::Value::array();
        for (const UnityEmitterParamCurves& clip : e.globalSequences)
            globalSequences.push(ParamsJson(clip));
        v.set("globalSequences", std::move(globalSequences));
        out.push(std::move(v));
    }
    return out;
}

} // namespace whiteout::flakes::tools::unity_export
