#ifndef WC3_RIBBON_INIT_INCLUDED
#define WC3_RIBBON_INIT_INCLUDED

// The Ribbon_* templates' Initialize block (one context per file, as Wc3Pe2Init.hlsl explains).

#include "Packages/com.icheremisov.wc3-effects/Shaders/Wc3Ribbon.hlsl"

// One edge of a Wc3Emit burst. count is the burst's interpolated edges; the event spawns one more,
// the head at the current pose. gravity is Unity metres a second squared, positive falling.
void Wc3RibbonInit(inout VFXAttributes attributes, float3 prevPos, float3 currPos, float3 prevDir, float3 currDir,
                   float3 prevUp, float3 currUp, float above, float below, float dt, float carryAtEntry, float ooSpan,
                   int count, float gravity, float life, float step, float epoch)
{
    // spawnIndexInStrip, not spawnIndex: Initialize takes strip slots with an atomic add, so the
    // order along the strip is the slot order, which spawnIndexInStrip names and spawnIndex does not.
    int index = (int)attributes.spawnIndexInStrip;
    float3 top;
    float3 bot;
    float age;
    if (index >= count)
    {
        top = currPos + currUp * above;
        bot = currPos + currUp * -below;
        age = 0.0;
    }
    else
    {
        float t = saturate(((float)(index + 1) - carryAtEntry) * ooSpan);
        float omt = 1.0 - t;
        float dist = length(currPos - prevPos);
        float3 prevDirS = prevDir * dist;
        float3 currDirS = currDir * dist;
        top = Wc3RibbonInterp(prevPos + prevUp * above, currPos + currUp * above, prevDirS, currDirS, t, omt);
        bot = Wc3RibbonInterp(prevPos + prevUp * -below, currPos + currUp * -below, prevDirS, currDirS, t, omt);
        // This tick's move, folded in: the renderer moves every edge but the head after emitting.
        float born = -dt * t;
        float fall = gravity * (dt * dt + 2.0 * born * dt);
        top.y -= fall;
        bot.y -= fall;
        age = born + dt;
    }
    float3 span = top - bot;
    float height = length(span);
    attributes.position = 0.5 * (top + bot);
    attributes.axisY = height > 1e-9 ? span / height : float3(0.0, 1.0, 0.0);
    attributes.size = height;
    attributes.age = age;
    attributes.texIndex = life > 0.0 ? age / life : 0.0;
    attributes.mass = step;
    attributes.lifetime = epoch;
}

#endif
