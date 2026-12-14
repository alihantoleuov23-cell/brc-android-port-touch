// Re-authored for Android (OpenGL ES 3.0+ / Vulkan), Unity 2021.3.27f1 Built-in RP.
// Boost-pack flame: a Standard PBR surface whose albedo is projected from
// _ScreenSpaceTexture in a distance-scaled planar projection centered on the
// object origin (port of the decompiled vertex projection):
//   suv = (screen01(pos) - screen01(origin)) * _TexScale
//   suv.x *= dist * aspect + ..; suv.y *= dist; suv += (_PositionX, _PositionY)
// _TexScale has NO material property (as in the original) — it is driven at
// runtime by Boostpack.cs (sharedMaterial.SetFloat("_TexScale", ...)), which
// works unchanged against this declared uniform.
// Implemented as a Surface shader so all FORWARDADD/DEFERRED/SHADOW variants
// compile cleanly for GLES3/Vulkan (#pragma target 3.0, no geometry/compute).
//
// B2 (2026-12-09): `exclude_path:deferred exclude_path:prepass nometa
// noforwardadd` — Android runs Built-in Forward only and every stage point
// light is NotImportant, so those variants were dead weight in the bundle.
Shader "Custom/ScreenWorldSpace" {
    Properties {
        _ScreenSpaceTexture ("ScreenSpaceTexture", 2D) = "white" {}
        _PositionX ("Position X", Float) = 1.0
        _PositionY ("Position Y", Float) = 1.0
        [HideInInspector] __dirty ("", Float) = 1.0
    }
    SubShader {
        Tags { "IsEmissive"="true" "Queue"="Geometry+0" "RenderType"="Transparent" }
        LOD 200

        CGPROGRAM
        #pragma surface surf Standard fullforwardshadows vertex:vert exclude_path:deferred exclude_path:prepass nometa noforwardadd
        #pragma target 3.0

        sampler2D _ScreenSpaceTexture;
        float _PositionX;
        float _PositionY;
        float _TexScale; // no property: set per-frame by Boostpack.cs

        struct Input {
            float2 screenUV;
        };

        void vert (inout appdata_full v, out Input o) {
            UNITY_INITIALIZE_OUTPUT(Input, o);
            float4 wp = mul(unity_ObjectToWorld, v.vertex);
            float4 sp = ComputeScreenPos(UnityObjectToClipPos(v.vertex));
            float2 suvP = sp.xy / max(sp.w, 1e-5);
            float4 op = unity_ObjectToWorld[3];
            float4 spO = ComputeScreenPos(mul(UNITY_MATRIX_VP, op));
            float2 suvO = spO.xy / max(spO.w, 1e-5);
            float dist = distance(_WorldSpaceCameraPos, op.xyz);
            float2 suv = (suvP - suvO) * _TexScale;
            suv.x *= dist * (_ScreenParams.x / max(_ScreenParams.y, 1.0));
            suv.y *= dist;
            suv += float2(_PositionX, _PositionY);
            o.screenUV = suv;
        }

        void surf (Input IN, inout SurfaceOutputStandard o) {
            fixed4 tex = tex2D(_ScreenSpaceTexture, IN.screenUV);
            o.Albedo = tex.rgb;
            o.Alpha = 1.0;
        }
        ENDCG
    }
}

// 2026-12-07 shadowmask-v2: LIGHTMAP_ON / SHADOWS_SHADOWMASK variants are
// retained by the project's GraphicsSettings custom lightmap stripping
// (Baked Non-Directional + Baked Shadowmask). This comment busts Unity's
// per-source shader build cache so the Android payload recompiles with them.
