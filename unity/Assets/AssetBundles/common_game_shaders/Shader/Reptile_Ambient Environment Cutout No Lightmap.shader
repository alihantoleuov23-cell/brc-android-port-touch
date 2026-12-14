// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Cutout + "No Lightmap" combination: fixed 0.5 discard, then the No-Lightmap
// lighting core (no _SelfShadowOpacity, no _Tendency bias).
//
// B1 (2026-12-08) perf pass — ZERO visual change:
//   * FP16 (half/fixed) for colour + lighting ALU on Adreno 740. Positions,
//     UVs, LIGHTING_COORDS/shadow coords and every UNITY_MATRIX transform stay
//     float.
//   * `_BRC_EMISSION` (multi_compile_local => both variants always compiled)
//     skips the _Emission fetch when no emission texture is bound. Only .rgb
//     is read, so the OFF path is bit-identical (unbound "black" = (0,0,0,1)
//     contributes 0 to rgb). Kept in sync by SyncEmissionKeywords.cs.
// B2 (2026-12-09): dropped the dead `float4 worldPos` interpolator (never read
// by frag) and the redundant `normalize(_WorldSpaceLightPos0.xyz)` (ForwardBase
// guarantees a unit directional light direction).
Shader "Reptile/Ambient Environment Cutout No Lightmap" {
    Properties {
        _MainTex ("MainTex", 2D) = "white" {}
        _Emission ("Emission", 2D) = "black" {}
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
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #pragma multi_compile_fwdbase
            #pragma multi_compile _ LOD_FADE_CROSSFADE
            #pragma multi_compile_local _ _BRC_EMISSION
            #include "UnityCG.cginc"
            #include "Lighting.cginc"
            #include "AutoLight.cginc"

            sampler2D _MainTex;
            float4 _MainTex_ST;
            sampler2D _Emission;
            half _Opacity;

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
                LIGHTING_COORDS(3,4)
            };

            v2f vert (appdata v) {
                v2f o;
                o.pos = UnityObjectToClipPos(v.vertex);
                o.uv = TRANSFORM_TEX(v.uv, _MainTex);
                o.worldNormal = UnityObjectToWorldNormal(v.normal);
                TRANSFER_VERTEX_TO_FRAGMENT(o);
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                // GT programs.glsl 395-424 dithers BEFORE the alpha
                // test (same ordering as Reptile/Ambient Environment
                // Cutout): a crossfaded-away fragment never reaches the
                // alpha fetch or the attenuation/shadow lookups.
                UNITY_APPLY_DITHER_CROSSFADE(i.pos.xy);
                fixed4 tex = tex2D(_MainTex, i.uv);
                clip(tex.a - 0.5);
                half atten = LIGHT_ATTENUATION(i);
                half3 N = normalize(i.worldNormal);
                half3 L = _WorldSpaceLightPos0.xyz;         // B2: already unit in ForwardBase
                half ndl = dot(N, L);
                half band = smoothstep(0.0, 1.0, saturate(ndl * 100.0));
                half k = atten * _Opacity * band;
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
    }
    FallBack "Transparent/Cutout/Diffuse"
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
// 2026-12-08 B1: FP16 + _BRC_EMISSION variant added (same cache-bust reason).
