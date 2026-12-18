#include "unity_particle_sim.h"
#include "unity_report.h"

#include "io/mdx_model_adapter.h"
#include "renderer/particle/base/particle2_emitter.h"
#include "renderer/particle/base/particle_squirt.h"
#include "renderer/particle/base/rnd_seed.h"
#include "renderer/particle/emitter_factory.h"
#include "renderer/particle/output/particle_geometry.h"
#include "renderer/particle/particle_adapters.h"
#include "renderer/particle/particle_service.h"
#include "whiteout/flakes/pose_request.h"

#include <whiteout/models/mdx/mdx.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <memory>
#include <set>

namespace whiteout::flakes::tools::unity_export {

namespace {

namespace json = ::whiteout::models::gltf::json;
namespace particle = ::whiteout::flakes::renderer::particle;

constexpr u32 kSeedBase = 0x1234567u;
constexpr u32 kParticleWarning = 1000;
constexpr u32 kSystemWarning = 8;

/// One seed's run of a clip: every emitter in one service, as a model's are.
struct SeedRun {
    particle::ParticleService service;
    std::vector<particle::Emitter2*> emitters;
    std::vector<particle::SquirtEdgeState> edges;
};

f32 Percentile(std::vector<f32>& values, f32 q) {
    const usize at = static_cast<usize>(std::lround(q * static_cast<f32>(values.size() - 1)));
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(at), values.end());
    return values[at];
}

/// The particles of emitter @p i over @p runs at @p time.
ReferenceSample Sample(const std::vector<std::unique_ptr<SeedRun>>& runs, usize i, f32 time, const UnitySpace& space) {
    ReferenceSample s;
    s.time = time;
    std::array<std::vector<f32>, 3> axes;
    Vector3f sum{0, 0, 0};
    for (const std::unique_ptr<SeedRun>& run : runs) {
        const particle::Emitter2& em = *run->emitters[i];
        const particle::ParticlePool& pool = em.Pool();
        const particle::LifetimeCurves& curves = em.Desc().curves;
        for (usize n = 0; n < pool.AliveCount(); ++n) {
            const particle::Particle2& p = pool[pool.AliveAt(n)];
            Vector3f pos, vel;
            particle::ResolveParticleWorld(em, p, pos, vel);
            const Vector3f u = ToUnityPosition(space, pos);
            sum = {sum.x + u.x, sum.y + u.y, sum.z + u.z};
            axes[0].push_back(u.x);
            axes[1].push_back(u.y);
            axes[2].push_back(u.z);
            const f32 life = em.EffectiveLifeSpan(p);
            const f32 age = life > 0.0f ? std::clamp(p.age / life, 0.0f, 1.0f) : 0.0f;
            const usize bin = std::min(static_cast<usize>(age * kReferenceAgeBins), kReferenceAgeBins - 1);
            ++s.binCount[bin];
            // `size` is the quad's half extent (particle_geometry.cpp).
            s.size[bin] += 2.0f * curves.size.Evaluate(age).x * space.unitScale;
            s.alpha[bin] += curves.alpha.Evaluate(age);
            const Vector3f c = curves.color.Evaluate(age);
            s.color[bin] = {s.color[bin].x + c.x, s.color[bin].y + c.y, s.color[bin].z + c.z};
        }
    }
    s.count = static_cast<u32>(axes[0].size());
    if (s.count == 0)
        return s;
    const f32 n = static_cast<f32>(s.count);
    s.centroid = {sum.x / n, sum.y / n, sum.z / n};
    s.p5 = {Percentile(axes[0], 0.05f), Percentile(axes[1], 0.05f), Percentile(axes[2], 0.05f)};
    s.p95 = {Percentile(axes[0], 0.95f), Percentile(axes[1], 0.95f), Percentile(axes[2], 0.95f)};
    for (usize b = 0; b < kReferenceAgeBins; ++b) {
        if (s.binCount[b] == 0)
            continue;
        const f32 k = static_cast<f32>(s.binCount[b]);
        s.size[b] /= k;
        s.alpha[b] /= k;
        s.color[b] = {s.color[b].x / k, s.color[b].y / k, s.color[b].z / k};
    }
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

// Only sources with the same draw state can share one output. A local system
// also has exactly one moving frame, unlike world-space births.
bool Compatible(const UnityEmitter& a, const UnityEmitter& b) {
    if (a.texture < 0 || a.texture != b.texture || a.replaceable != b.replaceable || a.blend != b.blend ||
        a.rows != b.rows || a.cols != b.cols || a.priorityPlane != b.priorityPlane || a.sort != b.sort ||
        a.modelSpace != b.modelSpace || !(a.headOn || a.tailOn) || !(b.headOn || b.tailOn) ||
        a.lifeSpan <= 0 || b.lifeSpan <= 0)
        return false;
    if (!a.modelSpace)
        return true;
    const auto frame = [](const UnityEmitter& e) {
        const UnityTrs& p = e.local;
        return std::array<f32, 10>{p.t.x, p.t.y, p.t.z, p.r.x, p.r.y, p.r.z, p.r.w, p.s.x, p.s.y, p.s.z};
    };
    return a.node == b.node && frame(a) == frame(b);
}

struct SpriteGroup {
    std::vector<usize> indices;
    std::vector<u32> live;
    u32 peak = 0;
    bool head = false, tail = false;
};

// The VFX Graph 17.6 particle allocator aligns small pools to four entries,
// and larger ones to a thread group. Round up once after combining streams.
u32 SharedCapacity(u32 peak) {
    const u64 need = std::max<u64>(1, (static_cast<u64>(peak) * 115 + 99) / 100);
    const u64 alignment = need <= 64 ? 4 : 64;
    return static_cast<u32>(std::min<u64>(8193, (need + alignment - 1) / alignment * alignment));
}

std::vector<SpriteGroup> SpriteGroups(const std::vector<UnityEmitter>& emitters, const ReferenceSet& ref) {
    std::vector<SpriteGroup> groups;
    for (usize i = 0; i < emitters.size(); ++i) {
        const UnityEmitter& e = emitters[i];
        std::vector<u32> counts;
        for (const auto& clip : ref.sequences) {
            if (i < clip.emitters.size()) {
                const auto& live = clip.emitters[i].aliveSeedZero;
                counts.insert(counts.end(), live.begin(), live.end());
            }
        }
        // An unsampled source cannot safely be sized by the peaks of other emitters.
        const u32 own = i < ref.peak.size() ? ref.peak[i] : 0;
        SpriteGroup* chosen = nullptr;
        u32 peak = own;
        if (own && !counts.empty()) {
            for (auto& group : groups) {
                if (!group.peak || group.live.size() != counts.size() ||
                    !Compatible(emitters[group.indices.front()], e))
                    continue;
                u32 combined = 0;
                for (usize k = 0; k < counts.size(); ++k)
                    combined = std::max(combined, counts[k] + group.live[k]);
                if (SharedCapacity(combined) <= 8192) {
                    chosen = &group;
                    peak = combined;
                    break;
                }
            }
        }
        if (!chosen) {
            chosen = &groups.emplace_back();
            chosen->live = std::move(counts);
        } else {
            for (usize k = 0; k < counts.size(); ++k)
                chosen->live[k] += counts[k];
        }
        chosen->indices.push_back(i);
        chosen->peak = peak;
        chosen->head |= e.headOn;
        chosen->tail |= e.tailOn;
    }
    return groups;
}

} // namespace

ReferenceSet SimulateReference(const io::MdxModelAdapter& adapter, const std::vector<UnityEmitter>& emitters,
                               const UnitySpace& space, u32 seeds, const UnityExportOptions& options) {
    ReferenceSet ref;
    ref.seeds = seeds;
    ref.peak.assign(emitters.size(), 0);
    if (emitters.empty() || seeds == 0)
        return ref;
    const mdx::Model& model = adapter.SourceModel();
    const std::vector<ParticleEmitterConfig> configs =
        const_cast<io::MdxModelAdapter&>(adapter).GetParticleConfigs();
    std::vector<std::shared_ptr<const particle::EmitterDesc>> descs;
    f32 longestLife = 0.0f;
    for (const ParticleEmitterConfig& cfg : configs) {
        descs.push_back(particle::DescFromWc3Config(cfg));
        longestLife = std::max(longestLife, descs.back()->lifeSpan);
    }
    const usize count = std::min(descs.size(), emitters.size());

    // The kept sequences, in `BakeSequences`' order.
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
        SequenceReference out;
        out.name = seq.name;
        out.loop = !mdx::hasFlag(seq.flags, mdx::Sequence::Flag::NonLooping) && len > 0;
        // Two loops, or the clip and its last particles held at its end.
        const i32 runMs = out.loop ? 2 * len : len + static_cast<i32>(std::lround(longestLife * 1000.0f));
        const u32 steps = static_cast<u32>((static_cast<i64>(runMs) * 60 + 999) / 1000);

        std::vector<std::unique_ptr<SeedRun>> runs;
        for (u32 k = 0; k < seeds; ++k) {
            auto run = std::make_unique<SeedRun>();
            // As the loader seeds a model's emitters, under a handle per seed.
            const u32 handle = particle::MixSeed(kSeedBase, k);
            for (usize i = 0; i < count; ++i) {
                std::unique_ptr<particle::Emitter2> em =
                    particle::EmitterFactory::Create(descs[i], {}, particle::MixSeed(handle, static_cast<u32>(i)));
                run->emitters.push_back(em.get());
                run->service.AddEmitter(handle, static_cast<i32>(i), std::move(em));
            }
            run->edges.resize(count);
            runs.push_back(std::move(run));
        }
        out.emitters.resize(count);
        for (EmitterReference& e : out.emitters) {
            e.aliveSeedZero.reserve(steps);
            e.aliveMean.reserve(steps);
            e.aliveMin.reserve(steps);
            e.aliveMax.reserve(steps);
        }

        u32 seedZeroSum = 0;
        for (u32 step = 0; step < steps; ++step) {
            // As the viewer: the clock moves before the frame evaluates, so step k
            // evaluates (k+1)·dt and t = 0 is never evaluated.
            const i32 elapsed = static_cast<i32>(std::lround((step + 1) * 1000.0 / 60.0));
            const ClipRef clip{static_cast<i32>(q), out.loop ? start + elapsed % len : start + std::min(elapsed, len)};
            PoseRequest request = PoseRequest::OneClip(clip);
            // The global sequences run on the wall clock, as the player runs them.
            request.globalTimeMs = elapsed;
            const auto states = adapter.Evaluate(request).particleStates;
            const f32 time = static_cast<f32>(step + 1) * ref.dt;
            u32 sumMax = 0, sumZero = 0;
            for (usize i = 0; i < count && i < states.size(); ++i) {
                EmitterReference& e = out.emitters[i];
                for (u32 k = 0; k < seeds; ++k) {
                    SeedRun& run = *runs[k];
                    particle::Emitter2& em = *run.emitters[i];
                    // As actor_eval.cpp drives a sprite: the state, then the squirt edge.
                    em.ApplyState(states[i]);
                    if (states[i].squirting && particle::SquirtEdge(states[i].emissionRate, run.edges[i]))
                        em.SetSquirtPending(true);
                    if (k == 0 && em.SquirtPending() && static_cast<i32>(states[i].emissionRate) >= 1)
                        e.squirtTimes.push_back(time);
                }
            }
            for (const std::unique_ptr<SeedRun>& run : runs)
                run->service.Simulate(ref.dt);
            for (usize i = 0; i < count; ++i) {
                EmitterReference& e = out.emitters[i];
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
                sumMax += static_cast<u32>(hi);
                const u32 zero = runs[0]->emitters[i]->TotalAlive();
                e.aliveSeedZero.push_back(zero);
                ref.peak[i] = std::max(ref.peak[i], zero);
                sumZero += zero;
                if (step % kReferenceSampleEvery == 0)
                    e.samples.push_back(Sample(runs, i, time, space));
            }
            out.peak = std::max(out.peak, sumMax);
            seedZeroSum = std::max(seedZeroSum, sumZero);
        }
        ref.totalPeak = std::max(ref.totalPeak, seedZeroSum);
        ref.sequences.push_back(std::move(out));
    }
    return ref;
}

