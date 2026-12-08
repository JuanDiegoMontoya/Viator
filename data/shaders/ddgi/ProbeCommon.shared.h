#ifndef COMMON_SHARED_H
#define COMMON_SHARED_H

#include "../voxels/Voxels.h.glsl"
#include "../Resources.h.glsl"
#include "../BasicTypes.h.glsl"
#include "../CommonTypes.shared.h"
#ifndef __cplusplus
#include "../Math.h.glsl"
#include "../DistanceFunctions.h.glsl"
#endif

#define DDGI_NUM_CASCADES 6
#define DDGI_WORKGROUP_SIZE 128

FVOG_INLINE FVOG_UINT32 EncodeCascadeAndProbeIndex(FVOG_INT32 cascade, FVOG_INT32 probeIndex)
{
  return ((FVOG_UINT32(cascade) & 0xF) << 28) | (FVOG_UINT32(probeIndex) & 0x0FFFFFFF);
}

FVOG_INLINE void DecodeCascadeAndProbeIndex(FVOG_UINT32 encoded, FVOG_OUT(FVOG_INT32) cascade, FVOG_OUT(FVOG_INT32) probeIndex)
{
  cascade    = int((encoded >> 28) & 0xF);
  probeIndex = int(encoded & 0x0FFFFFFF);
}

// When enabled, probes will be blended in a gamma-2 space to make gradients appear perceptually 
// smoother than a simple photometrically linear blend.
// TODO: FIXME: sqrt operation generates NaNs when enabled
#define PERCEPTUAL_BLEND 0

struct ProbeData
{
  FVOG_VEC3 averageLuminance;
  FVOG_VEC3 fastAverageLuminance;
  FVOG_VEC3 fastAverageLuminance2;
  FVOG_FLOAT validity;
  FVOG_INT32 age;
  FVOG_INT32 queryCount; // Number of times this probe was queried this frame.
  FVOG_INT32 priority;
};

#ifndef __cplusplus
FVOG_DECLARE_STORAGE_BUFFERS_2(ProbeInfo)
{
  ProbeData data[];
} probeInfosBuffers_actual[];
#define probeInfosBuffers(i) probeInfosBuffers_actual[NonUniformIndex(i)]
#endif

struct DDGIProbeGridInfo
{
  FVOG_FLOAT baseGridScale; // Scale of smallest cascade. Successive cascades have 2x the scale as the last.
  FVOG_IVEC3 gridOffset; // Offset of the grid, in baseGridScale units, from the origin.
  FVOG_IVEC3 oldGridOffset; // Previous frame's gridOffset. Used to determine which probes to reset.
  FVOG_VEC3 gridOffsetFraction;
  FVOG_UINT32 probeInfosIndex;
};

#ifndef __cplusplus
FVOG_DECLARE_BUFFER_REFERENCE(DDGIArgs)
#else
struct DDGIArgs
#endif
{
  // Basic info
  Voxels voxels;
  FVOG_UINT32 internalColorSpace;
  FVOG_SHARED Texture2D noiseTexture;
  FVOG_UINT32 globalUniformsIndex;
  FVOG_BOOL32 showCascadeIndexAsColor;
  FVOG_FLOAT minTemporalAlpha;
  FVOG_FLOAT fastMinTemporalAlpha;
  FVOG_FLOAT varianceClipGamma;
  FVOG_FLOAT convolveTemporalAlpha;

  // Probe info
  DDGIProbeGridInfo gridInfo[DDGI_NUM_CASCADES];
  FVOG_SHARED Image2DArray packedProbeRadiance;
  FVOG_SHARED Image2DArray packedProbeRadianceRaw;
  FVOG_SHARED Image2DArray packedProbeFastRadianceLuminance;
  FVOG_SHARED Image2DArray packedProbeIrradiance;
  FVOG_SHARED Image2DArray packedProbeIrradianceRaw;
  FVOG_SHARED Image2DArray packedProbeDepth;
  FVOG_SHARED Image2DArray packedProbeDepthMoments;

  FVOG_SHARED Texture2DArray packedProbeRadianceTex;
  FVOG_SHARED Texture2DArray packedProbeRadianceRawTex;
  FVOG_SHARED Texture2DArray packedProbeFastRadianceLuminanceTex;
  FVOG_SHARED Texture2DArray packedProbeIrradianceTex;
  FVOG_SHARED Texture2DArray packedProbeIrradianceRawTex;
  FVOG_SHARED Texture2DArray packedProbeDepthTex;
  FVOG_SHARED Texture2DArray packedProbeDepthMomentsTex;
  FVOG_SHARED Sampler linearSampler;

  FVOG_IVEC2 probeRadianceResolution;
  FVOG_IVEC2 probeIrradianceResolution;
  FVOG_IVEC2 probeDepthMomentsResolution;
  FVOG_IVEC3 gridResolution;

  DispatchIndirectCommandPtr wholeProbesIndirectCommand;
  DispatchIndirectCommandPtr probeTexelsIndirectCommand;
  UIntVector probesToUpdate;
  FVOG_INT32 probeUpdateBudget;
  FVOG_INT32 probeBaseAgePriority;
  FVOG_INT32 probeAgeFactor;
  FVOG_INT32 probeFrequencyFactor;
  FVOG_INT32 probeMinPriority;
  FVOG_INT32 sumProbePriority;
};

