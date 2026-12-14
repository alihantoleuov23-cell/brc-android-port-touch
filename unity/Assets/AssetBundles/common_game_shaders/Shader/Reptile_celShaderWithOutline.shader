// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Source math reverse-engineered from exports/shaders-ref/Reptile_celShaderWithOutline/{shader_info.json,programs.glsl}
// (Unity Platform 15 GLCore GLSL decompile of the original Windows DXBC shader).
// Render states (Cull Back, ZWrite On, ForwardBase + ShadowCaster + Front-cull outline)
// and ALL property names/defaults preserved so existing materials keep working.
//
// B2 (2026-12-09) perf pass — ZERO visual change:
//   * `ApplyHueShift` + the ramp/albedo/_LightColor0/shadow maths run in
//     half/fixed (positions, UVs, shadow coords and the dither `i.pos.xy`
//     stay float).
//   * The dead `float4 worldPos` interpolator is gone (the fragment never
//     read it).
//   * `normalize(_WorldSpaceLightPos0.xyz)` dropped — ForwardBase guarantees a
//     unit directional light direction.
Shader "Reptile/celShaderWithOutline" {
    Properties {
        _MainTex ("Texture", 2D) = "white" {}
        [NoScaleOffset] _RampTex ("Ramp", 2D) = "white" {}
        _Color ("Color", Color) = (1,1,1,1)
        _HueShift ("Shift Hue", Color) = (0,0,0,0)
        _ShadowBrightness ("Shadow Brightness", Range(0, 1)) = 0.2
        _CellShadeTendency ("CellShade Tendency", Range(-1, 1)) = 0
        _OutlineExtrusion ("Outline Extrusion", Float) = 0.01
        _OutlineColor ("Outline Color", Color) = (0,0,0,1)
    }
    SubShader {
        Tags { "RenderType"="Opaque" }
        LOD 200

        // Pass 0: cel base (ForwardBase, receives shadows)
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
                o.uv = v.uv;
                o.worldNormal = UnityObjectToWorldNormal(v.normal);
                TRANSFER_VERTEX_TO_FRAGMENT(o);
                return o;
            }

            // Shader Forge "Shift Hue" node, as found in the decompiled GLSL:
            // c += h.r*(c.yzx-c); c += h.g*(c.yzx-c); c += h.b*(c.zyx-c);
            half3 ApplyHueShift (half3 c, half3 h) {
                c = h.xxx * (c.yzx - c) + c;
                c = h.yyy * (c.yzx - c) + c;
                c = h.zzz * (c.zyx - c) + c;
                return c;
            }

            fixed4 frag (v2f i) : SV_Target {
                half3 lightDir = (half3)_WorldSpaceLightPos0.xyz;   // already unit
                half ndl = dot(normalize(i.worldNormal), lightDir) + (half)_CellShadeTendency;
                half3 ramp = (half3)tex2D(_RampTex, float2(saturate(ndl), 0.5)).rgb;
                half3 albedo = (half3)tex2D(_MainTex, i.uv).rgb;
                albedo = ApplyHueShift(albedo, (half3)_HueShift);
                half3 col = ramp * albedo * (half3)_LightColor0.rgb * (half3)_Color.rgb;
                half atten = (half)LIGHT_ATTENUATION(i);
                half shadow = clamp(max(atten, (half)_ShadowBrightness), 0.0, 1.0);
                col *= shadow;
                return fixed4(col, 1.0);
            }
            ENDCG
        }

        // Pass 1: shadow caster (unmodified depth; outline extrusion does NOT cast)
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
                SHADOW_CASTER_FRAGMENT(i)
            }
            ENDCG
        }

        // Pass 2: inverted-hull outline (Cull Front). Extrusion shrinks to 30%
        // within 1.65 m of the camera and is scaled by vertex color R, exactly
        // matching the decompiled vertex program.
        Pass {
            Cull Front
            ZWrite On
            ZTest LEqual
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #include "UnityCG.cginc"

            float _OutlineExtrusion;
            fixed4 _OutlineColor;

            struct appdata {
                float4 vertex : POSITION;
                float3 normal : NORMAL;
                float4 color : COLOR;
            };
            struct v2f {
                float4 pos : SV_POSITION;
            };

            v2f vert (appdata v) {
                v2f o;
                float3 camObj = mul(unity_WorldToObject, float4(_WorldSpaceCameraPos, 1.0)).xyz;
                float dist = distance(camObj, v.vertex.xyz);
                float extr = (dist < 1.65) ? _OutlineExtrusion * 0.3 : _OutlineExtrusion;
                float3 extruded = v.vertex.xyz + normalize(v.normal) * extr * v.color.r;
                o.pos = UnityObjectToClipPos(float4(extruded, 1.0));
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                return _OutlineColor;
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
