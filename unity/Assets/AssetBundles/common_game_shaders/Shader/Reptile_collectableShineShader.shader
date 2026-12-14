// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Flat-color shine used on collectables. The decompiled fragment outputs
// _Color unconditionally (_AnimateSpeed is animated C#-side via material
// property blocks on other shaders / reserved for parity — kept for compat).
Shader "Reptile/collectableShineShader" {
    Properties {
        _Color ("Color", Color) = (1,1,1,1)
        _AnimateSpeed (" Animate Speed", Float) = 1.0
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
            #pragma multi_compile _ LOD_FADE_CROSSFADE
            #include "UnityCG.cginc"

            fixed4 _Color;

            struct appdata {
                float4 vertex : POSITION;
            };
            struct v2f {
                float4 pos : SV_POSITION;
            };

            v2f vert (appdata v) {
                v2f o;
                o.pos = UnityObjectToClipPos(v.vertex);
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                // Dither first (LOD_FADE_CROSSFADE) so the collectable fades
                // instead of popping when its LODGroup crossfades.
                UNITY_APPLY_DITHER_CROSSFADE(i.pos.xy);
                return _Color;
            }
            ENDCG
        }
    }
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
