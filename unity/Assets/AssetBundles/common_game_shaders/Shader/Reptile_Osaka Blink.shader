// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Scrolling-sign shader (Osaka): uv.x += _Time.y * _Speed + objectZ * worldTx;
// plain opaque texture sample.
Shader "Reptile/Osaka Blink" {
    Properties {
        [NoScaleOffset] _MainTex ("Texture", 2D) = "white" {}
        _Speed ("Speed", Float) = 0.0
    }
    SubShader {
        Tags { "RenderType"="Opaque" }
        LOD 200

        Pass {
            Cull Back
            ZWrite On
            ZTest LEqual
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #include "UnityCG.cginc"

            sampler2D _MainTex;
            float _Speed;

            struct appdata {
                float4 vertex : POSITION;
                float4 color : COLOR;
                float2 uv : TEXCOORD0;
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float2 uv : TEXCOORD0;
                // Ref: vs_TEXCOORD1 = in_COLOR0 (vertex color, NOT position).
                float4 vcolor : TEXCOORD1;
            };

            v2f vert (appdata v) {
                v2f o;
                o.pos = UnityObjectToClipPos(v.vertex);
                o.uv = v.uv;
                o.vcolor = v.color;
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                // Exact decompiled offset: uv.x + time scroll + color.z *
                // (worldOrigin.x + worldOrigin.y).
                float2 uv = i.uv;
                uv.x += _Time.y * _Speed
                      + i.vcolor.z * (unity_ObjectToWorld[3].x + unity_ObjectToWorld[3].y);
                return tex2D(_MainTex, uv);
            }
            ENDCG
        }
    }
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