void AssignTiers(std::vector<UnityEmitter>& emitters, const ReferenceSet& reference, UnityReport& report) {
    for (usize i = 0; i < emitters.size(); ++i) {
        UnityEmitter& e = emitters[i];
        const f32 need = CapacityNeed(e, i < reference.peak.size() ? reference.peak[i] : 0);
        e.tier = CapacityTier(need);
        const u32 top = std::end(kCapacityTiers)[-1];
        if (need > static_cast<f32>(top))
            report.Add("emitter", e.name,
                       "needs " + std::to_string(static_cast<u32>(std::ceil(need))) +
                           " particles, above the largest tier (" + std::to_string(top) + "); Unity drops the rest");
    }
}

void ReportBudget(const std::vector<UnityEmitter>& emitters, const ReferenceSet& reference,
                  const std::vector<u64>& textureBytes, UnityReport& report, json::Value& doc) {
    u32 outputs = 0;
    std::map<u32, u32> tiers;
    std::set<i32> textures;
    json::Value list = json::Value::array();
    for (usize i = 0; i < emitters.size(); ++i) {
        const UnityEmitter& e = emitters[i];
        const u32 own = (e.headOn ? 1u : 0u) + (e.tailOn ? 1u : 0u);
        if (e.texture >= 0)
            textures.insert(e.texture);
        json::Value entry = json::Value::object();
        entry.set("name", json::Value::string(e.name));
        entry.set("peak", json::Value::number(i < reference.peak.size() ? reference.peak[i] : 0));
        entry.set("tier", json::Value::number(e.tier));
        entry.set("outputs", json::Value::number(own));
        list.push(std::move(entry));
    }
    u64 bytes = 0;
    for (const i32 t : textures)
        if (static_cast<usize>(t) < textureBytes.size())
            bytes += textureBytes[static_cast<usize>(t)];
    const auto groups = SpriteGroups(emitters, reference);
    const u32 systems = static_cast<u32>(groups.size());
    json::Value batches = json::Value::array();
    for (const SpriteGroup& group : groups) {
        const u32 draws = static_cast<u32>(group.head) + static_cast<u32>(group.tail);
        const u32 capacity = group.indices.size() == 1 ? emitters[group.indices[0]].tier : SharedCapacity(group.peak);
        outputs += draws;
        ++tiers[capacity];
        json::Value batch = json::Value::object();
        batch.set("sources", Numbers(group.indices));
        batch.set("peak", json::Value::number(group.peak));
        batch.set("capacity", json::Value::number(capacity));
        batch.set("outputs", json::Value::number(draws));
        batches.push(std::move(batch));
    }

    json::Value tierList = json::Value::array();
    std::string tierText;
    for (const auto& [tier, n] : tiers) {
        json::Value entry = json::Value::object();
        entry.set("tier", json::Value::number(tier));
        entry.set("count", json::Value::number(n));
        tierList.push(std::move(entry));
        tierText += (tierText.empty() ? "" : ", ") + std::to_string(tier) + " x" + std::to_string(n);
    }
    json::Value warnings = json::Value::array();
    const auto warn = [&](std::string_view item, const std::string& text) {
        report.Add("budget", item, text);
        warnings.push(json::Value::string(std::string(item) + ": " + text));
    };

    json::Value budget = json::Value::object();
    budget.set("peak", json::Value::number(reference.totalPeak));
    budget.set("groups", std::move(batches));
    budget.set("systems", json::Value::number(systems));
    budget.set("outputs", json::Value::number(outputs));
    budget.set("textureBytes", json::Value::number(static_cast<f64>(bytes)));
    budget.set("tiers", std::move(tierList));
    budget.set("emitters", std::move(list));
    if (systems > 0) {
        report.Add("budget", "model",
                   "peak " + std::to_string(reference.totalPeak) + " particles, " + std::to_string(systems) +
                       (systems == 1 ? " system, " : " systems, ") + std::to_string(outputs) +
                       (outputs == 1 ? " output, tiers " : " outputs, tiers ") + tierText + ", textures " +
                       std::to_string(bytes) + " B (RGBA8, no mips or compression)");
        if (reference.totalPeak > kParticleWarning)
            warn("particles",
                 "peak " + std::to_string(reference.totalPeak) + " above " + std::to_string(kParticleWarning));
        if (systems > kSystemWarning)
            warn("systems", std::to_string(systems) + " above " + std::to_string(kSystemWarning));
    }
    budget.set("warnings", std::move(warnings));
    doc.set("budget", std::move(budget));
}

