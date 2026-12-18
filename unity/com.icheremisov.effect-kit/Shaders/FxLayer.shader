// Emulate gamma-space layer blending in a linear render pipeline.
Shader "EffectKit/Layer"
{
    Properties
    {
        [NoScaleOffset] _MainTex ("Texture", 2D) = "white" {}
        [NoScaleOffset] _MainTexArray ("Texture Array", 2DArray) = "" {}
        _TexIndex ("Texture Index", Float) = 0
        _TeamColor ("Team Color", Color) = (1, 0.0118, 0.0118, 1)
        _GeosetColor ("Geoset Color", Color) = (1, 1, 1, 1)

        _GeosetAlpha ("Geoset Alpha", Float) = 1
        _LayerAlpha ("Layer Alpha", Float) = 1
        _AlphaRef ("Alpha Ref", Range(0, 1)) = 0

        _UvT ("UV Translation", Vector) = (0, 0, 0, 0)
        _UvS ("UV Scaling", Vector) = (1, 1, 1, 0)
        _UvR ("UV Rotation", Vector) = (0, 0, 0, 1)
        [ToggleUI] _UvFlipV ("UV Flip V", Float) = 0

        _GxAlpha ("Layer Blend Mode", Float) = 0
        [Enum(UnityEngine.Rendering.BlendMode)] _SrcBlend ("Src Blend", Float) = 1
        [Enum(UnityEngine.Rendering.BlendMode)] _DstBlend ("Dst Blend", Float) = 0
        [ToggleUI] _ZWrite ("ZWrite", Float) = 1
        [Enum(UnityEngine.Rendering.CompareFunction)] _ZTest ("ZTest", Float) = 4
        [Enum(UnityEngine.Rendering.CullMode)] _Cull ("Cull", Float) = 2
        [ToggleUI] _Unshaded ("Unshaded", Float) = 0
        _B ("Additive Background", Range(0, 1)) = 0.16
    }

    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" "RenderType" = "Transparent" "Queue" = "Transparent" }

        Pass
        {
            Name "FxLayer"
            Tags { "LightMode" = "UniversalForward" }

            Blend [_SrcBlend] [_DstBlend]
            ZWrite [_ZWrite]
            ZTest [_ZTest]
            Cull [_Cull]

            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag
            #pragma require 2darray
            #pragma shader_feature_local_fragment _ FX_ADDITIVE_EMU FX_MOD2X
            #pragma shader_feature_local_fragment _ FX_TEXARRAY
            #pragma shader_feature_local_fragment _ FX_REPLACEABLE

            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"
            #include "Packages/com.icheremisov.effect-kit/Shaders/FxGamma.hlsl"
            #include "Packages/com.icheremisov.effect-kit/Shaders/FxFog.hlsl"

            TEXTURE2D(_MainTex);
            SAMPLER(sampler_MainTex);
            TEXTURE2D_ARRAY(_MainTexArray);
            SAMPLER(sampler_MainTexArray);

            CBUFFER_START(UnityPerMaterial)
                float4 _TeamColor;
                float4 _GeosetColor;
                float4 _UvT;
                float4 _UvS;
                float4 _UvR;
                float _TexIndex;
                float _GeosetAlpha;
                float _LayerAlpha;
                float _AlphaRef;
                float _UvFlipV;
                float _GxAlpha;
                float _Unshaded;
                float _B;
            CBUFFER_END

            struct Attributes
            {
                float4 positionOS : POSITION;
                float3 normalOS : NORMAL;
                float2 uv : TEXCOORD0;
            };

            struct Varyings
            {
                float4 positionCS : SV_POSITION;
                float2 uv : TEXCOORD0;
                float4 color : TEXCOORD1;
                float3 positionWS : TEXCOORD2;
            };

            // uv' = ((uv + T - 0.5)·S)·R + 0.5 in source's own V; R rotates (u, v, 0).
            float2 FxUv(float2 uv)
            {
                bool flip = _UvFlipV > 0.5;
                float2 w = flip ? float2(uv.x, 1 - uv.y) : uv;
                float3 p = float3((w + _UvT.xy - 0.5) * _UvS.xy, 0);
                // Curves blend x..w per component, so between keys |q| < 1, which would also scale.
                float4 q = _UvR * rsqrt(max(dot(_UvR, _UvR), 1e-12));
                p += 2 * cross(q.xyz, cross(q.xyz, p) + q.w * p);
                w = p.xy + 0.5;
                return flip ? float2(w.x, 1 - w.y) : w;
            }

            Varyings Vert(Attributes v)
            {
                Varyings o;
                o.positionWS = TransformObjectToWorld(v.positionOS.xyz);
                o.positionCS = TransformWorldToHClip(o.positionWS);
                o.uv = FxUv(v.uv);

                // The SD vertex colour in gamma. Modulate takes the alpha in red and no geoset
                // colour (bls::ResolveLayerMaterial).
                float combined = _GeosetAlpha * _LayerAlpha;
                float4 material = abs(_GxAlpha - 4) < 0.5 ? float4(combined, 1, 1, 1)
                                                          : float4(FxToGamma(_GeosetColor.rgb), combined);
                if (_Unshaded < 0.5)
                {
                    // source lights per vertex: (diffuse·N·L + ambient)·material, clamped.
                    float3 n = TransformObjectToWorldNormal(v.normalOS);
                    Light light = GetMainLight();
                    float3 lit = FxToGamma(light.color) * saturate(dot(n, light.direction)) + FxToGamma(SampleSH(n));
                    material.rgb = saturate(lit * material.rgb);
                }
                o.color = material;
                return o;
            }

            float4 Frag(Varyings i) : SV_Target
            {
            #if defined(FX_TEXARRAY)
                float4 tex = SAMPLE_TEXTURE2D_ARRAY(_MainTexArray, sampler_MainTexArray, i.uv, _TexIndex);
            #else
                float4 tex = SAMPLE_TEXTURE2D(_MainTex, sampler_MainTex, i.uv);
            #endif
                tex.rgb = FxToGamma(tex.rgb);
            #if defined(FX_REPLACEABLE)
                // Only for a neutral texture (white swatch, grey glow); exported PNGs carry the colour baked in.
                tex.rgb *= FxToGamma(_TeamColor.rgb);
            #endif
                clip(_GeosetAlpha * _LayerAlpha - 0.004);
                float4 src = i.color * tex;
                clip(src.a - _AlphaRef);
                float4 result = FxLayerOutput(src.rgb, src.a, _B);
                // Modulate and Modulate2X multiply the already fogged destination.
                if (_GxAlpha < 3.5)
                    result.rgb = FxApplyFog(result.rgb, i.positionWS);
                return result;
            }
            ENDHLSL
        }
    }
}
