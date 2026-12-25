#version 330 core
in vec2 vUV;
// FEW_SAMPLERS: drivers with 16 samplers per fragment shader (macOS). Light probes, voxel GI, VSM
// moments and the point-light cube are left out; the cluster data shares one texture.
uniform sampler2D uGAlbedo;    // unit 0
uniform sampler2D uGNormal;    // unit 1
uniform sampler2D uGPbr;       // unit 2
uniform sampler2D uGEmissive;  // unit 3
uniform sampler2D uGDepth;     // unit 5
uniform sampler2D uShadowMap;            // unit 4 (kTextureUnitShadowMap)
uniform sampler2DArray uShadowMapArray;  // unit 10 (kTextureUnitShadowMapArray)
uniform samplerCube uIrradianceMap;      // unit 7 (kTextureUnitIrradiance)
uniform samplerCube uPrefilterMap;       // unit 8 (kTextureUnitPrefilter)
uniform sampler2D uBrdfLut;              // unit 9 (kTextureUnitBrdfLut)
uniform samplerCube uSkyCube;            // unit 11 (kTextureUnitSkyCube)
uniform int uUseSkyCube;                 // 1 = sample the sky cubemap for background pixels
uniform mat4 uInvViewProj;   // camera viewProj inverse: depth -> world position
uniform vec3 uCamPos;
uniform vec3 uAmbient;
uniform int uLightCount;
// P4 clustered lighting: per-cluster light lists (render/light_clusters.hpp); off = UBO loop
uniform int uClustered;          // 1 = iterate the cluster's light list instead of the UBO
uniform sampler2D uClLights;     // 5 RGBA32F texels per light (LightBlock layout), row = light
#ifdef FEW_SAMPLERS
uniform int uClTableAt;          // uClLights is 1024 texels wide: lights, the table and the index list from these texels on
uniform int uClIndexAt;
vec4 clFetch(int i) { return texelFetch(uClLights, ivec2(i & 1023, i >> 10), 0); }
vec4 clTable(int cell, int slice, int cells) { return clFetch(uClTableAt + cell + slice * cells); }
vec4 clIndex(int i) { return clFetch(uClIndexAt + i); }
vec4 clLight(int i, int field) { return clFetch(i * 5 + field); }
#else
uniform sampler2D uClTable;      // (offset, count) per cluster; x = tile x + tile y * nx, y = slice
uniform sampler2D uClIndex;      // 4 light indices per texel, 1024 texels per row
vec4 clTable(int cell, int slice, int cells) { return texelFetch(uClTable, ivec2(cell, slice), 0); }
vec4 clIndex(int i) { return texelFetch(uClIndex, ivec2(i & 1023, i >> 10), 0); }
vec4 clLight(int i, int field) { return texelFetch(uClLights, ivec2(field, i), 0); }
#endif
uniform int uClNx;
uniform int uClCells;            // tiles per slice
uniform int uClTilePx;
uniform int uClSlices;
uniform int uClGlobalCount;
uniform float uClZNear;
uniform float uClLogRatio;       // log(zFar / zNear)
uniform vec4 uClViewZ;           // view-matrix row 2: view depth = -dot(uClViewZ, vec4(worldPos, 1))
uniform vec3 uSkyTop;
uniform vec3 uSkyBottom;
uniform vec3 uFogColor;
uniform float uFogDensity;
uniform vec3 uSunDir;    // direction TO the sun
uniform vec3 uSunColor;  // HDR sun disk color (0 = off)
uniform float uSunCos;   // cos of the sun's angular radius
uniform int uEnvEnabled;
uniform float uPrefilterMaxLod;
uniform float uEnvIntensity;
uniform mat4 uLightVP;
uniform mat4 uLightVPs[8];
uniform mat4 uView;
uniform int uShadowEnabled;
uniform int uShadowLightIndex;
uniform float uShadowStrength;
uniform int uShadowMode;   // 0 = single 2D map, 1 = CSM array
uniform int uCascadeCount;
uniform float uCascadeSplits[9];
layout(std140) uniform LightBlock { // bound to binding point 0 from C++ (GLSL 330 has no binding qualifier)
    vec4 lightPosIntensity[64]; // xyz = position, w = intensity
    vec4 lightColor[64];        // rgb = color
    vec4 lightDirType[64];      // xyz = direction, w = type (0 point, 1 directional, 2 spot)
    vec4 lightParams0[64];      // atten const/linear/quadratic, range
    vec4 lightParams1[64];      // cos(coneInner), cos(coneOuter)
};
