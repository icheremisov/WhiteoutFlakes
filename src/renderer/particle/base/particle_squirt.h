#pragma once

// ============================================================================
// The WC3 squirt edge: a PE2 emitter with `squirting` set fires a one-shot
// burst on the frame its animated emission rate rises through zero. Needs last
// frame's rate, so the caller (the actor) owns the state.
// ============================================================================

#include "renderer/particle/base/particle_constants.h"
#include "whiteout/flakes/types.h"

namespace whiteout::flakes::renderer::particle {

struct SquirtEdgeState {
    f32 lastRate = 0.0f;
    bool valid = false; ///< False until the first frame has been seen.
};

/// True when this frame needs a squirt. The state is updated either way.
inline bool SquirtEdge(f32 emissionRate, SquirtEdgeState& state) {
    const bool fire = state.valid && emissionRate > kWc3SquirtEdgeRate && state.lastRate <= kWc3SquirtEdgeRate;
    state.lastRate = emissionRate;
    state.valid = true;
    return fire;
}

} // namespace whiteout::flakes::renderer::particle
