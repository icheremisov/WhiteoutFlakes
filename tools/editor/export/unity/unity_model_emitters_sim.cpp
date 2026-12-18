#include "unity_model_emitters_sim.h"
#include "unity_report.h"

#include "io/mdx_model_adapter.h"
#include "renderer/particle/base/child_model_emitter.h"
#include "renderer/particle/base/rnd_seed.h"
#include "renderer/particle/emitter_factory.h"
#include "renderer/particle/particle_adapters.h"
#include "whiteout/flakes/pose_request.h"

#include <whiteout/models/mdx/mdx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

namespace whiteout::flakes::tools::unity_export {

namespace {

namespace json = ::whiteout::models::gltf::json;
namespace particle = ::whiteout::flakes::renderer::particle;

constexpr u32 kSeedBase = 0x1234567u;

/// One seed's model emitters, as one actor's.
struct ModelEmitterRun {
    std::vector<std::unique_ptr<particle::Emitter2>> owned;
    std::vector<particle::ChildModelEmitter*> emitters;
    std::vector<renderer::particle::ChildModelEvent> drained;
    u32 nextHandle = 1;
};

f32 Percentile(std::vector<f32>& values, f32 q) {
    const usize at = static_cast<usize>(std::lround(q * static_cast<f32>(values.size() - 1)));
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(at), values.end());
    return values[at];
}

ModelEmitterSample Sample(const std::vector<std::unique_ptr<ModelEmitterRun>>& runs, usize i, f32 time, const UnitySpace& space) {
    ModelEmitterSample s;
    s.time = time;
    std::array<std::vector<f32>, 3> axes;
    Vector3f sum{0, 0, 0};
    for (usize k = 0; k < runs.size(); ++k) {
        const particle::ParticlePool& pool = runs[k]->emitters[i]->Pool();
        for (usize n = 0; n < pool.AliveCount(); ++n) {
            // A model emitter is never in model space: the position is the world one.
            const Vector3f u = ToUnityPosition(space, pool[pool.AliveAt(n)].position);
            sum = {sum.x + u.x, sum.y + u.y, sum.z + u.z};
            axes[0].push_back(u.x);
            axes[1].push_back(u.y);
            axes[2].push_back(u.z);
        }
        if (k == 0) {
            s.countSeed0 = static_cast<u32>(axes[0].size());
            if (s.countSeed0 > 0) {
                const f32 n0 = static_cast<f32>(s.countSeed0);
                s.centroidSeed0 = {sum.x / n0, sum.y / n0, sum.z / n0};
            }
        }
    }
    s.count = static_cast<u32>(axes[0].size());
    if (s.count == 0)
        return s;
    const f32 n = static_cast<f32>(s.count);
    s.centroid = {sum.x / n, sum.y / n, sum.z / n};
    s.p5 = {Percentile(axes[0], 0.05f), Percentile(axes[1], 0.05f), Percentile(axes[2], 0.05f)};
    s.p95 = {Percentile(axes[0], 0.95f), Percentile(axes[1], 0.95f), Percentile(axes[2], 0.95f)};
    return s;
}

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

} // namespace

