// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Depth-based water (ShaderForge). Port of
// exports/shaders-ref/Reptile_Water/programs.glsl:
//   distortion = (tex(_SurfaceDistortion, uv1)*2-1) * _SurfaceDistortionAmount
//   noiseUV = uv0 + _Time.yy * _SurfaceNoiseScroll + distortion
//   sceneDepth vs. surface depth -> foam band (normal-vs-view + FoamMin/Max
//     distances) and depth gradient lerp (Shallow -> Deep over _DepthMaxDistance)
//   foam = smoothstep-ish(noise - cutoff*band) blended with _FoamColor
// Requires the rendering camera to use DepthNormals depth texture mode
// (the original Windows build supplies _CameraDepthTexture/_CameraNormalsTexture;
// on Android keep the water camera on DepthNormalsTexture — see docs/SHADERS.md).
// On tile-based mobile GPUs this is a full-screen depth + normals resolve:
// keep water surfaces few and small (mobile quality preset).
//
// B1 (2026-12-08) perf pass — ZERO visual change:
//   * FP16 (half/fixed) for the colour/tint/foam/blend ALU on Adreno 740.
//     sceneDepth / surfaceDepth / depthDiff / screenPos / suv / LinearEyeDepth
//     / the _Time-driven scrolling UV coordinates / positions and every
//     UNITY_MATRIX transform stay float (depth must not lose precision).
//   * This variant has NO `_Emission` property/sampler, so no emission
//     keyword is declared here.
// B2 (2026-12-09): removed the dead `float4 wp` (never used) and the
// `o.viewDepth = o.pos.w` that `COMPUTE_EYEDEPTH` always overwrote.
Shader "Reptile/Water" {
    Properties {
        _DepthGradientShallow ("Depth Gradient Shallow", Color) = (0.325,0.807,0.971,0.725)
        _DepthGradientDeep ("Depth Gradient Deep", Color) = (0.086,0.407,1.0,0.749)
        _DepthMaxDistance ("Depth Maximum Distance", Float) = 1.0
        _FoamColor ("Foam Color", Color) = (1,1,1,1)
        _SurfaceNoise ("Surface Noise", 2D) = "white" {}
        _SurfaceNoiseScroll ("Surface Noise Scroll Amount", Vector) = (0.03,0.03,0,0)
        _SurfaceNoiseCutoff ("Surface Noise Cutoff", Range(0, 1)) = 0.777
        _SurfaceDistortion ("Surface Distortion", 2D) = "white" {}
        _SurfaceDistortionAmount ("Surface Distortion Amount", Range(0, 1)) = 0.27
        _FoamMaxDistance ("Foam Maximum Distance", Float) = 0.4
        _FoamMinDistance ("Foam Minimum Distance", Float) = 0.04
    }
    SubShader {
        Tags { "Queue"="Transparent" }
        LOD 200

        Pass {
            Cull Back
            ZWrite Off
            ZTest LEqual
            Blend SrcAlpha OneMinusSrcAlpha
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #include "UnityCG.cginc"

            sampler2D _SurfaceNoise;
            float4 _SurfaceNoise_ST;
            sampler2D _SurfaceDistortion;
            float4 _SurfaceDistortion_ST;
            fixed4 _DepthGradientShallow;
            fixed4 _DepthGradientDeep;
            float _DepthMaxDistance;
            fixed4 _FoamColor;
            float2 _SurfaceNoiseScroll;
            float _SurfaceNoiseCutoff;
            float _SurfaceDistortionAmount;
            float _FoamMaxDistance;
            float _FoamMinDistance;

            UNITY_DECLARE_DEPTH_TEXTURE(_CameraDepthTexture);
            sampler2D _CameraNormalsTexture;

            struct appdata {
                float4 vertex : POSITION;
                float3 normal : NORMAL;
                float2 uv : TEXCOORD0;
            };
            struct v2f {
                float4 pos : SV_POSITION;
                float2 uv : TEXCOORD0;
                float2 uvDistort : TEXCOORD1;
                float4 screenPos : TEXCOORD2;
                half3 worldNormal : TEXCOORD3;
                float viewDepth : TEXCOORD4;
            };

            v2f vert (appdata v) {
                v2f o;
                o.pos = UnityObjectToClipPos(v.vertex);
                o.uv = TRANSFORM_TEX(v.uv, _SurfaceNoise);
                o.uvDistort = TRANSFORM_TEX(v.uv, _SurfaceDistortion);
                o.screenPos = ComputeScreenPos(o.pos);
                // Ref vertex outputs the normal in VIEW space (WorldToObject
                // x MatrixInvV rows, programs.glsl); the _CameraNormalsTexture
                // sample is view-space too, so the ndv dot must use it.
                o.worldNormal = normalize(mul((float3x3)UNITY_MATRIX_V, UnityObjectToWorldNormal(v.normal)));
                // B2: dropped the dead `float4 wp` and the `o.viewDepth =
                // o.pos.w` that COMPUTE_EYEDEPTH immediately overwrites.
                COMPUTE_EYEDEPTH(o.viewDepth);
                return o;
            }

            half4 frag (v2f i) : SV_Target {
                // Distorted scrolling noise (UV math stays float — _Time driven).
                float2 distortion = tex2D(_SurfaceDistortion, i.uvDistort).xy * 2.0 - 1.0;
                float2 noiseUV = i.uv + _Time.yy * _SurfaceNoiseScroll
                    + distortion * _SurfaceDistortionAmount;
                half noise = tex2D(_SurfaceNoise, noiseUV).x;

                float2 suv = i.screenPos.xy / i.screenPos.w;
                float sceneDepth = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE(_CameraDepthTexture, suv));
                float surfaceDepth = i.viewDepth;
                float depthDiff = sceneDepth - surfaceDepth;

                // Foam band from view-angle + distance. Ref (programs.glsl):
                // width = Max - ndv*(Max-Min) (wide at grazing angles).
                half3 sceneNormal = tex2D(_CameraNormalsTexture, suv).xyz;
                half ndv = saturate(dot(sceneNormal, normalize(i.worldNormal)));
                half foamDenom = _FoamMaxDistance - ndv * (_FoamMaxDistance - _FoamMinDistance);
                half foamDist = saturate(depthDiff / foamDenom);
                half foamBand = foamDist * _SurfaceNoiseCutoff - 0.01;
                half foam = saturate((noise - foamBand) * 50.0);
                foam = foam * foam * (3.0 - 2.0 * foam);

                // Depth gradient, dimmed where foam covers.
                half depthT = saturate(depthDiff / _DepthMaxDistance);
                half gradMul = 1.0 - foam * _FoamColor.a;
                half4 grad = lerp(_DepthGradientShallow, _DepthGradientDeep, depthT) * gradMul;
                half foamA = foam * _FoamColor.a;
                return half4(_FoamColor.rgb * foamA + grad.rgb, foamA + grad.a);
            }
            ENDCG
        }
    }
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
// 2026-12-08 B1: FP16 colour/foam pass (same cache-bust reason).
