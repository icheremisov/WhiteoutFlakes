#include "unity_materials.h"
#include "unity_clips.h"
#include "unity_gamma.h"
#include "unity_report.h"

#include "io/mdx_animation.h"
#include "renderer/bls/bls_mat_params.h"
#include "renderer/bls/bls_pso_builder.h"
#include "renderer/bls/layer_material.h"

#include <whiteout/flakes/model_types.h>
#include <whiteout/models/mdx/mdx.h>

#include <algorithm>
#include <cstdio>
#include <numeric>
#include <set>
#include <string>

namespace whiteout::flakes::tools::unity_export {

namespace {

namespace json = ::whiteout::models::gltf::json;
namespace bls = renderer::bls;

constexpr i32 kSequenceClock = -1;
constexpr i32 kNoClock = -2;

/// The clock a track runs on, as the node clips read it (unity_clips.cpp).
template <typename T>
i32 ClockOf(const mdx::Track<T>& track, const std::vector<u32>& globalSequences) {
    if (!track.isUsed || track.keyCount == 0)
        return kNoClock;
    return track.globalSequenceId < globalSequences.size() ? static_cast<i32>(track.globalSequenceId)
                                                           : kSequenceClock;
}

UnityCurve ConstantCurve(f32 v) {
    return {UnityKey{0, v, 0, 0}};
}

/// The geoset animation the adapter applies to @p geoset: the last one naming it.
const mdx::GeosetAnimation* AnimationOf(const mdx::Model& model, u32 geoset) {
    const mdx::GeosetAnimation* found = nullptr;
    for (const mdx::GeosetAnimation& ga : model.geosetAnimations)
        if (ga.geosetId == geoset)
            found = &ga;
    return found;
}

class CurveSink {
public:
    CurveSink(const mdx::Model& model, const MaterialClip& clip) : model_(model), clip_(clip) {}

    bool Runs(i32 clock) const {
        return clock != kNoClock && clock == clip_.globalSequence;
    }
    template <typename T>
    bool Runs(const mdx::Track<T>& track) const {
        return Runs(ClockOf(track, model_.globalSequences));
    }

    void Scalar(usize layer, const char* prop, const mdx::Track<f32>& track, f32 def) {
        if (!Runs(track))
            return;
        Push(layer, prop,
             clip_.zero ? ConstantCurve(io::EvaluateTrackF32(track, clip_.zeroTime, clip_.zeroStart, clip_.zeroEnd, def))
                        : BakeScalar(track, clip_.window, def));
    }

    template <typename Map>
    void Vector(usize layer, const char* const props[3], const mdx::Track<Vector3f>& track, Vector3f def,
                const Map& map) {
        if (!Runs(track))
            return;
        std::array<UnityCurve, 3> curves;
        if (clip_.zero) {
            const Vector3f v = map(io::EvaluateTrackVec3(track, clip_.zeroTime, clip_.zeroStart, clip_.zeroEnd, def));
            curves = {ConstantCurve(v.x), ConstantCurve(v.y), ConstantCurve(v.z)};
        } else {
            curves = BakeVector(track, clip_.window, def, map);
        }
        for (usize c = 0; c < 3; ++c)
            Push(layer, props[c], curves[c]);
    }

    void Rotation(usize layer, const char* const props[4], const mdx::Track<Quaternion>& track,
                  const UnityExportOptions& options) {
        if (!Runs(track))
            return;
        std::array<UnityCurve, 4> curves;
        if (clip_.zero) {
            const Quaternion q = io::EvaluateTrackQuat(track, clip_.zeroTime, clip_.zeroStart, clip_.zeroEnd,
                                                       Quaternion{0, 0, 0, 1});
            curves = {ConstantCurve(q.x), ConstantCurve(q.y), ConstantCurve(q.z), ConstantCurve(q.w)};
        } else {
            curves = BakeQuaternion(track, clip_.window, options);
        }
        for (usize c = 0; c < 4; ++c)
            Push(layer, props[c], curves[c]);
    }

    void Step(usize layer, const char* prop, const mdx::Track<u32>& track, u32 def) {
        if (!Runs(track))
            return;
        Push(layer, prop,
             clip_.zero ? ConstantCurve(static_cast<f32>(
                              io::EvaluateTrackU32(track, clip_.zeroTime, clip_.zeroStart, clip_.zeroEnd, def)))
                        : BakeStep(track, clip_.window, def));
    }

