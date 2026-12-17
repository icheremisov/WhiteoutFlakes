#include "unity_clips.h"
#include "unity_materials.h"
#include "unity_nodes.h"
#include "unity_report.h"
#include "unity_space.h"

#include "io/mdx_animation.h"
#include "io/mdx_eval_math.h"

#include <whiteout/models/mdx/mdx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <queue>
#include <set>
#include <tuple>

namespace whiteout::flakes::tools::unity_export {

namespace {

namespace json = ::whiteout::models::gltf::json;

using NodeFlag = mdx::Node::NodeFlag;

constexpr u32 kDontInherit = static_cast<u32>(NodeFlag::DontInheritTranslation) |
                             static_cast<u32>(NodeFlag::DontInheritScaling) |
                             static_cast<u32>(NodeFlag::DontInheritRotation);
/// The playing sequence's clock; a global sequence's is its index.
constexpr i32 kSequenceClock = -1;
constexpr i32 kNoClock = -2;
/// A zero-length clip still needs a length Unity accepts: one 60 Hz frame.
constexpr f32 kZeroLength = 1.0f / 60.0f;
constexpr f64 kPi = 3.14159265358979323846;
/// Unity's constant tangent: the key's value holds until the next key.
constexpr f32 kStep = std::numeric_limits<f32>::infinity();

/// The clip being baked, in track time.
struct ClipWindow {
    i32 clock = kSequenceClock;
    SeqWindow window{0, 0};
    /// A zero-length clip: one key, sampled where the renderer samples it.
    bool zero = false;
    io::TrackTime zeroAt;
};

template <typename T>
i32 ClockOf(const mdx::Track<T>* track, const std::vector<u32>& globalSequences) {
    if (!track || !track->isUsed || track->keyCount == 0)
        return kNoClock;
    return track->globalSequenceId < globalSequences.size() ? static_cast<i32>(track->globalSequenceId)
                                                            : kSequenceClock;
}

template <typename T>
void AddKeyTimes(const mdx::Track<T>* track, SeqWindow w, std::set<i32>& out) {
    if (!track || !track->isUsed)
        return;
    for (const u32 stored : track->timestamps) {
        const i32 ms = mdx::keyTime(stored);
        if (ms > w.startMs && ms < w.endMs)
            out.insert(ms);
    }
}

/// Where a reduction may put keys, as offsets from the clip's start: the 1 / Hz
/// grid, the edges and the source keys. The edges and source keys are pinned:
/// a source key is where the curve may turn a corner, and the error that thinning
/// one away costs a rotation lands on every child's position.
struct KeyPlan {
    std::vector<usize> offsets;
    std::vector<bool> pinned;
};

KeyPlan PlanKeys(SeqWindow w, f32 hz, const std::set<i32>& keyTimes) {
    std::set<i32> ms{w.startMs, w.endMs};
    if (hz > 0)
        for (i64 n = 1;; ++n) {
            const i32 t = w.startMs + static_cast<i32>(std::llround(static_cast<f64>(n) * 1000.0 / hz));
            if (t >= w.endMs)
                break;
            ms.insert(t);
        }
    ms.insert(keyTimes.begin(), keyTimes.end());
    KeyPlan plan;
    for (const i32 t : ms) {
        plan.offsets.push_back(static_cast<usize>(t - w.startMs));
        plan.pinned.push_back(t == w.startMs || t == w.endMs || keyTimes.count(t) != 0);
    }
    return plan;
}

/// A channel group sampled at every millisecond of the clip.
template <usize N>
using Dense = std::vector<std::array<f32, N>>;

/// Unity's curve through keys at samples a and b, with linear tangents.
template <usize N>
struct LinearSpan {
    const Dense<N>& dense;
    std::array<f64, N> operator()(usize a, usize b, usize k) const {
        const f64 s = static_cast<f64>(k - a) / static_cast<f64>(b - a);
        std::array<f64, N> v;
        for (usize c = 0; c < N; ++c)
            v[c] = dense[a][c] + (static_cast<f64>(dense[b][c]) - dense[a][c]) * s;
        return v;
    }
};

/// Unity's curve through keys at samples a and b, with each key's slopes taken
/// from the samples on its side (second order), so a smooth stretch takes few
/// keys and a corner at a key stays sharp. A step (`steps[b]`, b = a + 1) holds
/// a's value, as the renderer does until b, and no slope reaches across one.
template <usize N>
struct SmoothSpan {
    const Dense<N>& dense;
    const std::vector<bool>& steps;
    bool Steps(usize k) const {
        return k < steps.size() && steps[k];
    }
    std::optional<f64> After(usize k, usize c) const {
        if (k + 2 < dense.size() && !Steps(k + 1) && !Steps(k + 2))
            return (-3.0 * dense[k][c] + 4.0 * dense[k + 1][c] - dense[k + 2][c]) / 0.002;
        if (k + 1 < dense.size() && !Steps(k + 1))
            return (static_cast<f64>(dense[k + 1][c]) - dense[k][c]) / 0.001;
        return std::nullopt;
    }
    std::optional<f64> Before(usize k, usize c) const {
        if (k >= 2 && !Steps(k) && !Steps(k - 1))
            return (3.0 * dense[k][c] - 4.0 * dense[k - 1][c] + dense[k - 2][c]) / 0.002;
        if (k >= 1 && !Steps(k))
            return (static_cast<f64>(dense[k][c]) - dense[k - 1][c]) / 0.001;
        return std::nullopt;
    }
    f64 Out(usize k, usize c) const {
        return After(k, c).value_or(Before(k, c).value_or(0.0));
    }
    f64 In(usize k, usize c) const {
        return Before(k, c).value_or(After(k, c).value_or(0.0));
    }
    std::array<f64, N> operator()(usize a, usize b, usize k) const {
        if (b == a + 1 && Steps(b)) {
            std::array<f64, N> held;
            for (usize c = 0; c < N; ++c)
                held[c] = dense[a][c];
            return held;
        }
        const f64 dt = static_cast<f64>(b - a) / 1000.0;
        const f64 s = static_cast<f64>(k - a) / static_cast<f64>(b - a);
        const f64 s2 = s * s, s3 = s2 * s;
        const f64 h00 = 2 * s3 - 3 * s2 + 1, h10 = s3 - 2 * s2 + s, h01 = -2 * s3 + 3 * s2, h11 = s3 - s2;
        std::array<f64, N> v;
        for (usize c = 0; c < N; ++c)
            v[c] = h00 * dense[a][c] + h10 * dt * Out(a, c) + h01 * dense[b][c] + h11 * dt * In(b, c);
        return v;
    }
};

/// How far the curve between keys @p a and @p b strays from the samples between
/// them, as @p error measures it.
template <usize N, typename Error, typename Span>
f64 SpanError(const Dense<N>& dense, usize a, usize b, const Error& error, const Span& span,
              usize* worst = nullptr) {
    f64 most = 0;
    for (usize k = a + 1; k < b; ++k) {
        const f64 e = error(span(a, b, k), dense[k]);
        if (e > most) {
            most = e;
            if (worst)
                *worst = k;
        }
    }
    return most;
}

/// The keys left of @p plan: from the pinned ones, every span that strays past
/// @p tolerance is split at the grid point nearest its worst sample (the sample
/// itself when the span holds none), then unpinned keys go, the cheapest first,
/// while every span stays within it. A group that never moves is one key.
template <usize N, typename Error, typename Span>
std::vector<usize> Reduce(const Dense<N>& dense, const KeyPlan& plan, const Error& error, const Span& span,
                          f64 tolerance) {
    std::array<f64, N> first;
    for (usize c = 0; c < N; ++c)
        first[c] = dense[0][c];
    bool flat = true;
    for (usize k = 1; flat && k < dense.size(); ++k)
        flat = error(first, dense[k]) <= tolerance;
    if (flat)
        return {0};

    const std::vector<usize>& grid = plan.offsets;
    std::vector<usize> anchors;
    for (usize c = 0; c < grid.size(); ++c)
        if (plan.pinned[c])
            anchors.push_back(grid[c]);
    std::vector<usize> keys;
    std::vector<bool> pinned;
    for (usize c = 0; c + 1 < anchors.size(); ++c) {
        std::vector<std::pair<usize, usize>> spans{{anchors[c], anchors[c + 1]}};
        std::vector<usize> inserted;
        while (!spans.empty()) {
            const auto [a, b] = spans.back();
            spans.pop_back();
            usize worst = a;
            if (SpanError(dense, a, b, error, span, &worst) <= tolerance)
                continue;
            usize split = worst;
            const auto lo = std::upper_bound(grid.begin(), grid.end(), a);
            const auto hi = std::lower_bound(grid.begin(), grid.end(), b);
            if (lo < hi) {
                const auto at = std::lower_bound(lo, hi, worst);
                if (at == hi)
                    split = *(at - 1);
                else if (at == lo)
                    split = *at;
                else
                    split = worst - *(at - 1) <= *at - worst ? *(at - 1) : *at;
            }
            inserted.push_back(split);
            spans.push_back({a, split});
            spans.push_back({split, b});
        }
        std::sort(inserted.begin(), inserted.end());
        keys.push_back(anchors[c]);
        pinned.push_back(true);
        keys.insert(keys.end(), inserted.begin(), inserted.end());
        pinned.insert(pinned.end(), inserted.size(), false);
    }
    keys.push_back(anchors.back());
    pinned.push_back(true);

    // Thinning over a linked list, the key whose removal costs least going first.
    const usize n = keys.size();
    std::vector<usize> prev(n), next(n), version(n, 0);
    std::vector<bool> alive(n, true);
    for (usize i = 0; i < n; ++i) {
        prev[i] = i - 1;
        next[i] = i + 1;
    }
    using Entry = std::tuple<f64, usize, usize>; // cost, key, version
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> queue;
    const auto push = [&](usize i) {
        if (pinned[i])
            return;
        queue.push({SpanError(dense, keys[prev[i]], keys[next[i]], error, span), i, ++version[i]});
    };
    for (usize i = 0; i < n; ++i)
        push(i);
    while (!queue.empty()) {
        const auto [cost, i, v] = queue.top();
        queue.pop();
        if (!alive[i] || v != version[i])
            continue;
        if (cost > tolerance)
            break;
        alive[i] = false;
        next[prev[i]] = next[i];
        prev[next[i]] = prev[i];
        push(prev[i]);
        push(next[i]);
    }
    std::vector<usize> kept;
    for (usize i = 0; i < n; ++i)
        if (alive[i])
            kept.push_back(keys[i]);
    return kept;
}

f32 KeySeconds(usize offset) {
    return static_cast<f32>(offset) / 1000.0f;
}

/// Linear tangents through the samples @p keys picks: the slope of each side's span.
template <usize N>
std::array<UnityCurve, N> LinearCurves(const Dense<N>& dense, const std::vector<usize>& keys) {
    std::array<UnityCurve, N> curves;
    for (usize c = 0; c < N; ++c) {
        for (usize k = 0; k < keys.size(); ++k)
            curves[c].push_back({KeySeconds(keys[k]), dense[keys[k]][c], 0.0f, 0.0f});
        for (usize k = 0; k + 1 < keys.size(); ++k) {
            UnityKey& a = curves[c][k];
            UnityKey& b = curves[c][k + 1];
            const f32 slope = (b.value - a.value) / (b.time - a.time);
            a.outSlope = slope;
            b.inSlope = slope;
        }
        if (keys.size() > 1) {
            curves[c].front().inSlope = curves[c].front().outSlope;
            curves[c].back().outSlope = curves[c].back().inSlope;
        }
    }
    return curves;
}

/// The keys @p keys picks with the slopes SmoothSpan measured them with, a step
/// as constant tangents.
template <usize N>
std::array<UnityCurve, N> SmoothCurves(const SmoothSpan<N>& span, const std::vector<usize>& keys) {
    std::array<UnityCurve, N> curves;
    for (usize c = 0; c < N; ++c)
        for (const usize k : keys) {
            const bool single = keys.size() == 1;
            const f32 in = single ? 0.0f : span.Steps(k) ? kStep : static_cast<f32>(span.In(k, c));
            const f32 out = single ? 0.0f : span.Steps(k + 1) ? kStep : static_cast<f32>(span.Out(k, c));
            curves[c].push_back({KeySeconds(k), span.dense[k][c], in, out});
        }
    return curves;
}

template <usize N>
std::array<UnityCurve, N> Constant(const std::array<f32, N>& v) {
    std::array<UnityCurve, N> curves;
    for (usize c = 0; c < N; ++c)
        curves[c].push_back({0.0f, v[c], 0.0f, 0.0f});
    return curves;
}

std::array<f32, 3> Arr(const Vector3f& v) {
    return {v.x, v.y, v.z};
}
std::array<f32, 4> Arr(const Quaternion& q) {
    return {q.x, q.y, q.z, q.w};
}

/// Each sample's sign follows the one before: q and -q are one rotation, and
/// the curves interpolate components.
void AlignSigns(Dense<4>& dense) {
    for (usize k = 1; k < dense.size(); ++k) {
        const auto& p = dense[k - 1];
        auto& q = dense[k];
        if (p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3] < 0)
            for (f32& c : q)
                c = -c;
    }
}

/// The angle in degrees between the normalized curve value @p got and the sample @p want.
f64 RotationError(const std::array<f64, 4>& got, const std::array<f32, 4>& want) {
    f64 gn = 0, wn = 0, dot = 0;
    for (usize c = 0; c < 4; ++c) {
        gn += got[c] * got[c];
        wn += static_cast<f64>(want[c]) * want[c];
        dot += got[c] * want[c];
    }
    if (gn <= 0 || wn <= 0)
        return 180.0;
    const f64 d = std::min(1.0, std::abs(dot) / std::sqrt(gn * wn));
    return 2.0 * std::acos(d) * 180.0 / kPi;
}

/// Positions and scales, held to 1e-6 relative: a tenth of what the node's
/// world may be off by, the rest left to its rotation and to float.
f64 VectorError(const std::array<f64, 3>& got, const std::array<f32, 3>& want) {
    f64 most = 0;
    for (usize c = 0; c < 3; ++c)
        most = std::max(most, std::abs(got[c] - want[c]) / std::max(1.0, std::abs(static_cast<f64>(want[c]))));
    return most;
}
constexpr f64 kVectorTolerance = 1e-6;

/// The thinning budget: the option's, and no more than turns a descendant
/// @p lever metres off by 1e-5 max(1, lever), so the node's error never moves a
/// child past the position tolerance; less 2% for the float evaluation Unity
/// does on what is measured here in double.
f64 RotationBudget(const UnityExportOptions& options, f64 lever) {
    f64 deg = std::max(0.0, static_cast<f64>(options.rotationToleranceDeg));
    if (lever > 0)
        deg = std::min(deg, 1e-5 * std::max(1.0, lever) / lever * 180.0 / kPi);
    return deg * 0.98;
}

std::array<UnityCurve, 4> ReduceRotation(Dense<4>& dense, const KeyPlan& plan, const UnityExportOptions& options,
                                         f64 lever) {
    AlignSigns(dense);
    return LinearCurves<4>(
        dense, Reduce<4>(dense, plan, RotationError, LinearSpan<4>{dense}, RotationBudget(options, lever)));
}

/// Where the samples step: a millisecond that changes the group past the
/// tolerance and over four times what either neighbour does, as when the world
/// snaps onto a track's first key. `steps[k]` is the step from k - 1 to k.
std::vector<bool> FindSteps(const Dense<3>& dense) {
    const auto change = [&](usize k) {
        return VectorError({dense[k - 1][0], dense[k - 1][1], dense[k - 1][2]}, dense[k]);
    };
    std::vector<bool> steps(dense.size(), false);
    for (usize k = 1; k < dense.size(); ++k) {
        const f64 jump = change(k);
        if (jump <= kVectorTolerance)
            continue;
        f64 around = 0;
        if (k >= 2)
            around = std::max(around, change(k - 1));
        if (k + 1 < dense.size())
            around = std::max(around, change(k + 1));
        steps[k] = jump > 4.0 * around;
    }
    return steps;
}

std::array<UnityCurve, 3> ReduceVector(const Dense<3>& dense, const KeyPlan& plan) {
    // A step keeps both its samples, so no span reaches across it.
    const std::vector<bool> steps = FindSteps(dense);
    std::map<usize, bool> keys;
    for (usize i = 0; i < plan.offsets.size(); ++i)
        keys[plan.offsets[i]] = plan.pinned[i];
    for (usize k = 1; k < steps.size(); ++k)
        if (steps[k])
            keys[k - 1] = keys[k] = true;
    KeyPlan stepped;
    for (const auto& [offset, pinned] : keys) {
        stepped.offsets.push_back(offset);
        stepped.pinned.push_back(pinned);
    }
    const SmoothSpan<3> span{dense, steps};
    return SmoothCurves<3>(span, Reduce<3>(dense, stepped, VectorError, span, kVectorTolerance));
}

/// The most a vector track plays, by @p measure: a Hermite span strays at most
/// 4/27 (|out| + |in|) past its keys and a Bezier one stays within its control
/// points, so a key's value plus both its tangents bounds either.
template <typename Measure>
f64 TrackBound(const mdx::Track<Vector3f>* track, Vector3f def, const Measure& measure) {
    f64 most = measure(def);
    if (!track || !track->isUsed)
        return most;
    if (mdx::isSmoothInterpolation(track->interpolationType))
        for (const auto& k : track->tangentKeys())
            most = std::max(most, measure(k.value) + measure(k.inTan) + measure(k.outTan));
    else
        for (const Vector3f& v : track->keys())
            most = std::max(most, measure(v));
    return most;
}

f64 Length(Vector3f v) {
    return std::sqrt(static_cast<f64>(v.x) * v.x + static_cast<f64>(v.y) * v.y + static_cast<f64>(v.z) * v.z);
}
f64 Largest(Vector3f v) {
    return std::max({std::abs(static_cast<f64>(v.x)), std::abs(static_cast<f64>(v.y)),
                     std::abs(static_cast<f64>(v.z))});
}

const char* const kPositionProps[3] = {"localPosition.x", "localPosition.y", "localPosition.z"};
const char* const kRotationProps[4] = {"localRotation.x", "localRotation.y", "localRotation.z", "localRotation.w"};
const char* const kScaleProps[3] = {"localScale.x", "localScale.y", "localScale.z"};

/// Bakes every node of one model into clips.
class ClipBaker {
public:
    ClipBaker(const mdx::Model& model, const UnityNodeTable& table, const UnitySpace& space,
              const UnityExportOptions& options)
        : model_(model), table_(table), space_(space), options_(options) {
        hierarchy_.Build(model);
        const auto& hnodes = hierarchy_.Nodes();
        index_.resize(table.nodes.size(), -1);
        diClock_.resize(table.nodes.size(), kNoClock);
        mixed_.resize(table.nodes.size(), false);
        resampled_.resize(table.nodes.size(), false);
        for (usize i = 0; i < table.nodes.size(); ++i)
            index_[i] = hierarchy_.ObjectIdToNodeIndex(static_cast<i32>(table.nodes[i].objectId));
        for (usize i = 0; i < table.nodes.size(); ++i) {
            if (index_[i] < 0)
                continue;
            // Resampled from the world: a DontInherit node, and one whose parent the
            // table left out, so its Unity parent is not its WC3 one.
            const io::HierarchyNode& own = hnodes[static_cast<usize>(index_[i])];
            const i32 tableParent = table.nodes[i].parent;
            const i32 unityParent = tableParent >= 0 ? index_[static_cast<usize>(tableParent)] : -1;
            resampled_[i] = (own.flags & kDontInherit) != 0 || unityParent != own.parentIdx;
            if (!resampled_[i])
                continue;
            // The clocks the node's world runs on: its own tracks' and its ancestors'.
            std::set<i32> clocks;
            for (i32 h = index_[i]; h >= 0; h = hnodes[static_cast<usize>(h)].parentIdx) {
                const io::HierarchyNode& n = hnodes[static_cast<usize>(h)];
                for (const i32 c : {ClockOf(n.translation, model.globalSequences),
                                    ClockOf(n.rotation, model.globalSequences),
                                    ClockOf(n.scaling, model.globalSequences)})
                    if (c != kNoClock)
                        clocks.insert(c);
            }
            if (clocks.size() == 1 && *clocks.begin() != kSequenceClock) {
                diClock_[i] = *clocks.begin();
            } else {
                diClock_[i] = kSequenceClock;
                mixed_[i] = clocks.size() > 1;
            }
        }
        BoundLevers();
    }

