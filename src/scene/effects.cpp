#include "fuhglgraphics/scene/effects.hpp"

#include "fuhglgraphics/render/deferred_renderer.hpp"

namespace fuhglgraphics::scene {

void Effects::setAll(bool on) {
    list.clear();
    if (on) {
        for (int i = 0; i < render::kEffectCount; ++i)
            list.push_back(static_cast<render::Effect>(i));
    }
}

void Effects::applyTo(render::DeferredRenderer& renderer) const {
    renderer.setAllEffects(false);
    for (render::Effect e : list) renderer.setEffectEnabled(e, true);
    renderer.exposure = params.exposure;
    renderer.taaBlend = params.taaBlend;
    renderer.upscaleSharpness = params.upscaleSharpness;
    renderer.setShadowStrength(params.shadowStrength);
    renderer.setShadowSceneBounds(params.shadowCenter, params.shadowRadius);
    renderer.setShadowZRange(params.shadowZNear, params.shadowZFar);
    // F45 shadow-kit parameters
    renderer.setShadowFilter(params.shadowFilter);
    renderer.shadowSnapToTexels = params.shadowSnapToTexels;
    renderer.shadowCascadeBlend = params.shadowCascadeBlend;
    renderer.shadowLightSize = params.shadowLightSize;
    renderer.shadowMinVariance = params.shadowMinVariance;
    renderer.shadowNormalOffset = params.shadowNormalOffset;
    renderer.shadowPcfRadius = params.shadowPcfRadius;
    // G7 light probes
    renderer.lightProbeStrength = params.lightProbeStrength;
    // G10 DoF
    renderer.dofFocusDist = params.dofFocusDist;
    renderer.dofStrength = params.dofStrength;
    renderer.dofMaxCoC = params.dofMaxCoC;
    // G15 SSAO
    renderer.ssaoRadius = params.ssaoRadius;
    renderer.ssaoIntensity = params.ssaoIntensity;
    renderer.ssaoBias = params.ssaoBias;
    renderer.ssaoSamples = params.ssaoSamples;
    // G16 SSR
    renderer.ssrMaxSteps = params.ssrMaxSteps;
    renderer.ssrThickness = params.ssrThickness;
    renderer.ssrMaxDist = params.ssrMaxDist;
    renderer.ssrStrength = params.ssrStrength;
    // G17 bloom
    renderer.bloomThreshold = params.bloomThreshold;
    renderer.bloomStrength = params.bloomStrength;
    renderer.bloomRadius = params.bloomRadius;
    // G21 volumetric fog
    renderer.volumetricDensity = params.volumetricDensity;
    renderer.volumetricCloudiness = params.volumetricCloudiness;
    renderer.volumetricHeightFalloff = params.volumetricHeightFalloff;
    renderer.volumetricNoiseScale = params.volumetricNoiseScale;
    renderer.volumetricAnisotropy = params.volumetricAnisotropy;
    renderer.volumetricMaxDist = params.volumetricMaxDist;
    renderer.volumetricStrength = params.volumetricStrength;
    renderer.volumetricSteps = params.volumetricSteps;
    renderer.volumetricPointLights = params.volumetricPointLights; // G44
    // G22 wetness
    renderer.wetnessAmount = params.wetnessAmount;
    renderer.wetnessPuddle = params.wetnessPuddle;
    renderer.wetnessNoiseScale = params.wetnessNoiseScale;
    // G31 weathering
    renderer.weatherStrength = params.weatherStrength;
    renderer.weatherHumidity = params.weatherHumidity;
    renderer.weatherBaseY = params.weatherBaseY;
    renderer.weatherRainStreaks = params.weatherRainStreaks;
    renderer.weatherSoilColor = params.weatherSoilColor;
    renderer.weatherMossColor = params.weatherMossColor;
    renderer.weatherBrickColor = params.weatherBrickColor;
    // G38 bridge waterline
    renderer.waterLevelWorld = params.waterLevelWorld;
    renderer.bridgeWaterlineStrength = params.bridgeWaterlineStrength;
    // G23 tonemap operator
    renderer.tonemapOperator = static_cast<render::TonemapOperator>(params.tonemapOperator);
    // P1 camera post (on/off: Effect::AutoExposure / Vignette / FilmGrain in the list)
    renderer.autoExposure.key = params.autoExposureKey;
    renderer.autoExposure.minEv = params.autoExposureMinEv;
    renderer.autoExposure.maxEv = params.autoExposureMaxEv;
    renderer.autoExposure.speedUp = params.autoExposureSpeedUp;
    renderer.autoExposure.speedDown = params.autoExposureSpeedDown;
    renderer.cameraLook.vignette = params.vignette;
    renderer.cameraLook.grain = params.filmGrain;
    // P2 terrain layers + surface wear (on/off: Effect::TerrainLayers / Effect::SurfaceWear)
    renderer.terrainLayers.materialId = static_cast<std::uint32_t>(params.terrainLayerMaterialId < 0 ? 0 : params.terrainLayerMaterialId);
    renderer.terrainLayers.scale = params.terrainLayerScale;
    renderer.terrainLayers.rockSlopeStart = params.terrainLayerRockSlope;
    renderer.terrainLayers.rockSlopeEnd = params.terrainLayerRockSlope + 0.2f;
    renderer.terrainLayers.mudLevel = params.terrainLayerMudLevel;
    renderer.terrainLayers.dirtAmount = params.terrainLayerDirt;
    renderer.terrainLayers.detail = params.terrainLayerDetail;
    renderer.surfaceWear.materialMask = static_cast<std::uint32_t>(params.wearMaterialMask);
    renderer.surfaceWear.edge = params.wearEdge;
    renderer.surfaceWear.grime = params.wearGrime;
    renderer.surfaceWear.moss = params.wearMoss;
    renderer.surfaceWear.dust = params.wearDust;
    renderer.surfaceWear.radius = params.wearRadius;
    // P3 atmosphere + cloud shadows (on/off: Effect::Atmosphere / Effect::CloudShadows)
    renderer.atmosphere.haze = params.atmosphereHaze;
    renderer.atmosphere.rayleigh = params.atmosphereRayleigh;
    renderer.atmosphere.sunIntensity = params.atmosphereSunIntensity;
    renderer.atmosphere.skyExposure = params.atmosphereSkyExposure;
    renderer.atmosphere.aerialScale = params.atmosphereAerialScale;
    renderer.atmosphere.aerialStrength = params.atmosphereAerialStrength;
    renderer.atmosphere.groundAltitude = params.atmosphereGroundAltitude;
    renderer.cloudShadows.strength = params.cloudShadowStrength;
    renderer.vegetationWind.strength = params.vegetationWindStrength;
    renderer.vegetationWind.speed = params.vegetationWindSpeed;
    renderer.vegetationWind.direction = params.vegetationWindDirection;
    renderer.vegetationWind.gustAmount = params.vegetationWindGust;
    renderer.vegetationWind.flutter = params.vegetationWindFlutter;
    renderer.vegetationWind.materialMask = static_cast<std::uint32_t>(params.vegetationWindMaterialMask);
    renderer.impostors.distanceScale = params.impostorDistanceScale;
    // god rays (crepuscular rays): only when the scene asks for them, so apps that configure
    // renderer.godRays directly keep their settings
    if (params.godRays) {
        renderer.godRays.enabled = true;
        renderer.godRays.strength = params.godRayStrength;
        renderer.godRays.decay = params.godRayDecay;
        renderer.godRays.samples = params.godRaySamples;
    }
    // G30 lens flare + anamorphic streaks
    renderer.lensFlareStrength = params.lensFlareStrength;
    renderer.anamorphicStrength = params.anamorphicStrength;
    renderer.anamorphicStretch = params.anamorphicStretch;
    renderer.anamorphicThreshold = params.anamorphicThreshold;
    // G31 HBAO
    renderer.hbaoRadius = params.hbaoRadius;
    renderer.hbaoBias = params.hbaoBias;
    renderer.hbaoDirections = params.hbaoDirections;
    renderer.hbaoSteps = params.hbaoSteps;
    renderer.hbaoPower = params.hbaoPower;
    // G32 chromatic aberration
    renderer.caStrength = params.caStrength;
    // G33 subsurface scattering
    renderer.sssDistortion = params.sssDistortion;
    renderer.sssPower = params.sssPower;
    renderer.sssScale = params.sssScale;
    renderer.sssThickness = params.sssThickness;
    // G34 screen-space GI
    renderer.giStrength = params.giStrength;
    renderer.giCones = params.giCones;
    renderer.giSteps = params.giSteps;
    renderer.giMaxDist = params.giMaxDist;
    renderer.giThickness = params.giThickness;
    // G40 comic look
    renderer.comicLevels = params.comicLevels;
    renderer.comicEdgeStrength = params.comicEdgeStrength;
    renderer.comicEdgeThreshold = params.comicEdgeThreshold;
    renderer.comicSaturation = params.comicSaturation;
    renderer.comicInkColor = params.comicInkColor;
    // (width() > 0: the renderer was create()d, so a GL context is current and the
    //  cube map can be allocated)
    if (enabled(render::Effect::PointShadows) && !renderer.pointShadowEnabled() && renderer.width() > 0)
        renderer.enablePointShadow(-1, 1024); // first point light of the frame, cube map 1024^2
}

} // namespace fuhglgraphics::scene
