// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Sun occlusion-replacement shader (see Reptile/SunFlareGPU): the occlusion
// camera renders the scene with this override into the global _RenderTexture
// that Reptile/ReptileLensFlare samples. Ground truth (exports/shaders-ref,
// GLCore programs 00/01) is TWO subshaders selected by RenderType:
//   - RenderType=Opaque (Queue Transparent): outputs BLACK (occluders).
//   - RenderType=SunFlare (Queue Geometry): outputs WHITE (the sun itself).
// So the occlusion RT holds a white sun disc on black; the lens flare fades
// with the center sample. Alpha = tex.a * vertexColor.a in both (identical
// to ground truth). Do NOT collapse to one subshader: a single WHITE
// subshader renders everything white, occlusion reads 1 everywhere, and the
// flare burns at full brightness through the whole frame.
Shader "Reptile/SunFlareReplacement" {
    Properties {
        _MainTex ("Albedo (RGB)", 2D) = "white" {}
    }
    // Occluders (opaque): encode as black.
    SubShader {
        Tags { "FORCENOSHADOWCASTING"="true" "IGNOREPROJECTOR"="true" "Queue"="Transparent" "RenderType"="Opaque" }
        LOD 200

        Pass {
            Cull Off
            ZWrite Off
            ZTest Off
            Blend SrcAlpha OneMinusSrcAlpha
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #include "UnityCG.cginc"

            sampler2D _MainTex;
            float4 _MainTex_ST;

            struct appdata {
                float4 vertex : POSITION;
                float4 color : COLOR;
                float2 uv : TEXCOORD0;
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float4 color : TEXCOORD0;
                float2 uv : TEXCOORD1;
            };

            v2f vert (appdata v) {
                v2f o;
                o.pos = UnityObjectToClipPos(v.vertex);
                o.color = v.color;
                o.uv = TRANSFORM_TEX(v.uv, _MainTex);
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                float a = tex2D(_MainTex, i.uv).a * i.color.a;
                return fixed4(0.0, 0.0, 0.0, a);
            }
            ENDCG
        }
    }
    // The sun billboard itself (RenderType=SunFlare): encode as white.
    SubShader {
        Tags { "FORCENOSHADOWCASTING"="true" "IGNOREPROJECTOR"="true" "Queue"="Geometry" "RenderType"="SunFlare" }
        LOD 200

        Pass {
            Cull Off
            ZWrite Off
            ZTest Off
            Blend SrcAlpha OneMinusSrcAlpha
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #include "UnityCG.cginc"

            sampler2D _MainTex;
            float4 _MainTex_ST;

            struct appdata {
                float4 vertex : POSITION;
                float4 color : COLOR;
                float2 uv : TEXCOORD0;
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float4 color : TEXCOORD0;
                float2 uv : TEXCOORD1;
            };

            v2f vert (appdata v) {
                v2f o;
                o.pos = UnityObjectToClipPos(v.vertex);
                o.color = v.color;
                o.uv = TRANSFORM_TEX(v.uv, _MainTex);
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                float a = tex2D(_MainTex, i.uv).a * i.color.a;
                return fixed4(1.0, 1.0, 1.0, a);
            }
            ENDCG
        }
    }
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
