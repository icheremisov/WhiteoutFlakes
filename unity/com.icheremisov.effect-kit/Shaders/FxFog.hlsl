#ifndef FX_FOG_INCLUDED
#define FX_FOG_INCLUDED

// An embedded package can apply the host's fog here. The standalone renderer preserves linear RGB.
float3 FxApplyFog(float3 color, float3 positionWS)
{
    return color;
}

#endif
