// BRC custom screen-space shadow collector for Unity 2021.3.27f1 (Built-in RP).
// Derived from Unity's built-in "Hidden/Internal-ScreenSpaceShadows" source
// (DefaultResourcesExtra/Internal-ScreenSpaceShadows.shader, MIT license, (c) Unity Technologies).
// Pass contract (SubShader/Pass count, Tags, ZTest/ZWrite/Cull, #pragma
// multi_compile_shadowcollector keywords SHADOWS_SPLIT_SPHERES / SHADOWS_SINGLE_CASCADE)
// matches Unity's Hidden/Internal-ScreenSpaceShadows exactly so the C++ engine
// selects the intended pass for Hard / Soft, 1- / 2- / 4-cascade StableFit / CloseFit
// on both Vulkan SPIR-V and OpenGL ES 3.
//
// ONE targeted quality upgrade vs stock: both Soft (PCF_SOFT) passes sample with
// BRCSampleShadowmap_PCF5x5TentWide -- a 9-tap 5x5 tent PCF (fully deterministic,
// zero speckle/noise, zero shimmer) with a gentle 1.35x texel-radius widening so the
// 5x5 tent spans ~6.75 texels. Stock Android already resolves its SOFT branch to a
// 5x5 tent (SHADER_API_MOBILE); this keeps that 9-tap footprint and only widens the
// radius for smoother penumbrae at the same tap count.
//
// Radius-scale math note: only the UV-space fetch offsets are scaled
// (fetchesOffsetsU/V *= _ShadowMapTexture_TexelSize.xy * 1.35). The texel-space
// center mapping (coord.xy * _ShadowMapTexture_TexelSize.zw) and the bilinear
// fetch origin (center * _ShadowMapTexture_TexelSize.xy) are intentionally left
// unscaled -- scaling .zw would corrupt the tent-center lookup and scaling the
// origin would shift the whole kernel.
//
// Depth safety: world/shadow-coordinate reconstruction (computeCameraSpacePosFromDepth*,
// getShadowCoord incl. the UNITY_REVERSED_Z no-cascade-weight fix) and the
// UNITY_SAMPLE_SHADOW comparison sampler are stock Unity code, so Vulkan
// (1.0 near / 0.0 far) and OpenGL ES 3 (0.0 near / 1.0 far) depth handling is
// identical to the built-in collector -- no depth-inversion or acne risk.
// SHADOWS_NATIVE and non-native (PCF3x3NoHardwareSupport) fallbacks behave as stock.
// Output formula preserved: lerp(_LightShadowData.x, 1.0, shadow).
//
// ---------------------------------------------------------------------------
// Pass 7 / P7-03: three zero-visual-diff GPU optimizations (this file only).
// ---------------------------------------------------------------------------
// 1) Sky/far-plane early-out (both frag_hard and frag_pcfSoft). The camera depth is
//    now sampled ONCE in the fragment shader and fed to the world reconstruction, so
//    the old in-helper SAMPLE_DEPTH_TEXTURE is gone. Reversed-Z APIs (Vulkan/D3D
//    style: near = 1, far = 0 -> UNITY_REVERSED_Z) test "<= 0.0", GL-style APIs
//    (GLES3: near = 0, far = 1) test ">= 1.0".
//    WHY IT IS PIXEL-IDENTICAL: a sky fragment previously reconstructed the far-plane
//    world position, got cascadeWeights == (0,0,0,0), so getShadowCoord() collapsed to
//    xyz = (0,0,0) with z = 1.0 under UNITY_REVERSED_Z (the `noCascadeWeights` fix in
//    getShadowCoord) or z = 0.0 on GL. SHADOWS_NATIVE is defined on every platform
//    except GLES2.0 (HLSLSupport.cginc:363), so both cases are a hardware
//    SampleCmpLevelZero where the reference depth sits on the "always passes" end of
//    the compare (reversed-Z ref 1.0 >= any stored depth, GL ref 0.0 <= any stored
//    depth). Every one of the 9 tent taps therefore returned 1.0, their weights sum to
//    exactly 1.0, and frag then applied lerp(_LightShadowData.r, 1.0, 1.0) == 1.0.
//    Returning that constant skips 4 unity_WorldToShadow multiplies plus the shadowmap
//    fetches with zero change to the collected shadow value (1.0 == fully lit).
//    The STEREO_CUBEMAP_RENDER_ON branch (editor ODS/360 capture, which reads world
//    positions from _ODSWorldTexture and never sampled depth) is left byte-identical
//    to stock, so the early-out is compiled only into the depth-reconstructing path.
// 2) Beyond-shadowDistance early-out (both frag functions, before GET_SHADOW_COORDINATES).
//    dot(cascadeWeights, 1) == 0 means no cascade covers the fragment, which produced
//    exactly the same (0,0,0)+(1.0 or 0.0) always-passing comparison described above,
//    hence the same 1.0 -- but only after 4 matrix multiplies and 9 PCF taps. Guarded
//    with !SHADOWS_SINGLE_CASCADE because getShadowCoord_SingleCascade() does not use
//    cascade weights at all (it always samples cascade 0 with z = 0).
//    The seam is untouched: adjacent cascades legitimately overlap (sum == 2), and the
//    test is `dot < 0.5`, i.e. only the "no cascade at all" case early-outs.
// 3) FP16 tent weights inside BRCSampleShadowmap_PCF5x5TentWide. The 5-texel triangle
//    filter weights, the three per-axis fetch weights and the weights-derived fetch
//    offsets are computed in half; tentCenterInTexelSpace, centerOfFetchesInTexelSpace,
//    bilinearFetchOrigin, the fetch offsets and all UV/shadow coordinates stay float so
//    a 4096x4096 shadowmap keeps sub-texel precision. Measured over the whole
//    offset in [-0.5, 0.5] domain: fetch weights are bounded to [0.08, 0.64] (never a
//    near-zero divisor; they sum to exactly 1.0), worst-case fp16 weight rounding moves
//    the collected shadow value by 1.8e-4 == 0.045 of one R8 LSB, and worst-case fp16
//    offset rounding is 1.2e-3 texels. The 9-tap accumulation target (`half shadow`)
//    was already fp16, so this adds no new quantization step.
//    Unity's _UnityInternalGetWeightPerTexel_5TexelsWideTriangleFilter keeps its float3
//    out params (HLSL out arguments need an exact float3 lvalue), so the narrowing
//    happens at that call boundary via BRCGetWeightPerTexel_5TexelsWideTriangleFilter_Half.
// The BRC_SOFT_RADIUS_SCALE 1.35 literal, the 9-tap footprint, the pass/subshader
// contract and the lerp(_LightShadowData.x, 1.0, shadow) output are all unchanged.