#ifndef __cplusplus
#ifndef DDGI_NO_PUSH_CONSTANTS
FVOG_DECLARE_ARGUMENTS(DDGIPushConstants)
{
  DDGIArgs args;
};
#endif // !DDGI_NO_PUSH_CONSTANTS

///// Helper functions for shaders.

vec3 ProbeIndexToCoord(int probeIndex, vec3 gridResolution)
{
  return vec3(
    mod(probeIndex, gridResolution.x),
    mod(floor(probeIndex / gridResolution.x), gridResolution.y),
    floor(probeIndex / (gridResolution.x * gridResolution.y))
  );
}

// Number of texels in a probe, including border texels.
// Accounts for 1-texel border.
int TotalTexelsPerProbe(ivec2 probeResolution)
{
  return (2 + probeResolution.x) * (2 + probeResolution.y);
}

ivec2 GetWorkTexelCoord(int workIndex, ivec2 probeResolution)
{
  const int numTexels = probeResolution.x * probeResolution.y;
  const int texelIndex = workIndex % numTexels;
  return ivec2(
    texelIndex % probeResolution.x,
    texelIndex / probeResolution.x
  );
}

// Gets the lower corner of a probe's __work area__ in image space.
vec2 GetProbeTexelOffset(int probeIndex, vec2 packedProbeImageSize, vec2 probeResolution)
{
  const vec2 probeGridSize2d = packedProbeImageSize / (2 + probeResolution);
  return (2 + probeResolution) * vec2(
    mod(probeIndex, probeGridSize2d.x),
    floor(probeIndex / probeGridSize2d.x)
  ) + 1;
}

vec2 ProbeDirectionToUv(vec3 direction, vec2 packedProbeImageSize, vec2 probeResolution)
{
  return (Vec3ToOct(normalize(direction)) * 0.5 + 0.5) / (packedProbeImageSize / probeResolution);
}

vec3 ProbeTexelCoordToDirection(vec2 texelCoord, vec2 probeResolution)
{
  const vec2 uv = (texelCoord + 0.5) / probeResolution;
  return OctToVec3(uv * 2 - 1);
}

vec3 ProbeTexelCoordToDirectionOffset(vec2 texelCoord, vec2 probeResolution, vec2 texelOffset)
{
  const vec2 uv = (texelCoord + texelOffset + 0.5) / probeResolution;
  return OctToVec3(uv * 2 - 1);
}

int ProbeCoordToIndex(vec3 probeCoord, vec3 gridResolution)
{
  return int((probeCoord.z * gridResolution.x * gridResolution.y) + 
    (probeCoord.y * gridResolution.x) + 
    probeCoord.x);
}

vec3 DDGI_ProbeCoordToStableCoord(vec3 probeCoord, vec3 gridOffset, vec3 gridResolution)
{
  return mod(probeCoord + gridOffset, gridResolution);
}

