// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Glass variant: standard ambient core PLUS an animated glint-stripe term.
// Ported term-by-term from the decompiled fragment:
//   stripe = clamp01(floor(sin(dot(viewDir, N)*5 + (wp.x - wp.y)) + (0.4, 0.1)))
//   k2 = (1 - tex.a) * _Color.a
//   rgb = ((k2*stripe.y*_LightColor0)*shimmer + (k2*stripe.x*tex*_Color)*shimmer
//          + tex) * _LightColor0, shimmer = max(sin(uv.y), 0.5)*0.5
//   out.rgb = rgb * k + emission; out.a = tex.a * _Color.a
// atten is the lightmapped shadow term: the realtime shadow and the baked
// shadowmask (unity_ShadowMask via UV1 * unity_LightmapST) are each cel
// anti-aliased through a tight smoothstep(0.30, 0.70) band (Android visual
// improvement: the Windows GT hard-stepped at 0.5, which aliased the shadow
// edge into a razor-sharp stair-stepped boundary on mobile shadowmaps),
// then blended by Unity's shadow fade (DistanceShadowmask):
//   atten = L_rt + fade * (L_bk - L_rt)
//
// B1 (2026-12-08) perf pass — ZERO visual change:
//   * FP16 (half/fixed) for colour + lighting ALU on Adreno 740. Positions,
//     UVs, lightmap UVs, shadow coords, worldPos and every UNITY_MATRIX
//     transform stay float. NOTE: the glint stripe `sin()` argument is driven
//     by world position (|wp| can reach hundreds of metres), so that floor()
//     chain is deliberately kept float — half would wreck the pattern. The
//     resulting stripe mask is an integer (0..2), so casting it to half for
//     the colour ALU is exact.
//   * `_BRC_EMISSION` (multi_compile_local => both variants always compiled)
//     skips the _Emission fetch when no emission texture is bound. Only .rgb
//     is read, so the OFF path is bit-identical (unbound "black" = (0,0,0,1)
//     contributes 0 to rgb). Kept in sync by SyncEmissionKeywords.cs.
//
// B2 (2026-12-09) perf pass — ZERO visual change:
//   * View depth packed into `worldPos.w` in the vertex shader (same scalar
//     the fragment used to recompute), so the fragment drops the
//     `dot(_WorldSpaceCameraPos - worldPos, UNITY_MATRIX_V[2].xyz)` chain.
//   * `SHADOW_ATTENUATION(i)` wrapped in `UNITY_BRANCH if (shadowFade <
//     0.999)` — past shadowDistance the blend discards the realtime term.
//   * `normalize(_WorldSpaceLightPos0.xyz)` dropped (ForwardBase guarantees a
//     unit directional light direction).
Shader "Reptile/Ambient Environment Glass" {
    Properties {
        _MainTex ("MainTex", 2D) = "white" {}
        _Color ("Color", Color) = (1,1,1,1)
        [NoScaleOffset] _Emission ("Emission", 2D) = "black" {}
        [HideInInspector] _Opacity ("Projected Shadow", Range(0, 1)) = 1.0
        [HideInInspector] _SelfShadowOpacity ("Self Shadow", Range(0, 1)) = 1.0
        [HideInInspector] _Tendency ("Tendency", Range(-1, 1)) = -0.2
    }
    SubShader {
        Tags { "RenderType"="Transparent" "Queue"="Transparent+1" }
        LOD 200

        Pass {
            Tags { "LightMode" = "ForwardBase" }
            Cull Back
            ZWrite Off
            ZTest LEqual
            Blend SrcAlpha OneMinusSrcAlpha
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #pragma multi_compile_fwdbase
            #pragma multi_compile_local _ _BRC_EMISSION
            #include "UnityCG.cginc"
            #include "Lighting.cginc"
            #include "AutoLight.cginc"

            sampler2D _MainTex;
            float4 _MainTex_ST;
            fixed4 _Color;
            sampler2D _Emission;
            half _Opacity;
            half _SelfShadowOpacity;
            half _Tendency;

            uniform fixed3 LightColor;
            uniform fixed3 ShadowColor;

            struct appdata {
                float4 vertex : POSITION;
                float3 normal : NORMAL;
                float2 uv : TEXCOORD0;
                float2 uv1 : TEXCOORD1;
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float2 uv : TEXCOORD0;
                half3 worldNormal : TEXCOORD1;
                // xyz = world position, w = positive view-space depth (B2).
                float4 worldPos : TEXCOORD2;
                float2 lmapUV : TEXCOORD3;
                half3 viewDir : TEXCOORD4;
                SHADOW_COORDS(5)
            };

            v2f vert (appdata v) {
                v2f o;
                float4 wp = mul(unity_ObjectToWorld, v.vertex);
                o.pos = mul(UNITY_MATRIX_VP, wp);
                o.uv = TRANSFORM_TEX(v.uv, _MainTex);
                o.worldNormal = UnityObjectToWorldNormal(v.normal);
                o.worldPos = wp;
                o.worldPos.w = -UnityObjectToViewPos(v.vertex).z;   // B2
                o.lmapUV = v.uv1 * unity_LightmapST.xy + unity_LightmapST.zw;
                o.viewDir = normalize(_WorldSpaceCameraPos - wp.xyz);
                TRANSFER_SHADOW(o);
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                // Cel anti-aliased shadow attenuation: the realtime shadow and
                // the baked shadowmask are each mapped through a tight
                // smoothstep(0.30, 0.70) band (was a hard `> 0.5` step, which
                // aliased) and then blended by the shadow fade (DistanceShadowmask).
                // The band is narrow enough to keep the cel look.
                float zDist = i.worldPos.w;                  // B2: packed in vert
                float fadeDist = UnityComputeShadowFadeDistance(i.worldPos.xyz, zDist);
                float shadowFade = UnityComputeShadowFade(fadeDist);
                // B2: skip the _ShadowMapTexture fetch past shadowDistance.
                float rtAtten = 1.0;
                UNITY_BRANCH if (shadowFade < 0.999)
                {
                    rtAtten = SHADOW_ATTENUATION(i);
                }
                half realtimeLit = smoothstep(0.30, 0.70, rtAtten);
                // Non-lightmapped objects have no baked occlusion and no
                // mapped UV1, so never sample unity_ShadowMask there.
                half bakedLit = 1.0;
                #if defined(LIGHTMAP_ON) && defined(SHADOWS_SHADOWMASK)
                    bakedLit = smoothstep(0.30, 0.70, UnitySampleBakedOcclusion(i.lmapUV, i.worldPos.xyz));
                #endif
                half atten = realtimeLit + shadowFade * (bakedLit - realtimeLit);
                half3 N = normalize(i.worldNormal);
                half3 L = _WorldSpaceLightPos0.xyz;         // B2: already unit in ForwardBase
                half ndl = dot(N, L) - _Tendency;
                half band = smoothstep(0.0, 1.0, saturate(ndl * 100.0));
                half k = atten * _Opacity * band * _SelfShadowOpacity;

                // World-position-driven sin() -> MUST stay float (see header).
                float2 stripeF = floor(sin(dot(i.viewDir, N) * 5.0
                    + (i.worldPos.x - i.worldPos.y)) + float2(0.4, 0.1));
                // Integer mask (0..2): exactly representable in half.
                half2 stripe = (half2)max(stripeF, 0.0);
                fixed4 tex = tex2D(_MainTex, i.uv);
                half k2 = (1.0 - tex.a) * _Color.a;
                half shimmer = max(sin(i.uv.y), 0.5) * 0.5;
                half3 lightColor0 = _LightColor0.rgb;
                half3 rgb = (k2 * stripe.y * lightColor0) * shimmer
                    + (k2 * stripe.x * tex.rgb * _Color.rgb) * shimmer
                    + tex.rgb;
                rgb *= lightColor0;
                half3 outRgb = rgb * lerp(ShadowColor, LightColor, k);
                #ifdef _BRC_EMISSION
                    // Unbound "black" samples (0,0,0,1) -> only .rgb is used,
                    // so the OFF path is mathematically identical.
                    outRgb += tex2D(_Emission, i.uv).rgb;
                #endif
                return fixed4(outRgb, tex.a * _Color.a);
            }
            ENDCG
        }
    }
    FallBack "Transparent/Diffuse"
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
// 2026-12-08 B1: FP16 + _BRC_EMISSION variant added (same cache-bust reason).
