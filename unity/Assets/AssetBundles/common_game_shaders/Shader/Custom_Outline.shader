// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Standalone inverted-hull outline used on enemy/character parts (see
// exports/shaders-ref/Custom_Outline/). Extrusion grows with camera distance
// (+5 m bias, 20% factor) and compensates FOV via 40/(_FOV+80), scaled by
// vertex color R; output is flat _Color. No lighting, no shadow passes.
Shader "Custom/Outline" {
    Properties {
        _Color ("Color", Color) = (0,0,0,0)
        _Amount ("Extrusion Amount", Range(0, 1)) = 0.01
        _FOV ("fov", Float) = 26.82
    }
    SubShader {
        Tags { "RenderType"="Opaque" }
        LOD 200

        Pass {
            Cull Front
            ZWrite On
            ZTest LEqual
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #include "UnityCG.cginc"

            fixed4 _Color;
            float _Amount;
            float _FOV;

            struct appdata {
                float4 vertex : POSITION;
                float3 normal : NORMAL;
                float4 color : COLOR;
            };
            struct v2f {
                float4 pos : SV_POSITION;
            };

            v2f vert (appdata v) {
                v2f o;
                float4 wp = mul(unity_ObjectToWorld, v.vertex);
                float dist = distance(wp.xyz, _WorldSpaceCameraPos) + 5.0;
                float fovComp = 40.0 / (_FOV + 80.0);
                float3 extruded = v.vertex.xyz
                    + normalize(v.normal) * (_Amount * v.color.r * dist * 0.2 * fovComp);
                o.pos = UnityObjectToClipPos(float4(extruded, 1.0));
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                return _Color;
            }
            ENDCG
        }
    }
    FallBack "Diffuse"
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
