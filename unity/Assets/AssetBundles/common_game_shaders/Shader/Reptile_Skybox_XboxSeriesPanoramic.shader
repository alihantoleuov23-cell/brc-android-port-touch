// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Faithful transcription of the game's LIVE compiled variant (GT programs.glsl
// program 00 = the no-keyword Latitude-Longitude path (XboxSeries GT adds
// explicit LOD 0); every shipped skybox
// material selects it — _Mapping=1 with _MAPPING_LATITUDE_LONGITUDE_LAYOUT in
// m_InvalidKeywords, _ImageType=0, _Layout=0, _MirrorOnBack=0 — verified in the
// Windows depot for Pyramid/Osaka/Osaka_Hideout/DownHill/Square/Tower/Black mats).
// Matches Unity's built-in Skybox/Panoramic ancestor source:
//   ToRadialCoords: uv = (0.5, 1.0) - (atan2(n.z, n.x), acos(n.y)) * (1/2pi, 1/pi)
//   - _Rotation rotates ONLY the rendered cube position (GT vertex: rotated pos
//     -> MVP, TEXCOORD0 = raw in_POSITION0). Sampling always uses the raw
//     direction, so _Rotation is a sampling no-op exactly as on Windows.
//   - ImageType=180 clip + horizontal scale/cutoff and Layout3D scale/offset are
//     carried through the official semantics (inert for the shipped materials).
//   - The 6-frames atlas variant (GT program 01, keyword _MAPPING_6_FRAMES_LAYOUT)
//     is never selected by any shipped material; this copy maps all inputs with
//     the Latitude-Longitude path (documented in docs/SHADERS.md §17-18).
//   - HDR decode formula + _Tint/_Exposure + 4.5947938 output gain
//     (unity_ColorSpaceDouble.rgb) preserved exactly as GT (untouched).
// GLES3 note: atan2/acos/fmod/sincos/tex2Dlod are all ES 3.0-safe; no geometry/tessellation.
Shader "Reptile/Skybox/XboxSeriesPanoramic" {
    Properties {
        _Tint ("Tint Color", Color) = (0.5, 0.5, 0.5, 0.5)
        [Gamma] _Exposure ("Exposure", Range(0, 8)) = 1.0
        _Rotation ("Rotation", Range(0, 360)) = 0.0
        [NoScaleOffset] _MainTex ("Spherical  (HDR)", 2D) = "grey" {}
        [KeywordEnum(6 Frames Layout, Latitude Longitude Layout)] _Mapping ("Mapping", Float) = 1.0
        [Enum(360 Degrees, 0, 180 Degrees, 1)] _ImageType ("Image Type", Float) = 0.0
        [Toggle] _MirrorOnBack ("Mirror on Back", Float) = 0.0
        [Enum(None, 0, Side by Side, 1, Over Under, 2)] _Layout ("3D Layout", Float) = 0.0
    }
    SubShader {
        Tags { "Queue"="Background" "RenderType"="Background" "PreviewType"="Skybox" }
        Cull Off
        ZWrite Off
        ZTest LEqual
        Pass {
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #include "UnityCG.cginc"

            sampler2D _MainTex;
            half4 _MainTex_HDR;
            half4 _Tint;
            half _Exposure;
            float _Rotation;
            float _ImageType;
            float _MirrorOnBack;
            float _Layout;

            struct appdata_t {
                float4 vertex : POSITION;
            };
            struct v2f {
                float4 vertex : SV_POSITION;
                float3 texcoord : TEXCOORD0;          // RAW unrotated direction (GT)
                float2 image180ScaleAndCutoff : TEXCOORD1;
                float4 layout3DScaleAndOffset : TEXCOORD2;
            };

            // GT vertex rotation: float3(mul(m, vertex.xz), vertex.y).xzy with
            // m = float2x2(cosa, -sina, sina, cosa) — rotates position only.
            float3 RotateAroundYInDegrees (float3 vertex, float degrees)
            {
                float alpha = degrees * UNITY_PI / 180.0;
                float sina, cosa;
                sincos(alpha, sina, cosa);
                float2x2 m = float2x2(cosa, -sina, sina, cosa);
                return float3(mul(m, vertex.xz), vertex.y).xzy;
            }

            v2f vert (appdata_t v)
            {
                v2f o;
                float3 rotated = RotateAroundYInDegrees(v.vertex.xyz, _Rotation);
                o.vertex = UnityObjectToClipPos(float4(rotated, 1.0));
                o.texcoord = v.vertex.xyz;            // GT: raw in_POSITION0
                // Official 180/360 scale+cutoff (360 => inert clip at >1.0).
                if (_ImageType == 0) // 360 degree
                    o.image180ScaleAndCutoff = float2(1.0, 1.0);
                else                 // 180 degree
                    o.image180ScaleAndCutoff = float2(2.0, _MirrorOnBack ? 1.0 : 0.5);
                // Official 3D layout scale/offset (None => identity window).
                if (_Layout == 0)   // No 3D layout
                    o.layout3DScaleAndOffset = float4(0.0, 0.0, 1.0, 1.0);
                else if (_Layout == 1) // Side-by-Side (mono eye 0 when stereo off)
                    o.layout3DScaleAndOffset = float4(0.0, 0.0, 0.5, 1.0);
                else                  // Over-Under
                    o.layout3DScaleAndOffset = float4(0.0, 1.0, 1.0, 0.5);
                return o;
            }

            half4 frag (v2f i) : SV_Target
            {
                // GT fragment program 00 (Latitude-Longitude, no keyword).
                float3 n = normalize(i.texcoord);
                float latitude = acos(clamp(n.y, -1.0, 1.0));
                float longitude = atan2(n.z, n.x);
                float2 tc = float2(0.5, 1.0) - float2(longitude, latitude) * float2(0.5 / UNITY_PI, 1.0 / UNITY_PI);
                if (tc.x > i.image180ScaleAndCutoff.y)   // GT clip (inert for 360)
                    return half4(0.0, 0.0, 0.0, 1.0);
                tc.x = fmod(tc.x * i.image180ScaleAndCutoff.x, 1.0);
                tc = (tc + i.layout3DScaleAndOffset.xy) * i.layout3DScaleAndOffset.zw;

                half4 tex = tex2Dlod(_MainTex, float4(tc, 0.0, 0.0));   // GT: textureLod(..., 0.0)
                // GT HDR decode (DecodeHDR formula), preserved as-is but with
                // the B2 half-precision output/tint/exposure chain.
                half a = _MainTex_HDR.w * (tex.a - 1.0) + 1.0;
                a = exp2(log2(max(a, 1e-4)) * _MainTex_HDR.y) * _MainTex_HDR.x;
                half3 c = tex.rgb * a;
                c = c * _Tint.rgb * 4.5947938;   // unity_ColorSpaceDouble.rgb (GT)
                c *= _Exposure;
                return half4(c, 1.0);
            }
            ENDCG
        }
    }
    Fallback Off
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
