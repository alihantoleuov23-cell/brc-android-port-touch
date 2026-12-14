// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Map pin billboard: tinted texture with a fixed 0.5 alpha cutout
// (discard where tex.a * _TintColor.a < 0.5).
Shader "Reptile/MapPins" {
    Properties {
        _TintColor ("Tint Color", Color) = (0.5,0.5,0.5,0.5)
        _MainTex ("Particle Texture", 2D) = "white" {}
        [HideInInspector] _texcoord ("", 2D) = "white" {}
    }
    SubShader {
        Tags { "IGNOREPROJECTOR"="true" "PreviewType"="Plane" "Queue"="AlphaTest" "RenderType"="GrassBillboard" }
        LOD 200

        Pass {
            Cull Off
            ZWrite On
            ZTest LEqual
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #include "UnityCG.cginc"

            sampler2D _MainTex;
            float4 _MainTex_ST;
            fixed4 _TintColor;

            struct appdata {
                float4 vertex : POSITION;
                float2 uv : TEXCOORD0;
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float2 uv : TEXCOORD0;
            };

            // Spherical billboard (exact transcription of the decompiled
            // vertex program in programs.glsl: camera-basis swizzles .yxz /
            // .xzy, worldpos re-projection through WorldToObject, doubled
            // offset, back through ObjectToWorld). The fragment ignores the
            // vertex color (dormant vs_COLOR0 in the ref), so no COLOR input.
            v2f vert (appdata v) {
                v2f o;
                float3 vr = float3(UNITY_MATRIX_V[0].x, UNITY_MATRIX_V[1].x, UNITY_MATRIX_V[2].x);
                vr = normalize(vr);
                float3 bx0 = vr.yxz;
                float3 vy = float3(UNITY_MATRIX_V[0].y, UNITY_MATRIX_V[1].y, UNITY_MATRIX_V[2].y);
                vy = normalize(vy);
                float3 bx2 = vy.xzy;
                float3 vz = normalize(float3(UNITY_MATRIX_V[0].z, UNITY_MATRIX_V[1].z, UNITY_MATRIX_V[2].z));
                float3 wp = mul(unity_ObjectToWorld, v.vertex).xyz;
                float bbx = dot(wp, float3(bx0.y, bx2.x, -vz.x));
                float ox0z = bx0.z;
                float ox2z = bx2.z;
                bx2.x = ox0z;
                bx0.y = ox2z;
                bx0.z = -vz.y;
                bx2.z = -vz.z;
                float bbz = dot(wp, bx2);
                float bby = dot(wp, bx0);
                float4 bb = float4(bbx, bby, bbz, dot(v.vertex, unity_ObjectToWorld[3]));
                float3 ob;
                ob.x = dot(bb, unity_WorldToObject[0]);
                ob.y = dot(bb, unity_WorldToObject[1]);
                ob.z = dot(bb, unity_WorldToObject[2]);
                ob += ob;
                float4 w2 = unity_ObjectToWorld[0] * ob.x
                          + unity_ObjectToWorld[1] * ob.y
                          + unity_ObjectToWorld[2] * ob.z
                          + unity_ObjectToWorld[3];
                o.pos = mul(UNITY_MATRIX_VP, w2);
                o.uv = TRANSFORM_TEX(v.uv, _MainTex);
                return o;
            }

            fixed4 frag (v2f i) : SV_Target {
                fixed4 tex = tex2D(_MainTex, i.uv);
                clip(tex.a * _TintColor.a - 0.5);
                return tex * _TintColor;
            }
            ENDCG
        }
    }
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
