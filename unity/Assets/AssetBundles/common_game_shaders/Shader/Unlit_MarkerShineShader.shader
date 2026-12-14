// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Pulsing billboard marker. Vertex billboards around the object origin with a
// time-hash blink envelope scaled by _Size (port of the decompiled vertex
// program, incl. the sin(20t)/sin(1000t)/sin(40t-0.1) hash and cos(500t) wobble).
// Fragment draws a soft ring: pow(abs(uv-0.5)*0.5, 0.2) falloff, alpha 1 inside,
// discard outside — output _Color.
Shader "Unlit/MarkerShineShader" {
    Properties {
        _Color ("Color", Color) = (0,0,0,1)
        _Size ("Size", Float) = 4.0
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
            #include "UnityCG.cginc"

            fixed4 _Color;
            float _Size;

            struct appdata {
                float4 vertex : POSITION;
                float2 uv : TEXCOORD0;
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float2 uv : TEXCOORD0;
            };

            v2f vert (appdata v) {
                v2f o;
                // Time-hash blink envelope (exact decompiled sequence:
                // b1 from sin(40t-0.1), b2 from sin(20t), wobble from
                // cos(500t)*2.6 + sin(1000t) + 0.3).
                float tt = frac(_Time.x);
                float b1 = min(ceil(sin(tt * 40.0 - 0.1) + 0.98), 1.0);
                float b2 = ceil(sin(tt * 20.0) + 0.5);
                float w = clamp(cos(tt * 500.0) * 2.6 + sin(tt * 1000.0) + 0.3, 0.0, 1.0);
                float blink = (1.0 - b1) * (1.0 - b2) * w;

                float2 scaled = blink * _Size * v.vertex.xy;
                // Billboard around the object origin (view-aligned).
                float4 originWS = mul(unity_ObjectToWorld, float4(0.0, 0.0, 0.0, 1.0));
                float4 viewPos = mul(UNITY_MATRIX_V, originWS);
                viewPos.xy += scaled;
                o.pos = mul(UNITY_MATRIX_P, viewPos);
                o.uv = v.uv;
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                float2 d = (i.uv - 0.5) * 0.5;
                float ring = pow(abs(d.x), 0.2) + pow(abs(d.y), 0.2);
                ring = min(ring, 1.0);
                ring = 1.0 - ring;
                ring = ceil(ring);
                clip(ring - 0.5);
                return fixed4(_Color.rgb, ring);
            }
            ENDCG
        }
    }
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