    bool Mixed(usize node) const {
        return mixed_[node];
    }
    f32 Shear(usize node) const {
        return shear_.count(node) ? shear_.at(node) : 0.0f;
    }

    std::vector<NodeCurves> Bake(const ClipWindow& clip) {
        std::vector<std::optional<NodeCurves>> baked(table_.nodes.size());
        std::vector<usize> resampled;
        const auto& hnodes = hierarchy_.Nodes();
        for (usize i = 0; i < table_.nodes.size(); ++i) {
            if (index_[i] < 0)
                continue;
            const io::HierarchyNode& n = hnodes[static_cast<usize>(index_[i])];
            if (resampled_[i]) {
                if (diClock_[i] == clip.clock)
                    resampled.push_back(i);
                continue;
            }
            NodeCurves curves;
            curves.node = static_cast<u32>(i);
            const Vector3f offset = n.parentIdx >= 0
                                        ? n.pivot - hnodes[static_cast<usize>(n.parentIdx)].pivot
                                        : n.pivot;
            if (ClockOf(n.translation, model_.globalSequences) == clip.clock)
                curves.t = BakeVec3(*n.translation, clip, Vector3f{0, 0, 0}, [&](Vector3f v) {
                    return ToUnityPosition(space_, offset + v);
                });
            if (ClockOf(n.scaling, model_.globalSequences) == clip.clock)
                curves.s = BakeVec3(*n.scaling, clip, Vector3f{1, 1, 1}, [](Vector3f v) { return ToUnityScale(v); });
            if (ClockOf(n.rotation, model_.globalSequences) == clip.clock)
                curves.r = clip.zero ? Constant<4>(Arr(ToUnityRotation(io::EvaluateTrackQuat(
                                           *n.rotation, clip.zeroAt.time, clip.zeroAt.start, clip.zeroAt.end,
                                           Quaternion{0, 0, 0, 1}))))
                                     : BakeRotation(*n.rotation, clip.window, options_, lever_[i]);
            if (!curves.t[0].empty() || !curves.r[0].empty() || !curves.s[0].empty())
                baked[i] = std::move(curves);
        }
        if (!resampled.empty())
            Resample(clip, resampled, baked);
        std::vector<NodeCurves> out;
        for (auto& b : baked)
            if (b)
                out.push_back(std::move(*b));
        return out;
    }

private:
    template <typename Map>
    std::array<UnityCurve, 3> BakeVec3(const mdx::Track<Vector3f>& track, const ClipWindow& clip, Vector3f def,
                                       const Map& map) {
        if (clip.zero)
            return Constant<3>(
                Arr(map(io::EvaluateTrackVec3(track, clip.zeroAt.time, clip.zeroAt.start, clip.zeroAt.end, def))));
        return BakeVector(track, clip.window, def, map);
    }