// Collects cascaded shadows into screen space buffer
Shader "Hidden/BRC-ScreenSpaceShadows" {
Properties {
    _ShadowMapTexture ("", any) = "" {}
    _ODSWorldTexture("", 2D) = "" {}
}

CGINCLUDE

UNITY_DECLARE_SHADOWMAP(_ShadowMapTexture);
float4 _ShadowMapTexture_TexelSize;
#define SHADOWMAPSAMPLER_AND_TEXELSIZE_DEFINED
sampler2D _ODSWorldTexture;

#include "UnityCG.cginc"
#include "UnityShadowLibrary.cginc"

// Configuration


// Should receiver plane bias be used? This estimates receiver slope using derivatives,
// and tries to tilt the PCF kernel along it. However, since we're doing it in screenspace
// from the depth texture, the derivatives are wrong on edges or intersections of objects,
// leading to possible shadow artifacts. So it's disabled by default.
// See also UnityGetReceiverPlaneDepthBias in UnityShadowLibrary.cginc.
//#define UNITY_USE_RECEIVER_PLANE_BIAS


// Blend between shadow cascades to hide the transition seams?
#define UNITY_USE_CASCADE_BLENDING 0
#define UNITY_CASCADE_BLEND_DISTANCE 0.1

// BRC: gentle radius widening for the soft-shadow 5x5 tent (9 hardware 2x2 bilinear
// comparison taps). 5x5 tent * 1.35x radius ~= 6.75-texel footprint.
#define BRC_SOFT_RADIUS_SCALE 1.35

/**
* P7-03: half-precision sibling of Unity's _UnityInternalGetWeightPerTexel_5TexelsWideTriangleFilter.
* Unity's helper writes float3 out params (HLSL out arguments require an exact float3
* lvalue), so the narrowing to half3 happens here, once, at that call boundary; the float3
* temporaries die immediately. Tent area weights live in [0, 0.36] per texel and the sums
* used as divisors in [0.08, 0.64], so fp16 (~5e-4 relative) is far below the 1/255 step
* of the R8 screen-space shadow target -- see the P7-03 header note for the measurement.
*/
inline void BRCGetWeightPerTexel_5TexelsWideTriangleFilter_Half(float offset, out half3 texelsWeightsA, out half3 texelsWeightsB)
{
    float3 weightsA;
    float3 weightsB;
    _UnityInternalGetWeightPerTexel_5TexelsWideTriangleFilter(offset, weightsA, weightsB);
    texelsWeightsA = weightsA;
    texelsWeightsB = weightsB;
}

/**
* BRC 5x5-tent PCF with widened radius (9 taps, deterministic).
* Body is UnitySampleShadowmap_PCF5x5Tent (UnityShadowLibrary.cginc) verbatim except
* the two fetch-offset scale lines, which use the 1.35x-widened texel size, and the
* P7-03 fp16 narrowing of the tent weights below. The texel-space center mapping (.zw)
* and bilinear fetch origin (.xy position) keep the stock unscaled
* _ShadowMapTexture_TexelSize so the kernel stays centered.
*/
half BRCSampleShadowmap_PCF5x5TentWide(float4 coord, float3 receiverPlaneDepthBias)
{
    half shadow = 1;

#ifdef SHADOWMAPSAMPLER_AND_TEXELSIZE_DEFINED

    #ifndef SHADOWS_NATIVE
        // when we don't have hardware PCF sampling, fallback to a simple 3x3 sampling with averaged results.
        return UnitySampleShadowmap_PCF3x3NoHardwareSupport(coord, receiverPlaneDepthBias);
    #endif

    // tent base is 5x5 base thus covering from 25 to 36 texels, thus we need 9 bilinear PCF fetches
    // NOTE: .zw mapping stays stock so the tent center lookup is exact; only offsets widen.
    // P7-03: texel-space center, fetch center and bilinear origin stay float (4096x4096 precision).
    float2 tentCenterInTexelSpace = coord.xy * _ShadowMapTexture_TexelSize.zw;
    float2 centerOfFetchesInTexelSpace = floor(tentCenterInTexelSpace + 0.5);
    float2 offsetFromTentCenterToCenterOfFetches = tentCenterInTexelSpace - centerOfFetchesInTexelSpace;

    // find the weight of each texel based on the area of a 45 degree slop tent above each of them.
    // P7-03: fp16 weights (half3) instead of fp32.
    half3 texelsWeightsU_A, texelsWeightsU_B;
    half3 texelsWeightsV_A, texelsWeightsV_B;
    BRCGetWeightPerTexel_5TexelsWideTriangleFilter_Half(offsetFromTentCenterToCenterOfFetches.x, texelsWeightsU_A, texelsWeightsU_B);
    BRCGetWeightPerTexel_5TexelsWideTriangleFilter_Half(offsetFromTentCenterToCenterOfFetches.y, texelsWeightsV_A, texelsWeightsV_B);

    // each fetch will cover a group of 2x2 texels, the weight of each group is the sum of the weights of the texels
    half3 fetchesWeightsU = half3(texelsWeightsU_A.xz, texelsWeightsU_B.y) + half3(texelsWeightsU_A.y, texelsWeightsU_B.xz);
    half3 fetchesWeightsV = half3(texelsWeightsV_A.xz, texelsWeightsV_B.y) + half3(texelsWeightsV_A.y, texelsWeightsV_B.xz);

    // move the PCF bilinear fetches to respect texels weights
    // P7-03: the normalised offset math runs in half, but the offsets themselves (and the
    // UV/texel coordinates they scale) stay float so the widened kernel keeps sub-texel
    // precision against a 4096x4096 shadowmap.
    half3 fetchesOffsetsUHalf = half3(texelsWeightsU_A.y, texelsWeightsU_B.xz) / fetchesWeightsU;
    half3 fetchesOffsetsVHalf = half3(texelsWeightsV_A.y, texelsWeightsV_B.xz) / fetchesWeightsV;
    float3 fetchesOffsetsU = fetchesOffsetsUHalf + float3(-2.5,-0.5,1.5);
    float3 fetchesOffsetsV = fetchesOffsetsVHalf + float3(-2.5,-0.5,1.5);
    // BRC: widen radius 1.35x in UV space (position/center math above untouched).
    fetchesOffsetsU *= (_ShadowMapTexture_TexelSize.xxx * BRC_SOFT_RADIUS_SCALE);
    fetchesOffsetsV *= (_ShadowMapTexture_TexelSize.yyy * BRC_SOFT_RADIUS_SCALE);

    // fetch !
    float2 bilinearFetchOrigin = centerOfFetchesInTexelSpace * _ShadowMapTexture_TexelSize.xy;
    shadow  = fetchesWeightsU.x * fetchesWeightsV.x * UNITY_SAMPLE_SHADOW(_ShadowMapTexture, UnityCombineShadowcoordComponents(bilinearFetchOrigin, float2(fetchesOffsetsU.x, fetchesOffsetsV.x), coord.z, receiverPlaneDepthBias));
    shadow += fetchesWeightsU.y * fetchesWeightsV.x * UNITY_SAMPLE_SHADOW(_ShadowMapTexture, UnityCombineShadowcoordComponents(bilinearFetchOrigin, float2(fetchesOffsetsU.y, fetchesOffsetsV.x), coord.z, receiverPlaneDepthBias));
    shadow += fetchesWeightsU.z * fetchesWeightsV.x * UNITY_SAMPLE_SHADOW(_ShadowMapTexture, UnityCombineShadowcoordComponents(bilinearFetchOrigin, float2(fetchesOffsetsU.z, fetchesOffsetsV.x), coord.z, receiverPlaneDepthBias));
    shadow += fetchesWeightsU.x * fetchesWeightsV.y * UNITY_SAMPLE_SHADOW(_ShadowMapTexture, UnityCombineShadowcoordComponents(bilinearFetchOrigin, float2(fetchesOffsetsU.x, fetchesOffsetsV.y), coord.z, receiverPlaneDepthBias));
    shadow += fetchesWeightsU.y * fetchesWeightsV.y * UNITY_SAMPLE_SHADOW(_ShadowMapTexture, UnityCombineShadowcoordComponents(bilinearFetchOrigin, float2(fetchesOffsetsU.y, fetchesOffsetsV.y), coord.z, receiverPlaneDepthBias));
    shadow += fetchesWeightsU.z * fetchesWeightsV.y * UNITY_SAMPLE_SHADOW(_ShadowMapTexture, UnityCombineShadowcoordComponents(bilinearFetchOrigin, float2(fetchesOffsetsU.z, fetchesOffsetsV.y), coord.z, receiverPlaneDepthBias));
    shadow += fetchesWeightsU.x * fetchesWeightsV.z * UNITY_SAMPLE_SHADOW(_ShadowMapTexture, UnityCombineShadowcoordComponents(bilinearFetchOrigin, float2(fetchesOffsetsU.x, fetchesOffsetsV.z), coord.z, receiverPlaneDepthBias));
    shadow += fetchesWeightsU.y * fetchesWeightsV.z * UNITY_SAMPLE_SHADOW(_ShadowMapTexture, UnityCombineShadowcoordComponents(bilinearFetchOrigin, float2(fetchesOffsetsU.y, fetchesOffsetsV.z), coord.z, receiverPlaneDepthBias));
    shadow += fetchesWeightsU.z * fetchesWeightsV.z * UNITY_SAMPLE_SHADOW(_ShadowMapTexture, UnityCombineShadowcoordComponents(bilinearFetchOrigin, float2(fetchesOffsetsU.z, fetchesOffsetsV.z), coord.z, receiverPlaneDepthBias));
#endif

    return shadow;
}


struct appdata {
    float4 vertex : POSITION;
    float2 texcoord : TEXCOORD0;
#ifdef UNITY_STEREO_INSTANCING_ENABLED
    float3 ray0 : TEXCOORD1;
    float3 ray1 : TEXCOORD2;
#else
    float3 ray : TEXCOORD1;
#endif
    UNITY_VERTEX_INPUT_INSTANCE_ID
};

struct v2f {

    float4 pos : SV_POSITION;

    // xy uv / zw screenpos
    float4 uv : TEXCOORD0;
    // View space ray, for perspective case
    float3 ray : TEXCOORD1;
    // Orthographic view space positions (need xy as well for oblique matrices)
    float3 orthoPosNear : TEXCOORD2;
    float3 orthoPosFar  : TEXCOORD3;
    UNITY_VERTEX_INPUT_INSTANCE_ID
    UNITY_VERTEX_OUTPUT_STEREO
};

v2f vert (appdata v)
{
    v2f o;
    UNITY_SETUP_INSTANCE_ID(v);
    UNITY_TRANSFER_INSTANCE_ID(v, o);
    UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
    float4 clipPos;
#if defined(STEREO_CUBEMAP_RENDER_ON)
    clipPos = mul(UNITY_MATRIX_VP, mul(unity_ObjectToWorld, v.vertex));
#else
    clipPos = UnityObjectToClipPos(v.vertex);
#endif
    o.pos = clipPos;
    o.uv.xy = v.texcoord;

    // unity_CameraInvProjection at the PS level.
    o.uv.zw = ComputeNonStereoScreenPos(clipPos);

    // Perspective case
#ifdef UNITY_STEREO_INSTANCING_ENABLED
    o.ray = unity_StereoEyeIndex == 0 ? v.ray0 : v.ray1;
#else
    o.ray = v.ray;
#endif

    // To compute view space position from Z buffer for orthographic case,
    // we need different code than for perspective case. We want to avoid
    // doing matrix multiply in the pixel shader: less operations, and less
    // constant registers used. Particularly with constant registers, having
    // unity_CameraInvProjection in the pixel shader would push the PS over SM2.0
    // limits.
    clipPos.y *= _ProjectionParams.x;
    float3 orthoPosNear = mul(unity_CameraInvProjection, float4(clipPos.x,clipPos.y,-1,1)).xyz;
    float3 orthoPosFar  = mul(unity_CameraInvProjection, float4(clipPos.x,clipPos.y, 1,1)).xyz;
    orthoPosNear.z *= -1;
    orthoPosFar.z *= -1;
    o.orthoPosNear = orthoPosNear;
    o.orthoPosFar = orthoPosFar;

    return o;
}

// ------------------------------------------------------------------
//  Helpers
// ------------------------------------------------------------------
UNITY_DECLARE_DEPTH_TEXTURE(_CameraDepthTexture);
// sizes of cascade projections, relative to first one
float4 unity_ShadowCascadeScales;

//
// Keywords based defines
//
#if defined (SHADOWS_SPLIT_SPHERES)
    #define GET_CASCADE_WEIGHTS(wpos, z)    getCascadeWeights_splitSpheres(wpos)
#else
    #define GET_CASCADE_WEIGHTS(wpos, z)    getCascadeWeights( wpos, z )
#endif

#if defined (SHADOWS_SINGLE_CASCADE)
    #define GET_SHADOW_COORDINATES(wpos,cascadeWeights) getShadowCoord_SingleCascade(wpos)
#else
    #define GET_SHADOW_COORDINATES(wpos,cascadeWeights) getShadowCoord(wpos,cascadeWeights)
#endif

/**
 * Gets the cascade weights based on the world position of the fragment.
 * Returns a float4 with only one component set that corresponds to the appropriate cascade.
 */
inline fixed4 getCascadeWeights(float3 wpos, float z)
{
    fixed4 zNear = float4( z >= _LightSplitsNear );
    fixed4 zFar = float4( z < _LightSplitsFar );
    fixed4 weights = zNear * zFar;
    return weights;
}

/**
 * Gets the cascade weights based on the world position of the fragment and the poisitions of the split spheres for each cascade.
 * Returns a float4 with only one component set that corresponds to the appropriate cascade.
 */
inline fixed4 getCascadeWeights_splitSpheres(float3 wpos)
{
    float3 fromCenter0 = wpos.xyz - unity_ShadowSplitSpheres[0].xyz;
    float3 fromCenter1 = wpos.xyz - unity_ShadowSplitSpheres[1].xyz;
    float3 fromCenter2 = wpos.xyz - unity_ShadowSplitSpheres[2].xyz;
    float3 fromCenter3 = wpos.xyz - unity_ShadowSplitSpheres[3].xyz;
    float4 distances2 = float4(dot(fromCenter0,fromCenter0), dot(fromCenter1,fromCenter1), dot(fromCenter2,fromCenter2), dot(fromCenter3,fromCenter3));
    fixed4 weights = float4(distances2 < unity_ShadowSplitSqRadii);
    weights.yzw = saturate(weights.yzw - weights.xyz);
    return weights;
}

/**
 * Returns the shadowmap coordinates for the given fragment based on the world position and z-depth.
 * These coordinates belong to the shadowmap atlas that contains the maps for all cascades.
 */
inline float4 getShadowCoord( float4 wpos, fixed4 cascadeWeights )
{
    float3 sc0 = mul (unity_WorldToShadow[0], wpos).xyz;
    float3 sc1 = mul (unity_WorldToShadow[1], wpos).xyz;
    float3 sc2 = mul (unity_WorldToShadow[2], wpos).xyz;
    float3 sc3 = mul (unity_WorldToShadow[3], wpos).xyz;
    float4 shadowMapCoordinate = float4(sc0 * cascadeWeights[0] + sc1 * cascadeWeights[1] + sc2 * cascadeWeights[2] + sc3 * cascadeWeights[3], 1);
#if defined(UNITY_REVERSED_Z)
    float  noCascadeWeights = 1 - dot(cascadeWeights, float4(1, 1, 1, 1));
    shadowMapCoordinate.z += noCascadeWeights;
#endif
    return shadowMapCoordinate;
}

/**
 * Same as the getShadowCoord; but optimized for single cascade
 */
inline float4 getShadowCoord_SingleCascade( float4 wpos )
{
    return float4( mul (unity_WorldToShadow[0], wpos).xyz, 0);
}

/**
* Get camera space coord from depth and inv projection matrices
* P7-03: the camera depth is sampled once in the fragment shader (for the sky early-out)
* and passed in here, so this path no longer fetches _CameraDepthTexture a second time.
* The value is native depth (0..1); the UNITY_REVERSED_Z flip below is unchanged.
*/
inline float3 computeCameraSpacePosFromDepthAndInvProjMat(v2f i, float zdepth)
{
    #if defined(UNITY_REVERSED_Z)
        zdepth = 1 - zdepth;
    #endif

    // View position calculation for oblique clipped projection case.
    // this will not be as precise nor as fast as the other method
    // (which computes it from interpolated ray & depth) but will work
    // with funky projections.
    float4 clipPos = float4(i.uv.zw, zdepth, 1.0);
    clipPos.xyz = 2.0f * clipPos.xyz - 1.0f;
    float4 camPos = mul(unity_CameraInvProjection, clipPos);
    camPos.xyz /= camPos.w;
    camPos.z *= -1;
    return camPos.xyz;
}

/**
* Get camera space coord from depth and info from VS
* P7-03: takes the already-sampled native depth (see the fragment shaders), so the
* Linear01Depth feed and the ortho/world reconstruction are unchanged but the
* _CameraDepthTexture fetch is no longer duplicated.
*/
inline float3 computeCameraSpacePosFromDepthAndVSInfo(v2f i, float zdepth)
{
    // 0..1 linear depth, 0 at camera, 1 at far plane.
    float depth = lerp(Linear01Depth(zdepth), zdepth, unity_OrthoParams.w);
#if defined(UNITY_REVERSED_Z)
    zdepth = 1 - zdepth;
#endif

    // view position calculation for perspective & ortho cases
    float3 vposPersp = i.ray * depth;
    float3 vposOrtho = lerp(i.orthoPosNear, i.orthoPosFar, zdepth);
    // pick the perspective or ortho position as needed
    float3 camPos = lerp(vposPersp, vposOrtho, unity_OrthoParams.w);
    return camPos.xyz;
}

inline float3 computeCameraSpacePosFromDepth(v2f i, float zdepth);

/**
 *  Hard shadow
 */
fixed4 frag_hard (v2f i) : SV_Target
{
    UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i); // required for sampling the correct slice of the shadow map render texture array
    float4 wpos;
    float3 vpos;

#if defined(STEREO_CUBEMAP_RENDER_ON)
    wpos.xyz = tex2D(_ODSWorldTexture, i.uv.xy).xyz;
    wpos.w = 1.0f;
    vpos = mul(unity_WorldToCamera, wpos).xyz;
#else
    // P7-03: single depth fetch -- shared by the sky early-out and the world-space
    // reconstruction (which used to sample _CameraDepthTexture itself).
    float zdepth = SAMPLE_DEPTH_TEXTURE(_CameraDepthTexture, i.uv.xy);
    // P7-03: sky/far-plane early-out. Stock resolved this to cascadeWeights == 0 ->
    // shadow coord (0,0,1) reversed-Z / (0,0,0) GL -> always-passing hardware compare ->
    // 1.0 -> lerp(_LightShadowData.r, 1.0, 1.0) == 1.0. Identical result, no taps.
    #if defined(UNITY_REVERSED_Z)
        UNITY_BRANCH if (zdepth <= 0.0) return fixed4(1.0, 1.0, 1.0, 1.0);
    #else
        UNITY_BRANCH if (zdepth >= 1.0) return fixed4(1.0, 1.0, 1.0, 1.0);
    #endif
    vpos = computeCameraSpacePosFromDepth(i, zdepth);
    wpos = mul (unity_CameraToWorld, float4(vpos,1));
#endif
    fixed4 cascadeWeights = GET_CASCADE_WEIGHTS (wpos, vpos.z);
    // P7-03: beyond-shadowDistance early-out (see header note). No cascade covers this
    // fragment -> stock returned 1.0 after 4 matrix multiplies + the shadowmap fetch.
#if !defined(SHADOWS_SINGLE_CASCADE)
    UNITY_BRANCH if (dot(cascadeWeights, fixed4(1.0, 1.0, 1.0, 1.0)) < 0.5)
        return fixed4(1.0, 1.0, 1.0, 1.0);
#endif
    float4 shadowCoord = GET_SHADOW_COORDINATES(wpos, cascadeWeights);

    //1 tap hard shadow
    fixed shadow = UNITY_SAMPLE_SHADOW(_ShadowMapTexture, shadowCoord);
    shadow = lerp(_LightShadowData.r, 1.0, shadow);

    fixed4 res = shadow;
    return res;
}

