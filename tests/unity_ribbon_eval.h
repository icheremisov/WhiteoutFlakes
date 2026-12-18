#pragma once

// What a ribbon template does per tick (Wc3RibbonSource.cs on the CPU, Wc3Ribbon.hlsl on the
// GPU), line for line and in Unity space, so the tests can hold both to the renderer's
// RibbonEmitter (R19):
//
//   CPU  Prep: clamp dt, reset the trail past a lifespan (a new epoch), gate the emission and
//        advance the carry; the burst goes to the graph as Wc3Emit with count + 1 spawns.
//   GPU  Initialize: spawn i < count is the interpolated edge i + 1, already aged by this
//        tick's move; spawn count is the head, at the current pose and age 0. Both record the
//        tick as their birth step.
//   GPU  Update: an edge born before this tick dies past life - dt or on a stale epoch, and
//        otherwise falls and ages. An edge born this tick is left alone, so it does not matter
//        whether Unity runs Update before or after Initialize in a frame.

#include "export/unity/unity_ribbons.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace unity_fixtures {

using whiteout::f32;
using whiteout::i32;
using whiteout::Vector2f;
using whiteout::Vector3f;

/// One pose in Unity space: the node's origin, its image of WC3 +Z (dir) and +Y (up).
struct RibbonPose {
    Vector3f pos{0, 0, 0};
    Vector3f dir{0, 1, 0};
    Vector3f up{-1, 0, 0};
};

/// What Wc3RibbonSource hands the graph for one tick.
struct RibbonTickInput {
    RibbonPose prev, curr;
    f32 above = 0, below = 0;   ///< Unity units.
    f32 dt = 0;                 ///< After the clamp and the reset.
    f32 carryAtEntry = 0;
    f32 ooSpan = 1;
    i32 count = 0;              ///< Interpolated edges; the event spawns count + 1.
    bool emit = false;
    i32 step = 0;
    i32 epoch = 0;
};

/// Wc3RibbonSource: the CPU half of the tick.
struct RibbonSourceMirror {
    f32 life = 1;   ///< SimLifespan.
    f32 rate = 0;
    bool posSet = false;
    RibbonPose prev, curr;
    f32 carry = 0;
    i32 step = 0;
    i32 epoch = 0;

    void SetPose(const RibbonPose& p) {
        if (posSet) {
            prev = curr;
        } else {
            prev = p;
            carry = 0;
            posSet = true;
        }
        curr = p;
    }

    RibbonTickInput Tick(f32 above, f32 below, f32 visibility, f32 dt) {
        RibbonTickInput in;
        dt = std::clamp(dt, 0.0f, 0.5f);
        if (dt >= life) {
            ++epoch;
            prev = curr;
            carry = 0;
            dt = 0;
        }
        ++step;
        in.prev = prev;
        in.curr = curr;
        in.above = above;
        in.below = below;
        in.dt = dt;
        in.step = step;
        in.epoch = epoch;
        in.emit = posSet && visibility > 0.0f && dt > 0.0f && rate > 0.0f;
        if (in.emit) {
            in.carryAtEntry = carry;
            const f32 end = carry + dt * rate;
            const f32 span = end - carry;
            in.count = static_cast<i32>(std::floor(end));
            in.ooSpan = span > 1e-6f ? 1.0f / span : 1.0f;
            carry = end - std::floor(end);
        }
        return in;
    }
};

struct RibbonGpuEdge {
    Vector3f top{0, 0, 0}, bot{0, 0, 0};
    f32 age = 0;
    i32 birthStep = 0;
    i32 epoch = 0;
};

inline Vector3f RibbonAdd(const Vector3f& a, const Vector3f& b, f32 s) {
    return {a.x + b.x * s, a.y + b.y * s, a.z + b.z * s};
}