    /// The renderer's world at @p ms of a clip on @p clock.
    void EvaluateClock(i32 clock, SeqWindow window, i32 ms, std::vector<Matrix44f>& bones,
                       std::vector<Matrix44f>& all) {
        if (clock == kSequenceClock)
            // A chain that mixes the sequence's clock with a global one holds the latter at 0.
            hierarchy_.Evaluate(ms, window.startMs, window.endMs, model_.globalSequences, bones, all, nullptr, 0);
        else
            hierarchy_.Evaluate(0, 0, 0, model_.globalSequences, bones, all, nullptr, ms, false, {}, {}, true);
    }

    /// A resampled node's Unity local: what is left of its world once the Unity
    /// parent's is taken off.
    UnityTrs ResampledLocal(usize node, const std::vector<Matrix44f>& all) const {
        const auto& hnodes = hierarchy_.Nodes();
        const usize h = static_cast<usize>(index_[node]);
        Matrix44f local = io::FrameFromSkin(all[h], hnodes[h].pivot);
        if (const i32 tp = table_.nodes[node].parent; tp >= 0 && index_[static_cast<usize>(tp)] >= 0) {
            const usize p = static_cast<usize>(index_[static_cast<usize>(tp)]);
            local = local * Matrix44f::inverse(io::FrameFromSkin(all[p], hnodes[p].pivot));
        }
        return DecomposeToUnity(space_, local);
    }