// Stable index for a world-space position.
int ProbeIndexToStableIndex(int probeIndex, int cascade, DDGIArgs ddgi)
{
  const vec3 probePos = ProbeIndexToCoord(probeIndex, ddgi.gridResolution);
  const vec3 probePosKindaWS = probePos + ddgi.gridInfo[cascade].gridOffset;
  const vec3 probePosKindaWSWrapped = mod(probePosKindaWS, ddgi.gridResolution);
  return ProbeCoordToIndex(ivec3(probePosKindaWSWrapped), ddgi.gridResolution);
}

void WriteToProbeWithBorder(Image2DArray packedProbeImage, int cascade, int probeIndex, vec2 probeResolution, vec2 texelCoord, vec4 value)
{
  const vec2 texelOffset = GetProbeTexelOffset(probeIndex, imageSize(packedProbeImage).xy, probeResolution);
  imageStore(packedProbeImage, ivec3(texelOffset + texelCoord, cascade), value);
  
  ///// For work texels on the edge of the probe, write to applicable border texels.
  // Sides
  if (texelCoord.x == 0)
  {
    const vec2 borderCoord = {-1, probeResolution.y - 1 - texelCoord.y};
    imageStore(packedProbeImage, ivec3(texelOffset + borderCoord, cascade), value);
  }
  
  if (texelCoord.x == probeResolution.x - 1)
  {
    const vec2 borderCoord = {probeResolution.x, probeResolution.y - 1 - texelCoord.y};
    imageStore(packedProbeImage, ivec3(texelOffset + borderCoord, cascade), value);
  }
  
  if (texelCoord.y == 0)
  {
    const vec2 borderCoord = {probeResolution.x - 1 - texelCoord.x, -1};
    imageStore(packedProbeImage, ivec3(texelOffset + borderCoord, cascade), value);
  }
  
  if (texelCoord.y == probeResolution.y - 1)
  {
    const vec2 borderCoord = {probeResolution.x - 1 - texelCoord.x, probeResolution.y};
    imageStore(packedProbeImage, ivec3(texelOffset + borderCoord, cascade), value);
  }

  // Corners
  if (texelCoord == ivec2(0, 0))
  {
    const vec2 borderCoord = probeResolution;
    imageStore(packedProbeImage, ivec3(texelOffset + borderCoord, cascade), value);
  }
  
  if (texelCoord == probeResolution - 1)
  {
    const vec2 borderCoord = {-1, -1};
    imageStore(packedProbeImage, ivec3(texelOffset + borderCoord, cascade), value);
  }
  
  if (texelCoord == ivec2(0, probeResolution.y - 1))
  {
    const vec2 borderCoord = {probeResolution.x, -1};
    imageStore(packedProbeImage, ivec3(texelOffset + borderCoord, cascade), value);
  }

  if (texelCoord == ivec2(probeResolution.x - 1, 0))
  {
    const vec2 borderCoord = {-1, probeResolution.y};
    imageStore(packedProbeImage, ivec3(texelOffset + borderCoord, cascade), value);
  }
}

