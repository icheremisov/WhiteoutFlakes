#ifndef FX_RIBBON_UPDATE_INCLUDED
#define FX_RIBBON_UPDATE_INCLUDED

// The Ribbon_* templates' Update block (one context per file, as FxSpriteInit.hlsl explains).

#include "Packages/com.icheremisov.effect-kit/Shaders/FxRibbon.hlsl"

// Retire, then Move, for the edges of earlier ticks. An edge born this tick was moved by
// FxRibbonInit, so it does not matter whether Unity updates a newborn in its first frame.
// A stale epoch is the trail a reset past a lifespan cleared. Edges die oldest first, as a
// strip needs: the renderer retires from the tail while age >= life - dt, and the ages fall
// along the strip.
void FxRibbonUpdate(inout VFXAttributes attributes, float dt, float gravity, float life, float step, float epoch)
{
    if (attributes.mass == step)
        return;
    // The VFX Graph attribute scanner misses a read directly before !=.
    float birthEpoch = attributes.lifetime;
    if (birthEpoch != epoch || attributes.age >= life - dt)
    {
        attributes.alive = false;
        return;
    }
    float fall = gravity * (dt * dt + 2.0 * attributes.age * dt);
    attributes.position.y -= fall;
    attributes.age += dt;
    attributes.texIndex = life > 0.0 ? attributes.age / life : 0.0;
}

#endif