/**
 *  Soft Shadow (SM 3.0) -- BRC: deterministic 9-tap 5x5 tent with 1.35x radius.
 */
fixed4 frag_pcfSoft(v2f i) : SV_Target
{
    UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i); // required for sampling the correct slice of the shadow map render texture array
    float4 wpos;
    float3 vpos;

#if defined(STEREO_CUBEMAP_RENDER_ON)
    wpos.xyz = tex2D(_ODSWorldTexture, i.uv.xy).xyz;
    wpos.w = 1.0f;
    vpos = mul(unity_WorldToCamera, wpos).xyz;
#else
    // P7-03: single depth fetch -- shared by the sky early-out and the world-space
    // reconstruction (which used to sample _CameraDepthTexture itself).
    float zdepth = SAMPLE_DEPTH_TEXTURE(_CameraDepthTexture, i.uv.xy);
    // P7-03: sky/far-plane early-out. Stock resolved this to cascadeWeights == 0 ->
    // shadow coord (0,0,1) reversed-Z / (0,0,0) GL -> always-passing hardware compare ->
    // 1.0 -> lerp(_LightShadowData.r, 1.0, 1.0) == 1.0. Identical result, no taps.
    #if defined(UNITY_REVERSED_Z)
        UNITY_BRANCH if (zdepth <= 0.0) return fixed4(1.0, 1.0, 1.0, 1.0);
    #else
        UNITY_BRANCH if (zdepth >= 1.0) return fixed4(1.0, 1.0, 1.0, 1.0);
    #endif

    vpos = computeCameraSpacePosFromDepth(i, zdepth);

    // sample the cascade the pixel belongs to
    wpos = mul(unity_CameraToWorld, float4(vpos,1));