    /// lever_[i]: how far, in Unity metres, any descendant of node i sits from it,
    /// so the rotation budget keeps them in place. A rotation off by θ moves a
    /// descendant by at most θ |ancestors' linear| s_i E_i, where s is a node's
    /// largest scale and E_i = max over children c of (|t_c| + s_c E_c), |t_c| the
    /// most the child's local position reaches: its bind plus its translation
    /// track's bound, or for a resampled child the most sampled over its clips.
    void BoundLevers() {
        const usize count = table_.nodes.size();
        const auto& hnodes = hierarchy_.Nodes();
        std::vector<f64> reach(count), scale(count);
        for (usize i = 0; i < count; ++i) {
            reach[i] = Length(table_.nodes[i].bindT);
            scale[i] = Largest(table_.nodes[i].bindS);
            if (index_[i] < 0 || resampled_[i])
                continue;
            const io::HierarchyNode& n = hnodes[static_cast<usize>(index_[i])];
            reach[i] += space_.unitScale * TrackBound(n.translation, Vector3f{0, 0, 0}, Length);
            scale[i] = TrackBound(n.scaling, Vector3f{1, 1, 1}, Largest);
        }
        BoundResampled(reach, scale);

        const auto parentOf = [&](i32 node) { return table_.nodes[static_cast<usize>(node)].parent; };
        std::vector<usize> depth(count, 0), order(count);
        for (usize i = 0; i < count; ++i) {
            for (i32 p = table_.nodes[i].parent; p >= 0 && depth[i] < count; p = parentOf(p))
                ++depth[i];
            order[i] = i;
        }
        std::sort(order.begin(), order.end(), [&](usize a, usize b) { return depth[a] > depth[b]; });
        std::vector<f64> below(count, 0.0); // E_i
        for (const usize c : order)
            if (const i32 p = table_.nodes[c].parent; p >= 0)
                below[static_cast<usize>(p)] = std::max(below[static_cast<usize>(p)], reach[c] + scale[c] * below[c]);
        lever_.assign(count, 0.0);
        for (usize i = 0; i < count; ++i) {
            f64 linear = scale[i];
            for (i32 p = table_.nodes[i].parent, n = 0; p >= 0 && n < static_cast<i32>(count); p = parentOf(p), ++n)
                linear *= scale[static_cast<usize>(p)];
            lever_[i] = linear * below[i];
        }
    }

