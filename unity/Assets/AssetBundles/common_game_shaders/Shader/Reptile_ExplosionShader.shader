// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Explosion / energy-burst shader. Decompiled core:
//   dissolve discard (luma(_DisolveTex) * TEXCOORD0.z - 0.5)
//   rampUv = NdotL (+ shadowmap * atten in the ADD pass)
//   rampCol = tex2D(_Ramp, rampUv)
//   selector = TEXCOORD0.w + TEXCOORD0.y:
//     selector >= 1  -> _Color2,  selector <= 1 -> white overrides ramp
//     (both can hold at exactly 1: _Color2 wins, matching the decompile)
//   rgb = rampCol * selectorColor  (alpha 1, opaque cutout)
//
// B2 (2026-12-09) perf pass — ZERO visual change:
//   * FP16 lighting (NdotL x LIGHT_ATTENUATION + ramp/selector colour chain);
//     the dissolve luma/clip test stays float.
//   * `_DisolveTex_ST` applied once in the vertex shader in all three passes.
//   * The dead `float4 worldPos` interpolator (never read) is gone.
//   * ForwardBase drops `normalize(_WorldSpaceLightPos0.xyz)` (already unit);
//     ForwardAdd keeps it (positional lights are NOT pre-normalised).
Shader "Reptile/ExplosionShader" {
    Properties {
        _DisolveTex ("DisolveTex", 2D) = "white" {}
        _Color ("Color", Color) = (0.5,0.5,0.5,1)
        _Color2 ("Color", Color) = (0.5,0.5,0.5,1)
        _Ramp ("Ramp", 2D) = "white" {}
        _ColorCutoff ("Color cutoff", Range(0, 1)) = 0.5
        _Cutoff ("Alpha cutoff", Range(0, 1)) = 0.5
    }
    SubShader {
        Tags { "Queue"="AlphaTest" "RenderType"="TransparentCutout" }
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

            sampler2D _DisolveTex;
            float4 _DisolveTex_ST;
            sampler2D _Ramp;
            float4 _Ramp_ST;
            fixed4 _Color;
            fixed4 _Color2;

            struct appdata {
                float4 vertex : POSITION;
                float3 normal : NORMAL;
                float4 uv : TEXCOORD0;
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float4 uv : TEXCOORD0;
                float3 worldNormal : TEXCOORD1;
                // B2: _DisolveTex_ST applied once in the vertex shader
                // (replaces the dropped, never-read worldPos interpolator).
                float2 disolveUV : TEXCOORD2;
                LIGHTING_COORDS(3,4)
            };

            v2f vert (appdata v) {
                v2f o;
                o.pos = UnityObjectToClipPos(v.vertex);
                o.uv = v.uv;
                o.worldNormal = UnityObjectToWorldNormal(v.normal);
                o.disolveUV = v.uv.xy * _DisolveTex_ST.xy + _DisolveTex_ST.zw;
                TRANSFER_VERTEX_TO_FRAGMENT(o);
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                float3 d = tex2D(_DisolveTex, i.disolveUV).rgb;
                clip(dot(d, float3(0.3, 0.59, 0.11)) * i.uv.z - 0.5);
                half3 N = normalize(i.worldNormal);
                // B2: FP16 lighting, `_WorldSpaceLightPos0` already unit here.
                half ndl = dot(N, (half3)_WorldSpaceLightPos0.xyz);
                ndl *= (half)LIGHT_ATTENUATION(i);
                half3 ramp = (half3)tex2D(_Ramp, ndl * _Ramp_ST.xy + _Ramp_ST.zw).rgb;
                half selector = (half)(i.uv.w + i.uv.y);
                half3 selectorColor = (selector >= 1.0) ? (half3)_Color2.rgb : (half3)_Color.rgb;
                half3 rampPart = (selector <= 1.0) ? half3(1.0, 1.0, 1.0) : ramp;
                return fixed4(rampPart * selectorColor, 1.0);
            }
            ENDCG
        }

        Pass {
            Tags { "LightMode" = "ForwardAdd" }
            Cull Back
            ZWrite On
            ZTest LEqual
            Blend One One
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #pragma multi_compile_fwdadd
            #include "UnityCG.cginc"
            #include "Lighting.cginc"
            #include "AutoLight.cginc"

            sampler2D _DisolveTex;
            float4 _DisolveTex_ST;
            sampler2D _Ramp;
            float4 _Ramp_ST;
            fixed4 _Color;
            fixed4 _Color2;

            struct appdata {
                float4 vertex : POSITION;
                float3 normal : NORMAL;
                float4 uv : TEXCOORD0;
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float4 uv : TEXCOORD0;
                float3 worldNormal : TEXCOORD1;
                // B2: _DisolveTex_ST applied once in the vertex shader.
                float2 disolveUV : TEXCOORD2;
                LIGHTING_COORDS(3,4)
            };

            v2f vert (appdata v) {
                v2f o;
                o.pos = UnityObjectToClipPos(v.vertex);
                o.uv = v.uv;
                o.worldNormal = UnityObjectToWorldNormal(v.normal);
                o.disolveUV = v.uv.xy * _DisolveTex_ST.xy + _DisolveTex_ST.zw;
                TRANSFER_VERTEX_TO_FRAGMENT(o);
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                float3 d = tex2D(_DisolveTex, i.disolveUV).rgb;
                clip(dot(d, float3(0.3, 0.59, 0.11)) * i.uv.z - 0.5);
                half3 N = normalize(i.worldNormal);
                // B2: ForwardAdd light positions need the float normalize.
                half ndl = dot(N, (half3)normalize(_WorldSpaceLightPos0.xyz));
                ndl *= (half)LIGHT_ATTENUATION(i);
                half3 ramp = (half3)tex2D(_Ramp, ndl * _Ramp_ST.xy + _Ramp_ST.zw).rgb;
                half selector = (half)(i.uv.w + i.uv.y);
                half3 selectorColor = (selector >= 1.0) ? (half3)_Color2.rgb : (half3)_Color.rgb;
                half3 rampPart = (selector <= 1.0) ? half3(1.0, 1.0, 1.0) : ramp;
                return fixed4(rampPart * selectorColor * (half3)_LightColor0.rgb, 1.0);
            }
            ENDCG
        }

        Pass {
            Tags { "LightMode" = "ShadowCaster" }
            Cull Back
            ZWrite On
            ZTest LEqual
            Offset 1, 1
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #pragma multi_compile_shadowcaster
            #include "UnityCG.cginc"

            sampler2D _DisolveTex;
            float4 _DisolveTex_ST;

            struct appdata {
                float4 vertex : POSITION;
                float3 normal : NORMAL;
                float4 uv : TEXCOORD0;
            };
            struct v2f {
                V2F_SHADOW_CASTER;
                float4 uv : TEXCOORD1;
                float2 disolveUV : TEXCOORD2;   // B2: _DisolveTex_ST applied in vert
            };
            v2f vert (appdata v) {
                v2f o;
                TRANSFER_SHADOW_CASTER_NORMALOFFSET(o)
                o.uv = v.uv;
                o.disolveUV = v.uv.xy * _DisolveTex_ST.xy + _DisolveTex_ST.zw;
                return o;
            }
            fixed4 frag (v2f i) : SV_Target {
                float3 d = tex2D(_DisolveTex, i.disolveUV).rgb;
                clip(dot(d, float3(0.3, 0.59, 0.11)) * i.uv.z - 0.5);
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
