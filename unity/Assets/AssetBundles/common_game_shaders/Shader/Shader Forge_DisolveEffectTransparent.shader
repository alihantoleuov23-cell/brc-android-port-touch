// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Transparent dissolve (graffiti vanish, ghost effects). Decompiled core:
//   dissolve discard (luma * TEXCOORD0.z - 0.5)
//   col = ramp(NdotL) * _Color * vertexColor.rgb
//   alpha = vertexColor.a * _Color.a
Shader "Shader Forge/DisolveEffectTransparent" {
    Properties {
        _DisolveTex ("DisolveTex", 2D) = "white" {}
        _Color ("Color", Color) = (0.5,0.5,0.5,1)
        _Ramp ("Ramp", 2D) = "white" {}
        [HideInInspector] _Cutoff ("Alpha cutoff", Range(0, 1)) = 0.5
    }
    SubShader {
        // Ref: QUEUE Transparent, RenderType Transparent (NOT cutout queue).
        Tags { "Queue"="Transparent" "RenderType"="Transparent" }
        LOD 200

        Pass {
            Tags { "LightMode" = "ForwardBase" }
            Cull Back
            // Ref zwrite Off (transparent dissolve, no depth write).
            ZWrite Off
            ZTest LEqual
            Blend SrcAlpha OneMinusSrcAlpha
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

            struct appdata {
                float4 vertex : POSITION;
                float3 normal : NORMAL;
                float4 color : COLOR;
                float4 uv : TEXCOORD0;
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float4 color : TEXCOORD0;
                float4 uv : TEXCOORD1;
                float3 worldNormal : TEXCOORD2;
                float4 worldPos : TEXCOORD3;
                LIGHTING_COORDS(4,5)
            };

            v2f vert (appdata v) {
                v2f o;
                o.pos = UnityObjectToClipPos(v.vertex);
                o.color = v.color;
                o.uv = v.uv;
                o.worldNormal = UnityObjectToWorldNormal(v.normal);
                o.worldPos = mul(unity_ObjectToWorld, v.vertex);
                TRANSFER_VERTEX_TO_FRAGMENT(o);
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                float2 duv = i.uv.xy * _DisolveTex_ST.xy + _DisolveTex_ST.zw;
                float3 d = tex2D(_DisolveTex, duv).rgb;
                clip(dot(d, float3(0.3, 0.59, 0.11)) * i.uv.z - 0.5);
                float3 N = normalize(i.worldNormal);
                // Ref: shadow multiplies NdotL BEFORE the ramp lookup.
                float ndl = dot(N, normalize(_WorldSpaceLightPos0.xyz)) * LIGHT_ATTENUATION(i);
                float3 ramp = tex2D(_Ramp, ndl * _Ramp_ST.xy + _Ramp_ST.zw).rgb;
                float3 col = ramp * _Color.rgb * i.color.rgb;
                return fixed4(col, i.color.a * _Color.a);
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