vec3 SampleIlluminanceFieldRaw(vec3 positionWS, vec3 normalWS, Sampler linearSampler, DDGIArgs ddgi, int cascade, out float outWeight)
{
  if (bool(ddgi.showCascadeIndexAsColor))
  {
    outWeight = 1;
    return TurboColormap(float(cascade) / (DDGI_NUM_CASCADES - 1.0));
  }

  if (cascade >= DDGI_NUM_CASCADES)
  {
    return vec3(0);
  }

  float sumWeights = 0;
  float sumWeightsNoShadow = 0;
  vec3 irradiance_internal = vec3(0);
  vec3 irradiance_internalNoShadow = vec3(0);
  //uint rng = PCG_Hash(gid.x + PCG_Hash(gid.y));

  const vec3 posProbeSpacePreMod = ((positionWS - 0.5) / ddgi.gridInfo[cascade].baseGridScale) - ddgi.gridInfo[cascade].gridOffset;
  const vec3 posProbeSpace = mod(posProbeSpacePreMod, ddgi.gridResolution);
  const vec3 minProbe = floor(posProbeSpace);

  const ivec2 packedProbeIrradianceSize   = imageSize(ddgi.packedProbeIrradiance).xy;
  const ivec2 packedProbeDepthMomentsSize = imageSize(ddgi.packedProbeDepthMoments).xy;
  const ivec2 packedProbeDepthSize        = imageSize(ddgi.packedProbeDepth).xy;

  // Sample nearest 8 probes with weights.
  for (int z = 0; z <= 1; z++)
  for (int y = 0; y <= 1; y++)
  for (int x = 0; x <= 1; x++)
  {
    //const ivec3 p = ivec3(round(probeCoord));
    const vec3 probePos = minProbe + vec3(x, y, z);
    const vec3 stableProbePos = DDGI_ProbeCoordToStableCoord(probePos, ddgi.gridInfo[cascade].gridOffset, ddgi.gridResolution);
    const vec3 probePosWS = (probePos + ddgi.gridInfo[cascade].gridOffset) * ddgi.gridInfo[cascade].baseGridScale + 0.5;
    const float trilinearWeight = TrilinearWeight(probePos, posProbeSpace);

    // Give less weight to probes that lie below the plane of the shaded point.
    const vec3 dirToProbe = normalize(probePos - posProbeSpace);
    //const float backfaceWeight = max(1e-4, dot(dirToProbe, normal));
    const float backfaceWeight = square(max(1e-4, dot(dirToProbe, normalWS) * 0.5 + 0.5)) + 0.2; // Wrap shading term

    // Sample probe illuminance and depth moments.
    const int probeIndex = ProbeCoordToIndex(ivec3(stableProbePos), ddgi.gridResolution);
    ++probeInfosBuffers(ddgi.gridInfo[cascade].probeInfosIndex).data[probeIndex].queryCount;

    const vec2 texelOffset = GetProbeTexelOffset(probeIndex, packedProbeIrradianceSize, ddgi.probeIrradianceResolution);
    const vec2 uvOffset = vec2(texelOffset) / packedProbeIrradianceSize;
    const vec2 uv = ProbeDirectionToUv(normalWS, packedProbeIrradianceSize, ddgi.probeIrradianceResolution);
    const vec3 illuminance = textureLod(ddgi.packedProbeIrradianceTex, linearSampler, vec3(uvOffset + uv, cascade), 0).rgb;
    
    float shadowWeight = 1;
    const float normalBias = 0.45 * ddgi.gridInfo[cascade].baseGridScale;
    //const vec3 probeToPointBiasedWS = positionWS - probePosWS + (normal + 3.0 * viewDirWS) * normalBias;
    const vec3 probeToPointBiasedWS = (positionWS + normalWS * normalBias) - probePosWS;
    const vec3 dirToProbeBiased = normalize(-probeToPointBiasedWS);
    const float distToProbeWS = length(probeToPointBiasedWS);
    //const float distToProbeWS = length(probePos - posProbeSpace) * ddgi.gridInfo.baseGridScale;

#if 1 // Chebyshev test.
    const vec2 texelOffset2 = GetProbeTexelOffset(probeIndex, packedProbeDepthMomentsSize, ddgi.probeDepthMomentsResolution);
    const vec2 uvOffset2 = vec2(texelOffset2) / packedProbeDepthMomentsSize;
    const vec2 uv2 = ProbeDirectionToUv(-dirToProbeBiased, packedProbeDepthMomentsSize, ddgi.probeDepthMomentsResolution);
    const vec2 depthMoments = textureLod(ddgi.packedProbeDepthMomentsTex, linearSampler, vec3(uvOffset2 + uv2, cascade), 0).xy;
    const float mean = depthMoments.x;
    const float mean2 = depthMoments.y;

    if (distToProbeWS > mean)
    {
      const float variance = abs(mean * mean - mean2);
      shadowWeight = variance / (variance + square(max(distToProbeWS - mean, 0.0)));
    }
#else // Regular shadow test.
    const vec2 texelOffset2 = GetProbeTexelOffset(probeIndex, packedProbeDepthSize, ddgi.probeRadianceResolution);
    const vec2 uvOffset2 = vec2(texelOffset2) / packedProbeDepthSize;
    const vec2 uv2 = ProbeDirectionToUv(-dirToProbeBiased, packedProbeDepthSize, ddgi.probeRadianceResolution);
    const float rawDepth = textureLod(ddgi.packedProbeDepthTex, linearSampler, vec3(uvOffset2 + uv2, cascade), 0).x;

    if (distToProbeWS > rawDepth)
    {
      shadowWeight = 0;
    }
#endif

    const float validityWeight = probeInfosBuffers(ddgi.gridInfo[cascade].probeInfosIndex).data[probeIndex].validity;
    float weightNoTrilinear = backfaceWeight * shadowWeight * validityWeight;
    float weightNoTrilinearNoShadow = backfaceWeight * validityWeight;
    
    weightNoTrilinear = max(1e-5, weightNoTrilinear);
    weightNoTrilinearNoShadow = max(1e-5, weightNoTrilinearNoShadow);

    // Since tiny leaks are very visible, we crush tiny weights here while keeping the curve continuous.
    const float threshold = 0.2;
    if (weightNoTrilinear < threshold)
    {
      weightNoTrilinear *= square(weightNoTrilinear) / square(threshold);
    }
    if (weightNoTrilinearNoShadow < threshold)
    {
      weightNoTrilinearNoShadow *= square(weightNoTrilinearNoShadow) / square(threshold);
    }

    const float weight = trilinearWeight * weightNoTrilinear;
    const float weightNoShadow = trilinearWeight * weightNoTrilinearNoShadow;
#if PERCEPTUAL_BLEND
    irradiance_internal += weight * sqrt(illuminance);
    irradiance_internalNoShadow += weightNoShadow * sqrt(illuminance);
#else
    irradiance_internal += weight * illuminance;
    irradiance_internalNoShadow += weightNoShadow * illuminance;
#endif
    sumWeights += weight;
    sumWeightsNoShadow += weightNoShadow;
  }

  if (sumWeights < 1e-4 || sumWeightsNoShadow < 1e-4)
  {
    return vec3(0);
  }

  irradiance_internal /= sumWeights;
  irradiance_internalNoShadow /= sumWeightsNoShadow;

#if PERCEPTUAL_BLEND
  irradiance_internal *= irradiance_internal;
  irradiance_internalNoShadow *= irradiance_internalNoShadow;
#endif

  outWeight = sumWeights;
  irradiance_internal = mix(irradiance_internalNoShadow, irradiance_internal, smoothstep(0, 1e-5, sumWeights));

  // DDGI uses this artificial energy-reducing term to mitigate the perception of light leaks in dark rooms.
  // The chosen constant is arbitrary and must be in [0, 1].
  const float ENERGY_PRESERVATION = 0.8;
  return ENERGY_PRESERVATION * irradiance_internal;
}