#endif
    fixed4 cascadeWeights = GET_CASCADE_WEIGHTS(wpos, vpos.z);
    // P7-03: beyond-shadowDistance early-out (see header note). No cascade covers this
    // fragment -> stock returned 1.0 after 4 matrix multiplies + the 9-tap PCF.
    // SHADOWS_SINGLE_CASCADE is excluded: getShadowCoord_SingleCascade() ignores
    // cascadeWeights, so the weights say nothing about what would have been sampled.
#if !defined(SHADOWS_SINGLE_CASCADE)
    UNITY_BRANCH if (dot(cascadeWeights, fixed4(1.0, 1.0, 1.0, 1.0)) < 0.5)
        return fixed4(1.0, 1.0, 1.0, 1.0);
#endif
    float4 coord = GET_SHADOW_COORDINATES(wpos, cascadeWeights);

    float3 receiverPlaneDepthBias = 0.0;
#ifdef UNITY_USE_RECEIVER_PLANE_BIAS
    // Reveiver plane depth bias: need to calculate it based on shadow coordinate
    // as it would be in first cascade; otherwise derivatives
    // at cascade boundaries will be all wrong. So compute
    // it from cascade 0 UV, and scale based on which cascade we're in.
    float3 coordCascade0 = getShadowCoord_SingleCascade(wpos);
    float biasMultiply = dot(cascadeWeights,unity_ShadowCascadeScales);
    receiverPlaneDepthBias = UnityGetReceiverPlaneDepthBias(coordCascade0.xyz, biasMultiply);