    /// Raises @p reach and @p scale of each resampled node to the most its local
    /// takes at any millisecond of the clips it is baked in.
    void BoundResampled(std::vector<f64>& reach, std::vector<f64>& scale) {
        std::set<i32> clocks;
        for (usize i = 0; i < table_.nodes.size(); ++i)
            if (resampled_[i] && index_[i] >= 0) {
                clocks.insert(diClock_[i]);
                reach[i] = 0;
                scale[i] = 0;
            }
        std::vector<Matrix44f> bones, all;
        const auto sample = [&](i32 clock, SeqWindow window) {
            for (i32 ms = window.startMs; ms <= std::max(window.startMs, window.endMs); ++ms) {
                EvaluateClock(clock, window, ms, bones, all);
                for (usize i = 0; i < table_.nodes.size(); ++i)
                    if (resampled_[i] && index_[i] >= 0 && diClock_[i] == clock) {
                        const UnityTrs trs = ResampledLocal(i, all);
                        reach[i] = std::max(reach[i], Length(trs.t));
                        scale[i] = std::max(scale[i], Largest(trs.s));
                    }
            }
        };
        if (clocks.count(kSequenceClock))
            for (const mdx::Sequence& seq : model_.sequences) {
                const i32 start = static_cast<i32>(seq.intervalStart), end = static_cast<i32>(seq.intervalEnd);
                sample(kSequenceClock, {start, std::max(start, end)});
            }
        for (u32 k = 0; k < model_.globalSequences.size(); ++k)
            if (clocks.count(static_cast<i32>(k)))
                sample(static_cast<i32>(k), {0, static_cast<i32>(model_.globalSequences[k])});
    }

