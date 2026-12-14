// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Lens-flare texture blit: tex * vertex color, additive.
Shader "Reptile/ReptileLensFlare" {
    // No property block on purpose (it must stay absent): the engine feeds _FlareTexture; a declared "white" default rendered the sun as a white square (docs/SHADERS.md §19).
    SubShader {
        Tags { "RenderType"="Overlay" }
        LOD 200

        Pass {
            Cull Off
            ZWrite Off
            // Ref zTest Always (X-ray silhouette visible through walls).
            ZTest Always
            Blend One One
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #include "UnityCG.cginc"

            sampler2D _FlareTexture;
            float4 _FlareTexture_ST;

            // Sun-occlusion term (ground truth programs.glsl): SunFlareGPU
            // renders the occlusion camera with SunFlareReplacement into the
            // global _RenderTexture (white sun disc on black occluders) and
            // Awake() publishes it via Shader.SetGlobalTexture. The blurred
            // center sample fades the flare: 1 in open sky, 0 when occluded.
            // Do NOT drop this: without it the flare burns at full vertex
            // color through every frame.
            sampler2D _RenderTexture;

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
                // Ground-truth occlusion curve (programs.glsl fab5d625d822):
                // x*1.27339864, clamp 0..1, smoothstep t*t*(3-2t).
                float occ = tex2Dlod(_RenderTexture, float4(0.5, 0.5, 0.0, 6.0)).x * 1.27339864;
                occ = clamp(occ, 0.0, 1.0);
                occ = occ * occ * (3.0 - 2.0 * occ);
                o.color = v.color * occ;
                // Ref vertex applies _FlareTexture_ST (programs.glsl).
                o.uv = TRANSFORM_TEX(v.uv, _FlareTexture);
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                return tex2D(_FlareTexture, i.uv) * i.color;
            }
            ENDCG
        }
    }
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
