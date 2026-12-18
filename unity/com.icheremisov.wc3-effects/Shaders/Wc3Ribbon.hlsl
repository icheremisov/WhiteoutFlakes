#ifndef WC3_RIBBON_INCLUDED
#define WC3_RIBBON_INCLUDED

// WC3 ribbon emitters on VFX Graph (Custom HLSL blocks of the Ribbon_* templates). The mirror of
// these files is tests/unity_ribbon_eval.h, which the tests hold to the renderer's RibbonEmitter
// (TickWc3: Prep, Retire, Emit, Move); keep the two line for line.
//
//  Wc3RibbonSource.cs  <- RibbonSourceMirror: the clamp, the reset past a lifespan, ShouldEmit and
//                         AdvanceEmissionCarry, on the CPU; the burst arrives as Wc3Emit with
//                         count + 1 spawns and the poses as properties.
//  Wc3RibbonInit       <- RibbonInit: spawn i < count is the edge InterpEdge lays at fraction
//                         Fraction(i + 1), already moved by this tick; spawn count is the head.
//  Wc3RibbonUpdate     <- RibbonUpdate: Retire and Move for the edges born on earlier ticks.
//
// An edge is stored for the strip output: its centre in position, the unit bottom-to-top
// direction in axisY and the height in size, so the output's quad spans bottom (uv.y 0) to top
// (uv.y 1) without an output block writing position. age is the renderer's age, texIndex its
// age / life (the strip's custom u, R17), mass the tick it was born on and lifetime the trail's
// epoch, which a reset past a lifespan advances. Lengths are Unity metres, in world space.

/// Hidden
float3 Wc3RibbonInterp(float3 p0, float3 p1, float3 prevDirS, float3 currDirS, float t, float omt)
{
    // InterpEdge, operand for operand.
    return (p0 + prevDirS * t) * omt + (p1 - currDirS * omt) * t;
}

#endif
