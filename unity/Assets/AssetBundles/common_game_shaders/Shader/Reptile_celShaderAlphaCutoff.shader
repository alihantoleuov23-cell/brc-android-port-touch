// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Alpha-tested cel variant: discards where _MainTex.a < _AlphaCutoff, then the
// same +0.5-biased NdotL -> _RampTex lookup as Reptile/CelShader, with the
// cutout-aware shadow caster from exports/shaders-ref/Reptile_celShaderAlphaCutoff/.
//
// B2 (2026-12-09) perf pass — ZERO visual change: ramp/albedo/_LightColor0/
// _Color/shadow maths run in half/fixed (positions, UVs, shadow coords stay
// float) and `normalize(_WorldSpaceLightPos0.xyz)` is dropped (ForwardBase
// already supplies a unit directional light direction).
Shader "Reptile/celShaderAlphaCutoff" {
    Properties {
        _MainTex ("Texture", 2D) = "white" {}
        [NoScaleOffset] _RampTex ("Ramp", 2D) = "white" {}
        _Color ("Color", Color) = (1,1,1,1)
        _ShadowBrightness ("Shadow Brightness", Range(0, 1)) = 0.2
        _AlphaCutoff ("Alpha Cutoff", Range(0, 1)) = 0.5
    }
    SubShader {
        // Ref FORWARDBASE pass QUEUE is Transparent (opaque-blend cutout in
        // the transparent queue) — matched exactly.
        Tags { "RenderType"="TransparentCutout" "Queue"="Transparent" }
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
            #include "UnityCG.cginc"
            #include "Lighting.cginc"
            #include "AutoLight.cginc"

            sampler2D _MainTex;
            float4 _MainTex_ST;
            sampler2D _RampTex;
            fixed4 _Color;
            float _ShadowBrightness;
            float _AlphaCutoff;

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

            fixed4 frag (v2f i) : SV_Target {
                fixed4 tex = tex2D(_MainTex, i.uv);
                clip(tex.a - _AlphaCutoff);
                half3 lightDir = (half3)_WorldSpaceLightPos0.xyz;   // already unit
                half ndl = dot(normalize(i.worldNormal), lightDir) + 0.5;
                half3 ramp = (half3)tex2D(_RampTex, float2(saturate(ndl), 0.5)).rgb;
                half3 col = ramp * (half3)tex.rgb * (half3)_LightColor0.rgb * (half3)_Color.rgb;
                half atten = (half)LIGHT_ATTENUATION(i);
                col *= clamp(max(atten, (half)_ShadowBrightness), 0.0, 1.0);
                return fixed4(col, tex.a);
            }
            ENDCG
        }

        // Cutout-aware shadow caster: same alpha test as the base pass.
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
            #include "UnityCG.cginc"

            sampler2D _MainTex;
            float4 _MainTex_ST;
            float _AlphaCutoff;

            struct appdata {
                float4 vertex : POSITION;
                float3 normal : NORMAL;
                float2 uv : TEXCOORD0;
            };
            struct v2f {
                V2F_SHADOW_CASTER;
                float2 uv : TEXCOORD1;
            };
            v2f vert (appdata v) {
                v2f o;
                TRANSFER_SHADOW_CASTER_NORMALOFFSET(o)
                o.uv = TRANSFORM_TEX(v.uv, _MainTex);
                return o;
            }
            fixed4 frag (v2f i) : SV_Target {
                clip(tex2D(_MainTex, i.uv).a - _AlphaCutoff);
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
