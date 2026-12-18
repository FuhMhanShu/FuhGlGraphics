#pragma once

/// @file effects.hpp
/// @brief G3 effect registry + capability mapping (F39/F40-style): which features of
/// fuhglgraphics::render::DeferredRenderer the current GPU can run, plus a uniform
/// on/off API. The mapping effectSupported() is a pure function of the GL version,
/// so it is unit-testable without a GL context.

#include <fuhgl/gl/info.hpp>
#include <fuhgl/gl/loader.hpp>
#include <fuhgl/math/func.hpp>
#include <fuhgl/math/vec.hpp>

#include <cstdio>
#include <string>

namespace fuhglgraphics::render {

/// @brief Toggleable features owned by the G3 deferred renderer.
enum class Effect {
    Taa = 0,    ///< temporal anti-aliasing: Halton subpixel jitter + motion-vector history blend
    Upscale,    ///< FSR1-style EASU+RCAS upscaling when renderScale < 1
    Tonemap,    ///< ACES tonemap + gamma in the final pass (off = raw clamped HDR)
    Msaa,       ///< multisampled G-buffer + resolve (create() parameter, not runtime-toggleable)
    Shadows,    ///< single depth shadow map (FuhGLCore ShadowMap on the F45 shadow kit, F15/F46)
    CsmShadows, ///< cascaded shadow maps (FuhGLCore CascadeShadowMap on the F45 shadow kit, F30/F46)
    Ibl,        ///< image-based lighting from SceneView::env (F29)
    PointShadows,   ///< cube depth map for one point light (FuhGLCore CubeShadowMap, F46 shadow kit)
    ContactShadows, ///< screen-space raymarched contact shadows on the shadow light (F46)
    Particles,      ///< G5 particle systems (compute on GL >= 4.3, CPU fallback below)
    LightProbes,    ///< G7 SH-irradiance light-probe grid (diffuse indirect light, 3D textures)
    Decals,         ///< G8 deferred decals projected into the G-buffer (material-ID gated)
    Dof,            ///< G10 depth of field with a hexagonal bokeh kernel (post pass after upscale)
    DebugHud,       ///< G10 mini debug HUD (fps, frame time, effect toggles) on FuhGLCore TextRenderer
    Water,          ///< G13 water surface: Gerstner waves + planar reflection + foam pass
    GpuSkinning,    ///< G14 GPU skinning: matrix-palette SSBO in the G-buffer pass (GL >= 4.3, CPU fallback below)
    Ssao,           ///< G15 screen-space ambient occlusion from the G-buffer (pass before lighting)
    Ssr,            ///< G16 screen-space reflections: raymarch vs the G-buffer depth (post pass after lighting)
    Bloom,          ///< G17 bloom: bright-pass (adjustable threshold) + blur + add in the HDR chain before TAA
    VolumetricFog,  ///< G21 volumetric fog/clouds: raymarched 3D-noise volume with height falloff + HG phase (post pass after particles, before bloom)
    Wetness,        ///< G22 wetness/rain on PBR: lighting-pass roughness/albedo modulation + puddle mask + SSR boost
    LensFlare,      ///< G30 lens flare around the sun: glow + inverted ghosts + diffraction streak (post pass after bloom)
    Anamorphic,     ///< G30 anamorphic streaks: wide horizontal blur of the HDR bright-pass (same post pass, own toggle)
    Hbao,           ///< G31 horizon-based ambient occlusion from the G-buffer (pass before lighting, preferred over G15 SSAO)
    ChromaticAberration, ///< G32 chromatic aberration: radial RGB channel split from the frame center (post pass after upscale)
    Subsurface,     ///< G33 subsurface scattering: wrap diffuse + backlit translucency for thin materials (lighting pass, G-buffer pbr.a)
    Gi,             ///< G34 screen-space global illumination: cone march against the lit HDR buffer (post pass after lighting)
    Weathering,     ///< G31 building weathering in the lighting pass: moss/lichen on north+up faces (humidity), soil-colored splash stain in the lowest ~2 m, vertical rain streaks on walls (material-ID gated)
    Sky,            ///< G38 weather sky: procedural sky (gradient + sun disc + wind-scrolled fBm cloud layer) replaces the sky cubemap/gradient for background pixels, driven by the weather uniform block
    Lightning,      ///< G38 thunderstorm: lightning flash — sky-flash uniform + a temporary point light at the bolt for 1-2 frames (seeded schedule in weather::WeatherSystem)
    ComicLook,      ///< G40 comic/cel look: final post pass after tonemap (posterized colors + Sobel ink edges from the G-buffer); also gates the custom-post-pass chain
    Glass,          ///< G45 glass: forward pass over the lit HDR image — dielectric Fresnel, dispersive refraction (Cauchy/Abbe), Beer-Lambert absorption, frosted blur (DeferredRenderer::setGlass)
    Fire,           ///< G44 volumetric fire: raymarched blackbody emission of a turbulent temperature field + soot absorption (DeferredRenderer::setFires)
    HeatHaze,       ///< G44 heat haze: refraction by the turbulent hot plume above each fire (Gladstone-Dale n(T), physically scaled deflection)
    AutoExposure,   ///< P1 eye adaptation: 1x1 feedback pass meters the frame after TAA, tonemap scales the exposure (DeferredRenderer::autoExposure)
    Vignette,       ///< P1 lens vignette: corner darkening in the tonemap pass (DeferredRenderer::cameraLook.vignette)
    FilmGrain,      ///< P1 film grain: mid-tone weighted noise in display space (DeferredRenderer::cameraLook.grain)
    TerrainLayers,  ///< P2 terrain material layers: grass/dirt/rock/mud by slope, height, moisture + height blend + detail normal (lighting pass, DeferredRenderer::terrainLayers)
    SurfaceWear,    ///< P2 material weathering: edge wear, cavity grime, moss, dust on a material-ID mask (lighting pass, DeferredRenderer::surfaceWear)
    Atmosphere,     ///< P3 physical atmosphere: Rayleigh/Mie/ozone sky, aerial perspective, sun-light tint, sky ambient (lighting pass, DeferredRenderer::atmosphere)
    CloudShadows,   ///< P3 cloud shadows: the volumetric cloud layer of Effect::Sky attenuates the sun light (lighting pass, DeferredRenderer::cloudShadows)
    VegetationWind, ///< P4 vegetation wind: vertex bending of batches with InstanceBatch::wind > 0 and of masked materials (G-buffer pass, DeferredRenderer::vegetationWind)
    Impostors,      ///< P4 impostors: far instances of batches with an impostor drawn as baked camera-facing quads (G-buffer pass, DeferredRenderer::impostors)
    OcclusionCulling, ///< P5 Hi-Z occlusion culling of instance batches on the GPU path (G-buffer pass; needs GL 4.3, no MSAA)
    ShadowCulling,  ///< P5 shadow caster culling: batch instances whose shadow cannot reach the view are skipped in directional shadow passes
    HairShading,    ///< P6 strand hair: tagged hair ribbons split into fibres + Marschner R/TT/TRT shading (G-buffer + lighting, DeferredRenderer::hairShading)
    ClothShading,   ///< P6 cloth: weave normal + sheen/wrap fabric shading for garments and masked materials (G-buffer + lighting, DeferredRenderer::clothShading)
    VoxelGi,        ///< P7 dynamic GI: voxel cone tracing around the camera (bounce light + ambient occlusion; needs GL 4.3, DeferredRenderer::voxelGi)
    ScanMaterials,  ///< P8 photogrammetry materials: ORM map + close-range triplanar detail normal/albedo for materials registered with DeferredRenderer::setScanMaterial (G-buffer pass)
};

/// @brief Number of Effect values.
constexpr int kEffectCount = 49;

/// @brief Human-readable name of an Effect (for logs/warnings).
inline const char* effectName(Effect e) {
    switch (e) {
        case Effect::Taa: return "TAA";
        case Effect::Upscale: return "upscaling";
        case Effect::Tonemap: return "tonemap";
        case Effect::Msaa: return "MSAA";
        case Effect::Shadows: return "shadows";
        case Effect::CsmShadows: return "CSM shadows";
        case Effect::Ibl: return "IBL";
        case Effect::PointShadows: return "point shadows";
        case Effect::ContactShadows: return "contact shadows";
        case Effect::Particles: return "particles";
        case Effect::LightProbes: return "light probes";
        case Effect::Decals: return "decals";
        case Effect::Dof: return "DoF";
        case Effect::DebugHud: return "debug HUD";
        case Effect::Water: return "water";
        case Effect::GpuSkinning: return "GPU skinning";
        case Effect::Ssao: return "SSAO";
        case Effect::Ssr: return "SSR";
        case Effect::Bloom: return "bloom";
        case Effect::VolumetricFog: return "volumetric fog";
        case Effect::Wetness: return "wetness";
        case Effect::LensFlare: return "lens flare";
        case Effect::Anamorphic: return "anamorphic streaks";
        case Effect::Hbao: return "HBAO";
        case Effect::ChromaticAberration: return "chromatic aberration";
        case Effect::Subsurface: return "subsurface scattering";
        case Effect::Gi: return "GI";
        case Effect::Weathering: return "weathering";
        case Effect::Sky: return "sky";
        case Effect::Lightning: return "lightning";
        case Effect::ComicLook: return "comic look";
        case Effect::Glass: return "glass";
        case Effect::Fire: return "fire";
        case Effect::HeatHaze: return "heat haze";
        case Effect::AutoExposure: return "auto exposure";
        case Effect::Vignette: return "vignette";
        case Effect::FilmGrain: return "film grain";
        case Effect::TerrainLayers: return "terrain layers";
        case Effect::SurfaceWear: return "surface wear";
        case Effect::Atmosphere: return "atmosphere";
        case Effect::CloudShadows: return "cloud shadows";
        case Effect::VegetationWind: return "vegetation wind";
        case Effect::Impostors: return "impostors";
        case Effect::OcclusionCulling: return "occlusion culling";
        case Effect::ShadowCulling: return "shadow culling";
        case Effect::HairShading: return "hair shading";
        case Effect::ClothShading: return "cloth shading";
        case Effect::VoxelGi: return "voxel GI";
        case Effect::ScanMaterials: return "scan materials";
    }
    return "unknown";
}

/// @brief Inverse of effectName() (for config files / scene serialization). False when unknown.
inline bool effectFromName(const std::string& name, Effect& out) {
    for (int i = 0; i < kEffectCount; ++i) {
        const Effect e = static_cast<Effect>(i);
        if (name == effectName(e)) {
            out = e;
            return true;
        }
    }
    return false;
}

/// @brief Pure capability mapping (F39): can a GPU with the given GL version run the effect?
/// All G3 shaders are GLSL 330 and multisample textures are core since GL 3.2, so every
/// effect needs GL >= 3.3. Kept as a pure function so unit tests need no GL context.
inline bool effectSupported(Effect e, int glMajor, int glMinor) {
    // G14: the matrix-palette SSBO path of the G-buffer pass needs GL >= 4.3
    // (below that the renderer falls back to CPU skinning, G6)
    // P5: Hi-Z occlusion culling runs in compute shaders (GL >= 4.3)
    // P7: voxel GI voxelizes with image stores and injects light in compute (GL >= 4.3)
    if (e == Effect::GpuSkinning || e == Effect::OcclusionCulling || e == Effect::VoxelGi)
        return glMajor > 4 || (glMajor == 4 && glMinor >= 3);
    return glMajor > 3 || (glMajor == 3 && glMinor >= 3);
}

/// @brief W3b: the desktop-GL level the effect mapping uses for an API. Desktop GL is taken as
/// is; GLES 3.0+ / WebGL 2 count as GL 3.3 (FuhGLCore converts the GLSL 330 shaders to
/// GLSL ES 3.00 and gates float targets separately), so compute-based effects (GL 4.3) stay
/// off there. `gl::version()` reports 0.0 on ES and must not be used for this.
#if defined(FUHGL_GL_API_FAMILY_W2A)
inline void effectGlLevel(const fuhgl::gl::Api& api, int& glMajor, int& glMinor) {
    if (!api.es()) {
        glMajor = api.version.major;
        glMinor = api.version.minor;
        return;
    }
    const bool es30 = api.version.atLeast(3, 0);
    glMajor = es30 ? 3 : 0;
    glMinor = es30 ? 3 : 0;
}
inline void effectGlLevel(int& glMajor, int& glMinor) { effectGlLevel(fuhgl::gl::api(), glMajor, glMinor); }
#else // FuhGLCore before W2a: desktop GL only
inline void effectGlLevel(int& glMajor, int& glMinor) {
    const fuhgl::gl::Version v = fuhgl::gl::version();
    glMajor = v.major;
    glMinor = v.minor;
}
#endif

/// @brief Same mapping from a queried DeviceInfo (call with a current GL context).
inline bool effectSupported(Effect e, const fuhgl::gl::DeviceInfo& info) {
#if defined(FUHGL_GL_API_FAMILY_W2A)
    if (info.api.es()) {
        int major = 0, minor = 0;
        effectGlLevel(info.api, major, minor);
        return effectSupported(e, major, minor);
    }
#endif
    return effectSupported(e, info.version.major, info.version.minor);
}

/// @brief Prints a warning that an effect was disabled because the GPU does not
/// support it (graceful degradation, F39).
inline void warnUnsupported(const char* rendererName, Effect e, int glMajor, int glMinor) {
    std::fprintf(stderr, "%s: effect '%s' disabled — not supported by this GPU (GL %d.%d)\n",
                 rendererName, effectName(e), glMajor, glMinor);
}

/// @brief TAA subpixel jitter in NDC units for `frameIndex` at the given internal
/// resolution (Halton(2,3) sequence, centered). Pure/deterministic — unit-testable.
inline fuhgl::math::Vec2 taaJitterNdc(unsigned frameIndex, int width, int height) {
    const fuhgl::math::Vec2 h = fuhgl::math::halton(frameIndex);
    const float w = width > 0 ? static_cast<float>(width) : 1.f;
    const float hgt = height > 0 ? static_cast<float>(height) : 1.f;
    return {(h.x - 0.5f) * 2.f / w, (h.y - 0.5f) * 2.f / hgt};
}

} // namespace fuhglgraphics::render