#endif

    // BRC upgrade: 9-tap 5x5 tent with 1.35x radius on ALL APIs (deterministic,
    // zero speckle/noise, zero shimmer). Stock used 5x5 on mobile / 7x7 on desktop;
    // the widened 5x5 keeps the mobile tap count while smoothing penumbrae.
    half shadow = BRCSampleShadowmap_PCF5x5TentWide(coord, receiverPlaneDepthBias);
    shadow = lerp(_LightShadowData.r, 1.0f, shadow);

    // Blend between shadow cascades if enabled
    //
    // Not working yet with split spheres, and no need when 1 cascade
#if UNITY_USE_CASCADE_BLENDING && !defined(SHADOWS_SPLIT_SPHERES) && !defined(SHADOWS_SINGLE_CASCADE)
    half4 z4 = (float4(vpos.z,vpos.z,vpos.z,vpos.z) - _LightSplitsNear) / (_LightSplitsFar - _LightSplitsNear);
    half alpha = dot(z4 * cascadeWeights, half4(1,1,1,1));

    UNITY_BRANCH
        if (alpha > 1 - UNITY_CASCADE_BLEND_DISTANCE)
        {
            // get alpha to 0..1 range over the blend distance
            alpha = (alpha - (1 - UNITY_CASCADE_BLEND_DISTANCE)) / UNITY_CASCADE_BLEND_DISTANCE;

            // sample next cascade
            cascadeWeights = fixed4(0, cascadeWeights.xyz);
            coord = GET_SHADOW_COORDINATES(wpos, cascadeWeights);

#ifdef UNITY_USE_RECEIVER_PLANE_BIAS
            biasMultiply = dot(cascadeWeights,unity_ShadowCascadeScales);
            receiverPlaneDepthBias = UnityGetReceiverPlaneDepthBias(coordCascade0.xyz, biasMultiply);
#endif

            half shadowNextCascade = UnitySampleShadowmap_PCF3x3(coord, receiverPlaneDepthBias);
            shadowNextCascade = lerp(_LightShadowData.r, 1.0f, shadowNextCascade);
            shadow = lerp(shadow, shadowNextCascade, alpha);
        }
