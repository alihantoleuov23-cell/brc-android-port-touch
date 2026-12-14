// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Base cel shader WITHOUT outline (props/characters use this for parts that
// must not be outlined). Math identical to the _CellShadeTendency + 0.5 biased
// NdotL -> _RampTex lookup found in exports/shaders-ref/Reptile_CelShader/.
//
// B2 (2026-12-09) perf pass — ZERO visual change: `ApplyHueShift` and the
// ramp/albedo/_LightColor0/_Color/shadow maths run in half/fixed (positions,
// UVs, shadow coords and the dither `i.pos.xy` stay float) and the redundant
// `normalize(_WorldSpaceLightPos0.xyz)` is dropped (ForwardBase already
// supplies a unit directional light direction).
Shader "Reptile/CelShader" {
    Properties {
        _MainTex ("Texture", 2D) = "white" {}
        [NoScaleOffset] _RampTex ("Ramp", 2D) = "white" {}
        _Color ("Color", Color) = (1,1,1,1)
        _HueShift ("Shift Hue", Color) = (0,0,0,0)
        _ShadowBrightness ("Shadow Brightness", Range(0, 1)) = 0.2
        _CellShadeTendency ("CellShade Tendency", Range(-1, 1)) = 0
    }
    SubShader {
        Tags { "RenderType"="Opaque" }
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
            #include "UnityCG.cginc"
            #include "Lighting.cginc"
            #include "AutoLight.cginc"

            sampler2D _MainTex;
            float4 _MainTex_ST;
            sampler2D _RampTex;
            fixed4 _Color;
            fixed3 _HueShift;
            float _ShadowBrightness;
            float _CellShadeTendency;

            struct appdata {
                float4 vertex : POSITION;
                float3 normal : NORMAL;
                float2 uv : TEXCOORD0;
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float2 uv : TEXCOORD0;
                half3 worldNormal : TEXCOORD1;
                LIGHTING_COORDS(2,3)
            };

            v2f vert (appdata v) {
                v2f o;
                o.pos = UnityObjectToClipPos(v.vertex);
                o.uv = TRANSFORM_TEX(v.uv, _MainTex);
                o.worldNormal = UnityObjectToWorldNormal(v.normal);
                TRANSFER_VERTEX_TO_FRAGMENT(o);
                return o;
            }

            half3 ApplyHueShift (half3 c, half3 h) {
                c = h.xxx * (c.yzx - c) + c;
                c = h.yyy * (c.yzx - c) + c;
                c = h.zzz * (c.zyx - c) + c;
                return c;
            }

            fixed4 frag (v2f i) : SV_Target {
                UNITY_APPLY_DITHER_CROSSFADE(i.pos.xy);
                half3 lightDir = (half3)_WorldSpaceLightPos0.xyz;   // already unit
                // NOTE: +0.5 bias here (base CelShader), unlike withOutline's +0.0.
                half ndl = dot(normalize(i.worldNormal), lightDir) + (half)_CellShadeTendency + 0.5;
                half3 ramp = (half3)tex2D(_RampTex, float2(saturate(ndl), 0.5)).rgb;
                half3 albedo = (half3)tex2D(_MainTex, i.uv).rgb;
                albedo = ApplyHueShift(albedo, (half3)_HueShift);
                half3 col = ramp * albedo * (half3)_LightColor0.rgb * (half3)_Color.rgb;
                half atten = (half)LIGHT_ATTENUATION(i);
                col *= clamp(max(atten, (half)_ShadowBrightness), 0.0, 1.0);
                return fixed4(col, 1.0);
            }
            ENDCG
        }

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
            #pragma multi_compile _ LOD_FADE_CROSSFADE
            #include "UnityCG.cginc"
            struct appdata {
                float4 vertex : POSITION;
                float3 normal : NORMAL;
            };
            struct v2f {
                V2F_SHADOW_CASTER;
            };
            v2f vert (appdata v) {
                v2f o;
                TRANSFER_SHADOW_CASTER_NORMALOFFSET(o)
                return o;
            }
            fixed4 frag (v2f i) : SV_Target {
                UNITY_APPLY_DITHER_CROSSFADE(i.pos.xy);
                SHADOW_CASTER_FRAGMENT(i)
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
