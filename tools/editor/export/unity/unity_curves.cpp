#include "unity_curves.h"

#include "io/mdx_animation.h"
#include "io/mdx_eval_math.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace whiteout::flakes::tools::unity_export {

namespace {

using mdx::InterpolationType;

constexpr f32 kStep = std::numeric_limits<f32>::infinity();

/// A key in track units: value and slopes per second, before any map.
template <typename V>
struct RawKey {
    i32 ms;
    V value;
    V inSlope;
    V outSlope;
    bool stepIn = false;
    bool stepOut = false;
};

template <typename V>
V Lerp(const V& a, const V& b, f32 s) {
    return a * (1.0f - s) + b * s;
}

/// The derivative, per unit of the span's parameter, of the curve from key @p lo
/// to key @p hi at parameter @p s. A smooth span is restated as a Bezier, whose
/// hodograph de Casteljau splits at @p s: the tangent both halves of the cut share.
template <typename V>
V SpanDerivative(const mdx::Track<V>& track, i32 lo, i32 hi, f32 s, const V& zero) {
    const InterpolationType interp = track.interpolationType;
    if (interp == InterpolationType::Linear) {
        const auto keys = track.keys();
        if (lo >= (i32)keys.size() || hi >= (i32)keys.size())
            return zero;
        return keys[hi] - keys[lo];
    }
    const auto keys = track.tangentKeys();
    if (lo >= (i32)keys.size() || hi >= (i32)keys.size())
        return zero;
    const V& a = keys[lo].value;
    const V& b = keys[hi].value;
    const V& outA = keys[lo].outTan;
    const V& inB = keys[hi].inTan;
    // Control-point differences: a Hermite tangent is the derivative, so its
    // handle sits a third of it from the key; a Bezier tangent is the handle.
    const bool hermite = interp == InterpolationType::Hermite;
    const V d0 = hermite ? outA * (1.0f / 3.0f) : outA - a;
    const V d2 = hermite ? inB * (1.0f / 3.0f) : b - inB;
    const V d1 = hermite ? (b - a) - (outA + inB) * (1.0f / 3.0f) : inB - outA;
    return Lerp(Lerp(d0, d1, s), Lerp(d1, d2, s), s) * 3.0f;
}

/// The keys that reproduce a track over @p w at every millisecond.
///
/// Between consecutive key times the renderer plays one span of one curve,
/// its parameter linear in time, so a Unity Hermite on the span's end slopes
/// is that curve. Where the renderer jumps — onto the first key out of the
/// wrap before it, or past a key that shares its time — the last millisecond
/// before the jump holds, with a constant tangent, into the key at it.
///
/// @p evaluate is the renderer's evaluator; @p derivative(lo, hi, s) is
/// SpanDerivative. Every key's value comes from @p evaluate.
template <typename V, typename Evaluate, typename Derivative>
std::vector<RawKey<V>> BakeRaw(const std::vector<u32>& timestamps, bool hasKeys, SeqWindow w,
                               bool stepped, const V& zero, Evaluate evaluate, Derivative derivative) {
    const i32 start = w.startMs, end = w.endMs;
    const i32 count = (i32)timestamps.size();

    std::vector<i32> cuts{start};
    i32 first = 0, last = 0, inWindow = 0;
    for (i32 i = 0; hasKeys && i < count; ++i) {
        const i32 t = mdx::keyTime(timestamps[i]);
        if (t < start || t > end)
            continue;
        if (inWindow++ == 0)
            first = t;
        last = t;
        if (t > cuts.back())
            cuts.push_back(t);
    }
    if (end > cuts.back())
        cuts.push_back(end);

    // No key in the window plays the default, one key its own value: a constant.
    if (inWindow <= 1 || cuts.size() < 2)
        return {RawKey<V>{start, evaluate(start), zero, zero}};

    const i32 wrapMs = (first - last) + (end - start);
    const auto spanMs = [&](const io::KeyBracket& br) {
        return br.lo < br.hi ? mdx::keyTime(timestamps[br.hi]) - mdx::keyTime(timestamps[br.lo]) : wrapMs;
    };
    const auto bracket = [&](i32 ms) { return io::FindBracket(timestamps.data(), count, ms, start, end); };
    // The slope per second at parameter s of the span br plays.
    const auto slope = [&](const io::KeyBracket& br, f32 s) {
        const i32 ms = spanMs(br);
        return ms > 0 ? derivative(br.lo, br.hi, s) * (1000.0f / (f32)ms) : zero;
    };

    std::vector<RawKey<V>> keys{RawKey<V>{start, evaluate(start), zero, zero}};
    for (usize i = 0; i + 1 < cuts.size(); ++i) {
        const i32 a = cuts[i], b = cuts[i + 1];
        const io::KeyBracket span = bracket(a);
        const io::KeyBracket atB = bracket(b);
        const bool sameSpan = atB.lo == span.lo && atB.hi == span.hi;
        // A forward span ends on its upper key, which the next span starts from.
        const bool ontoNext = span.lo < span.hi && atB.lo == span.hi;
        if (stepped) {
            keys.back().stepOut = true;
            keys.push_back({b, evaluate(b), zero, zero, true, false});
        } else if (sameSpan || ontoNext) {
            keys.back().outSlope = slope(span, span.t);
            keys.push_back({b, evaluate(b), slope(span, sameSpan ? atB.t : 1.0f), zero});
        } else {
            keys.back().outSlope = slope(span, span.t);
            if (b - 1 > a)
                keys.push_back({b - 1, evaluate(b - 1), slope(span, bracket(b - 1).t), zero});
            keys.back().stepOut = true;
            keys.push_back({b, evaluate(b), zero, zero, true, false});
        }
    }
    keys.front().inSlope = keys.front().outSlope;
    keys.front().stepIn = keys.front().stepOut;
    keys.back().outSlope = keys.back().inSlope;
    keys.back().stepOut = keys.back().stepIn;
    return keys;
}

f32 ClipSeconds(SeqWindow w, i32 ms) {
    return (f32)(ms - w.startMs) / 1000.0f;
}

} // namespace

