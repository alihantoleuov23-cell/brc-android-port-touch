// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Tayx Graphy debug-graph shader (FPS/audio/RAM overlays). Near-verbatim port
// of exports/shaders-ref/Graphy_Graph_Mobile/programs.glsl:
//   GraphValues[] float array + GraphValues_Length int are set from C#
//   (G_GraphShader.SetFloatArray/SetInt) — declared as bare uniforms, exactly
//   like the original (Average likewise has no material property).
// Color logic: value >= _GoodThreshold -> _GoodColor, >= _CautionThreshold ->
// _CautionColor, else _CriticalColor; threshold/average marker lines in white/
// caution/good; edge fade; alpha 0 above the graph line.
// This is a DEBUG overlay (not used in release builds); kept functional so
// development builds can profile on-device.
Shader "Graphy/Graph Standard" {
    Properties {
        [PerRendererData] _MainTex ("Sprite Texture", 2D) = "white" {}
        _Color ("Tint", Color) = (1,1,1,1)
        [MaterialToggle] PixelSnap ("Pixel snap", Float) = 0
        _GoodColor ("Good Color", Color) = (1,1,1,1)
        _CautionColor ("Caution Color", Color) = (1,1,1,1)
        _CriticalColor ("Critical Color", Color) = (1,1,1,1)
        _GoodThreshold ("Good Threshold", Float) = 0.5
        _CautionThreshold ("Caution Threshold", Float) = 0.25
    }
    SubShader {
        Tags { "CanUseSpriteAtlas"="true" "IGNOREPROJECTOR"="true" "PreviewType"="Plane" "Queue"="Transparent" "RenderType"="Transparent" }
        LOD 200

        Pass {
            Cull Off
            ZWrite Off
            ZTest Always
            Blend One OneMinusSrcAlpha
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #include "UnityCG.cginc"

            sampler2D _MainTex;
            fixed4 _Color;
            fixed4 _GoodColor;
            fixed4 _CautionColor;
            fixed4 _CriticalColor;
            float _GoodThreshold;
            float _CautionThreshold;

            // Driven from C# (Tayx.Graphy.G_GraphShader); no material properties.
            uniform float GraphValues[512];
            uniform float GraphValues_Length;
            uniform float Average;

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
                o.uv = v.uv;
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                float idx = floor(i.uv.x * GraphValues_Length);
                float gval = GraphValues[(int)idx];

                fixed4 col = i.color * _GoodColor;
                fixed4 cautionC = i.color * _CautionColor;
                fixed4 criticalC = i.color * _CriticalColor;
                cautionC = (_CautionThreshold < gval) ? cautionC : criticalC;
                col = (_GoodThreshold < gval) ? col : cautionC;

                float h = i.uv.y * 0.3 / max(gval, 1e-5);
                h *= col.a;
                float above = gval - i.uv.y;
                float inRange = (4.0 / max(GraphValues_Length - 1.0, 1.0)) < above ? h : col.a;
                float alpha = (gval < i.uv.y) ? 0.0 : inRange;

                // Marker lines for average / thresholds ([center-0.02, center) bands).
                float3 centers = float3(Average, _CautionThreshold, _GoodThreshold);
                float3 inBandLo = step(centers - 0.02, i.uv.yyy);
                float3 inBandHi = step(i.uv.yyy, centers);
                if (inBandLo.x * inBandHi.x > 0.5) col = fixed4(1.0, 1.0, 1.0, 1.0);
                if (inBandLo.y * inBandHi.y > 0.5) col = _CautionColor;
                if (inBandLo.z * inBandHi.z > 0.5) col = _GoodColor;

                // Edge fade near u = 0 and u = 1.
                float edgeL = (i.uv.x - 0.03) * 33.33 + 1.0;
                float edgeR = (1.0 - i.uv.x) * 33.33;
                float edgeA = alpha;
                if (i.uv.x > 0.97) edgeA = edgeR * col.a;
                if (i.uv.x < 0.03) edgeA = edgeL * col.a;

                fixed4 tex = tex2D(_MainTex, i.uv);
                col *= tex;
                return fixed4(edgeA * col.rgb, edgeA);
            }
            ENDCG
        }
    }
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
