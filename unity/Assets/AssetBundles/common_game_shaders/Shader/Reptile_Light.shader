// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Soft additive glow quad (lamps, particles). Decompiled core:
//   fade = clamp((viewDepth - near - _Distance) / _Falloff, vertexColor.r, 1)
//   out = tex * _Power * fade   with OneMinusDstColor/One blending.
Shader "Reptile/Light" {
    Properties {
        _TintColor ("Tint Color", Color) = (0.5,0.5,0.5,0.5)
        _MainTex ("Particle Texture", 2D) = "white" {}
        _InvFade ("Soft Particles Factor", Range(0.01, 3)) = 1.0
        _Power ("Power", Float) = 2.0
        // NOTE: Header()/ASEEnd attributes from the original ShaderForge source
        // are cosmetic and intentionally not reproduced.
        _Falloff ("Falloff", Float) = 0.1
        _Distance ("Distance", Float) = 1.0
        [HideInInspector] _texcoord ("", 2D) = "white" {}
    }
    SubShader {
        Tags { "IGNOREPROJECTOR"="true" "PreviewType"="Plane" "Queue"="Transparent" "RenderType"="Transparent" }
        LOD 200

        Pass {
            Cull Off
            ZWrite Off
            ZTest LEqual
            // Ref blend state colorMask 14 (RGB-only; alpha channel untouched).
            ColorMask RGB
            Blend OneMinusDstColor One
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #include "UnityCG.cginc"

            sampler2D _MainTex;
            float4 _MainTex_ST;
            float _Power;
            float _Falloff;
            float _Distance;

            struct appdata {
                float4 vertex : POSITION;
                float4 color : COLOR;
                float4 uv : TEXCOORD0;
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float4 color : TEXCOORD0;
                float2 uv : TEXCOORD1;
                float viewDepth : TEXCOORD2;
            };

            v2f vert (appdata v) {
                v2f o;
                o.pos = UnityObjectToClipPos(v.vertex);
                o.color = v.color;
                o.uv = TRANSFORM_TEX(v.uv.xy, _MainTex);
                o.viewDepth = o.pos.w;
                COMPUTE_EYEDEPTH(o.viewDepth);
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                float fade = (i.viewDepth - _ProjectionParams.y - _Distance) / _Falloff;
                fade = clamp(fade, i.color.r, 1.0);
                fixed4 tex = tex2D(_MainTex, i.uv) * _Power;
                return tex * fade;
            }
            ENDCG
        }
    }
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
