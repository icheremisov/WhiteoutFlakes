#pragma once

// Test oracle: the model emitter spawner the Unity package runs (ModelSpawner.cs and
// EffectRandom.cs), written once more in C++ so it can be held to the renderer's
// ChildModelEmitter. ModelSpawner.Step is this file line for line, in Unity
// space; here it stays in the renderer's. Not part of any product target.
//
// What it copies (stage 4 plan R22, R23):
//   - the stream: xorshift32 seeded with MixSeed(seed), real_ = (x >> 8) / 2^24,
//     reals_ = 2 real_ - 1; a second stream MixSeed(seed ^ 0x5BF03635) for the
//     pool's compaction, dice_(32) == 0 with nothing alive;
//   - one update: dt clamped to [0, 0.5]; when visible, the pool grows to
//     (u32)(1.15 rate life); when visible, numNew += dt rate and floor(numNew)
//     particles are born while the pool has room, numNew drops by those born;
//     each birth draws age = dt real_, rotY = lat reals_, rotZ = lon reals_ and
//     one reals_ for the speed variance model emitter does not have; then every particle
//     ages by dt, dies at age >= life, else moves p += v dt + g dt^2 / 2, v += g dt;
//   - the life is the animated lifespan, the static one when the track is negative.

#include "renderer/particle/base/particle_constants.h"
#include "renderer/particle/base/rnd_seed.h"

#include "whiteout/flakes/types.h"

#include <whiteout/vector_types.h>

#include <cmath>
#include <vector>

namespace unity_fixtures {

struct ModelEmitterMirrorState {
    whiteout::f32 rate = 0, speed = 0, latitude = 0, longitude = 0, gravity = 0, lifeSpan = -1;
    bool visible = false;
    whiteout::Matrix44f transform = whiteout::Matrix44f::identity();
};

class ModelEmitterMirror {
public:
    struct Particle {
        whiteout::Vector3f position{0, 0, 0}, velocity{0, 0, 0};
        whiteout::f32 age = 0;
    };

    ModelEmitterMirror(whiteout::f32 staticLifeSpan, whiteout::u32 seed) : staticLife_(staticLifeSpan) {
        namespace particle = whiteout::flakes::renderer::particle;
        rnd_.SetSeed(particle::MixSeed(seed));
        compact_.SetSeed(particle::MixSeed(seed ^ particle::kCompactSeedSalt));
    }

    void Apply(const ModelEmitterMirrorState& s) {
        state_ = s;
    }

    void Update(whiteout::f32 dt) {
        namespace particle = whiteout::flakes::renderer::particle;
        using particle::CRandom::real_;
        using particle::CRandom::reals_;
        if (dt < 0.0f)
            dt = 0.0f;
        if (dt > 0.5f)
            dt = 0.5f;
        const whiteout::f32 life = state_.lifeSpan >= 0.0f ? state_.lifeSpan : staticLife_;
        if (state_.visible && state_.rate > 0.0f && life > 0.0f) {
            const auto capacity = static_cast<whiteout::u32>(particle::kPoolHeadroom * state_.rate * life);
            if (capacity > capacity_)
                capacity_ = capacity;
        }
        if (state_.visible) {
            numNew_ += dt * state_.rate;
            whiteout::u32 planned = numNew_ >= 1.0f ? static_cast<whiteout::u32>(numNew_) : 0u;
            whiteout::u32 emitted = 0;
            while (planned > 0 && alive_.size() < capacity_) {
                Particle p;
                p.age = dt * real_(rnd_);
                const whiteout::f32 rotY = state_.latitude * reals_(rnd_);
                const whiteout::f32 rotZ = state_.longitude * reals_(rnd_);
                const whiteout::f32 speed = state_.speed * (1.0f + reals_(rnd_) * 0.0f);
                whiteout::f32 vx = speed * std::sin(rotY);
                const whiteout::f32 vz = speed * std::cos(rotY);
                const whiteout::f32 vy = vx * std::sin(rotZ);
                vx = vx * std::cos(rotZ);
                p.position = whiteout::transform_point(whiteout::Vector3f{0, 0, 0}, state_.transform);
                p.velocity = whiteout::transform_normal(whiteout::Vector3f{vx, vy, vz}, state_.transform);
                alive_.push_back(p);
                ++emitted;
                --planned;
            }
            numNew_ -= static_cast<whiteout::f32>(emitted);
        }
        const whiteout::Vector3f g{0.0f, 0.0f, -state_.gravity};
        for (std::size_t i = 0; i < alive_.size();) {
            Particle& p = alive_[i];
            p.age += dt;
            if (life <= p.age) {
                alive_[i] = alive_.back();
                alive_.pop_back();
                continue;
            }
            p.position.x += p.velocity.x * dt + 0.5f * g.x * dt * dt;
            p.position.y += p.velocity.y * dt + 0.5f * g.y * dt * dt;
            p.position.z += p.velocity.z * dt + 0.5f * g.z * dt * dt;
            p.velocity.x += g.x * dt;
            p.velocity.y += g.y * dt;
            p.velocity.z += g.z * dt;
            ++i;
        }
        if (alive_.empty() && particle::CRandom::dice_(particle::kCompactOdds, compact_) == 0)
            capacity_ = 0;
        state_.visible = false;
    }

    const std::vector<Particle>& Alive() const {
        return alive_;
    }
    whiteout::u32 Capacity() const {
        return capacity_;
    }

private:
    whiteout::flakes::renderer::particle::RndSeed rnd_, compact_;
    ModelEmitterMirrorState state_;
    std::vector<Particle> alive_;
    whiteout::u32 capacity_ = 0;
    whiteout::f32 numNew_ = 0;
    whiteout::f32 staticLife_ = 0;
};

} // namespace unity_fixtures