    /// The nodes @p nodes, from the renderer's world matrices: Unity has no
    /// DontInherit, so their local is what is left of the world once the Unity
    /// parent's is taken off.
    void Resample(const ClipWindow& clip, const std::vector<usize>& nodes,
                  std::vector<std::optional<NodeCurves>>& baked) {
        const auto& hnodes = hierarchy_.Nodes();
        const usize count = clip.zero ? 1 : static_cast<usize>(clip.window.endMs - clip.window.startMs) + 1;
        std::vector<Dense<3>> t(nodes.size(), Dense<3>(count));
        std::vector<Dense<4>> r(nodes.size(), Dense<4>(count));
        std::vector<Dense<3>> s(nodes.size(), Dense<3>(count));
        std::vector<Matrix44f> bones, all;
        for (usize k = 0; k < count; ++k) {
            EvaluateClock(clip.clock, clip.window, clip.window.startMs + static_cast<i32>(k), bones, all);
            for (usize j = 0; j < nodes.size(); ++j) {
                const UnityTrs trs = ResampledLocal(nodes[j], all);
                t[j][k] = Arr(trs.t);
                r[j][k] = Arr(trs.r);
                s[j][k] = Arr(trs.s);
                f32& shear = shear_[nodes[j]];
                shear = std::max(shear, trs.shear);
            }
        }
        const i32 end = clip.zero ? clip.window.startMs : clip.window.endMs;
        for (usize j = 0; j < nodes.size(); ++j) {
            NodeCurves curves;
            curves.node = static_cast<u32>(nodes[j]);
            if (clip.zero) {
                curves.t = Constant<3>(t[j][0]);
                curves.r = Constant<4>(r[j][0]);
                curves.s = Constant<3>(s[j][0]);
            } else {
                std::set<i32> keyTimes;
                const SeqWindow w{clip.window.startMs, end};
                for (i32 h = index_[nodes[j]]; h >= 0; h = hnodes[static_cast<usize>(h)].parentIdx) {
                    const io::HierarchyNode& n = hnodes[static_cast<usize>(h)];
                    AddKeyTimes(n.translation, w, keyTimes);
                    AddKeyTimes(n.rotation, w, keyTimes);
                    AddKeyTimes(n.scaling, w, keyTimes);
                }
                const KeyPlan plan = PlanKeys(w, options_.rotationSampleHz, keyTimes);
                curves.t = ReduceVector(t[j], plan);
                curves.r = ReduceRotation(r[j], plan, options_, lever_[nodes[j]]);
                curves.s = ReduceVector(s[j], plan);
            }
            baked[nodes[j]] = std::move(curves);
        }
    }

