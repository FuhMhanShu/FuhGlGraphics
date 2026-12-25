
uniform sampler2DArray uShadowMomentsArray; // unit 12 (VSM array, matches the CSM; or the lamp shadows)
#ifndef FEW_SAMPLERS
uniform sampler2D uShadowMoments;           // unit 11 (kTextureUnitShadowMoments, VSM 2D)
uniform samplerCube uShadowCube;            // unit 13 (point-light cube depth)
uniform samplerCube uShadowCubeMoments;     // unit 14 (point-light cube VSM moments)
uniform sampler2D uSceneDepth;              // unit 5 = uGDepth (contact shadows)
#else
#define uSceneDepth uGDepth
#endif
uniform vec3 uLightPos;                     // point-shadow light position
uniform float uShadowFar;                   // point-shadow far plane
uniform float uShadowNear;                  // point-shadow near plane (linearizes the cube depth)
uniform float uNormalOffset;               // normal-offset bias, world units
uniform float uLightSize;                   // PCSS world-space light size
uniform float uShadowWorldWidth;            // PCSS: world width covered by one map layer
uniform float uMinVariance;                 // VSM min variance
uniform int uShadowFilterMode;              // 0 = 3x3 PCF, 1 = poisson PCF, 2 = PCSS, 3 = VSM
uniform float uShadowBlend;                 // CSM cross-fade fraction of a cascade span
uniform float uPcfRadius;                   // poisson PCF kernel radius in texels
uniform float uShadowRotation;              // per-frame poisson disk rotation (anti-shimmer)
uniform int uPointShadows;                  // 1 = sample uShadowCube for uPointShadowLightIndex
uniform int uPointShadowLightIndex;
uniform float uPointShadowStrength;
uniform float uPointShadowRadius;           // cube PCF kernel radius in world units
uniform int uLampShadows;                   // lamps with a shadow; their depth layers sit in uShadowMomentsArray
uniform vec3 uLampShadowSlot[8];            // light index, first layer (then +X -X +Y -Y +Z -Z), strength
uniform vec4 uLampShadowAt[8];              // position, far plane
uniform float uLampShadowNear;
uniform float uLampShadowSoft;              // soft edge as a share of a layer
uniform int uContactShadows;                // 1 = screen-space contact shadows on the shadow light
uniform float uContactShadowStrength;
uniform float uContactShadowMaxDist;
uniform float uContactShadowThickness;
uniform int uContactShadowSteps;
uniform mat4 uProj;                         // camera projection (contact shadows)
uniform float uCsZNear, uCsZFar;            // camera near/far (contact shadows)
