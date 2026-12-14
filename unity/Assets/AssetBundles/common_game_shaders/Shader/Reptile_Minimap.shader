// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Height-tinted minimap blit: lerp(_ColorLow, _ColorHigh, saturate((worldY +
// _Offset) / _Scale)). The _MainTex property is kept for compatibility (the
// decompiled fragment samples nothing).
Shader "Reptile/Minimap" {
    Properties {
        _MainTex ("MainTex", 2D) = "white" {}
        _ColorLow ("Color Low", Color) = (1,1,1,1)
        _ColorHigh ("Color High", Color) = (1,1,1,1)
        _Offset ("Height Offset", Float) = 5000.0
        _Scale ("Height Scale", Float) = 100.0
    }
    SubShader {
        Tags { "LightMode"="ForwardBase" "Queue"="Transparent" "RenderType"="Transparent" }
        LOD 200

        Pass {
            Tags { "LightMode" = "ForwardBase" }
            Cull Back
            ZWrite On
            ZTest LEqual
            Blend SrcAlpha OneMinusSrcAlpha
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #include "UnityCG.cginc"

            fixed4 _ColorLow;
            fixed4 _ColorHigh;
            float _Offset;
            float _Scale;

            struct appdata {
                float4 vertex : POSITION;
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float3 worldPos : TEXCOORD0;
            };

            v2f vert (appdata v) {
                v2f o;
                float4 wp = mul(unity_ObjectToWorld, v.vertex);
                o.pos = mul(UNITY_MATRIX_VP, wp);
                o.worldPos = wp.xyz;
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                float t = saturate((i.worldPos.y + _Offset) / _Scale);
                return lerp(_ColorLow, _ColorHigh, t);
            }
            ENDCG
        }
    }
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