vec3 SampleAverageLuminanceRaw(vec3 positionWS, Sampler linearSampler, DDGIArgs ddgi, int cascade, out float outWeight)
{
  // TODO: rename variables in this function to reflect that it's sampling luminance, not illuminance
  if (bool(ddgi.showCascadeIndexAsColor))
  {
    outWeight = 1;
    return TurboColormap(float(cascade) / (DDGI_NUM_CASCADES - 1.0));
  }

  if (cascade >= DDGI_NUM_CASCADES)
  {
    return vec3(0);
  }

  float sumWeights = 0;
  float sumWeightsNoShadow = 0;
  vec3 irradiance_internal = vec3(0);
  vec3 irradiance_internalNoShadow = vec3(0);
  //uint rng = PCG_Hash(gid.x + PCG_Hash(gid.y));

  const vec3 posProbeSpacePreMod = ((positionWS - 0.5) / ddgi.gridInfo[cascade].baseGridScale) - ddgi.gridInfo[cascade].gridOffset;
  const vec3 posProbeSpace = mod(posProbeSpacePreMod, ddgi.gridResolution);
  const vec3 minProbe = ivec3(floor(posProbeSpace));

  const ivec2 packedProbeIrradianceSize   = imageSize(ddgi.packedProbeIrradiance).xy;
  const ivec2 packedProbeDepthMomentsSize = imageSize(ddgi.packedProbeDepthMoments).xy;
  const ivec2 packedProbeDepthSize        = imageSize(ddgi.packedProbeDepth).xy;

  // Sample nearest 8 probes with weights.
  for (int z = 0; z <= 1; z++)
  for (int y = 0; y <= 1; y++)
  for (int x = 0; x <= 1; x++)
  {
    //const ivec3 p = ivec3(round(probeCoord));
    const vec3 probePos = minProbe + vec3(x, y, z);
    const vec3 stableProbePos = DDGI_ProbeCoordToStableCoord(probePos, ddgi.gridInfo[cascade].gridOffset, ddgi.gridResolution);
    const vec3 probePosWS = (probePos + ddgi.gridInfo[cascade].gridOffset) * ddgi.gridInfo[cascade].baseGridScale + 0.5;
    const float trilinearWeight = TrilinearWeight(probePos, posProbeSpace);

    // Give less weight to probes that lie below the plane of the shaded point.
    const vec3 dirToProbe = normalize(probePos - posProbeSpace);

    // Sample probe illuminance and depth moments.
    const int probeIndex = ProbeCoordToIndex(ivec3(stableProbePos), ddgi.gridResolution);
    ++probeInfosBuffers(ddgi.gridInfo[cascade].probeInfosIndex).data[probeIndex].queryCount;

    const vec2 texelOffset = GetProbeTexelOffset(probeIndex, packedProbeIrradianceSize, ddgi.probeIrradianceResolution);
    const vec2 uvOffset = vec2(texelOffset) / packedProbeIrradianceSize;
    //const vec2 uv = ProbeDirectionToUv(normalWS, probeIndex, imageSize(ddgi.packedProbeIrradiance).xy, ddgi.gridInfo[cascade].probeIrradianceResolution);
    //const vec3 illuminance = textureLod(ddgi.packedProbeIrradianceTex, linearSampler, vec3(uvOffset + uv, cascade), 0).rgb;
    const vec3 illuminance = probeInfosBuffers(ddgi.gridInfo[cascade].probeInfosIndex).data[probeIndex].averageLuminance;

    float shadowWeight = 1;
    const float normalBias = 0.45 * ddgi.gridInfo[cascade].baseGridScale;
    //const vec3 probeToPointBiasedWS = positionWS - probePosWS + (normal + 3.0 * viewDirWS) * normalBias;
    const vec3 probeToPointBiasedWS = positionWS - probePosWS;
    const vec3 dirToProbeBiased = normalize(-probeToPointBiasedWS);
    const float distToProbeWS = length(probeToPointBiasedWS);
    //const float distToProbeWS = length(probePos - posProbeSpace) * ddgi.gridInfo.baseGridScale;

#if 1 // Chebyshev test.
    const vec2 texelOffset2 = GetProbeTexelOffset(probeIndex, packedProbeDepthMomentsSize, ddgi.probeDepthMomentsResolution);
    const vec2 uvOffset2 = vec2(texelOffset2) / packedProbeDepthMomentsSize;
    const vec2 uv2 = ProbeDirectionToUv(-dirToProbeBiased, packedProbeDepthMomentsSize, ddgi.probeDepthMomentsResolution);
    const vec2 depthMoments = textureLod(ddgi.packedProbeDepthMomentsTex, linearSampler, vec3(uvOffset2 + uv2, cascade), 0).xy;
    const float mean = depthMoments.x;
    const float mean2 = depthMoments.y;

    if (distToProbeWS > mean)
    {
      const float variance = abs(mean * mean - mean2);
      shadowWeight = variance / (variance + square(max(distToProbeWS - mean, 0.0)));
    }
#else // Regular shadow test.
    const vec2 texelOffset2 = GetProbeTexelOffset(probeIndex, packedProbeDepthSize, ddgi.probeRadianceResolution);
    const vec2 uvOffset2 = vec2(texelOffset2) / packedProbeDepthSize;
    const vec2 uv2 = ProbeDirectionToUv(-dirToProbeBiased, packedProbeDepthSize, ddgi.probeRadianceResolution);
    const float rawDepth = textureLod(ddgi.packedProbeDepthTex, linearSampler, vec3(uvOffset2 + uv2, cascade), 0).x;

    if (distToProbeWS > rawDepth)
    {
      shadowWeight = 0;
    }
#endif

    const float validityWeight = probeInfosBuffers(ddgi.gridInfo[cascade].probeInfosIndex).data[probeIndex].validity;
    float weightNoTrilinear = shadowWeight * validityWeight;
    float weightNoTrilinearNoShadow = validityWeight;
    
    weightNoTrilinear = max(1e-5, weightNoTrilinear);
    weightNoTrilinearNoShadow = max(1e-5, weightNoTrilinearNoShadow);

    // Since tiny leaks are very visible, we crush tiny weights here while keeping the curve continuous.
    const float threshold = 0.2;
    if (weightNoTrilinear < threshold)
    {
      weightNoTrilinear *= square(weightNoTrilinear) / square(threshold);
    }
    if (weightNoTrilinearNoShadow < threshold)
    {
      weightNoTrilinearNoShadow *= square(weightNoTrilinearNoShadow) / square(threshold);
    }

    const float weight = trilinearWeight * weightNoTrilinear;
    const float weightNoShadow = trilinearWeight * weightNoTrilinearNoShadow;
#if PERCEPTUAL_BLEND
    irradiance_internal += weight * sqrt(illuminance);
    irradiance_internalNoShadow += weightNoShadow * sqrt(illuminance);
#else
    irradiance_internal += weight * illuminance;
    irradiance_internalNoShadow += weightNoShadow * illuminance;
#endif
    sumWeights += weight;
    sumWeightsNoShadow += weightNoShadow;
  }

  if (sumWeights < 1e-4 || sumWeightsNoShadow < 1e-4)
  {
    return vec3(0);
  }

  irradiance_internal /= sumWeights;
  irradiance_internalNoShadow /= sumWeightsNoShadow;

#if PERCEPTUAL_BLEND
  irradiance_internal *= irradiance_internal;
  irradiance_internalNoShadow *= irradiance_internalNoShadow;
#endif

  outWeight = sumWeights;
  irradiance_internal = mix(irradiance_internalNoShadow, irradiance_internal, smoothstep(0, 1e-5, sumWeights));

  // DDGI uses this artificial energy-reducing term to mitigate the perception of light leaks in dark rooms.
  // The chosen constant is arbitrary and must be in [0, 1].
  const float ENERGY_PRESERVATION = 0.8;
  return ENERGY_PRESERVATION * irradiance_internal;
}