UnityCurve BakeScalar(const mdx::Track<f32>& track, SeqWindow window, f32 defaultValue, f32 scale, bool stepped) {
    const auto raw = BakeRaw<f32>(
        track.timestamps, track.isUsed && track.keyCount > 0, window,
        stepped || track.interpolationType == InterpolationType::None, 0.0f,
        [&](i32 ms) { return io::EvaluateTrackF32(track, ms, window.startMs, window.endMs, defaultValue, stepped); },
        [&](i32 lo, i32 hi, f32 s) { return SpanDerivative(track, lo, hi, s, 0.0f); });
    UnityCurve curve;
    curve.reserve(raw.size());
    for (const auto& k : raw)
        curve.push_back({ClipSeconds(window, k.ms), k.value * scale, k.stepIn ? kStep : k.inSlope * scale,
                         k.stepOut ? kStep : k.outSlope * scale});
    return curve;
}

std::array<UnityCurve, 3> BakeVector(const mdx::Track<Vector3f>& track, SeqWindow window,
                                     Vector3f defaultValue,
                                     const std::function<Vector3f(Vector3f)>& map) {
    const Vector3f zero{0, 0, 0};
    const auto raw = BakeRaw<Vector3f>(
        track.timestamps, track.isUsed && track.keyCount > 0, window,
        track.interpolationType == InterpolationType::None, zero,
        [&](i32 ms) { return io::EvaluateTrackVec3(track, ms, window.startMs, window.endMs, defaultValue); },
        [&](i32 lo, i32 hi, f32 s) { return SpanDerivative(track, lo, hi, s, zero); });
    // An affine map moves a slope by its linear part alone.
    const Vector3f origin = map(zero);
    const auto mapSlope = [&](const Vector3f& d) { return map(d) - origin; };
    std::array<UnityCurve, 3> curves;
    for (const auto& k : raw) {
        const Vector3f v = map(k.value), in = mapSlope(k.inSlope), out = mapSlope(k.outSlope);
        const f32 t = ClipSeconds(window, k.ms);
        for (int c = 0; c < 3; ++c)
            curves[c].push_back({t, v.data[c], k.stepIn ? kStep : in.data[c], k.stepOut ? kStep : out.data[c]});
    }
    return curves;
}

UnityCurve BakeStep(const mdx::Track<u32>& track, SeqWindow window, u32 defaultValue) {
    const auto raw = BakeRaw<f32>(
        track.timestamps, track.isUsed && track.keyCount > 0, window, true, 0.0f,
        [&](i32 ms) { return (f32)io::EvaluateTrackU32(track, ms, window.startMs, window.endMs, defaultValue); },
        [](i32, i32, f32) { return 0.0f; });
    UnityCurve curve;
    curve.reserve(raw.size());
    for (const auto& k : raw)
        curve.push_back({ClipSeconds(window, k.ms), k.value, kStep, kStep});
    return curve;
}

::whiteout::models::gltf::json::Value CurveToJson(const UnityCurve& curve) {
    namespace json = ::whiteout::models::gltf::json;
    // The writer prints a non-finite number as 0 (json.cpp), which would turn a step into a ramp.
    const auto number = [](f32 x) {
        if (std::isinf(x))
            return json::Value::string(x > 0 ? "inf" : "-inf");
        return json::Value::number(x);
    };
    json::Value keys = json::Value::array();
    for (const UnityKey& k : curve) {
        json::Value key = json::Value::array();
        key.push(number(k.time));
        key.push(number(k.value));
        key.push(number(k.inSlope));
        key.push(number(k.outSlope));
        keys.push(std::move(key));
    }
    return keys;
}

} // namespace whiteout::flakes::tools::unity_export