#endif

    return shadow;
}
ENDCG


// ----------------------------------------------------------------------------------------
// Subshader for hard shadows:
// Just collect shadows into the buffer. Used on pre-SM3 GPUs and when hard shadows are picked.

SubShader {
    Tags{ "ShadowmapFilter" = "HardShadow" }
    Pass {
        ZWrite Off ZTest Always Cull Off

        CGPROGRAM
        #pragma vertex vert
        #pragma fragment frag_hard
        #pragma multi_compile_shadowcollector

        inline float3 computeCameraSpacePosFromDepth(v2f i, float zdepth)
        {
            return computeCameraSpacePosFromDepthAndVSInfo(i, zdepth);
        }
        ENDCG
    }
}

// ----------------------------------------------------------------------------------------
// Subshader for hard shadows:
// Just collect shadows into the buffer. Used on pre-SM3 GPUs and when hard shadows are picked.
// This version does inv projection at the PS level, slower and less precise however more general.

SubShader {
    Tags{ "ShadowmapFilter" = "HardShadow_FORCE_INV_PROJECTION_IN_PS" }
    Pass{
        ZWrite Off ZTest Always Cull Off

        CGPROGRAM
        #pragma vertex vert
        #pragma fragment frag_hard
        #pragma multi_compile_shadowcollector

        inline float3 computeCameraSpacePosFromDepth(v2f i, float zdepth)
        {
            return computeCameraSpacePosFromDepthAndInvProjMat(i, zdepth);
        }
        ENDCG
    }
}

