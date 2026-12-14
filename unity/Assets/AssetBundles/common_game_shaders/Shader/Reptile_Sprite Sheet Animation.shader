// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Sprite-sheet flipbook: the frame index derives from vertex color R + time,
// (colorR + _Time.y) * _Speed wrapped into [0, _Max), shifting uv.x by
// frame/_Max. Exact port of the decompiled vertex program.
Shader "Reptile/Sprite Sheet Animation" {
    Properties {
        [NoScaleOffset] _MainTex ("Texture", 2D) = "white" {}
        _Max ("Max. Frames", Float) = 4.0
        _Speed ("Speed", Float) = 1.0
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
            float _Max;
            float _Speed;

            struct appdata {
                float4 vertex : POSITION;
                float4 color : COLOR;
                float2 uv : TEXCOORD0;
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float2 uv : TEXCOORD0;
            };

            // Signed fmod helper reproducing the decompiled wrap sequence.
            float Wrap01Signed (float x) {
                float ax = abs(x);
                float f = frac(ax);
                return (x >= -x) ? f : -f;
            }

            v2f vert (appdata v) {
                v2f o;
                o.pos = UnityObjectToClipPos(v.vertex);
                float cols = floor(_Max);
                float f = Wrap01Signed(((v.color.r + _Time.y) * _Speed) / cols);
                f = trunc(f * cols) / _Max;
                f = Wrap01Signed(f) * _Max;
                o.uv = float2(v.uv.x + f / _Max, v.uv.y);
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