    const mdx::Model& model_;
    const UnityNodeTable& table_;
    const UnitySpace& space_;
    const UnityExportOptions& options_;
    io::MdxHierarchy hierarchy_;
    /// Per table node: its hierarchy index, and for a resampled one the clock it is baked on.
    std::vector<i32> index_;
    std::vector<i32> diClock_;
    std::vector<bool> mixed_;
    std::vector<bool> resampled_;
    std::vector<f64> lever_;
    std::map<usize, f32> shear_;
};

void ReportShear(const ClipBaker& baker, const UnityNodeTable& table, UnityReport& report) {
    for (usize i = 0; i < table.nodes.size(); ++i) {
        const f32 shear = baker.Shear(i);
        if (shear > 1e-4f) {
            char text[160];
            std::snprintf(text, sizeof text,
                          "resampled local is sheared (up to %.2g); a Unity TRS drops the shear", shear);
            report.Add("node", table.nodes[i].name, text);
        }
    }
}

MaterialClip MaterialFor(const ClipWindow& window, i32 globalSequence) {
    MaterialClip clip;
    clip.globalSequence = globalSequence;
    clip.window = window.window;
    clip.zero = window.zero;
    clip.zeroTime = window.zeroAt.time;
    clip.zeroStart = window.zeroAt.start;
    clip.zeroEnd = window.zeroAt.end;
    return clip;
}

json::Value CurveEntry(u32 node, const char* prop, const UnityCurve& curve) {
    json::Value entry = json::Value::object();
    entry.set("node", json::Value::number(node));
    entry.set("prop", json::Value::string(prop));
    entry.set("keys", CurveToJson(curve));
    return entry;
}

} // namespace

std::vector<UnityClip> BakeSequences(const mdx::Model& model, const UnityNodeTable& table, const UnitySpace& space,
                                     const UnityExportOptions& options, UnityReport& report) {
    ClipBaker baker(model, table, space, options);
    std::vector<UnityClip> clips;
    for (u32 q = 0; q < model.sequences.size(); ++q) {
        const ClipPick* pick = nullptr;
        for (const ClipPick& p : options.clips)
            if (p.clip == q)
                pick = &p;
        if (pick && !pick->keep)
            continue;
        const mdx::Sequence& seq = model.sequences[q];
        UnityClip clip;
        clip.name = pick && !pick->name.empty() ? pick->name : seq.name;
        clip.loop = !mdx::hasFlag(seq.flags, mdx::Sequence::Flag::NonLooping);
        clip.rarity = seq.rarity;
        clip.moveSpeed = seq.moveSpeed;
        ClipWindow window;
        window.clock = kSequenceClock;
        window.window = {static_cast<i32>(seq.intervalStart), static_cast<i32>(seq.intervalEnd)};
        window.zero = window.window.endMs <= window.window.startMs;
        if (window.zero)
            window.window.endMs = window.window.startMs;
        window.zeroAt = {window.window.startMs, window.window.startMs, window.window.endMs};
        clip.length = window.zero ? kZeroLength : static_cast<f32>(window.window.endMs - window.window.startMs) / 1000.0f;
        clip.nodes = baker.Bake(window);
        clip.materials = BakeMaterialCurves(model, MaterialFor(window, -1), options);
        clips.push_back(std::move(clip));
    }
    for (usize i = 0; i < table.nodes.size(); ++i)
        if (baker.Mixed(i))
            report.Add("node", table.nodes[i].name,
                       "world runs on more than one clock; resampled with its global sequences held at 0");
    ReportShear(baker, table, report);
    return clips;
}