int SelectMinimumCascade(vec3 positionWS, DDGIArgs ddgi, out vec3 posProbeSpacePreMod)
{
  // Select lowest possible cascade to sample.
  for (int i = 0; i < DDGI_NUM_CASCADES; i++)
  {
    posProbeSpacePreMod = ((positionWS - 0.5) / ddgi.gridInfo[i].baseGridScale) - ddgi.gridInfo[i].gridOffset;
    posProbeSpacePreMod -= ddgi.gridInfo[i].gridOffsetFraction;
    if (all(greaterThanEqual(posProbeSpacePreMod, vec3(0))) && all(lessThan(posProbeSpacePreMod, ddgi.gridResolution - 1)))
    {
      return i;
    }
  }
  // A suitable cascade was not found.
  return -1;
}

vec3 SampleIlluminanceField(vec3 positionWS, vec3 normalWS, Sampler linearSampler, DDGIArgs ddgi)
{
  vec3 posProbeSpacePreMod;
  const int cascade = SelectMinimumCascade(positionWS, ddgi, posProbeSpacePreMod);
  if (cascade == -1)
  {
    return vec3(0, 0, 0); // No available cascade
  }
  const vec3 posProbeSpace = mod(posProbeSpacePreMod, ddgi.gridResolution);

  const float MAGIC_IDK_WHY = 0.9999; // Chosen after visualizing with TurboColorMap. The exact value 1 does not work!
  const vec3 halfGridExtent = (ddgi.gridResolution - MAGIC_IDK_WHY) / 2;
  const vec3 centeredPos = posProbeSpace - halfGridExtent;
  const float distFromEdgeA = sd_Box(centeredPos, halfGridExtent);
  // Decrease the distance if negative. This gives some room for gridOffsetFraction to move the space around.
  const float distFromEdge = clamp(distFromEdgeA < 0 ? -distFromEdgeA - 1 : distFromEdgeA, 0, 1);

  float sumWeight;
  const vec3 lowerCascadeIlluminance = SampleIlluminanceFieldRaw(positionWS, normalWS, linearSampler, ddgi, cascade, sumWeight);
  if (distFromEdge > 1 || cascade + 1 >= DDGI_NUM_CASCADES)
  {
    return lowerCascadeIlluminance;
  }

  float sumWeight2;
  const vec3 upperCascadeIlluminance = SampleIlluminanceFieldRaw(positionWS, normalWS, linearSampler, ddgi, cascade + 1, sumWeight2);

  // These checks mitigate black spots that are caused by one of the two selected cascades being 
  // totally invalid (all eight probes in the cage are inside opaque blocks). However, they do 
  // not fix situations in which both cascades are invalid. These checks also add a visible discontinuity.
  if (sumWeight < 1e-4)
  {
    return upperCascadeIlluminance;
  }
  if (sumWeight2 < 1e-4)
  {
    return lowerCascadeIlluminance;
  }

  return mix(lowerCascadeIlluminance, upperCascadeIlluminance, 1 - distFromEdge);
}