ModelEmitterReferenceSet SimulateModelEmitterReference(const io::MdxModelAdapter& adapter, const std::vector<UnityModelEmitter>& emitters,
                                     const UnitySpace& space, u32 seeds, const UnityExportOptions& options) {
    ModelEmitterReferenceSet ref;
    ref.seeds = seeds;
    ref.peak.assign(emitters.size(), 0);
    if (emitters.empty() || seeds == 0)
        return ref;
    const mdx::Model& model = adapter.SourceModel();
    const std::vector<renderer::model::PE1EmitterConfig> configs =
        const_cast<io::MdxModelAdapter&>(adapter).GetPE1Configs();
    const usize count = std::min(configs.size(), emitters.size());
    std::vector<std::shared_ptr<const particle::EmitterDesc>> descs;
    f32 longestLife = 0.0f;
    for (usize i = 0; i < count; ++i) {
        // Registered by the loader only with a path; run with one regardless.
        renderer::model::PE1EmitterConfig cfg = configs[i];
        if (cfg.modelPath.empty())
            cfg.modelPath = "none";
        descs.push_back(particle::DescFromWc3ChildModelConfig(cfg));
        longestLife = std::max(longestLife, descs.back()->lifeSpan);
        // An animated lifespan outlives the static one: hold for the longest key too.
        for (const UnityModelEmitterParamCurves& clip : emitters[i].sequences)
            for (const UnityKey& key : clip.lifeSpan)
                longestLife = std::max(longestLife, key.value);
    }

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
        ModelEmitterSequenceReference out;
        out.name = seq.name;
        out.loop = !mdx::hasFlag(seq.flags, mdx::Sequence::Flag::NonLooping) && len > 0;
        const i32 runMs = out.loop ? 2 * len : len + static_cast<i32>(std::lround(longestLife * 1000.0f));
        const u32 steps = static_cast<u32>((static_cast<i64>(runMs) * 60 + 999) / 1000);

        std::vector<std::unique_ptr<ModelEmitterRun>> runs;
        for (u32 k = 0; k < seeds; ++k) {
            auto run = std::make_unique<ModelEmitterRun>();
            const u32 handle = particle::MixSeed(kSeedBase, k);
            ModelEmitterRun* raw = run.get();
            for (usize i = 0; i < count; ++i) {
                std::unique_ptr<particle::Emitter2> em = particle::EmitterFactory::Create(
                    descs[i], {}, particle::MixSeed(handle, particle::kPe1SeedSalt + static_cast<u32>(i)),
                    {handle, static_cast<i32>(i), [raw] { return raw->nextHandle++; }});
                run->emitters.push_back(em->AsChildModel());
                run->owned.push_back(std::move(em));
            }
            runs.push_back(std::move(run));
        }
        out.emitters.resize(count);

        u32 seedZeroSum = 0;
        for (u32 step = 0; step < steps; ++step) {
            // As SimulateReference: step k evaluates (k+1)·dt.
            const i32 elapsed = static_cast<i32>(std::lround((step + 1) * 1000.0 / 60.0));
            const ClipRef clip{static_cast<i32>(q), out.loop ? start + elapsed % len : start + std::min(elapsed, len)};
            PoseRequest request = PoseRequest::OneClip(clip);
            request.globalTimeMs = elapsed;
            const auto states = adapter.Evaluate(request).pe1States;
            const f32 time = static_cast<f32>(step + 1) * ref.dt;
            for (const std::unique_ptr<ModelEmitterRun>& run : runs) {
                for (usize i = 0; i < count && i < states.size(); ++i) {
                    run->emitters[i]->ApplyPE1State(states[i]);
                    run->emitters[i]->Update(ref.dt, 1.0f);
                }
                // The host drains the events every frame; nothing here spawns.
                run->drained.clear();
                for (particle::ChildModelEmitter* em : run->emitters)
                    em->CollectOutputEvents(run->drained);
            }
            u32 sumZero = 0;
            for (usize i = 0; i < count; ++i) {
                ModelEmitterReference& e = out.emitters[i];
                f32 sum = 0.0f, lo = 0.0f, hi = 0.0f;
                for (u32 k = 0; k < seeds; ++k) {
                    const f32 alive = static_cast<f32>(runs[k]->emitters[i]->TotalAlive());
                    sum += alive;
                    lo = k == 0 ? alive : std::min(lo, alive);
                    hi = k == 0 ? alive : std::max(hi, alive);
                }
                e.aliveMean.push_back(sum / static_cast<f32>(seeds));
                e.aliveMin.push_back(lo);
                e.aliveMax.push_back(hi);
                e.peak = std::max(e.peak, static_cast<u32>(hi));
                const u32 zero = static_cast<u32>(runs[0]->emitters[i]->TotalAlive());
                e.aliveSeed0.push_back(zero);
                ref.peak[i] = std::max(ref.peak[i], zero);
                sumZero += zero;
                if (step % kReferenceSampleEvery == 0)
                    e.samples.push_back(Sample(runs, i, time, space));
            }
            seedZeroSum = std::max(seedZeroSum, sumZero);
        }
        ref.totalPeak = std::max(ref.totalPeak, seedZeroSum);
        ref.sequences.push_back(std::move(out));
    }
    return ref;
}