    json::Value Take() {
        return std::move(out_);
    }

private:
    void Push(usize layer, const char* prop, const UnityCurve& curve) {
        json::Value entry = json::Value::object();
        entry.set("layer", json::Value::number(static_cast<f64>(layer)));
        entry.set("prop", json::Value::string(prop));
        entry.set("keys", CurveToJson(curve));
        out_.push(std::move(entry));
    }

    const mdx::Model& model_;
    const MaterialClip& clip_;
    json::Value out_ = json::Value::array();
};

/// `UnityEngine.Rendering.BlendMode` of a renderer blend factor.
const char* BlendModeName(gfx::BlendFactor factor) {
    using F = gfx::BlendFactor;
    switch (factor) {
    case F::Zero:
        return "Zero";
    case F::One:
        return "One";
    case F::SrcAlpha:
        return "SrcAlpha";
    case F::InvSrcAlpha:
        return "OneMinusSrcAlpha";
    case F::SrcColor:
        return "SrcColor";
    case F::DstColor:
        return "DstColor";
    case F::InvSrcColor:
        return "OneMinusSrcColor";
    case F::InvDstColor:
        return "OneMinusDstColor";
    case F::DstAlpha:
        return "DstAlpha";
    case F::InvDstAlpha:
        return "OneMinusDstAlpha";
    }
    return "One";
}

/// The render state fields of a layer, as the renderer's pipeline builder has them.
void SetState(json::Value& out, const bls::MatParams& mat) {
    const gfx::BlendDesc blend = bls::BlendFor(mat.alpha);
    const gfx::DepthStencilDesc depth = bls::DepthFor(mat);
    out.set("gxAlpha", json::Value::string(GxAlphaName(mat.alpha)));
    // A disabled blend writes the source as is.
    out.set("srcBlend", json::Value::string(blend.enable ? BlendModeName(blend.srcColor) : "One"));
    out.set("dstBlend", json::Value::string(blend.enable ? BlendModeName(blend.dstColor) : "Zero"));
    out.set("alphaRef", json::Value::number(bls::ResolveAlphaRef(mat)));
    out.set("zWrite", json::Value::boolean(depth.depthWrite));
    out.set("zTest", json::Value::string(depth.depthTest ? "LessEqual" : "Always"));
    out.set("cull", json::Value::string(mat.CullEnabled() ? "Back" : "Off"));
    out.set("unshaded", json::Value::boolean(!mat.LightingEnabled()));
    out.set("unfogged", json::Value::boolean(!mat.FogEnabled()));
}

std::string LayerName(const LayerRef& ref) {
    return "geoset " + std::to_string(ref.geoset) + " material " + std::to_string(ref.material) + " layer " +
           std::to_string(ref.layer);
}

std::string GammaLine(bls::GxMatAlpha mode, f32 fitted) {
    std::string text = "gamma blend emulated in linear, error in 8-bit steps (max/mean):";
    const f32 backgrounds[3] = {0.0f, fitted, 0.5f};
    for (usize i = 0; i < 3; ++i) {
        const GammaError e = EstimateGammaError(mode, backgrounds[i], fitted);
        char buffer[96];
        std::snprintf(buffer, sizeof(buffer), "%s background %.2f: %.2f/%.2f", i == 0 ? "" : ";", backgrounds[i],
                      e.maxAbs8, e.mean8);
        text += buffer;
    }
    return text;
}

} // namespace

const char* GxAlphaName(bls::GxMatAlpha alpha) {
    switch (alpha) {
    case bls::GxMatAlpha::Opaque:
        return "Opaque";
    case bls::GxMatAlpha::AlphaKey:
        return "AlphaKey";
    case bls::GxMatAlpha::Blend:
        return "Blend";
    case bls::GxMatAlpha::Add:
        return "Add";
    case bls::GxMatAlpha::Modulate:
        return "Modulate";
    case bls::GxMatAlpha::Modulate2X:
        return "Modulate2X";
    // Corn-fx modes; no MDX layer reaches them.
    case bls::GxMatAlpha::AddNoAlpha:
        return "AddNoAlpha";
    case bls::GxMatAlpha::PremulBlend:
        return "PremulBlend";
    case bls::GxMatAlpha::BlendKeepDst:
        return "BlendKeepDst";
    }
    return "Opaque";
}

std::vector<LayerRef> ListLayers(const mdx::Model& model) {
    std::vector<LayerRef> out;
    for (u32 g = 0; g < model.geosets.size(); ++g) {
        const u32 m = model.geosets[g].materialId;
        if (m >= model.materials.size())
            continue;
        for (u32 l = 0; l < model.materials[m].layers.size(); ++l)
            out.push_back({g, m, l});
    }
    return out;
}

json::Value BakeMaterialCurves(const mdx::Model& model, const MaterialClip& clip, const UnityExportOptions& options) {
    static const char* const kColor[3] = {"_GeosetColor.r", "_GeosetColor.g", "_GeosetColor.b"};
    static const char* const kUvT[3] = {"_UvT.x", "_UvT.y", "_UvT.z"};
    static const char* const kUvS[3] = {"_UvS.x", "_UvS.y", "_UvS.z"};
    static const char* const kUvR[4] = {"_UvR.x", "_UvR.y", "_UvR.z", "_UvR.w"};
    CurveSink sink(model, clip);
    const std::vector<LayerRef> layers = ListLayers(model);
    for (usize j = 0; j < layers.size(); ++j) {
        const mdx::Layer& layer = model.materials[layers[j].material].layers[layers[j].layer];
        sink.Scalar(j, "_LayerAlpha", layer.alphaTracks, 1.0f);
        if (const mdx::GeosetAnimation* ga = AnimationOf(model, layers[j].geoset)) {
            sink.Scalar(j, "_GeosetAlpha", ga->alphaTracks, 1.0f);
            // Keyed blue first, as the adapter reads it.
            sink.Vector(j, kColor, ga->colorTracks, Vector3f{0, 0, 0},
                        [](Vector3f bgr) { return Vector3f{bgr.z, bgr.y, bgr.x}; });
        }
        if (layer.textureAnimationId < model.textureAnimations.size()) {
            const mdx::TextureAnimation& uv = model.textureAnimations[layer.textureAnimationId];
            const auto same = [](Vector3f v) { return v; };
            sink.Vector(j, kUvT, uv.translationTracks, Vector3f{0, 0, 0}, same);
            sink.Vector(j, kUvS, uv.scalingTracks, Vector3f{1, 1, 1}, same);
            sink.Rotation(j, kUvR, uv.rotationTracks, options);
        }
        sink.Step(j, "_TexIndex", layer.textureIdTracks, layer.textureId);
    }
    return sink.Take();
}

json::Value LayersJson(const mdx::Model& model, const std::vector<renderer::model::MaterialData>& materials,
                       const UnityExportOptions& options, UnityReport& report) {
    const std::vector<LayerRef> layers = ListLayers(model);
    // WC3's draw order: materials by priority plane, then geosets, then layers in order.
    std::vector<usize> order(layers.size());
    std::iota(order.begin(), order.end(), usize{0});
    std::stable_sort(order.begin(), order.end(), [&](usize a, usize b) {
        return model.materials[layers[a].material].priorityPlane < model.materials[layers[b].material].priorityPlane;
    });
    std::vector<usize> rank(layers.size());
    for (usize r = 0; r < order.size(); ++r)
        rank[order[r]] = r;

    // Hidden at rest or drawn only by team colour: the FBX still carries the mesh.
    for (u32 g = 0; g < model.geosets.size(); ++g) {
        const u32 m = model.geosets[g].materialId;
        const mdx::GeosetAnimation* ga = AnimationOf(model, g);
        bool teamOnly = m < model.materials.size() && !model.materials[m].layers.empty();
        if (teamOnly)
            for (const mdx::Layer& layer : model.materials[m].layers) {
                const u32 id = layer.textureId < model.textures.size() ? model.textures[layer.textureId].replaceableId : 0;
                teamOnly = teamOnly && (id == 1 || id == 2);
            }
        if ((ga != nullptr && ga->alpha == 0.0f) || teamOnly)
            report.Add("geoset", std::to_string(g),
                       "hidden at rest / drawn only by team colour \xE2\x80\x94 present in FBX for the prefab's layers");
    }

    json::Value out = json::Value::array();
    for (usize j = 0; j < layers.size(); ++j) {
        const LayerRef& ref = layers[j];
        const mdx::Layer& layer = model.materials[ref.material].layers[ref.layer];
        // The flags the renderer draws with: the layer's, with the material's own folded in.
        i32 filterMode = static_cast<i32>(layer.filterMode);
        i32 flags = 0;
        for (const renderer::model::MaterialData& m : materials)
            if (m.materialId == static_cast<i32>(ref.material) && ref.layer < m.layers.size()) {
                filterMode = m.layers[ref.layer].filterMode;
                flags = m.layers[ref.layer].flags;
            }
        const bls::MatParams base = bls::FromMdxLayer(filterMode, flags, bls::GxShaderID::SD);

        const mdx::GeosetAnimation* ga = AnimationOf(model, ref.geoset);
        const f32 geosetAlpha = ga ? ga->alpha : 1.0f;
        const Vector3f geosetColor = ga ? ga->color : Vector3f{1, 1, 1};

        json::Value entry = json::Value::object();
        entry.set("geoset", json::Value::number(ref.geoset));
        entry.set("material", json::Value::number(ref.material));
        entry.set("layer", json::Value::number(ref.layer));
        entry.set("renderQueueOffset", json::Value::number(static_cast<f64>(rank[j])));
        entry.set("filterMode", json::Value::number(filterMode));
        SetState(entry, base);
        // A fading opaque or alpha-key layer is drawn blended (geoset_pass_bls.h).
        const bool promotable = bls::FilterToGxAlpha(filterMode) < bls::GxMatAlpha::Blend;
        entry.set("promotable", json::Value::boolean(promotable));
        json::Value promoted = json::Value::object();
        SetState(promoted, bls::ResolveLayerMaterial(bls::DepthFill::None, base, promotable,
                                                     Vector4f{geosetColor.x, geosetColor.y, geosetColor.z, 0.5f}));
        entry.set("promoted", std::move(promoted));

        const bool known = layer.textureId < model.textures.size();
        entry.set("texture", json::Value::number(known ? static_cast<f64>(layer.textureId) : -1.0));
        entry.set("replaceable", json::Value::number(known ? model.textures[layer.textureId].replaceableId : 0));
        std::set<u32> ids;
        ids.insert(layer.textureId);
        if (layer.textureIdTracks.isUsed) {
            const mdx::Track<u32>& flip = layer.textureIdTracks;
            if (mdx::isSmoothInterpolation(flip.interpolationType))
                for (const auto& key : flip.tangentKeys())
                    ids.insert(key.value);
            else
                ids.insert(flip.keys().begin(), flip.keys().end());
        }
        json::Value textureIds = json::Value::array();
        for (const u32 id : ids)
            textureIds.push(json::Value::number(id));
        entry.set("textureIds", std::move(textureIds));
        entry.set("uvAnimation", json::Value::number(layer.textureAnimationId < model.textureAnimations.size()
                                                         ? static_cast<f64>(layer.textureAnimationId)
                                                         : -1.0));
        json::Value still = json::Value::object();
        still.set("layerAlpha", json::Value::number(layer.alpha));
        still.set("geosetAlpha", json::Value::number(geosetAlpha));
        json::Value colour = json::Value::array();
        for (const f32 c : {geosetColor.x, geosetColor.y, geosetColor.z})
            colour.push(json::Value::number(c));
        still.set("geosetColor", std::move(colour));
        entry.set("static", std::move(still));
        out.push(std::move(entry));

        if (base.alpha >= bls::GxMatAlpha::Blend && base.alpha <= bls::GxMatAlpha::Modulate2X) {
            std::string line = GammaLine(base.alpha, options.gammaBackground);
            if (base.alpha == bls::GxMatAlpha::Modulate2X)
                line += "; needs an HDR colour target (values > 1)";
            report.Add("layer", LayerName(ref), line);
        }
    }
    return out;
}

std::array<u8, 3> PlayerColor(u32 player) {
    // The classic twelve, as the game's player colours.
    static constexpr std::array<std::array<u8, 3>, kUnityPlayerColors> kPlayers = {{{255, 3, 3},
                                                                    {0, 66, 255},
                                                                    {28, 230, 185},
                                                                    {84, 0, 129},
                                                                    {255, 252, 0},
                                                                    {254, 138, 14},
                                                                    {32, 192, 0},
                                                                    {229, 91, 176},
                                                                    {149, 150, 151},
                                                                    {126, 191, 241},
                                                                    {16, 98, 70},
                                                                    {78, 42, 4}}};
    return player < kPlayers.size() ? kPlayers[player] : kPlayers[0];
}

} // namespace whiteout::flakes::tools::unity_export
