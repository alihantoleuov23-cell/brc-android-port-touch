// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// EasyDecal unlit alpha decal: raw texture sample, alpha blended, no depth
// write, double-sided. (Decompiled frag is a single tex2D.)
// Render state matches GT shader_info (cull Off / zWrite Off / zTest LEqual /
// offset -1,-1): the polygon offset was dropped by the first port and is
// restored here so the decal wins the depth test against its host surface.
Shader "Easy Decal/Unlit/ED Alpha" {
    Properties {
        _MainTex ("Texture", 2D) = "white" {}
    }
    SubShader {
        Tags { "IGNOREPROJECTOR"="true" "PreviewType"="Plane" "Queue"="Transparent" "RenderType"="Transparent" }
        LOD 200

        Pass {
            Cull Off
            ZWrite Off
            ZTest LEqual
            Blend SrcAlpha OneMinusSrcAlpha
            Offset -1, -1
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #include "UnityCG.cginc"

            sampler2D _MainTex;
            float4 _MainTex_ST;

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
                o.pos = UnityObjectToClipPos(v.vertex);
                o.uv = TRANSFORM_TEX(v.uv, _MainTex);
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                return tex2D(_MainTex, i.uv);
            }
            ENDCG
        }
    }
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