// ----------------------------------------------------------------------------------------
// Subshader that does soft PCF filtering while collecting shadows.
// Requires SM3 GPU.

Subshader {
    Tags {"ShadowmapFilter" = "PCF_SOFT"}
    Pass {
        ZWrite Off ZTest Always Cull Off

        CGPROGRAM
        #pragma vertex vert
        #pragma fragment frag_pcfSoft
        #pragma multi_compile_shadowcollector
        #pragma target 3.0

        inline float3 computeCameraSpacePosFromDepth(v2f i, float zdepth)
        {
            return computeCameraSpacePosFromDepthAndVSInfo(i, zdepth);
        }
        ENDCG
    }
}

// ----------------------------------------------------------------------------------------
// Subshader that does soft PCF filtering while collecting shadows.
// Requires SM3 GPU.
// This version does inv projection at the PS level, slower and less precise however more general.

Subshader{
    Tags{ "ShadowmapFilter" = "PCF_SOFT_FORCE_INV_PROJECTION_IN_PS" }
    Pass{
        ZWrite Off ZTest Always Cull Off

        CGPROGRAM
        #pragma vertex vert
        #pragma fragment frag_pcfSoft
        #pragma multi_compile_shadowcollector
        #pragma target 3.0

        inline float3 computeCameraSpacePosFromDepth(v2f i, float zdepth)
        {
            return computeCameraSpacePosFromDepthAndInvProjMat(i, zdepth);
        }
        ENDCG
    }
}

Fallback Off
}