ModelEmitterTree ReportModelEmitterBudget(const std::vector<UnityModelEmitter>& emitters, const ModelEmitterReferenceSet& reference,
                        const std::vector<ModelEmitterTree>& children, UnityReport& report, json::Value& doc) {
    ModelEmitterTree tree;
    json::Value list = json::Value::array();
    json::Value warnings = json::Value::array();
    const auto warn = [&](std::string_view item, const std::string& text) {
        report.Add("budget", item, text);
        warnings.push(json::Value::string(std::string(item) + ": " + text));
    };
    u32 spawning = 0;
    for (usize i = 0; i < emitters.size(); ++i) {
        const UnityModelEmitter& e = emitters[i];
        const u32 peak = i < reference.peak.size() ? reference.peak[i] : 0;
        const ModelEmitterTree child = i < children.size() ? children[i] : ModelEmitterTree{};
        json::Value entry = json::Value::object();
        entry.set("name", json::Value::string(e.name));
        entry.set("peak", json::Value::number(peak));
        if (e.model.empty()) {
            list.push(std::move(entry));
            continue;
        }
        ++spawning;
        // Each live child is a whole child package, its own children included.
        const u32 below = peak * std::max(1u, child.instances);
        entry.set("instances", json::Value::number(below));
        list.push(std::move(entry));
        tree.instances += below;
        tree.depth = std::max(tree.depth, 1 + child.depth);
        if (peak > kModelEmitterPeakWarning)
            warn("model emitter " + e.name, "peak " + std::to_string(peak) + " children above " + std::to_string(kModelEmitterPeakWarning));
    }
    json::Value budget = json::Value::object();
    budget.set("peak", json::Value::number(reference.totalPeak));
    budget.set("instances", json::Value::number(tree.instances));
    budget.set("depth", json::Value::number(tree.depth));
    budget.set("emitters", std::move(list));
    if (spawning > 0) {
        report.Add("budget", "model emitter",
                   "peak " + std::to_string(reference.totalPeak) + " children, " + std::to_string(tree.instances) +
                       " instances in the tree, depth " + std::to_string(tree.depth));
        if (tree.instances > kModelEmitterInstanceCap)
            warn("model emitter tree", std::to_string(tree.instances) + " instances above the viewer's cap of " +
                                 std::to_string(kModelEmitterInstanceCap) + ": both stop spawning there");
        if (tree.depth > kModelEmitterDepthCap)
            warn("model emitter tree", "depth " + std::to_string(tree.depth) + " above the viewer's cap of " +
                                 std::to_string(kModelEmitterDepthCap) + ": nothing spawns below it");
    }
    budget.set("warnings", std::move(warnings));
    doc.set("modelEmitterBudget", std::move(budget));
    return tree;
}

json::Value ModelEmitterReferenceJson(const ModelEmitterReferenceSet& reference, const std::vector<UnityModelEmitter>& emitters) {
    json::Value doc = json::Value::object();
    doc.set("seeds", json::Value::number(reference.seeds));
    doc.set("dt", json::Value::number(reference.dt));
    doc.set("sampleEvery", json::Value::number(kReferenceSampleEvery));
    doc.set("peak", json::Value::number(reference.totalPeak));
    json::Value sequences = json::Value::array();
    for (const ModelEmitterSequenceReference& seq : reference.sequences) {
        json::Value s = json::Value::object();
        s.set("name", json::Value::string(seq.name));
        s.set("loop", json::Value::boolean(seq.loop));
        json::Value list = json::Value::array();
        for (usize i = 0; i < seq.emitters.size(); ++i) {
            const ModelEmitterReference& r = seq.emitters[i];
            json::Value e = json::Value::object();
            e.set("name", json::Value::string(i < emitters.size() ? emitters[i].name : std::string()));
            e.set("peak", json::Value::number(r.peak));
            e.set("aliveMean", Numbers(r.aliveMean));
            e.set("aliveMin", Numbers(r.aliveMin));
            e.set("aliveMax", Numbers(r.aliveMax));
            e.set("aliveSeed0", Numbers(r.aliveSeed0));
            json::Value samples = json::Value::array();
            for (const ModelEmitterSample& sample : r.samples) {
                json::Value v = json::Value::object();
                v.set("time", json::Value::number(sample.time));
                v.set("count", json::Value::number(sample.count));
                v.set("centroid", Vec(sample.centroid));
                v.set("p5", Vec(sample.p5));
                v.set("p95", Vec(sample.p95));
                v.set("countSeed0", json::Value::number(sample.countSeed0));
                v.set("centroidSeed0", Vec(sample.centroidSeed0));
                samples.push(std::move(v));
            }
            e.set("samples", std::move(samples));
            list.push(std::move(e));
        }
        s.set("emitters", std::move(list));
        sequences.push(std::move(s));
    }
    doc.set("sequences", std::move(sequences));
    return doc;
}

} // namespace whiteout::flakes::tools::unity_export