vec3 SampleAverageLuminance(vec3 positionWS, Sampler linearSampler, DDGIArgs ddgi)
{
  // TODO: fix variable names in this function too
  vec3 posProbeSpacePreMod;
  const int cascade = SelectMinimumCascade(positionWS, ddgi, posProbeSpacePreMod);
  if (cascade == -1)
  {
    return vec3(0, 0, 0); // No available cascade
  }
  const vec3 posProbeSpace = mod(posProbeSpacePreMod, ddgi.gridResolution);

  const float MAGIC_IDK_WHY = 0.9999; // Chosen after visualizing with TurboColorMap. The exact value 1 does not work!
  const vec3 halfGridExtent = (ddgi.gridResolution - MAGIC_IDK_WHY) / 2;
  const vec3 centeredPos = posProbeSpace - halfGridExtent;
  const float distFromEdgeA = sd_Box(centeredPos, halfGridExtent);
  // Decrease the distance if negative. This gives some room for gridOffsetFraction to move the space around.
  const float distFromEdge = clamp(distFromEdgeA < 0 ? -distFromEdgeA - 1 : distFromEdgeA, 0, 1);
  float sumWeight;
  const vec3 lowerCascadeIlluminance = SampleAverageLuminanceRaw(positionWS, linearSampler, ddgi, cascade, sumWeight);

  if (distFromEdge > 1 || cascade + 1 >= DDGI_NUM_CASCADES)
  {
    return lowerCascadeIlluminance;
  }

  float sumWeight2;
  const vec3 upperCascadeIlluminance = SampleAverageLuminanceRaw(positionWS, linearSampler, ddgi, cascade + 1, sumWeight2);

  // These checks mitigate black spots that are caused by one of the two selected cascades being 
  // totally invalid (all eight probes in the cage are inside opaque blocks). However, they do 
  // not fix situations in which both cascades are invalid. These checks also add a visible discontinuity.
  if (sumWeight < 1e-4)
  {
    return upperCascadeIlluminance;
  }
  if (sumWeight2 < 1e-4)
  {
    return lowerCascadeIlluminance;
  }
  
  return mix(lowerCascadeIlluminance, upperCascadeIlluminance, 1 - distFromEdge);
}

#endif // !__cplusplus

#endif // COMMON_SHARED_H