/// Wc3Ribbon.hlsl Initialize for spawn @p index of a tick.
inline RibbonGpuEdge RibbonInit(const RibbonTickInput& in, f32 gravity, i32 index) {
    RibbonGpuEdge e;
    e.birthStep = in.step;
    e.epoch = in.epoch;
    if (index >= in.count) {
        e.top = RibbonAdd(in.curr.pos, in.curr.up, in.above);
        e.bot = RibbonAdd(in.curr.pos, in.curr.up, -in.below);
        e.age = 0;
        return e;
    }
    const f32 t = std::clamp((static_cast<f32>(index + 1) - in.carryAtEntry) * in.ooSpan, 0.0f, 1.0f);
    const f32 omt = 1.0f - t;
    const Vector3f d = {in.curr.pos.x - in.prev.pos.x, in.curr.pos.y - in.prev.pos.y,
                        in.curr.pos.z - in.prev.pos.z};
    const f32 dist = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    const Vector3f prevDirS = {in.prev.dir.x * dist, in.prev.dir.y * dist, in.prev.dir.z * dist};
    const Vector3f currDirS = {in.curr.dir.x * dist, in.curr.dir.y * dist, in.curr.dir.z * dist};
    const auto interp = [&](const Vector3f& p0, const Vector3f& p1) {
        return Vector3f{(p0.x + prevDirS.x * t) * omt + (p1.x - currDirS.x * omt) * t,
                        (p0.y + prevDirS.y * t) * omt + (p1.y - currDirS.y * omt) * t,
                        (p0.z + prevDirS.z * t) * omt + (p1.z - currDirS.z * omt) * t};
    };
    e.top = interp(RibbonAdd(in.prev.pos, in.prev.up, in.above), RibbonAdd(in.curr.pos, in.curr.up, in.above));
    e.bot = interp(RibbonAdd(in.prev.pos, in.prev.up, -in.below), RibbonAdd(in.curr.pos, in.curr.up, -in.below));
    // This tick's move, folded in: the renderer moves every edge but the head after emitting.
    const f32 age = -in.dt * t;
    const f32 fall = gravity * (in.dt * in.dt + 2.0f * age * in.dt);
    e.top.y -= fall;
    e.bot.y -= fall;
    e.age = age + in.dt;
    return e;
}

/// Wc3Ribbon.hlsl Update: false kills the edge.
inline bool RibbonUpdate(const RibbonTickInput& in, f32 life, f32 gravity, RibbonGpuEdge& e) {
    if (e.birthStep == in.step)
        return true;
    if (e.epoch != in.epoch || e.age >= life - in.dt)
        return false;
    const f32 fall = gravity * (in.dt * in.dt + 2.0f * e.age * in.dt);
    e.top.y -= fall;
    e.bot.y -= fall;
    e.age += in.dt;
    return true;
}

/// The whole ribbon as the graph runs it: the strip in birth order.
struct RibbonGpuMirror {
    f32 life = 1;
    f32 gravity = 0;   ///< Unity units, positive falls.
    bool updateFirst = true;
    std::vector<RibbonGpuEdge> edges;

    void Run(const RibbonTickInput& in) {
        const auto update = [&] {
            std::vector<RibbonGpuEdge> kept;
            for (RibbonGpuEdge e : edges)
                if (RibbonUpdate(in, life, gravity, e))
                    kept.push_back(e);
            edges.swap(kept);
        };
        if (updateFirst)
            update();
        if (in.emit)
            for (i32 i = 0; i <= in.count; ++i)
                edges.push_back(RibbonInit(in, gravity, i));
        if (!updateFirst)
            update();
    }
};

/// R17: the uv the Wc3Particle fragment samples for a ribbon vertex, with Wc3FlipBook =
/// (rows, cols), Wc3Cell = slotCol * rows + slotRow, uv.x = age / life, uv.y = 1 on top.
inline Vector2f RibbonSampleUv(i32 rows, i32 cols, i32 slot, f32 age, f32 life, bool top) {
    rows = (std::max)(rows, 1);
    cols = (std::max)(cols, 1);
    slot = std::clamp(slot, 0, rows * cols - 1);
    const f32 cell = static_cast<f32>((slot % cols) * rows + slot / cols);
    // Wc3Particle.hlsl, flipBook = (rows, cols).
    const f32 fbCols = static_cast<f32>(rows);
    const f32 fbRows = static_cast<f32>(cols);
    const f32 c = std::floor(cell + 0.5f);
    const f32 row = std::floor((c + 0.5f) / fbCols);
    const f32 col = c - row * fbCols;
    const Vector2f uv = {age / life, top ? 1.0f : 0.0f};
    return {(col + uv.x) / fbCols, 1.0f - (row + 1.0f - uv.y) / fbRows};
}

} // namespace unity_fixtures
