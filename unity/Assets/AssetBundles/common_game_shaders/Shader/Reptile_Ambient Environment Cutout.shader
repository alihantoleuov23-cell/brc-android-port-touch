// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Alpha-tested Ambient variant: fixed 0.5 alpha discard (as in the decompiled
// GLSL), then the standard Reptile ambient lighting core, plus the ref's
// cutout ShadowCaster pass.
// atten is the lightmapped shadow term: the realtime shadow and the baked
// shadowmask (unity_ShadowMask via UV1 * unity_LightmapST) are each cel
// anti-aliased through a tight smoothstep(0.30, 0.70) band (Android visual
// improvement: the Windows GT hard-stepped at 0.5, which aliased the shadow
// edge into a razor-sharp stair-stepped boundary on mobile shadowmaps),
// then blended by Unity's shadow fade (DistanceShadowmask):
//   atten = L_rt + fade * (L_bk - L_rt)
// ForwardBase carries `Offset -1, -4` (Android depth-precision fix for the
// cutout fence/lattice winning the depth test against the retaining wall at
// sub-centimetre separation). GT shipped 0,0; ShadowCaster stays 0,0.
//
// B1 (2026-12-08) perf pass — ZERO visual change:
//   * FP16 (half/fixed) for colour + lighting ALU on Adreno 740. Positions,
//     UVs, lightmap UVs, shadow coords and every UNITY_MATRIX transform stay
//     float. The ShadowCaster pass is untouched (no colour/lighting ALU).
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
//     0.999)` — past shadowDistance the blend discards the realtime term, so
//     the `_ShadowMapTexture` fetch is skipped with no visual change.
//   * `normalize(_WorldSpaceLightPos0.xyz)` dropped (ForwardBase guarantees a
//     unit directional light direction).
//
// R2 (Pass 9) GPU-instancing support — ZERO visual change:
//   * ForwardBase: `#pragma multi_compile_instancing` + the standard Unity
//     instance-id plumbing. Under INSTANCING_ON the compiler injects
//     UNITY_INSTANCED_LIGHTMAPSTS / UNITY_INSTANCED_LOD_FADE, so
//     unity_ObjectToWorld / unity_WorldToObject / unity_LightmapST /
//     unity_LODFade resolve per instance — identical output, one draw call.
//   * ShadowCaster: same pragma + UNITY_SETUP_INSTANCE_ID(v) before
//     TRANSFER_SHADOW_CASTER_NORMALOFFSET (which reads unity_ObjectToWorld /
//     unity_WorldToObject). The `clip(tex2D(_MainTex, i.uv).a - 0.5)` alpha
//     test is untouched, so instanced cutout shadow casting stays exact.
Shader "Reptile/Ambient Environment Cutout" {
    Properties {
        _MainTex ("MainTex", 2D) = "white" {}
        [NoScaleOffset] _Emission ("Emission", 2D) = "black" {}
        [HideInInspector] _Opacity ("Projected Shadow", Range(0, 1)) = 1.0
        [HideInInspector] _SelfShadowOpacity ("Self Shadow", Range(0, 1)) = 1.0
        [HideInInspector] _Tendency ("Tendency", Range(-1, 1)) = -0.2
    }
    SubShader {
        Tags { "RenderType"="TransparentCutout" "Queue"="AlphaTest" }
        LOD 200

        Pass {
            Tags { "LightMode" = "ForwardBase" }
            Cull Back
            ZWrite On
            ZTest LEqual
            Offset -1, -4
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #pragma multi_compile_fwdbase
            #pragma multi_compile_instancing
            #pragma multi_compile _ LOD_FADE_CROSSFADE
            #pragma multi_compile_local _ _BRC_EMISSION
            #include "UnityCG.cginc"
            #include "Lighting.cginc"
            #include "AutoLight.cginc"

            sampler2D _MainTex;
            float4 _MainTex_ST;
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
                UNITY_VERTEX_INPUT_INSTANCE_ID
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float2 uv : TEXCOORD0;
                half3 worldNormal : TEXCOORD1;
                // xyz = world position, w = positive view-space depth (B2).
                float4 worldPos : TEXCOORD2;
                float2 lmapUV : TEXCOORD3;
                SHADOW_COORDS(4)
                UNITY_VERTEX_INPUT_INSTANCE_ID
            };

            v2f vert (appdata v) {
                v2f o;
                // R2: latch this instance's id before any transform macro.
                UNITY_SETUP_INSTANCE_ID(v);
                UNITY_TRANSFER_INSTANCE_ID(v, o);
                o.pos = UnityObjectToClipPos(v.vertex);
                // Ref vertex applies _MainTex_ST (programs.glsl).
                o.uv = TRANSFORM_TEX(v.uv, _MainTex);
                o.worldNormal = UnityObjectToWorldNormal(v.normal);
                o.worldPos = mul(unity_ObjectToWorld, v.vertex);
                o.worldPos.w = -UnityObjectToViewPos(v.vertex).z;   // B2
                o.lmapUV = v.uv1 * unity_LightmapST.xy + unity_LightmapST.zw;
                TRANSFER_SHADOW(o);
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                // R2: the LOD_FADE_CROSSFADE variants read the instanced
                // unity_LODFade array, so the instance id must be latched first.
                UNITY_SETUP_INSTANCE_ID(i);
                UNITY_APPLY_DITHER_CROSSFADE(i.pos.xy);
                // Alpha test BEFORE the shadow fetches (Windows GT ordering):
                // discarded cutout fence/grate fragments must not sample the
                // shadowmap or the shadowmask.
                fixed4 tex = tex2D(_MainTex, i.uv);
                clip(tex.a - 0.5);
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
                half3 lightColor0 = _LightColor0.rgb;
                half3 lit = lerp(ShadowColor, LightColor, k) * tex.rgb * lightColor0;
                #ifdef _BRC_EMISSION
                    // Unbound "black" samples (0,0,0,1) -> only .rgb is used,
                    // so the OFF path is mathematically identical.
                    lit += tex2D(_Emission, i.uv).rgb;
                #endif
                return fixed4(lit, 1.0);
            }
            ENDCG
        }

        // Cutout ShadowCaster (ref program 12: clip(tex.a - 0.5), black out).
        // NOTE: the ref caster vertex scales UVs by _MainTex_ST.xy ONLY
        // (ignores the ST offset) — replicated exactly.
        Pass {
            Tags { "LightMode" = "ShadowCaster" }
            Cull Back
            ZWrite On
            ZTest LEqual
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #pragma multi_compile_shadowcaster
            #pragma multi_compile_instancing
            #include "UnityCG.cginc"

            sampler2D _MainTex;
            float4 _MainTex_ST;

            struct appdata {
                float4 vertex : POSITION;
                float3 normal : NORMAL;
                float2 uv : TEXCOORD0;
                UNITY_VERTEX_INPUT_INSTANCE_ID
            };
            struct v2f {
                V2F_SHADOW_CASTER;
                float2 uv : TEXCOORD1;
            };
            v2f vert (appdata v) {
                v2f o;
                // R2: TRANSFER_SHADOW_CASTER_NORMALOFFSET goes through
                // UnityClipSpaceShadowCasterPos -> unity_ObjectToWorld /
                // unity_WorldToObject, so the instance id must be latched first.
                UNITY_SETUP_INSTANCE_ID(v);
                TRANSFER_SHADOW_CASTER_NORMALOFFSET(o)
                o.uv = v.uv * _MainTex_ST.xy;
                return o;
            }
            fixed4 frag (v2f i) : SV_Target {
                clip(tex2D(_MainTex, i.uv).a - 0.5);
                SHADOW_CASTER_FRAGMENT(i)
            }
            ENDCG
        }
    }
    FallBack "Transparent/Cutout/Diffuse"
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
// 2026-12-08 B1: FP16 + _BRC_EMISSION variant added (same cache-bust reason).
