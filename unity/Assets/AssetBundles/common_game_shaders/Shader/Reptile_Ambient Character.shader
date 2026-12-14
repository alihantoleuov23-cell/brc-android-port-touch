// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Character variant of the Ambient core. Two passes replicate the original:
//   pass 0 (Cull Front): depth-scaled black outline shell (2.4-8 mm extrusion,
//     outputs 0,0,0,1, ZWrite On)
//   pass 1 (Cull Back):  lit pass with the Light material multiplier:
//     k = smoothstep01(clamp(dot(L,N)*100)) * Light
//     rgb = lerp(ShadowColor, LightColor, k) * albedo * _LightColor0 + emission
//
// B1 (2026-12-08) perf pass — ZERO visual change:
//   * FP16 (half/fixed) for the LIT pass colour + lighting ALU on Adreno 740.
//     The outline pass is untouched (pure vertex/position math — must stay
//     float), and positions/UVs/UNITY_MATRIX transforms stay float.
//   * `_BRC_EMISSION` (multi_compile_local => both variants always compiled)
//     is declared on the LIT pass only (the outline pass never samples
//     _Emission). Only .rgb is read, so the OFF path is bit-identical (unbound
//     "black" = (0,0,0,1) contributes 0 to rgb). Kept in sync by
//     SyncEmissionKeywords.cs.
// B2 (2026-12-09): `normalize(_WorldSpaceLightPos0.xyz)` dropped in the lit
// pass — ForwardBase guarantees a unit directional light direction.
//
// R3 (Pass 9) named outline pass — ZERO visual change by itself:
//   * Pass 0 (the Cull Front outline shell) now carries `Name "OUTLINE"`, so
//     StreetLifeCluster can switch the strictly sub-pixel shell off beyond
//     30 m with Material.SetShaderPassEnabled("OUTLINE", false) on a per
//     material clone. Neither pass's math, tags, culling or state is changed.
Shader "Reptile/Ambient Character" {
    Properties {
        _MainTex ("MainTex", 2D) = "white" {}
        _Emission ("Emission", 2D) = "black" {}
        Light ("Light", Range(0, 1)) = 1.0
    }
    SubShader {
        Tags { "RenderType"="Opaque" }
        LOD 200

        // Depth pre-pass for back faces (exact original behavior).
        // R3: named so Material.SetShaderPassEnabled("OUTLINE", false) can skip
        // the shell on distant pedestrians (it is 0.07-0.23 px at 30 m).
        Pass {
            Name "OUTLINE"
            Tags { "LightMode" = "ForwardBase" }
            Cull Front
            ZWrite On
            ZTest LEqual
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #pragma multi_compile _ LOD_FADE_CROSSFADE
            #include "UnityCG.cginc"
            struct appdata {
                float4 vertex : POSITION;
                float3 normal : NORMAL;
            };
            struct v2f {
                float4 pos : SV_POSITION;
            };
            v2f vert (appdata v) {
                v2f o;
                // Depth-scaled outline shell (exact decompiled sequence in
                // programs.glsl program 00: w = smootherstep(clamp(
                // ((viewDepth - _ProjectionParams.y) * 0.6060606 - 0.8) * 5))
                // * 0.0056 + 0.0024, extruded along the object-space normal).
                float viewDepth = -mul(UNITY_MATRIX_MV, v.vertex).z;
                float x = clamp((viewDepth - _ProjectionParams.y) * 0.606060624 - 0.8, 0.0, 1.0) * 5.0;
                x = clamp(x, 0.0, 1.0);
                float w = x * x * (3.0 - 2.0 * x) * 0.0056 + 0.0024;
                float3 extruded = v.vertex.xyz + normalize(v.normal) * w;
                o.pos = UnityObjectToClipPos(float4(extruded, 1.0));
                return o;
            }
            fixed4 frag (v2f i) : SV_Target {
                // GT programs.glsl program 01 is the LOD_FADE_CROSSFADE
                // variant of this otherwise stencil-black fragment: it
                // dithers first, then writes the same black. Without it
                // the shell pops while the lit pass fades, leaving a
                // hard black halo.
                UNITY_APPLY_DITHER_CROSSFADE(i.pos.xy);
                return fixed4(0.0, 0.0, 0.0, 1.0);
            }
            ENDCG
        }

        Pass {
            Tags { "LightMode" = "ForwardBase" }
            Cull Back
            ZWrite On
            ZTest LEqual
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #pragma multi_compile_fwdbase
            #pragma multi_compile _ LOD_FADE_CROSSFADE
            #pragma multi_compile_local _ _BRC_EMISSION
            #include "UnityCG.cginc"
            #include "UnityLightingCommon.cginc"

            sampler2D _MainTex;
            sampler2D _Emission;
            // Ref uniform is `Light` (NOT _Light): live materials serialize
            // `Light: 0/1` and bind by exact name.
            half Light;

            uniform fixed3 LightColor;
            uniform fixed3 ShadowColor;

            struct appdata {
                float4 vertex : POSITION;
                float3 normal : NORMAL;
                float2 uv : TEXCOORD0;
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float2 uv : TEXCOORD0;
                half3 worldNormal : TEXCOORD1;
            };

            v2f vert (appdata v) {
                v2f o;
                o.pos = UnityObjectToClipPos(v.vertex);
                o.uv = v.uv;
                o.worldNormal = UnityObjectToWorldNormal(v.normal);
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                UNITY_APPLY_DITHER_CROSSFADE(i.pos.xy);
                // Ref lit program (programs.glsl 02) has NO shadow/fade code:
                // k = smootherstep(ndl*100) * Light (no atten term).
                half3 N = normalize(i.worldNormal);
                half3 L = _WorldSpaceLightPos0.xyz;         // B2: already unit in ForwardBase
                half ndl = dot(N, L);
                half band = smoothstep(0.0, 1.0, saturate(ndl * 100.0));
                half k = band * Light;
                half3 albedo = tex2D(_MainTex, i.uv).rgb;
                half3 lightColor0 = _LightColor0.rgb;
                half3 lit = lerp(ShadowColor, LightColor, k) * albedo * lightColor0;
                #ifdef _BRC_EMISSION
                    // Unbound "black" samples (0,0,0,1) -> only .rgb is used,
                    // so the OFF path is mathematically identical.
                    lit += tex2D(_Emission, i.uv).rgb;
                #endif
                return fixed4(lit, 1.0);
            }
            ENDCG
        }
    }
    FallBack "Diffuse"
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
// 2026-12-08 B1: FP16 + _BRC_EMISSION variant added (same cache-bust reason).