json::Value ReferenceJson(const ReferenceSet& reference, const std::vector<UnityEmitter>& emitters) {
    json::Value doc = json::Value::object();
    doc.set("seeds", json::Value::number(reference.seeds));
    doc.set("dt", json::Value::number(reference.dt));
    doc.set("sampleEvery", json::Value::number(kReferenceSampleEvery));
    doc.set("peak", json::Value::number(reference.totalPeak));
    json::Value sequences = json::Value::array();
    for (const SequenceReference& seq : reference.sequences) {
        json::Value s = json::Value::object();
        s.set("name", json::Value::string(seq.name));
        s.set("loop", json::Value::boolean(seq.loop));
        s.set("peak", json::Value::number(seq.peak));
        json::Value list = json::Value::array();
        for (usize i = 0; i < seq.emitters.size(); ++i) {
            const EmitterReference& r = seq.emitters[i];
            json::Value e = json::Value::object();
            e.set("name", json::Value::string(i < emitters.size() ? emitters[i].name : std::string()));
            e.set("peak", json::Value::number(r.peak));
            e.set("aliveMean", Numbers(r.aliveMean));
            e.set("aliveMin", Numbers(r.aliveMin));
            e.set("aliveMax", Numbers(r.aliveMax));
            e.set("squirtTimes", Numbers(r.squirtTimes));
            json::Value samples = json::Value::array();
            for (const ReferenceSample& sample : r.samples) {
                json::Value v = json::Value::object();
                v.set("time", json::Value::number(sample.time));
                v.set("count", json::Value::number(sample.count));
                v.set("centroid", Vec(sample.centroid));
                v.set("p5", Vec(sample.p5));
                v.set("p95", Vec(sample.p95));
                v.set("binCount", Numbers(sample.binCount));
                v.set("size", Numbers(sample.size));
                v.set("alpha", Numbers(sample.alpha));
                json::Value colors = json::Value::array();
                for (const Vector3f& c : sample.color)
                    colors.push(Vec(c));
                v.set("color", std::move(colors));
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