std::vector<UnityClip> BakeGlobalSequences(const mdx::Model& model, const UnityNodeTable& table,
                                           const UnitySpace& space, const UnityExportOptions& options,
                                           UnityReport& report) {
    ClipBaker baker(model, table, space, options);
    std::vector<UnityClip> clips;
    for (u32 k = 0; k < model.globalSequences.size(); ++k) {
        UnityClip clip;
        clip.name = "globalSequence_" + std::to_string(k);
        clip.loop = true;
        ClipWindow window;
        window.clock = static_cast<i32>(k);
        window.window = {0, static_cast<i32>(model.globalSequences[k])};
        window.zero = model.globalSequences[k] == 0;
        // Where the renderer samples a loop of length 0.
        window.zeroAt = io::GlobalSequenceTime(k, model.globalSequences, 0, 0, 0, 0);
        clip.length = window.zero ? kZeroLength : static_cast<f32>(model.globalSequences[k]) / 1000.0f;
        clip.nodes = baker.Bake(window);
        clip.materials = BakeMaterialCurves(model, MaterialFor(window, static_cast<i32>(k)), options);
        clips.push_back(std::move(clip));
    }
    ReportShear(baker, table, report);
    return clips;
}

namespace {

template <typename Map>
std::array<UnityCurve, 4> BakeQuaternionMapped(const mdx::Track<Quaternion>& track, SeqWindow window,
                                               const UnityExportOptions& options, f64 lever, const Map& map) {
    const Quaternion identity{0, 0, 0, 1};
    if (window.endMs <= window.startMs)
        return Constant<4>(
            Arr(map(io::EvaluateTrackQuat(track, window.startMs, window.startMs, window.endMs, identity))));
    Dense<4> dense(static_cast<usize>(window.endMs - window.startMs) + 1);
    for (usize k = 0; k < dense.size(); ++k)
        dense[k] = Arr(map(io::EvaluateTrackQuat(track, window.startMs + static_cast<i32>(k), window.startMs,
                                                 window.endMs, identity)));
    std::set<i32> keyTimes;
    AddKeyTimes(&track, window, keyTimes);
    return ReduceRotation(dense, PlanKeys(window, options.rotationSampleHz, keyTimes), options, lever);
}

} // namespace

std::array<UnityCurve, 4> BakeRotation(const mdx::Track<Quaternion>& track, SeqWindow window,
                                       const UnityExportOptions& options, f64 lever) {
    return BakeQuaternionMapped(track, window, options, lever, [](const Quaternion& q) { return ToUnityRotation(q); });
}

std::array<UnityCurve, 4> BakeQuaternion(const mdx::Track<Quaternion>& track, SeqWindow window,
                                         const UnityExportOptions& options) {
    return BakeQuaternionMapped(track, window, options, 0, [](const Quaternion& q) { return q; });
}

json::Value ClipToJson(const UnityClip& clip) {
    json::Value out = json::Value::object();
    out.set("name", json::Value::string(clip.name));
    out.set("length", json::Value::number(clip.length));
    out.set("loop", json::Value::boolean(clip.loop));
    out.set("rarity", json::Value::number(clip.rarity));
    out.set("moveSpeed", json::Value::number(clip.moveSpeed));
    json::Value curves = json::Value::array();
    for (const NodeCurves& n : clip.nodes) {
        for (usize c = 0; c < 3; ++c)
            if (!n.t[c].empty())
                curves.push(CurveEntry(n.node, kPositionProps[c], n.t[c]));
        for (usize c = 0; c < 4; ++c)
            if (!n.r[c].empty())
                curves.push(CurveEntry(n.node, kRotationProps[c], n.r[c]));
        for (usize c = 0; c < 3; ++c)
            if (!n.s[c].empty())
                curves.push(CurveEntry(n.node, kScaleProps[c], n.s[c]));
    }
    out.set("curves", std::move(curves));
    out.set("materialCurves", clip.materials.isArray() ? clip.materials : json::Value::array());
    return out;
}

} // namespace whiteout::flakes::tools::unity_export
