#include "unity_ribbon_sim.h"
#include "unity_emitters.h"
#include "unity_report.h"

#include "io/mdx_model_adapter.h"
#include "renderer/ribbon/ribbon_desc.h"
#include "renderer/ribbon/ribbon_emitter.h"
#include "renderer/ribbon/ribbon_frame_state.h"
#include "whiteout/flakes/pose_request.h"

#include <whiteout/models/mdx/mdx.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <memory>

namespace whiteout::flakes::tools::unity_export {

namespace {

namespace json = ::whiteout::models::gltf::json;
namespace ribbon = ::whiteout::flakes::renderer::ribbon;

json::Value Vec(const Vector3f& v) {
    json::Value out = json::Value::array();
    for (const f32 c : {v.x, v.y, v.z})
        out.push(json::Value::number(c));
    return out;
}

template <class T>
json::Value Numbers(const T& values) {
    json::Value out = json::Value::array();
    for (const auto v : values)
        out.push(json::Value::number(static_cast<f64>(v)));
    return out;
}

RibbonSample Sample(const ribbon::RibbonEmitter& em, f32 time, const UnitySpace& space) {
    RibbonSample s;
    s.time = time;
    s.visibility = em.State().visibility;
    for (const ribbon::RibbonElement& e : em.Edges()) {
        s.top.push_back(ToUnityPosition(space, e.top));
        s.bot.push_back(ToUnityPosition(space, e.bot));
        s.age.push_back(e.age);
    }
    return s;
}

} // namespace

RibbonReferenceSet SimulateRibbonReference(const io::MdxModelAdapter& adapter, const std::vector<UnityRibbon>& ribbons,
                                           const UnitySpace& space, const UnityExportOptions& options) {
    RibbonReferenceSet ref;
    ref.peak.assign(ribbons.size(), 0);
    if (ribbons.empty())
        return ref;
    const mdx::Model& model = adapter.SourceModel();
    const std::vector<RibbonEmitterConfig> configs = const_cast<io::MdxModelAdapter&>(adapter).GetRibbonConfigs();
    std::vector<ribbon::RibbonDesc> descs;
    f32 longestLife = 0.0f;
    for (const RibbonEmitterConfig& cfg : configs) {
        descs.push_back(ribbon::DescFromWc3Config(cfg));
        longestLife = std::max(longestLife, ribbon::RibbonEmitter(descs.back()).SimLifespan());
    }
    const usize count = std::min(descs.size(), ribbons.size());

    for (u32 q = 0; q < model.sequences.size(); ++q) {
        bool keep = true;
        for (const ClipPick& pick : options.clips)
            if (pick.clip == q)
                keep = pick.keep;
        if (!keep)
            continue;
        const mdx::Sequence& seq = model.sequences[q];
        const i32 start = static_cast<i32>(seq.intervalStart);
        const i32 len = std::max(0, static_cast<i32>(seq.intervalEnd) - start);
        RibbonSequenceReference out;
        out.name = seq.name;
        out.loop = !mdx::hasFlag(seq.flags, mdx::Sequence::Flag::NonLooping) && len > 0;
        const i32 runMs = out.loop ? 2 * len : len + static_cast<i32>(std::lround(longestLife * 1000.0f));
        const u32 steps = static_cast<u32>((static_cast<i64>(runMs) * 60 + 999) / 1000);

        std::vector<std::unique_ptr<ribbon::RibbonEmitter>> sims;
        for (usize i = 0; i < count; ++i)
            sims.push_back(std::make_unique<ribbon::RibbonEmitter>(descs[i]));
        out.ribbons.resize(count);
        for (u32 step = 0; step < steps; ++step) {
            const i32 elapsed = static_cast<i32>(std::lround((step + 1) * 1000.0 / 60.0));
            const ClipRef clip{static_cast<i32>(q), out.loop ? start + elapsed % len : start + std::min(elapsed, len)};
            PoseRequest request = PoseRequest::OneClip(clip);
            request.globalTimeMs = elapsed;
            const auto states = adapter.Evaluate(request).ribbonStates;
            const f32 time = static_cast<f32>(step + 1) * ref.dt;
            u32 sum = 0;
            for (usize i = 0; i < count && i < states.size(); ++i) {
                ribbon::RibbonEmitter& em = *sims[i];
                // As actor_eval.cpp drives a ribbon: the state, then the tick.
                em.SetState(ribbon::ToRibbonState(states[i], {}));
                em.Update(ref.dt);
                RibbonReference& r = out.ribbons[i];
                const u32 edges = static_cast<u32>(em.Edges().size());
                r.edges.push_back(edges);
                r.peak = std::max(r.peak, edges);
                ref.peak[i] = std::max(ref.peak[i], edges);
                sum += edges;
                if (step % kRibbonSampleEvery == 0)
                    r.samples.push_back(Sample(em, time, space));
            }
            out.peak = std::max(out.peak, sum);
        }
        ref.totalPeak = std::max(ref.totalPeak, out.peak);
        ref.sequences.push_back(std::move(out));
    }
    return ref;
}

void AssignRibbonTiers(std::vector<UnityRibbon>& ribbons, const RibbonReferenceSet& reference, UnityReport& report) {
    for (usize i = 0; i < ribbons.size(); ++i) {
        UnityRibbon& r = ribbons[i];
        const f32 need = RibbonCapacityNeed(r, i < reference.peak.size() ? reference.peak[i] : 0);
        r.tier = CapacityTier(need);
        const u32 top = std::end(kCapacityTiers)[-1];
        if (need > static_cast<f32>(top))
            report.Add("ribbon", r.name,
                       "needs " + std::to_string(static_cast<u32>(std::ceil(need))) +
                           " edges, above the largest tier (" + std::to_string(top) + "); Unity drops the oldest");
    }
}

json::Value RibbonBudget(const std::vector<UnityRibbon>& ribbons, const RibbonReferenceSet& reference,
                         UnityReport& report) {
    std::map<u32, u32> tiers;
    json::Value list = json::Value::array();
    for (usize i = 0; i < ribbons.size(); ++i) {
        ++tiers[ribbons[i].tier];
        json::Value entry = json::Value::object();
        entry.set("name", json::Value::string(ribbons[i].name));
        entry.set("peak", json::Value::number(i < reference.peak.size() ? reference.peak[i] : 0));
        entry.set("tier", json::Value::number(ribbons[i].tier));
        list.push(std::move(entry));
    }
    std::string tierText;
    for (const auto& [tier, n] : tiers)
        tierText += (tierText.empty() ? "" : ", ") + std::to_string(tier) + " x" + std::to_string(n);
    json::Value budget = json::Value::object();
    budget.set("peak", json::Value::number(reference.totalPeak));
    budget.set("strips", json::Value::number(static_cast<u32>(ribbons.size())));
    budget.set("ribbons", std::move(list));
    if (!ribbons.empty())
        report.Add("budget", "ribbons",
                   "peak " + std::to_string(reference.totalPeak) + " edges, " + std::to_string(ribbons.size()) +
                       " strips, tiers " + tierText);
    return budget;
}

json::Value RibbonReferenceJson(const RibbonReferenceSet& reference, const std::vector<UnityRibbon>& ribbons) {
    json::Value doc = json::Value::object();
    doc.set("dt", json::Value::number(reference.dt));
    doc.set("sampleEvery", json::Value::number(kRibbonSampleEvery));
    doc.set("peak", json::Value::number(reference.totalPeak));
    json::Value sequences = json::Value::array();
    for (const RibbonSequenceReference& seq : reference.sequences) {
        json::Value s = json::Value::object();
        s.set("name", json::Value::string(seq.name));
        s.set("loop", json::Value::boolean(seq.loop));
        s.set("peak", json::Value::number(seq.peak));
        json::Value list = json::Value::array();
        for (usize i = 0; i < seq.ribbons.size(); ++i) {
            const RibbonReference& r = seq.ribbons[i];
            json::Value e = json::Value::object();
            e.set("name", json::Value::string(i < ribbons.size() ? ribbons[i].name : std::string()));
            e.set("peak", json::Value::number(r.peak));
            e.set("edges", Numbers(r.edges));
            json::Value samples = json::Value::array();
            for (const RibbonSample& sample : r.samples) {
                json::Value v = json::Value::object();
                v.set("time", json::Value::number(sample.time));
                v.set("visibility", json::Value::number(sample.visibility));
                json::Value top = json::Value::array(), bot = json::Value::array();
                for (usize k = 0; k < sample.top.size(); ++k) {
                    top.push(Vec(sample.top[k]));
                    bot.push(Vec(sample.bot[k]));
                }
                v.set("top", std::move(top));
                v.set("bot", std::move(bot));
                v.set("age", Numbers(sample.age));
                samples.push(std::move(v));
            }
            e.set("samples", std::move(samples));
            list.push(std::move(e));
        }
        s.set("ribbons", std::move(list));
        sequences.push(std::move(s));
    }
    doc.set("sequences", std::move(sequences));
    return doc;
}

} // namespace whiteout::flakes::tools::unity_export
