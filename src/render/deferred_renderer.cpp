#include "fuhglgraphics/render/deferred_renderer.hpp"
#include "fuhglgraphics/render/sky.hpp"
#include "fuhglgraphics/render/gpu_culling.hpp"
#include "fuhglgraphics/gpu/gpu_resources.hpp"
#include "fuhglgraphics/gpu/sim_fields.hpp"
#include "fuhglgraphics/shader/shader_library.hpp"
#include "fuhglgraphics/render/material_block.hpp"

#include <fuhglgraphics/anim/gpu_skinner.hpp>
#include <fuhglgraphics/render/bloom.hpp>
#include <fuhglgraphics/render/light_clusters.hpp>
#include <fuhglgraphics/render/ssao.hpp>
#include <fuhglgraphics/render/ssr.hpp>
#include <fuhglgraphics/particles/particle_system.hpp>
#include <fuhglgraphics/probes/light_probes.hpp>
#include <fuhglgraphics/water/flow_water.hpp>
#include <fuhglgraphics/water/water_surface.hpp>
#include <fuhglgraphics/weather/weather.hpp>

#include "fuhglgraphics/shader/embedded_shaders.hpp"

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/math/frustum.hpp>
#include <fuhgl/render/lod.hpp>
#include <fuhgl/render/shadow_glsl.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
// W3b: unbind GL_TEXTURE_2D on every sampler unit the renderer uses (0..kVoxelGiUnit+1)
void releaseTextureUnits2D() {
    static int units = -1;
    if (units < 0) {
        fuhgl::gl::GLint maxUnits = 0;
        fuhgl::gl::functions().glGetIntegerv(fuhgl::gl::GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &maxUnits);
        units = maxUnits < 32 ? maxUnits : 32;
    }
    for (int unit = 0; unit < units; ++unit) {
        fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + static_cast<fuhgl::gl::GLenum>(unit));
        fuhgl::gl::functions().glBindTexture(fuhgl::gl::GL_TEXTURE_2D, 0);
    }
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0);
}

// WG1: true when the device (or the cap set by setMaxGBufferDrawBuffers) cannot bind six
// colour targets at once -> the G-buffer is drawn in two passes
bool gbufferNeedsSplit(int cap) {
    fuhgl::gl::GLint drawBuffers = 0, attachments = 0;
    fuhgl::gl::functions().glGetIntegerv(fuhgl::gl::GL_MAX_DRAW_BUFFERS, &drawBuffers);
    fuhgl::gl::functions().glGetIntegerv(fuhgl::gl::GL_MAX_COLOR_ATTACHMENTS, &attachments);
    return fuhglgraphics::render::gBufferPassesFor(drawBuffers, attachments, cap) == 2;
}

bool isGles() {
#if defined(FUHGL_GL_API_FAMILY_W2A)
    return fuhgl::gl::api().es();
#else
    return false;
#endif
}

// WG1: RGBA16F / RG16F colour targets — core on desktop GL 3.0+, an extension on GLES 3.0 /
// WebGL 2 (EXT_color_buffer_float; Emscripten enables it when the browser offers it)
bool floatTargetsRenderable() {
#if defined(FUHGL_GL_API_FAMILY_W2A)
    if (!fuhgl::gl::api().es()) return true;
    return fuhgl::gl::hasExtension("GL_EXT_color_buffer_float") ||
           fuhgl::gl::hasExtension("EXT_color_buffer_float");
#else
    return true; // older FuhGLCore: desktop GL only
#endif
}
} // namespace

namespace fuhglgraphics::render {
namespace {
/// rendering 2.0: G-buffer normals as GL_RGB10_A2 (10 bit per axis; RGBA8 banded smooth highlights)
constexpr fuhgl::gl::GLenum kNormalFormat = 0x8059;

void makeTarget(fuhgl::Texture& tex, fuhgl::gl::GLenum internal, int w, int h, int msaa) {
    if (msaa > 0) {
        tex = fuhgl::Texture(fuhgl::Texture::Target::Tex2DMultisample);
        tex.bind();
        tex.storageMultisample2D(msaa, internal, w, h);
    } else {
        tex = fuhgl::Texture(fuhgl::Texture::Target::Tex2D);
        tex.bind();
        tex.texStorage2D(1, internal, w, h);
        tex.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_NEAREST);
        tex.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_NEAREST);
        tex.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
        tex.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
    }
}

// B1: the renderer's GLSL, registered under virtual names in the shader library. The
// sources are the files under shaders/ (embedded at build time, cmake/EmbedShaders.cmake) plus
// FuhGLCore's shadow kit; ShaderLibrary::exportSources() writes them as files,
// setSourceDirectory() makes edited files override them (hot reload via
// DeferredRenderer::reloadShadersIfChanged).
/// Samplers one fragment shader may use. FUHGLGRAPHICS_MAX_SAMPLERS lowers the driver's value, to test the
/// macOS path (16) elsewhere.
int fragmentSamplers() {
    fuhgl::gl::GLint units = 16;
    fuhgl::gl::functions().glGetIntegerv(fuhgl::gl::GL_MAX_TEXTURE_IMAGE_UNITS, &units);
    if (const char* text = std::getenv("FUHGLGRAPHICS_MAX_SAMPLERS")) units = std::min(int(units), std::max(16, std::atoi(text)));
    return int(units);
}
/// The full lighting shader needs 31; below that it is built with FEW_SAMPLERS (16).
bool fewSamplers() { return fragmentSamplers() < 31; }

/// Samplers a linked program uses, all stages together.
int activeSamplers(unsigned program) {
    auto& f = fuhgl::gl::functions();
    constexpr fuhgl::gl::GLenum activeUniforms = 0x8B86;
    fuhgl::gl::GLint count = 0;
    f.glGetProgramiv(program, activeUniforms, &count);
    int samplers = 0;
    for (fuhgl::gl::GLint i = 0; i < count; ++i) {
        char name[128];
        fuhgl::gl::GLint size = 0;
        fuhgl::gl::GLenum type = 0;
        f.glGetActiveUniform(program, fuhgl::gl::GLuint(i), sizeof name, nullptr, &size, &type, name);
        const bool sampler = (type >= 0x8B5D && type <= 0x8B64) || type == 0x8DC1 || type == 0x8DC4 || type == 0x8DC5 ||
                             (type >= 0x8DC9 && type <= 0x8DD7) || (type >= 0x9108 && type <= 0x910D);
        if (sampler) samplers += size;
    }
    return samplers;
}

void registerDeferredShaderSources(fuhglgraphics::shader::ShaderLibrary& lib) {
    std::size_t count = 0;
    const fuhglgraphics::shader::EmbeddedShader* embedded = fuhglgraphics::shader::embeddedShaders(&count);
    for (std::size_t i = 0; i < count; ++i)
        lib.addSource(embedded[i].name, std::string(embedded[i].text, embedded[i].size));
    lib.addSource("fuhgl/shadow_kit_funcs.glsl", fuhgl::render::kSkFuncs);
    lib.addSource("material/block.glsl", kMaterialBlockGlsl); // B2 MaterialBlock + uniform aliases
    // composed programs (formerly C++ string concatenation)
    lib.addSource("deferred/lighting.frag",
                  "#include \"lighting/head.glsl\"\n"
                  "#include \"lighting/shadow_kit.glsl\"\n"
                  "#include \"fuhgl/shadow_kit_funcs.glsl\"\n"
                  "#include \"lighting/probes.glsl\"\n"
                  "#include \"lighting/ssao.glsl\"\n"
                  "#include \"lighting/wetness.glsl\"\n"
                  "#include \"lighting/weathering.glsl\"\n"
                  "#include \"lighting/surface_layers.glsl\"\n"
                  "#include \"lighting/bridge_waterline.glsl\"\n"
                  "#include \"lighting/atmosphere.glsl\"\n"
                  "#include \"lighting/sky.glsl\"\n" // before pbr: cloud shadows in the light loop
                  "#include \"lighting/hair_cloth.glsl\"\n" // P6: hair / cloth models used by pbr
                  "#include \"lighting/voxel_gi.glsl\"\n"   // P7: voxel cone tracing used by pbr
                  "#include \"lighting/pbr.glsl\"\n"
                  "#include \"lighting/main.glsl\"\n");
    // SSR: the wetness block goes right after #version (it was inserted after line 1)
    lib.addSource("deferred/ssr.frag", "#version 330 core\n"
                                       "#include \"lighting/wetness.glsl\"\n"
                                       "#include \"ssr_body.frag\"\n");
}

} // namespace

struct DeferredRenderer::Impl {
    fuhgl::Framebuffer gbuffer, resolve, output;
    RibbonRenderer ribbons; // one context-owned upload buffer for the G5 HDR pass
    bool ribbonCreateAttempted = false;
    fuhgl::Framebuffer gbufferB;   ///< WG1 split fallback: motion + material ID (second geometry pass)
    bool gbufferSplit = false;     ///< the programs below were built with GBUFFER_SPLIT
    // Decals read copies of albedo/normal/depth while writing albedo/normal.
    // Allocate once on the first actual decal draw for this Impl, regardless
    // of GL dialect or MSAA. Never sample attachments of the draw FBO.
    bool decalCopyAttempted = false;
    bool decalCopy = false;
    fuhgl::Framebuffer decalFbo, decalCopyFbo;
    fuhgl::Texture decalSrcAlbedo{fuhgl::Texture::Target::Tex2D}, decalSrcNormal{fuhgl::Texture::Target::Tex2D},
        decalSrcDepth{fuhgl::Texture::Target::Tex2D};
    fuhgl::Renderbuffer depthMsaa;
    fuhgl::Texture texAlbedo{fuhgl::Texture::Target::Tex2D}, texNormal{fuhgl::Texture::Target::Tex2D},
        texPbr{fuhgl::Texture::Target::Tex2D}, texEmissive{fuhgl::Texture::Target::Tex2D},
        texMotion{fuhgl::Texture::Target::Tex2D}, texMatId{fuhgl::Texture::Target::Tex2D},
        texDepth{fuhgl::Texture::Target::Tex2D};
    fuhgl::Texture rAlbedo{fuhgl::Texture::Target::Tex2D}, rNormal{fuhgl::Texture::Target::Tex2D},
        rPbr{fuhgl::Texture::Target::Tex2D}, rEmissive{fuhgl::Texture::Target::Tex2D},
        rMotion{fuhgl::Texture::Target::Tex2D}, rMatId{fuhgl::Texture::Target::Tex2D};
    fuhgl::Texture texOutput{fuhgl::Texture::Target::Tex2D};

    fuhgl::render::Material impostorMat; // P4
    bool impostorProgramReady = false;
    HiZPyramid hiz; // P5 occlusion culling (built lazily for the internal size)
    VoxelGi vxgi;   // P7 voxel GI (created lazily when Effect::VoxelGi is on)
    std::uint64_t vxFrame = 0;
    VoxelGrid vxGrid;
    fuhgl::render::Material gbufferMat, gbufferSkinMat, lightingMat, ssaoMat, hbaoMat, ssrMat, bloomMat, flareMat, volumetricMat, taaMat, upscaleMat, dofMat, tonemapMat, exposureMat, copyMat, decalMat, giMat, caMat, comicMat;
    fuhgl::render::Material glassMat, fireMat, hazeMat; // G44/G45
    fuhgl::math::Vec3 bbColor[32]; // G44 blackbody LUT (500 K .. 2600 K), luminance-normalized
    float bbLum[32] = {};          // relative luminance, 1 at 1500 K
    std::vector<fuhgl::math::Vec3> ssaoKernel; ///< G15: generated once per createInternal
    struct GbufferVariant {
        fuhgl::render::Material mat;
        std::uint8_t state = 0; ///< 0 = not tried, 1 = ready, 2 = failed (falls back to the generic program)
    };
    GbufferVariant gbufferVariants[16]; ///< material permutations, index = feature mask
    bool skinProgramReady = false; ///< G14: the GLSL 430 skinning G-buffer program (GL >= 4.3)
    // B1: which library/generation the programs were built from (reused across createInternal)
    const fuhglgraphics::shader::ShaderLibrary* programLib = nullptr;
    std::uint64_t programGeneration = 0;
    bool programsBuilt = false;
    fuhgl::render::Mesh decalBox; ///< G8: unit box for the decal projection pass
    // G13 water: planar-reflection target + cheap forward materials + the water surface pass
    fuhgl::Framebuffer reflFbo;
    fuhgl::Texture reflColor{fuhgl::Texture::Target::Tex2D};
    fuhgl::Texture reflDepth{fuhgl::Texture::Target::Tex2D};
    int reflW = 0, reflH = 0;
    fuhgl::render::Material reflSkyMat, reflMat, waterMat;
    fuhgl::render::Material flowWaterMat; // Water 2.0 rivers / waterfalls
    fuhgl::UniformBuffer lightsUbo;
    fuhgl::VertexArray fsVao;
    fuhgl::render::RenderGraph post;
    fuhgl::render::ShadowMap shadowMap;
    fuhgl::render::CascadeShadowMap csm;
    fuhgl::Texture dummyShadowTex{fuhgl::Texture::Target::Tex2D};
    fuhgl::Texture dummyShadowArrayTex{fuhgl::Texture::Target::Tex2DArray};
    fuhgl::Texture dummyCube{fuhgl::Texture::Target::Cube};
    fuhgl::Texture dummy2D{fuhgl::Texture::Target::Tex2D};
    // F46 shadow-kit dummies (keep the lighting pass complete when a sampler is unused)
    fuhgl::Texture dummyMomentsTex{fuhgl::Texture::Target::Tex2D};        // RGBA32F 2D (unit 11)
    fuhgl::Texture dummyMomentsArrayTex{fuhgl::Texture::Target::Tex2DArray}; // RGBA32F array (unit 12)
    fuhgl::Texture dummyShadowCubeTex{fuhgl::Texture::Target::Cube};       // depth cube (unit 13)
    fuhgl::Texture dummyCubeMomentsTex{fuhgl::Texture::Target::Cube};      // RGBA32F cube (unit 14)
    fuhgl::Texture dummy3D{fuhgl::Texture::Target::Tex3D};                 // G7 probe dummy (units 17..23)
    // P4 clustered lighting (units 26..28): packed light data / cluster table / index list
    render::LightClusters clusters;
    fuhgl::Texture clLights{fuhgl::Texture::Target::Tex2D}, clTable{fuhgl::Texture::Target::Tex2D},
        clIndex{fuhgl::Texture::Target::Tex2D};
    bool clCreated = false;
    std::vector<float> clShared; ///< all three in one, see FEW_SAMPLERS
    // A4: registrations of every GPU resource owned here (removed with the Impl) + the
    // size-tracked aggregates whose memory lives in FuhGLCore objects / the graph pool
    std::vector<fuhglgraphics::gpu::TrackedResource> tracked;
    fuhglgraphics::gpu::TrackedResource trackPost, trackShadow, trackCsm, trackPointShadow, trackLampShadow, trackMaterials;
    MaterialBlockBuffer materials; ///< B2: per-frame material uniform buffer (binding 2)
};

DeferredRenderer::DeferredRenderer() : impl_(std::make_unique<Impl>()) {}
DeferredRenderer::~DeferredRenderer() = default;
DeferredRenderer::DeferredRenderer(DeferredRenderer&&) noexcept = default;
DeferredRenderer& DeferredRenderer::operator=(DeferredRenderer&&) noexcept = default;

bool DeferredRenderer::create(int width, int height, int msaaSamples) {
    width_ = width;
    height_ = height;
    requestedMsaa_ = msaaSamples > 0 ? msaaSamples : 0;
    msaa_ = requestedMsaa_;
    effectGlLevel(glMajor_, glMinor_); // W3b: WebGL 2 / GLES 3.0 count as GL 3.3
    temporal_.reset(TemporalReset::Resize);
    profiler_.create(/*useGl=*/true); // Milestone A: GPU timestamps when available
    shaderGeneration_ = shaderLib_->generation();
    return createInternal();
}

void DeferredRenderer::resize(int width, int height) {
    if (width == width_ && height == height_) return;
    width_ = width;
    height_ = height;
    temporal_.reset(TemporalReset::Resize);
    createInternal();
}

void DeferredRenderer::setRenderScale(float scale) {
    const float s = clampedRenderScale(scale);
    if (s == renderScale_ || width_ <= 0) {
        renderScale_ = s;
        return;
    }
    renderScale_ = s;
    temporal_.reset(TemporalReset::Resize);
    createInternal();
}

bool DeferredRenderer::createInternal() {
    // B1: programs do not depend on sizes — when nothing shader-related changed, take them
    // over from the previous Impl instead of rebuilding (a resize then costs no compile/load).
    // The old Impl is released before the new one is allocated (no doubled VRAM peak).
    using ImplMaterial = fuhgl::render::Material Impl::*; // every program-carrying material
    static const ImplMaterial kPrograms[] = {
        &Impl::gbufferMat, &Impl::gbufferSkinMat, &Impl::lightingMat, &Impl::ssaoMat, &Impl::hbaoMat,
        &Impl::ssrMat, &Impl::bloomMat, &Impl::flareMat, &Impl::volumetricMat, &Impl::taaMat,
        &Impl::upscaleMat, &Impl::dofMat, &Impl::tonemapMat, &Impl::exposureMat, &Impl::copyMat, &Impl::decalMat,
        &Impl::giMat, &Impl::caMat, &Impl::comicMat, &Impl::glassMat, &Impl::fireMat, &Impl::hazeMat,
        &Impl::reflSkyMat, &Impl::reflMat, &Impl::waterMat, &Impl::impostorMat, &Impl::flowWaterMat};
    constexpr std::size_t kProgramCount = sizeof(kPrograms) / sizeof(kPrograms[0]);
    std::vector<fuhgl::render::Material> keptPrograms;
    bool keptSkin = false, keptImpostor = false;
    const bool split = gbufferNeedsSplit(maxGBufferDrawBuffers_);
    if (impl_ && impl_->programsBuilt && impl_->programLib == shaderLib_ &&
        impl_->programGeneration == shaderLib_->generation() && impl_->gbufferSplit == split) {
        keptPrograms.reserve(kProgramCount);
        for (ImplMaterial m : kPrograms) keptPrograms.push_back(std::move((*impl_).*m));
        keptSkin = impl_->skinProgramReady;
        keptImpostor = impl_->impostorProgramReady;
    }
    // Ribbon geometry/programs are independent of target resolution and of
    // the G-buffer variant. Keep their context-local resources on resize.
    RibbonRenderer keptRibbons;
    if (impl_ && impl_->ribbons.isReady()) keptRibbons = std::move(impl_->ribbons);
    impl_.reset();
    impl_ = std::make_unique<Impl>();
    Impl& im = *impl_;
    im.ribbons = std::move(keptRibbons);
    im.ribbonCreateAttempted = im.ribbons.isReady();
    createError_.clear();
    // WG1: float render targets (emissive, motion, HDR chain) need EXT_color_buffer_float on
    // GLES / WebGL 2; without it every RGBA16F/RG16F framebuffer is incomplete.
    if (!floatTargetsRenderable()) {
        createError_ = "float render targets unsupported (GLES / WebGL 2 needs EXT_color_buffer_float)";
        std::fprintf(stderr, "fuhglgraphics::DeferredRenderer: %s\n", createError_.c_str());
        return false;
    }
    // WG1: fewer than six draw buffers -> two geometry passes; multisampled textures are not
    // part of that path (GLES 3.0 / WebGL 2 have none), so MSAA is off there
    gBufferSplit_ = split;
    im.gbufferSplit = split;
    // WG2a: the MSAA path renders into multisampled textures and resolves them in GLSL 330
    // (sampler2DMS); the shaders run as GLSL ES 3.00 on GLES/WebGL, which has neither
    const bool msTextures = !isGles();
    msaa_ = (split || !msTextures) ? 0 : requestedMsaa_;
    if (split && requestedMsaa_ > 0)
        std::fprintf(stderr, "fuhglgraphics::DeferredRenderer: MSAA off (G-buffer split into two passes)\n");
    else if (!msTextures && requestedMsaa_ > 0)
        std::fprintf(stderr, "fuhglgraphics::DeferredRenderer: MSAA off (no multisampled textures on GLES/WebGL 2)\n");
    internalSize(width_, height_, renderScale_, internalWidth_, internalHeight_);
    if (internalWidth_ <= 0 || internalHeight_ <= 0 || width_ <= 0 || height_ <= 0) return false;
    const int iw = internalWidth_, ih = internalHeight_;

    // --- G-buffer targets (multisampled when requested) ---
    makeTarget(im.texAlbedo, fuhgl::gl::GL_RGBA8, iw, ih, msaa_);
    makeTarget(im.texNormal, kNormalFormat, iw, ih, msaa_); // rendering 2.0: 10-bit normals
    makeTarget(im.texPbr, fuhgl::gl::GL_RGBA8, iw, ih, msaa_);
    makeTarget(im.texEmissive, fuhgl::gl::GL_RGBA16F, iw, ih, msaa_);
    makeTarget(im.texMotion, fuhgl::gl::GL_RG16F, iw, ih, msaa_);
    makeTarget(im.texMatId, fuhgl::gl::GL_RGBA8, iw, ih, msaa_);
    im.texDepth = fuhgl::Texture(fuhgl::Texture::Target::Tex2D);
    im.texDepth.bind();
    im.texDepth.texStorage2D(1, fuhgl::gl::GL_DEPTH_COMPONENT24, iw, ih);
    im.texDepth.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_NEAREST);
    im.texDepth.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_NEAREST);
    im.texDepth.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
    im.texDepth.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);

    im.gbuffer.create();
    im.gbuffer.setSize(iw, ih);
    im.gbuffer.bind();
    {
        // multisampled targets need a target-agnostic attach (glFramebufferTexture, GL 3.2):
        // glFramebufferTexture2D(GL_TEXTURE_2D, <2D-multisample>) is GL_INVALID_OPERATION and
        // left the MSAA G-buffer without colour attachments (found by the A4 GPU registry test)
        const fuhgl::Texture* colour[6] = {&im.texAlbedo, &im.texNormal, &im.texPbr,
                                           &im.texEmissive, &im.texMotion, &im.texMatId};
        const unsigned count = split ? 4u : 6u; // WG1: motion + material ID go to gbufferB
        for (unsigned i = 0; i < count; ++i) {
            if (msaa_ > 0)
                im.gbuffer.attachTexture(static_cast<fuhgl::Framebuffer::Attachment>(fuhgl::gl::GL_COLOR_ATTACHMENT0 + i),
                                         *colour[i]);
            else
                im.gbuffer.attachTexture2D(i, *colour[i]);
        }
    }
    if (msaa_ > 0) {
        im.depthMsaa.create();
        im.depthMsaa.bind();
        im.depthMsaa.storageMultisample(msaa_, fuhgl::gl::GL_DEPTH24_STENCIL8, iw, ih);
        im.gbuffer.attachRenderbuffer(fuhgl::Framebuffer::Attachment::Depth, im.depthMsaa);
    } else {
        im.gbuffer.attachTexture2D(fuhgl::Framebuffer::Attachment::Depth, im.texDepth);
    }
    if (split) {
        im.gbufferB.create();
        im.gbufferB.setSize(iw, ih);
        im.gbufferB.bind();
        im.gbufferB.attachTexture2D(0, im.texMotion);
        im.gbufferB.attachTexture2D(1, im.texMatId);
        im.gbufferB.attachTexture2D(fuhgl::Framebuffer::Attachment::Depth, im.texDepth);
        if (!im.gbufferB.isComplete()) {
            createError_ = "second G-buffer framebuffer incomplete";
            std::fprintf(stderr, "fuhglgraphics::DeferredRenderer: G-buffer B incomplete (0x%x)\n", im.gbufferB.status());
            return false;
        }
        im.gbuffer.bind();
    }
    if (!im.gbuffer.isComplete()) {
        createError_ = "G-buffer framebuffer incomplete";
        std::fprintf(stderr, "fuhglgraphics::DeferredRenderer: G-buffer incomplete (0x%x)\n", im.gbuffer.status());
        return false;
    }

    // --- G13: planar-reflection target (internal size * waterReflectionScale) ---
    im.reflW = std::max(1, static_cast<int>(static_cast<float>(iw) * waterReflectionScale));
    im.reflH = std::max(1, static_cast<int>(static_cast<float>(ih) * waterReflectionScale));
    makeTarget(im.reflColor, fuhgl::gl::GL_RGBA16F, im.reflW, im.reflH, 0);
    im.reflColor.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR);
    im.reflColor.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    im.reflDepth.bind();
    im.reflDepth.texStorage2D(1, fuhgl::gl::GL_DEPTH_COMPONENT24, im.reflW, im.reflH);
    im.reflDepth.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_NEAREST);
    im.reflDepth.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_NEAREST);
    im.reflDepth.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
    im.reflDepth.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
    im.reflFbo.create();
    im.reflFbo.setSize(im.reflW, im.reflH);
    im.reflFbo.bind();
    im.reflFbo.attachTexture2D(0, im.reflColor);
    im.reflFbo.attachTexture2D(fuhgl::Framebuffer::Attachment::Depth, im.reflDepth);
    if (!im.reflFbo.isComplete()) {
        std::fprintf(stderr, "fuhglgraphics::DeferredRenderer: reflection FBO incomplete (0x%x)\n", im.reflFbo.status());
        return false;
    }

    // --- resolve target (MSAA only) ---
    if (msaa_ > 0) {
        makeTarget(im.rAlbedo, fuhgl::gl::GL_RGBA8, iw, ih, 0);
        makeTarget(im.rNormal, kNormalFormat, iw, ih, 0);
        makeTarget(im.rPbr, fuhgl::gl::GL_RGBA8, iw, ih, 0);
        makeTarget(im.rEmissive, fuhgl::gl::GL_RGBA16F, iw, ih, 0);
        makeTarget(im.rMotion, fuhgl::gl::GL_RG16F, iw, ih, 0);
        makeTarget(im.rMatId, fuhgl::gl::GL_RGBA8, iw, ih, 0);
        im.resolve.create();
        im.resolve.setSize(iw, ih);
        im.resolve.bind();
        im.resolve.attachTexture2D(0, im.rAlbedo);
        im.resolve.attachTexture2D(1, im.rNormal);
        im.resolve.attachTexture2D(2, im.rPbr);
        im.resolve.attachTexture2D(3, im.rEmissive);
        im.resolve.attachTexture2D(4, im.rMotion);
        im.resolve.attachTexture2D(5, im.rMatId);
        im.resolve.attachTexture2D(fuhgl::Framebuffer::Attachment::Depth, im.texDepth);
        if (!im.resolve.isComplete()) {
            std::fprintf(stderr, "fuhglgraphics::DeferredRenderer: resolve FBO incomplete (0x%x)\n", im.resolve.status());
            return false;
        }
    }

    // --- LDR output target ---
    makeTarget(im.texOutput, fuhgl::gl::GL_RGBA8, width_, height_, 0);
    im.output.create();
    im.output.setSize(width_, height_);
    im.output.bind();
    im.output.attachTexture2D(0, im.texOutput);
    if (!im.output.isComplete()) {
        std::fprintf(stderr, "fuhglgraphics::DeferredRenderer: output FBO incomplete (0x%x)\n", im.output.status());
        return false;
    }
    fuhgl::Framebuffer::unbind();

    // --- shaders (B1): every program is built through the ShaderLibrary from named sources
    // (registerDeferredShaderSources) — program binaries are cached, so recreating the
    // renderer (resize, render scale, reloadShaders) only compiles what changed ---
    registerDeferredShaderSources(*shaderLib_);
    const bool reuse = keptPrograms.size() == kProgramCount;
    if (reuse) {
        for (std::size_t k = 0; k < kProgramCount; ++k) im.*kPrograms[k] = std::move(keptPrograms[k]);
        im.skinProgramReady = keptSkin;
        im.impostorProgramReady = keptImpostor;
    }
    auto build = [&](fuhgl::render::Material& mat, const char* name, const char* vs, const char* fs,
                     bool required = true, bool gbufferOut = false) {
        if (!mat.create()) return false;
        fuhglgraphics::shader::ProgramDesc d;
        d.name = name;
        d.stages.push_back({fuhglgraphics::shader::Stage::Vertex, shaderLib_->source(vs), vs});
        d.stages.push_back({fuhglgraphics::shader::Stage::Fragment, shaderLib_->source(fs), fs});
        if (split && gbufferOut) d.defines.push_back({"GBUFFER_SPLIT", ""}); // WG1
        if (fewSamplers()) d.defines.push_back({"FEW_SAMPLERS", ""});
        bool ok = shaderLib_->build(mat.program(), d);
        if (const int used = ok ? activeSamplers(mat.program().id()) : 0; used > fragmentSamplers()) {
            std::fprintf(stderr, "fuhglgraphics::DeferredRenderer: shader '%s' uses %d samplers, %d allowed\n", name, used, fragmentSamplers());
            ok = false;
        }
        if (!ok && required) std::fprintf(stderr, "fuhglgraphics::DeferredRenderer: shader '%s' failed\n", name);
        return ok;
    };
    if (!reuse) {
    if (!build(im.gbufferMat, "gbuffer", "deferred/gbuffer.vert", "deferred/gbuffer.frag", true, true)) return false;
    // G14: skinning variant of the G-buffer pass (GLSL 430 SSBO palette) on GL >= 4.3;
    // when it fails to compile the renderer silently falls back to CPU skinning (G6)
    im.skinProgramReady = false;
    if (glMajor_ > 4 || (glMajor_ == 4 && glMinor_ >= 3))
        im.skinProgramReady = build(im.gbufferSkinMat, "gbuffer skin", "deferred/gbuffer_skin.vert",
                                    "deferred/gbuffer.frag", false, true);
    // P4 impostor quads (G-buffer pass); optional — without it impostor batches draw meshes
    im.impostorProgramReady = build(im.impostorMat, "impostor", "deferred/impostor.vert", "deferred/impostor.frag", false, true);
    if (im.impostorProgramReady) im.impostorMat.program().bindUniformBlock("MaterialBlock", kMaterialBlockBinding);
    // G8 decal pass (projects into gAlbedo/gNormal between geometry and lighting)
    if (!build(im.decalMat, "decal", "deferred/decal.vert", "deferred/decal.frag")) return false;
    } // !reuse
    if (!im.decalBox.create()) return false;
    im.decalBox.setMeshData(fuhgl::render::shapes::boxData({1.f, 1.f, 1.f}, {1.f, 1.f, 1.f}));
    im.ssaoKernel = ssaoKernel(std::min(ssaoSamples > 0 ? ssaoSamples : 24, 64), 1337u);
    const struct { fuhgl::render::Material* mat; const char* name; const char* fs; } posts[] = {
        {&im.lightingMat, "lighting", "deferred/lighting.frag"}, // composed via #include (G38 wetness, F45 kit, ...)
        {&im.ssaoMat, "ssao", "deferred/ssao.frag"},
        {&im.hbaoMat, "hbao", "deferred/hbao.frag"},
        {&im.ssrMat, "ssr", "deferred/ssr.frag"}, // G38: shades the same wet roughness as lighting
        {&im.bloomMat, "bloom", "deferred/bloom.frag"},
        {&im.flareMat, "flare", "deferred/flare.frag"},
        {&im.giMat, "gi", "deferred/gi.frag"},
        {&im.caMat, "ca", "deferred/ca.frag"},
        {&im.volumetricMat, "volumetric", "deferred/volumetric.frag"},
        {&im.taaMat, "taa", "deferred/taa.frag"},
        {&im.upscaleMat, "upscale", "deferred/upscale.frag"},
        {&im.dofMat, "dof", "deferred/dof.frag"},
        {&im.tonemapMat, "tonemap", "deferred/tonemap.frag"},
        {&im.exposureMat, "exposure", "deferred/exposure.frag"}, // P1 eye adaptation
        {&im.comicMat, "comic", "deferred/comic.frag"},
        {&im.copyMat, "copy", "deferred/copy.frag"},
        {&im.fireMat, "fire", "fx/fire.frag"},
        {&im.hazeMat, "heat haze", "fx/haze.frag"},
        {&im.reflSkyMat, "reflection sky", "deferred/reflection_sky.frag"},
    };
    if (!reuse) {
        for (const auto& pp : posts)
            if (!build(*pp.mat, pp.name, "deferred/fullscreen.vert", pp.fs)) return false;
        // G13 water shaders (reflection geometry + water surface), G45 glass mesh shader
        if (!build(im.reflMat, "reflection", "deferred/reflection.vert", "deferred/reflection.frag") ||
            !build(im.waterMat, "water", "deferred/water.vert", "deferred/water.frag") ||
            !build(im.flowWaterMat, "flow water", "deferred/flow_water.vert", "deferred/flow_water.frag") ||
            !build(im.glassMat, "glass", "deferred/glass.vert", "deferred/glass.frag"))
            return false;
    }
    im.programLib = shaderLib_;
    im.programGeneration = shaderLib_->generation();
    im.programsBuilt = true;
    // B2: G-buffer programs read the material parameters from the MaterialBlock UBO
    im.gbufferMat.program().bindUniformBlock("MaterialBlock", kMaterialBlockBinding);
    if (im.skinProgramReady) im.gbufferSkinMat.program().bindUniformBlock("MaterialBlock", kMaterialBlockBinding);
    if (!im.materials.create()) return false;
    // G44 blackbody LUT (CPU Planck x CIE integration, once per create)
    for (int i = 0; i < 32; ++i) {
        const float T = 500.f + 2100.f * static_cast<float>(i) / 31.f;
        im.bbColor[i] = blackbodyRgb(T);
        im.bbLum[i] = blackbodyLuminance(T, 1500.f);
    }
    hud_.create(); // G10 HUD (best effort — the hud pass checks isCreated())
    im.lightingMat.program().bindUniformBlock("LightBlock", 0);

    if (!im.lightsUbo.create()) return false;
    im.lightsUbo.bindBase(0);
    if (!im.fsVao.create()) return false;
    im.fsVao.bind();

    // --- recreate shadow maps when they were enabled before a (re)create ---
    // (F46: VSM additionally renders RGBA32F moments into a second attachment)
    const bool moments = shadowFilter == fuhgl::render::ShadowFilter::Vsm;
    if (shadows_ && shadowSize_ > 0) impl_->shadowMap.create(shadowSize_, moments);
    if (csmEnabled_ && csmSize_ > 0) impl_->csm.create(csmSize_, csmCascades_, moments);
    if (pointShadows_ && pointShadowSize_ > 0) pointShadowMap_.create(pointShadowSize_, moments);
    if (lampShadows_ > 0) enableLampShadows(lampShadows_, lampShadowSize_);

    // --- dummy samplers keep the lighting pass complete when shadows/IBL are off ---
    im.dummyShadowTex.bind();
    im.dummyShadowTex.texStorage2D(1, fuhgl::gl::GL_DEPTH_COMPONENT24, 1, 1);
    im.dummyShadowTex.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_NEAREST);
    im.dummyShadowTex.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_NEAREST);
    im.dummyShadowArrayTex.bind();
    im.dummyShadowArrayTex.texStorage3D(1, fuhgl::gl::GL_DEPTH_COMPONENT24, 1, 1, 1);
    im.dummyShadowArrayTex.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_NEAREST);
    im.dummyShadowArrayTex.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_NEAREST);
    const fuhgl::Texture::CubeFace cubeFaces[6] = {
        fuhgl::Texture::CubeFace::PosX, fuhgl::Texture::CubeFace::NegX, fuhgl::Texture::CubeFace::PosY,
        fuhgl::Texture::CubeFace::NegY, fuhgl::Texture::CubeFace::PosZ, fuhgl::Texture::CubeFace::NegZ,
    };
    im.dummyCube.bind();
    for (int face = 0; face < 6; ++face)
        im.dummyCube.setImageCubeFace(cubeFaces[face], 0, fuhgl::gl::GL_RGBA8, 1,
                                      fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, nullptr);
    im.dummyCube.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_NEAREST);
    im.dummyCube.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_NEAREST);
    im.dummy2D.bind();
    im.dummy2D.texStorage2D(1, fuhgl::gl::GL_RG16F, 1, 1);
    im.dummy2D.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_NEAREST);
    im.dummy2D.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_NEAREST);
    // F46 shadow-kit dummies: VSM moments 2D/array (RGBA32F), point cube depth + moments
    im.dummyMomentsTex.bind();
    im.dummyMomentsTex.texStorage2D(1, fuhgl::gl::GL_RGBA32F, 1, 1);
    im.dummyMomentsTex.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR);
    im.dummyMomentsTex.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    im.dummyMomentsArrayTex.bind();
    im.dummyMomentsArrayTex.texStorage3D(1, fuhgl::gl::GL_RGBA32F, 1, 1, 1);
    im.dummyMomentsArrayTex.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR);
    im.dummyMomentsArrayTex.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    im.dummyShadowCubeTex.bind();
    for (int face = 0; face < 6; ++face)
        im.dummyShadowCubeTex.setImageCubeFace(cubeFaces[face], 0,
                                               fuhgl::gl::GL_DEPTH_COMPONENT24, 1, fuhgl::gl::GL_DEPTH_COMPONENT,
                                               fuhgl::gl::GL_UNSIGNED_INT, nullptr); // W3b: FLOAT is invalid for DEPTH24 on GLES/WebGL
    im.dummyShadowCubeTex.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_NEAREST);
    im.dummyShadowCubeTex.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_NEAREST);
    im.dummyCubeMomentsTex.bind();
    for (int face = 0; face < 6; ++face)
        im.dummyCubeMomentsTex.setImageCubeFace(cubeFaces[face], 0,
                                                fuhgl::gl::GL_RGBA32F, 1, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_FLOAT,
                                                nullptr);
    im.dummyCubeMomentsTex.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR);
    im.dummyCubeMomentsTex.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    // G7: dummy 3D texture keeps the lighting pass complete when probes are off
    im.dummy3D.bind();
    im.dummy3D.setImage3D(0, fuhgl::gl::GL_RGBA16F, 1, 1, 1, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_HALF_FLOAT, nullptr);
    im.dummy3D.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR);
    im.dummy3D.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);

    registerGpuResources();
    if (!buildPostGraph()) return false;
    refreshGpuTracking();
    return true;
}

// A4: every texture/renderbuffer created in createInternal() is registered (debug label +
// category + size) in the GPU resource registry; the registrations die with the Impl, i.e.
// exactly when the GL objects do.
void DeferredRenderer::registerGpuResources() {
    namespace gpu = fuhglgraphics::gpu;
    Impl& im = *impl_;
    gpu::GpuResourceRegistry& reg = *gpuRegistry_;
    using C = gpu::ResourceCategory;
    namespace g = fuhgl::gl;
    const int iw = internalWidth_, ih = internalHeight_;
    auto tex = [&](const fuhgl::Texture& t, const char* name, C c, g::GLenum fmt, int w, int h, int d = 1, int samples = 0) {
        im.tracked.push_back(gpu::trackTexture(reg, t, std::string("FGG.") + name, c, fmt, w, h, d, 1, samples));
    };
    tex(im.texAlbedo, "gbuffer.albedo", C::GBuffer, g::GL_RGBA8, iw, ih, 1, msaa_);
    tex(im.texNormal, "gbuffer.normal", C::GBuffer, kNormalFormat, iw, ih, 1, msaa_);
    tex(im.texPbr, "gbuffer.pbr", C::GBuffer, g::GL_RGBA8, iw, ih, 1, msaa_);
    tex(im.texEmissive, "gbuffer.emissive", C::GBuffer, g::GL_RGBA16F, iw, ih, 1, msaa_);
    tex(im.texMotion, "gbuffer.motion", C::GBuffer, g::GL_RG16F, iw, ih, 1, msaa_);
    tex(im.texMatId, "gbuffer.matid", C::GBuffer, g::GL_RGBA8, iw, ih, 1, msaa_);
    tex(im.texDepth, "gbuffer.depth", C::GBuffer, g::GL_DEPTH_COMPONENT24, iw, ih);
    if (msaa_ > 0) {
        im.tracked.push_back(gpu::trackRenderbuffer(reg, im.depthMsaa, "FGG.gbuffer.depth_msaa", C::GBuffer,
                                                    g::GL_DEPTH24_STENCIL8, iw, ih, msaa_));
        tex(im.rAlbedo, "gbuffer.resolve.albedo", C::GBuffer, g::GL_RGBA8, iw, ih);
        tex(im.rNormal, "gbuffer.resolve.normal", C::GBuffer, kNormalFormat, iw, ih);
        tex(im.rPbr, "gbuffer.resolve.pbr", C::GBuffer, g::GL_RGBA8, iw, ih);
        tex(im.rEmissive, "gbuffer.resolve.emissive", C::GBuffer, g::GL_RGBA16F, iw, ih);
        tex(im.rMotion, "gbuffer.resolve.motion", C::GBuffer, g::GL_RG16F, iw, ih);
        tex(im.rMatId, "gbuffer.resolve.matid", C::GBuffer, g::GL_RGBA8, iw, ih);
    }
    if (im.decalCopy) { // live lazy decal targets (also on registry changes)
        tex(im.decalSrcAlbedo, "gbuffer.decal_src.albedo", C::GBuffer, g::GL_RGBA8, iw, ih);
        tex(im.decalSrcNormal, "gbuffer.decal_src.normal", C::GBuffer, kNormalFormat, iw, ih);
        tex(im.decalSrcDepth, "gbuffer.decal_src.depth", C::GBuffer, g::GL_DEPTH_COMPONENT24, iw, ih);
    }
    tex(im.reflColor, "reflection.color", C::Reflection, g::GL_RGBA16F, im.reflW, im.reflH);
    tex(im.reflDepth, "reflection.depth", C::Reflection, g::GL_DEPTH_COMPONENT24, im.reflW, im.reflH);
    tex(im.texOutput, "output.ldr", C::Output, g::GL_RGBA8, width_, height_);
    tex(im.dummyShadowTex, "dummy.shadow", C::Internal, g::GL_DEPTH_COMPONENT24, 1, 1);
    tex(im.dummyShadowArrayTex, "dummy.shadow_array", C::Internal, g::GL_DEPTH_COMPONENT24, 1, 1);
    tex(im.dummyCube, "dummy.cube", C::Internal, g::GL_RGBA8, 1, 1, 6);
    tex(im.dummy2D, "dummy.2d", C::Internal, g::GL_RG16F, 1, 1);
    tex(im.dummyMomentsTex, "dummy.moments", C::Internal, g::GL_RGBA32F, 1, 1);
    tex(im.dummyMomentsArrayTex, "dummy.moments_array", C::Internal, g::GL_RGBA32F, 1, 1);
    tex(im.dummyShadowCubeTex, "dummy.shadow_cube", C::Internal, g::GL_DEPTH_COMPONENT24, 1, 1, 6);
    tex(im.dummyCubeMomentsTex, "dummy.moments_cube", C::Internal, g::GL_RGBA32F, 1, 1, 6);
    tex(im.dummy3D, "dummy.3d", C::Internal, g::GL_RGBA16F, 1, 1);
    // memory owned by FuhGLCore objects / the render-graph pool: size-tracked aggregates
    im.trackPost = gpu::trackBytes(reg, "FGG.postgraph", C::PostGraph, 0, gpu::ResourceKind::Aggregate,
                                   gpu::Lifetime::Transient);
    im.trackShadow = gpu::trackBytes(reg, "FGG.shadow.map", C::Shadow, 0);
    im.trackCsm = gpu::trackBytes(reg, "FGG.shadow.cascades", C::Shadow, 0);
    im.trackPointShadow = gpu::trackBytes(reg, "FGG.shadow.point_cube", C::Shadow, 0);
    im.trackLampShadow = gpu::trackBytes(reg, "FGG.shadow.lamps", C::Shadow, 0);
    im.trackMaterials = gpu::trackBytes(reg, "FGG.materials.ubo", C::Internal, 0, gpu::ResourceKind::Buffer,
                                        gpu::Lifetime::Transient);
}

// A4: sizes of the aggregates — called after createInternal() and once per frame (cheap:
// unchanged sizes are a no-op in the registry).
void DeferredRenderer::refreshGpuTracking() {
    if (!impl_) return;
    Impl& im = *impl_;
    namespace gpu = fuhglgraphics::gpu;
    // depth = DEPTH_COMPONENT24 (4 B/texel), VSM moments = RGBA32F (16 B/texel)
    auto shadowBytes = [](int size, int layers, bool moments) {
        return static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * static_cast<std::size_t>(layers) *
               (4u + (moments ? 16u : 0u));
    };
#ifdef FUHGL_RENDER_GRAPH_F48
    im.trackPost.setBytes(im.post.allocatedTextureBytes());
#else
    im.trackPost.setBytes(graphDecl_.ownedBytes());
#endif
    im.trackShadow.setBytes(im.shadowMap.size() > 0 ? shadowBytes(im.shadowMap.size(), 1, im.shadowMap.moments()) : 0u);
    im.trackCsm.setBytes(im.csm.cascadeCount() > 0 ? shadowBytes(im.csm.size(), im.csm.cascadeCount(), im.csm.moments()) : 0u);
    im.trackMaterials.setBytes(im.materials.capacityBytes());
    im.trackPointShadow.setBytes(pointShadowMap_.size() > 0 ? shadowBytes(pointShadowMap_.size(), 6, pointShadowMap_.moments()) : 0u);
    im.trackLampShadow.setBytes(lampShadows_ > 0 ? shadowBytes(lampShadowMap_.size(), lampShadows_ * 6, false) : 0u);
}

int DeferredRenderer::materialVariantCount() const {
    int n = 0;
    if (impl_)
        for (const Impl::GbufferVariant& v : impl_->gbufferVariants) n += v.state == 1 ? 1 : 0;
    return n;
}

void DeferredRenderer::setShaderLibrary(fuhglgraphics::shader::ShaderLibrary* library) {
    shaderLib_ = library ? library : &fuhglgraphics::shader::ShaderLibrary::shared();
}

bool DeferredRenderer::reloadShaders() {
    if (width_ <= 0) return false;
    std::unique_ptr<Impl> previous = std::move(impl_);
    const RenderGraphInfo previousDecl = graphDecl_;
    if (createInternal()) {
        temporal_.reset(TemporalReset::Resize); // new targets: no TAA history
        shaderGeneration_ = shaderLib_->generation();
        return true;
    }
    impl_ = std::move(previous); // keep rendering with the old programs
    graphDecl_ = previousDecl;
    return false;
}

bool DeferredRenderer::reloadShadersIfChanged() {
    shaderLib_->pollChanges();
    if (shaderLib_->generation() == shaderGeneration_) return false;
    const bool ok = reloadShaders();
    shaderGeneration_ = shaderLib_->generation(); // a failing edit is not retried every frame
    return ok;
}

void DeferredRenderer::setGpuRegistry(fuhglgraphics::gpu::GpuResourceRegistry* registry) {
    gpuRegistry_ = registry ? registry : &fuhglgraphics::gpu::GpuResourceRegistry::shared();
    if (impl_ && width_ > 0) { // re-register the live resources in the new registry
        impl_->tracked.clear();
        registerGpuResources();
        refreshGpuTracking();
    }
}

// G40: declares the whole post graph and compiles it: the built-in chain
// (ssao/hbao -> lighting -> gi -> ssr -> water -> particles -> volumetric -> bloom -> flare
// -> taa -> upscale -> ca -> dof -> tonemap) plus the final chain
// tonemap -> [custom post passes] -> comic -> present. Called from createInternal().
bool DeferredRenderer::buildPostGraph() {
    Impl& im = *impl_;
    const int iw = internalWidth_, ih = internalHeight_;
    // Milestone A: every declaration is recorded in graphDecl_ (introspection/visualization),
    // every pass callback runs inside a profiler scope (+ KHR_debug group) and marks itself
    // as run for postGraphInfo().
    graphDecl_ = RenderGraphInfo{};
    struct Recorder {
        DeferredRenderer& r;
        fuhgl::render::RenderGraph& g;
        void external(const std::string& name, const fuhgl::Texture* tex, int w, int h, fuhgl::gl::GLenum fmt) {
            g.addExternal(name, tex, w, h);
            r.graphDecl_.resources.push_back({name, w, h, static_cast<std::uint32_t>(fmt), true, {}});
        }
        void resource(const std::string& name, int w, int h, fuhgl::gl::GLenum fmt) {
            g.addResource(name, w, h, fmt);
            r.graphDecl_.resources.push_back({name, w, h, static_cast<std::uint32_t>(fmt), false, {}});
        }
        /// @param frame A5: frame pre-pass (reflection/shadows/gbuffer) — self-targeted (the
        /// callback binds its own FBO / shadow kit) and profiled at the top level; post-chain
        /// passes are profiled as children of one lazily opened "post" scope.
        void pass(const std::string& name, std::vector<std::string> inputs, std::vector<std::string> outputs,
                  fuhgl::render::RenderGraph::PassFn fn, bool feedback = false, bool frame = false) {
            RenderGraphInfo::Pass info;
            info.name = name;
            info.inputs = inputs;
            info.outputs = outputs;
            info.feedback = feedback;
            const std::size_t idx = r.graphDecl_.passes.size();
            r.graphDecl_.passes.push_back(std::move(info));
            DeferredRenderer* self = &r;
            g.addPass(name, std::move(inputs), std::move(outputs),
                      [self, idx, frame, fn = std::move(fn)](fuhgl::render::RenderGraph::PassContext& ctx) {
                          RenderGraphInfo::Pass& p = self->graphDecl_.passes[idx];
                          p.ranLastFrame = true;
                          ++self->profiler_.counters().passesRun;
                          if (frame) {
                              if (self->postScopeOpen_) { // defensive: a frame pass after the chain started
                                  self->profiler_.pop();
                                  self->postScopeOpen_ = false;
                              }
                          } else if (!self->postScopeOpen_) {
                              self->profiler_.push("post");
                              self->postScopeOpen_ = true;
                          }
                          ProfileScopeGuard scope(&self->profiler_, p.name.c_str());
                          fn(ctx);
                      },
                      feedback);
            if (frame) g.setPassSelfTargeted(name);
        }
    } rg{*this, im.post};

    // --- A5: frame pre-passes are real graph passes now. They are *self-targeted* (FuhGLCore
    // F50): ordered, culled (rules below) and introspected through their declared inputs/
    // outputs, while the callbacks keep binding their own targets — the reflection FBO, the
    // FuhGLCore shadow kit (raw depth-map handles, hence the declare-only "shadowMaps"
    // resource) and the MSAA + depth G-buffer. Declared first, so the stable order of
    // resolvePassOrder() runs reflection -> shadows -> gbuffer -> post chain, as render() did.
    // Per-frame inputs reach them through frame_.
#ifndef FUHGL_RENDER_GRAPH_F50
#error "FuhGLCore with F50 (RenderGraph::setPassSelfTargeted) is required for the whole-frame render graph"
#endif
    rg.pass("reflection", {}, {"refl"},
            [this](fuhgl::render::RenderGraph::PassContext&) {
                renderReflection(*frame_.scene, frame_.reflViewProj, waterClipPlane_, frame_.reflEye);
            }, false, /*frame=*/true);
    rg.pass("shadows", {}, {"shadowMaps"},
            [this](fuhgl::render::RenderGraph::PassContext&) { renderShadows(); }, false, true);
    rg.pass("gbuffer", {"shadowMaps"},
            {"gAlbedo", "gNormal", "gPbr", "gEmissive", "gMotion", "gMatId", "gDepth"},
            [this](fuhgl::render::RenderGraph::PassContext&) { renderGBufferPass(); }, false, true);
    rg.external("shadowMaps", nullptr, shadowSize_, shadowSize_, fuhgl::gl::GL_DEPTH_COMPONENT24);

    // --- post graph: lighting -> TAA -> upscale -> tonemap -> [custom] -> comic -> present ---
    const fuhgl::Texture& gAlbedo = msaa_ > 0 ? im.rAlbedo : im.texAlbedo;
    const fuhgl::Texture& gNormal = msaa_ > 0 ? im.rNormal : im.texNormal;
    const fuhgl::Texture& gPbr = msaa_ > 0 ? im.rPbr : im.texPbr;
    const fuhgl::Texture& gEmissive = msaa_ > 0 ? im.rEmissive : im.texEmissive;
    const fuhgl::Texture& gMotion = msaa_ > 0 ? im.rMotion : im.texMotion;
    rg.external("gAlbedo", &gAlbedo, iw, ih, fuhgl::gl::GL_RGBA8);
    rg.external("gNormal", &gNormal, iw, ih, fuhgl::gl::GL_RGBA8);
    rg.external("gPbr", &gPbr, iw, ih, fuhgl::gl::GL_RGBA8);
    rg.external("gEmissive", &gEmissive, iw, ih, fuhgl::gl::GL_RGBA16F);
    rg.external("gMotion", &gMotion, iw, ih, fuhgl::gl::GL_RG16F);
    rg.external("gMatId", &(msaa_ > 0 ? im.rMatId : im.texMatId), iw, ih, fuhgl::gl::GL_RGBA8);
    rg.external("gDepth", &im.texDepth, iw, ih, fuhgl::gl::GL_DEPTH_COMPONENT24);
    // A5: the planar-reflection target joins the snapshot — the "water" post pass reads it,
    // so the declared input documents (and orders) the reflection -> water dependency.
    rg.external("refl", &im.reflColor, im.reflW, im.reflH, fuhgl::gl::GL_RGBA16F);
    rg.resource("ssao", iw, ih, fuhgl::gl::GL_RG16F); // G15 AO factor in .r
    rg.resource("hbao", iw, ih, fuhgl::gl::GL_RG16F); // G31 horizon-based AO factor in .r
    rg.resource("hdr", iw, ih, fuhgl::gl::GL_RGBA16F);
    rg.resource("hdrG", iw, ih, fuhgl::gl::GL_RGBA16F); // G34: hdr + screen-space GI
    rg.resource("hdrS", iw, ih, fuhgl::gl::GL_RGBA16F); // G16: hdrG + screen-space reflections
    rg.resource("hdrW", iw, ih, fuhgl::gl::GL_RGBA16F); // hdr + G13 water
    rg.resource("hdrFw", iw, ih, fuhgl::gl::GL_RGBA16F); // hdrW + Water 2.0 rivers / waterfalls
    rg.resource("hdrP", iw, ih, fuhgl::gl::GL_RGBA16F); // hdrW + G5 particles
    rg.resource("hdrFi", iw, ih, fuhgl::gl::GL_RGBA16F); // G44: hdrP + volumetric fire
    rg.resource("hdrH", iw, ih, fuhgl::gl::GL_RGBA16F);  // G44: + heat haze
    rg.resource("hdrGl", iw, ih, fuhgl::gl::GL_RGBA16F); // G45: + glass
    rg.resource("hdrV", iw, ih, fuhgl::gl::GL_RGBA16F); // G21: hdrP + volumetric fog
    rg.resource("hdrB", iw, ih, fuhgl::gl::GL_RGBA16F); // G17: hdrV + bloom
    rg.resource("hdrF", iw, ih, fuhgl::gl::GL_RGBA16F); // G30: hdrB + lens flare/anamorphic
    rg.resource("taa", iw, ih, fuhgl::gl::GL_RGBA16F);
    rg.resource("up", width_, height_, fuhgl::gl::GL_RGBA16F);
    rg.resource("ca", width_, height_, fuhgl::gl::GL_RGBA16F);  // G32 chromatic aberration at output res
    rg.resource("dof", width_, height_, fuhgl::gl::GL_RGBA16F); // G10 DoF at output res
    rg.resource("exposure", 1, 1, fuhgl::gl::GL_RGBA16F); // P1: .r = adapted log2 avg luminance (feedback)
    rg.resource("ldr", width_, height_, fuhgl::gl::GL_RGBA16F);  // G40: tonemapped LDR at output res
    rg.resource("comic", width_, height_, fuhgl::gl::GL_RGBA16F); // G40 comic look at output res
    rg.pass("ssao", {"gNormal", "gDepth"}, {"ssao"}, // G15, runs before lighting
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawSsao(ctx); });
    rg.pass("hbao", {"gNormal", "gDepth"}, {"hbao"}, // G31, runs before lighting (next to SSAO)
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawHbao(ctx); });
    rg.pass("lighting", {"gAlbedo", "gNormal", "gPbr", "gEmissive", "gDepth", "ssao", "hbao"}, {"hdr"},
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawLighting(ctx); });
    rg.pass("gi", {"hdr", "gAlbedo", "gNormal", "gDepth"}, {"hdrG"}, // G34, after lighting
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawGi(ctx); });
    rg.pass("ssr", {"hdrG", "gNormal", "gDepth", "gPbr"}, {"hdrS"}, // G16, after GI
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawSsr(ctx); });
    rg.pass("water", {"hdrS", "gDepth", "refl"}, {"hdrW"}, // G13 water shades the SSR result
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawWater(ctx); });
    rg.pass("flowWater", {"hdrW", "gDepth"}, {"hdrFw"}, // Water 2.0: rivers + waterfalls refract the lake
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawFlowWater(ctx); });
    rg.pass("particles", {"hdrFw", "gDepth"}, {"hdrP"},
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawParticles(ctx); });
    rg.pass("fire", {"hdrP", "gDepth"}, {"hdrFi"}, // G44 volumetric flames after the particles
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawFire(ctx); });
    rg.pass("haze", {"hdrFi", "gDepth"}, {"hdrH"}, // G44 heat haze distorts everything behind the plume
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawHaze(ctx); });
    // G45 glass last among the transparents: it refracts the lit scene incl. water, particles,
    // flames and haze behind it (transparents in front of a glass item are covered by it)
    rg.pass("glass", {"hdrH", "gDepth"}, {"hdrGl"},
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawGlass(ctx); });
    rg.pass("volumetric", {"hdrGl", "gDepth"}, {"hdrV"}, // G21, after the transparents, before bloom
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawVolumetric(ctx); });
    rg.pass("bloom", {"hdrV"}, {"hdrB"}, // G17, after volumetric fog, before TAA
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawBloom(ctx); });
    rg.pass("flare", {"hdrB"}, {"hdrF"}, // G30 lens flare + anamorphic, after bloom, before TAA
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawFlare(ctx); });
    rg.pass("taa", {"hdrF", "gMotion", "taa", "gAlbedo"}, {"taa"},
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawTaa(ctx); }, /*feedback=*/true);
    rg.pass("upscale", {"taa"}, {"up"},
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawUpscale(ctx); });
    rg.pass("ca", {"up"}, {"ca"}, // G32 chromatic aberration, after upscale, before DoF
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawCa(ctx); });
    rg.pass("dof", {"ca", "gDepth"}, {"dof"},
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawDof(ctx); });
    rg.pass("exposure", {"taa", "exposure"}, {"exposure"}, // P1 eye adaptation, meters after TAA
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawExposure(ctx); }, /*feedback=*/true);
    rg.pass("tonemap", {"dof", "gDepth", "exposure"}, {"ldr"}, // G40: writes the "ldr" resource now
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawTonemap(ctx); });
    // G40: custom post passes, chained after the tonemap. The declared "@chain" input is the
    // previous pass's output (ordering edge); at runtime the wrapper re-resolves "@chain" to
    // the previous *enabled* output, so disabling a chain pass needs no rebuild.
    std::string chain = "ldr";
    for (const PostPass& cp : customPasses_) {
        const int ow = cp.atOutputSize ? width_ : iw;
        const int oh = cp.atOutputSize ? height_ : ih;
        const fuhgl::gl::GLenum fmt = cp.outputFormat ? cp.outputFormat : fuhgl::gl::GL_RGBA16F;
        rg.resource(cp.output, ow, oh, fmt);
        std::vector<std::string> inputs;
        inputs.reserve(cp.inputs.size());
        for (const std::string& in : cp.inputs) inputs.push_back(in == "@chain" ? chain : in);
        const std::string passName = cp.name;
        rg.pass(cp.name, inputs, {cp.output},
                        [this, passName](fuhgl::render::RenderGraph::PassContext& ctx) {
                            const PostPass* p = postPass(passName);
                            if (!p || !p->fn) return;
                            std::size_t idx = 0;
                            while (idx < customPasses_.size() && customPasses_[idx].name != passName) ++idx;
                            for (std::size_t u = 0; u < p->inputs.size(); ++u)
                                ctx.bindInput(static_cast<int>(u),
                                              p->inputs[u] == "@chain" ? chainInputBefore(idx) : chainSource(p->inputs[u]));
                            p->fn(ctx);
                        });
        im.post.setPassEnabled(cp.name, cp.enabled);
        chain = cp.output;
    }
    // G40: built-in comic look pass (Effect::ComicLook) after the custom passes
    rg.pass("comic", {chain, "gNormal", "gDepth", "gPbr", "gMatId"}, {"comic"},
                    [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawComic(ctx); });
    im.post.setPassEnabled("comic", comicEnabled_ && effectSupported(Effect::ComicLook));
    // G40: "present" pass — no outputs, copies the final chain end into output(). It declares
    // every chain resource as input so the order resolver runs it after all chain writers
    // (resolvePassOrder() is LIFO for independent passes, so a no-output pass needs these
    // declared edges to run last). The callback binds output() itself, like the old tonemap.
    {
        std::vector<std::string> presentInputs;
        presentInputs.push_back("ldr");
        for (const PostPass& cp : customPasses_) presentInputs.push_back(cp.output);
        presentInputs.push_back("comic");
        rg.pass("present", presentInputs, {},
                        [this](fuhgl::render::RenderGraph::PassContext& ctx) { drawPresent(ctx); });
    }
    // NOTE: the G10 HUD is NOT a graph pass — resolvePassOrder() is LIFO for independent
    // passes, so a no-output pass would run before tonemap and be overwritten. render()
    // draws it directly after post.execute() instead.
    // A2 pass routing: when a rule says "inactive" the pass is not executed; a pass-through
    // pass's output then aliases its first declared input (its off-path is an exact copy),
    // so consumers read the upstream resource directly via chainSource().
    passRules_.assign(graphDecl_.passes.size(), PassRule{});
    auto rule = [this](const char* name, std::function<bool()> active, bool passthrough) {
        for (std::size_t k = 0; k < graphDecl_.passes.size(); ++k)
            if (graphDecl_.passes[k].name == name) {
                passRules_[k].active = std::move(active);
                passRules_[k].passthrough = passthrough;
                graphDecl_.passes[k].passthrough = passthrough;
            }
    };
    rule("reflection", [this] { return curWater_ != nullptr; }, false);
    rule("shadows", [this] { return shadows_ || csmEnabled_ || pointShadows_ || lampShadows_ > 0; }, false);
    ssaoNeutral_ = hbaoNeutral_ = false; // fresh targets: write them once even when off
    rule("ssao", [this] { return effectEnabled(Effect::Ssao) || !ssaoNeutral_; }, false);
    rule("hbao", [this] { return effectEnabled(Effect::Hbao) || !hbaoNeutral_; }, false);
    rule("gi", [this] { return effectEnabled(Effect::Gi); }, true);
    rule("ssr", [this] { return effectEnabled(Effect::Ssr); }, true);
    rule("water", [this] { return curWater_ != nullptr; }, true);
    rule("flowWater", [this] { return flowWaterActive_; }, true);
    rule("particles", [this] {
        return effectEnabled(Effect::Particles) &&
               ((curParticles_ && !curParticles_->empty()) ||
                (curRibbons_ && !curRibbons_->empty()));
    }, true);
    rule("fire", [this] { return fireActive_; }, true);
    rule("haze", [this] { return hazeActive_; }, true);
    rule("glass", [this] { return glassActive_; }, true);
    rule("volumetric", [this] { return effectEnabled(Effect::VolumetricFog); }, true);
    rule("bloom", [this] { return effectEnabled(Effect::Bloom); }, true);
    rule("flare", [this] { return effectEnabled(Effect::LensFlare) || effectEnabled(Effect::Anamorphic); }, true);
    rule("taa", [this] { return effectEnabled(Effect::Taa); }, true);
    rule("upscale", [this] { return internalWidth_ != width_ || internalHeight_ != height_; }, true);
    rule("ca", [this] { return effectEnabled(Effect::ChromaticAberration); }, true);
    rule("dof", [this] { return effectEnabled(Effect::Dof); }, true);
    rule("exposure", [this] { return effectEnabled(Effect::AutoExposure); }, false); // P1 (tonemap ignores it when off)
    exposureReset_ = true; // fresh 1x1 target: no adaptation history
    rule("comic", [this] { return effectEnabled(Effect::ComicLook); }, false); // G40 (present picks the chain end)
    for (const PostPass& cp : customPasses_) { // user passes keep their own enabled flag
        const std::string n = cp.name;
        rule(n.c_str(), [this, n] { const PostPass* p = postPass(n); return p && p->enabled; }, false);
    }
#ifdef FUHGL_RENDER_GRAPH_F48
    // A3 (FuhGLCore F48): the graph knows the pass-through passes (bypass aliases, declared-read
    // validation) and shares textures between resources with disjoint lifetimes. Resources read
    // outside the graph (hdrTexture(), texSsao(), the "hbao" target) or kept across frames by
    // the AO-neutral logic stay dedicated.
    for (std::size_t k = 0; k < graphDecl_.passes.size(); ++k)
        if (passRules_[k].passthrough) im.post.setPassThrough(graphDecl_.passes[k].name);
    for (const char* n : {"hdr", "ssao", "hbao"}) im.post.setResourcePersistent(n);
    im.post.setAliasingEnabled(transientAliasing_);
#endif
    if (!im.post.compile()) {
        std::fprintf(stderr, "fuhglgraphics::DeferredRenderer: post graph compile failed\n");
        return false;
    }
    return true;
}

void DeferredRenderer::renderGBuffer(const fuhgl::render::SceneView& scene,
                                     const std::vector<std::uint32_t>* materialIds,
                                     const std::vector<const anim::GpuSkinner*>* skins,
                                     const std::vector<float>* subsurface,
                                     const std::vector<bool>* simTint) {
    Impl& im = *impl_;
    auto& f = fuhgl::gl::functions();
    fuhgl::gl::enable(fuhgl::gl::Cap::DepthTest);
    fuhgl::gl::depthFunc(fuhgl::gl::CompareFunc::Less);
    fuhgl::gl::depthMask(true);
    fuhgl::gl::enable(fuhgl::gl::Cap::CullFace);
    fuhgl::gl::cullFace(fuhgl::gl::Face::Back);
    fuhgl::gl::frontFace(true);
    fuhgl::gl::disable(fuhgl::gl::Cap::Blend);

    fuhgl::render::LightBlock block{};
    packLightBlock(scene.lights, block);
    im.lightsUbo.upload(block);
    im.lightsUbo.bindBase(0);

    // W3b: the previous frame's lighting/post passes leave G-buffer textures bound on sampler
    // units the G-buffer shaders still declare (units up to kVoxelGiUnit). WebGL drops every
    // draw while a bound texture is also attached to the target ("feedback loop"); desktop GL
    // only misbehaves when it is actually sampled. Release the 2D units first.
    releaseTextureUnits2D();
    im.gbuffer.bind();
    const fuhgl::gl::GLenum drawBufs[6] = {fuhgl::gl::GL_COLOR_ATTACHMENT0, fuhgl::gl::GL_COLOR_ATTACHMENT1,
                                            fuhgl::gl::GL_COLOR_ATTACHMENT2, fuhgl::gl::GL_COLOR_ATTACHMENT3,
                                            fuhgl::gl::GL_COLOR_ATTACHMENT4, fuhgl::gl::GL_COLOR_ATTACHMENT5};
    const int targetCount = gBufferSplit_ ? 4 : 6; // WG1: motion + material ID in pass 1
    fuhgl::gl::drawBuffers(targetCount, drawBufs);
    fuhgl::gl::viewport(0, 0, internalWidth_, internalHeight_);
    const float clearZero[4] = {0.f, 0.f, 0.f, 0.f};
    const float clearAlbedo[4] = {scene.clearColor.x, scene.clearColor.y, scene.clearColor.z, 1.f};
    fuhgl::gl::clearBufferfv(fuhgl::gl::GL_COLOR, 0, clearAlbedo);
    for (int i = 1; i < targetCount; ++i) fuhgl::gl::clearBufferfv(fuhgl::gl::GL_COLOR, i, clearZero);
    fuhgl::gl::clear(fuhgl::gl::ClearBit::Depth);

    const fuhgl::math::Mat4 viewProj =
        fuhgl::math::jitterViewProj(scene.camera->viewProj(scene.aspect), scene.jitter);
    const fuhgl::math::Mat4 prevViewProj = temporal_.prevViewProj();

    fuhgl::Program& prog = im.gbufferMat.program();
    prog.use();
    prog.setUniform("uViewProj", viewProj);
    prog.setUniform("uPrevViewProj", prevViewProj);
    prog.setUniform("uCamPos", scene.camera->eye()); // POM view ray
    prog.setUniform("uResolution", fuhgl::math::Vec2(static_cast<float>(internalWidth_),
                                                      static_cast<float>(internalHeight_)));
    auto setSpecAA = [&](fuhgl::Program& gp) {
        gp.setUniform(gp.uniformLocation("uSpecularAA"), lighting.specularAA ? 1 : 0);
        gp.setUniform("uSpecularAAVariance", lighting.specularAAVariance);
        gp.setUniform("uSpecularAAMax", lighting.specularAAMax);
        gp.setUniform(gp.uniformLocation("uSrgbAlbedo"), lighting.srgbAlbedo ? 1 : 0);
    };
    setSpecAA(prog);
    // B2: material parameters come from one uniform buffer (MaterialBlock, one slot per
    // material of this frame, uploaded once) — per item only the slot is bound and the
    // per-item uniforms are set through locations looked up once per frame. Textures are
    // re-bound only when they change between consecutive items.
    MaterialBlockBuffer& mats = im.materials;
    mats.begin();
    std::vector<int> itemSlot(scene.items.size(), 0);
    for (std::size_t i = 0; i < scene.items.size(); ++i) {
        const MaterialInstance* inst =
            materialInstances_ && i < materialInstances_->size() ? (*materialInstances_)[i] : nullptr;
        itemSlot[i] = inst ? mats.slotFor(inst, scene.items[i].material) : mats.slotFor(scene.items[i].material);
    }
    std::vector<int> batchSlot;
    if (instanceBatches_)
        for (const InstanceBatch* b : *instanceBatches_) batchSlot.push_back(b ? mats.slotFor(b->material) : 0);
    mats.upload();
    profiler_.counters().materialSlots = static_cast<std::uint32_t>(mats.slotCount());
    struct ItemLocs {
        fuhgl::gl::GLint model, instanced, materialId, sss, simTint, wind, cloth;
        fuhgl::gl::GLint scanItem, scanDetail, scanOrm, atlas;
        fuhgl::gl::GLint prevModel = -1, mover = -1, moved = -1;
    };
    // P6 hair / cloth (G-buffer side: fibres, strand tangent, weave)
    const bool hairOn = effectEnabled(Effect::HairShading);
    const bool clothOn = effectEnabled(Effect::ClothShading);
    const auto inDetailAtlas = [&](std::uint32_t id) {
        return detailAtlasMaterialId != 0 && id >= detailAtlasMaterialId && id <= std::max(detailAtlasMaterialId, detailAtlasMaterialLast);
    };
    auto itemCloth = [&](std::uint32_t materialId) {
        return clothOn && materialId < 32u && ((clothShading.materialMask >> materialId) & 1u) ? 1 : 0;
    };
    // P4 vegetation wind: per-frame state (weather-driven when a weather system is rendered)
    const bool windOn = effectEnabled(Effect::VegetationWind);
    float windSpeed = vegetationWind.speed, windAngle = vegetationWind.direction;
    if (vegetationWind.followWeather && curWeather_) {
        windSpeed = curWeather_->params().windSpeed;
        windAngle = curWeather_->params().windDirection;
    }
    const fuhgl::math::Vec2 windDir = vegetationWindDir(windAngle);
    const float windAmount = windOn ? vegetationWindAmount(windSpeed, vegetationWind.strength) : 0.f;
    auto itemWind = [&](std::uint32_t materialId) {
        return windOn && materialId < 32u && ((vegetationWind.materialMask >> materialId) & 1u) ? vegetationWind.itemBend
                                                                                                 : 0.f;
    };
    // 12d: the live sim field atlas is bound once per G-buffer program (unit 2 is free in this
    // pass: the material textures sit on units 3/4/5, shadow units are lighting-pass-only)
    const bool simBound = simFields_ && simFields_->texture() != nullptr;
    auto bindSimUniforms = [&](fuhgl::Program& p) {
        p.use();
        p.setUniform(p.uniformLocation("uSimTex"), kTextureUnitSimFields);
        p.setUniform("uSimTint", 0); // default; set per item below
        if (simBound) {
            p.setUniform("uSimGrid", simFields_->gridSize());
            p.setUniform("uSimOriginCell", fuhgl::math::Vec3(simFields_->origin().x, simFields_->origin().y,
                                                             simFields_->cellSize()));
            fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + kTextureUnitSimFields);
            f.glBindTexture(fuhgl::gl::GL_TEXTURE_2D, simFields_->texture()->id());
        }
    };
    auto locsOf = [&](fuhgl::Program& p) {
        bindSimUniforms(p);
        p.setUniform(p.uniformLocation("uMatTex"), fuhgl::render::kTextureUnitAlbedo);
        p.setUniform(p.uniformLocation("uNormalTex"), fuhgl::render::kTextureUnitNormalMap);
        p.setUniform(p.uniformLocation("uHeightTex"), fuhgl::render::kTextureUnitHeightMap);
        p.setUniform("uVegWind", fuhgl::math::Vec4(windDir.x, windDir.y, windAmount, windTime));
        p.setUniform("uVegWindPrevT", windPrevTime_);
        p.setUniform("uVegWindShape", fuhgl::math::Vec4(vegetationWind.gustScale, vegetationWind.gustSpeed,
                                                        vegetationWind.gustAmount, vegetationWind.flutter));
        p.setUniform("uVegWindBend", 0.f);
        const int pushes = windOn ? std::min(static_cast<int>(vegetationWind.pushes.size()), kMaxVegetationPushes) : 0;
        p.setUniform("uVegPushCount", pushes);
        for (int i = 0; i < pushes; ++i)
            p.setUniform(("uVegPush[" + std::to_string(i) + "]").c_str(), vegetationWind.pushes[static_cast<std::size_t>(i)]);
        p.setUniform(p.uniformLocation("uHairStrands"), hairOn ? 1 : 0);
        p.setUniform(p.uniformLocation("uHairFibers"), std::clamp(hairShading.fibers, 0, 32));
        p.setUniform(p.uniformLocation("uClothOn"), clothOn ? 1 : 0);
        p.setUniform(p.uniformLocation("uClothItem"), 0);
        p.setUniform("uClothWeave", fuhgl::math::Vec2(std::clamp(clothShading.weave, 0.f, 1.f),
                                                      std::max(clothShading.threadsPerMeter, 1.f)));
        p.setUniform("uDetailGlow", std::max(detailGlow, 0.f));
        p.setUniform(p.uniformLocation("uScanItem"), 0); // P8: per item below
        p.setUniform(p.uniformLocation("uScanOrmTex"), kTextureUnitScanOrm);
        p.setUniform(p.uniformLocation("uEmissiveTex"), fuhgl::render::kTextureUnitEmissiveMap);
        p.setUniform(p.uniformLocation("uScanDetailNormal"), kTextureUnitScanDetailNormal);
        p.setUniform(p.uniformLocation("uScanDetailAlbedo"), kTextureUnitScanDetailAlbedo);
        return ItemLocs{p.uniformLocation("uModel"), p.uniformLocation("uInstanced"), p.uniformLocation("uMaterialId"),
                        p.uniformLocation("uSss"), p.uniformLocation("uSimTint"), p.uniformLocation("uVegWindBend"),
                        p.uniformLocation("uClothItem"), p.uniformLocation("uScanItem"),
                        p.uniformLocation("uScanDetail"), p.uniformLocation("uScanOrm"), p.uniformLocation("uDetailAtlas"),
                        p.uniformLocation("uPrevModel"), p.uniformLocation("uMover"), p.uniformLocation("uMoved")};
    };
    const bool skinAvailable = im.skinProgramReady && effectEnabled(Effect::GpuSkinning);
    const ItemLocs skinLocs = skinAvailable ? locsOf(im.gbufferSkinMat.program()) : ItemLocs{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    ItemLocs plainLocs = locsOf(prog); // leaves the plain program current
    // Material permutations: per feature mask (1 albedo tex, 2 normal map, 4 height map, 8 sim tint)
    // a compile-time variant of the G-buffer program; set up once per frame on first use.
    struct PermFrame {
        ItemLocs locs{};
        bool init = false;
    };
    PermFrame permFrame[16];
    fuhgl::Program* curProg = &prog;
    auto plainFor = [&](unsigned mask, const ItemLocs*& locsOut) -> fuhgl::Program& {
        locsOut = &plainLocs;
        if (!materialPermutations) return prog;
        Impl::GbufferVariant& v = im.gbufferVariants[mask & 15u];
        if (v.state == 0) {
            v.state = 2;
            if (v.mat.create()) {
                fuhglgraphics::shader::ProgramDesc d;
                d.name = "gbuffer permutation";
                d.stages.push_back({fuhglgraphics::shader::Stage::Vertex,
                                    shaderLib_->source("deferred/gbuffer.vert"), "deferred/gbuffer.vert"});
                d.stages.push_back({fuhglgraphics::shader::Stage::Fragment,
                                    shaderLib_->source("deferred/gbuffer.frag"), "deferred/gbuffer.frag"});
                d.defines = {{"MAT_STATIC", ""},
                             {"MAT_TEX", (mask & 1u) ? "1" : "0"},
                             {"MAT_NORMAL", (mask & 2u) ? "1" : "0"},
                             {"MAT_HEIGHT", (mask & 4u) ? "1" : "0"},
                             {"MAT_SIMTINT", (mask & 8u) ? "1" : "0"}};
                if (gBufferSplit_) d.defines.push_back({"GBUFFER_SPLIT", ""}); // WG1
                if (shaderLib_->build(v.mat.program(), d)) {
                    v.mat.program().bindUniformBlock("MaterialBlock", kMaterialBlockBinding);
                    v.state = 1;
                }
            }
        }
        if (v.state != 1) return prog;
        PermFrame& pf = permFrame[mask & 15u];
        fuhgl::Program& p = v.mat.program();
        if (!pf.init) {
            p.use();
            p.setUniform("uViewProj", viewProj);
            p.setUniform("uPrevViewProj", prevViewProj);
            p.setUniform("uCamPos", scene.camera->eye());
            p.setUniform("uResolution", fuhgl::math::Vec2(static_cast<float>(internalWidth_),
                                                          static_cast<float>(internalHeight_)));
            setSpecAA(p);
            pf.locs = locsOf(p);
            pf.init = true;
            curProg = &p;
        }
        locsOut = &pf.locs;
        return p;
    };
    auto featureMask = [](const fuhgl::render::Material* m, bool simTinted) {
        unsigned mask = simTinted ? 8u : 0u;
        if (m && m->builtinShader) mask |= (m->albedoTexture ? 1u : 0u) | (m->normalMap ? 2u : 0u) | (m->heightMap ? 4u : 0u);
        return mask;
    };
    fuhgl::gl::GLuint boundTex[7] = {~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u}; // albedo, normal, height, P8 orm/detail N/detail A, emissive
    auto bindTex = [&](int k, int unit, const fuhgl::Texture* t) {
        if (!t || boundTex[k] == t->id()) return;
        fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + unit);
        f.glBindTexture(static_cast<fuhgl::gl::GLenum>(t->target()), t->id());
        boundTex[k] = t->id();
    };
    // P8 photogrammetry materials: per item ORM + triplanar detail (registry by material)
    const bool scanOn = scanMaterialsEnabled_ && !scanMaterials_.empty();
    auto applyScan = [&](fuhgl::Program& p, const ItemLocs& l, const fuhgl::render::Material* m) {
        const ScanMaterial* sm = scanOn && m && m->builtinShader ? scanMaterial(m) : nullptr;
        const int mask = sm ? scanFeatureMask(*sm) : 0;
        p.setUniform(l.scanItem, mask);
        if (!mask) return;
        p.setUniform(l.scanDetail, fuhgl::math::Vec4(std::max(sm->detailTiling, 1e-3f), sm->detailStrength,
                                                     sm->detailFadeStart, sm->detailFadeEnd));
        p.setUniform(l.scanOrm, fuhgl::math::Vec4(std::clamp(sm->aoStrength, 0.f, 1.f), sm->roughnessScale,
                                                  sm->metallicScale, sm->detailAlbedoStrength));
        bindTex(3, kTextureUnitScanOrm, sm->orm);
        bindTex(4, kTextureUnitScanDetailNormal, sm->detailNormal);
        bindTex(5, kTextureUnitScanDetailAlbedo, sm->detailAlbedo);
    };
    // Movers: where each stood in the last frame, looked up once (a split G-buffer draws the items twice).
    struct Moved { fuhgl::math::Mat4 before{}; bool known = false, moved = false; };
    std::vector<Moved> moved;
    if (movers_ && movers_->size() == scene.items.size() && effectEnabled(Effect::Taa)) {
        moved.resize(scene.items.size());
        ++moverFrame_;
        for (std::size_t i = 0; i < scene.items.size(); ++i) {
            const void* who = (*movers_)[i];
            const auto& item = scene.items[i];
            if (!who || !item.mesh) continue;
            if (item.mesh->instanceCount() > 0) { moved[i].moved = true; continue; } // merged: many places in one item
            MoverState& state = moverStates_[who];
            moved[i].known = state.mesh && state.frame + 1u == moverFrame_;
            moved[i].before = state.model;
            moved[i].moved = moved[i].known && (state.mesh != item.mesh || !std::equal(state.model.m, state.model.m + 16, item.model.m));
            state = {item.model, item.mesh, moverFrame_};
        }
        for (auto it = moverStates_.begin(); it != moverStates_.end();)
            it = it->second.frame == moverFrame_ ? std::next(it) : moverStates_.erase(it);
    } else moverStates_.clear();
    auto setItemUniforms = [&](fuhgl::Program& p, const ItemLocs& l, const fuhgl::render::DrawItem& item,
                               std::size_t i, int instanced) {
        p.setUniform(l.model, item.model);
        p.setUniform(l.instanced, instanced);
        const Moved* way = i < moved.size() ? &moved[i] : nullptr;
        p.setUniform(l.mover, way && way->known ? 1 : 0);
        p.setUniform(l.moved, way && way->moved ? 1 : 0);
        if (way && way->known) p.setUniform(l.prevModel, way->before);
        const std::uint32_t mid = materialIds && i < materialIds->size() ? (*materialIds)[i] : 0u;
        p.setUniform(l.materialId, mid);
        p.setUniform(l.wind, itemWind(mid)); // P4
        p.setUniform(l.cloth, itemCloth(mid)); // P6
        p.setUniform(l.atlas, inDetailAtlas(mid) ? detailAtlasGrid : 0);
        // G33: per-item subsurface factor -> oPbr.a (parallel array, 0 when absent / no preset)
        const bool preset = item.material && item.material->builtinShader;
        p.setUniform(l.sss, preset && subsurface && i < subsurface->size() ? (*subsurface)[i] : 0.f);
        // 12d: per-item sim-field tint opt-in (terrain)
        p.setUniform(l.simTint, simBound && simTint && i < simTint->size() && (*simTint)[i] ? 1 : 0);
        mats.bind(itemSlot[i]);
        if (preset) {
            bindTex(0, fuhgl::render::kTextureUnitAlbedo, item.material->albedoTexture);
            bindTex(1, fuhgl::render::kTextureUnitNormalMap, item.material->normalMap);
            bindTex(2, fuhgl::render::kTextureUnitHeightMap, item.material->heightMap);
            bindTex(3, kTextureUnitScanOrm, item.material->surfaceMap); // a scan material below may replace it
            bindTex(6, fuhgl::render::kTextureUnitEmissiveMap, item.material->emissiveMap);
        }
        applyScan(p, l, item.material); // P8
    };
    const fuhgl::math::Frustum itemFrustum = fuhgl::math::Frustum::fromViewProj(viewProj);
    auto drawItems = [&]() {
        for (std::size_t i = 0; i < scene.items.size(); ++i) {
            const fuhgl::render::DrawItem& item = scene.items[i];
            if (curWater_ && item.mesh == &curWater_->mesh()) continue; // G13: water leaves the G-buffer
            int lodLevel = -1;
            const fuhgl::render::Mesh* mesh =
                fuhgl::render::resolveLodMesh(item, scene.camera->eye(), scene.lodEnabled, &lodLevel);
            if (!mesh) continue;
            // Behind the camera or beside the picture: the items also hold everything that only casts shadows.
            // (own shaders may move vertices, a skin does, instances have no single sphere)
            if (cullItems && !(skins && i < skins->size() && (*skins)[i]) && mesh->instanceCount() == 0 &&
                (!item.material || item.material->builtinShader)) {
                const fuhgl::math::Vec4 ball = fuhgl::math::transformSphere(item.model, mesh->boundingSphere());
                if (!itemFrustum.containsSphere({ball.x, ball.y, ball.z}, ball.w)) continue;
            }
            if (lodLevel >= 0) scene.lastLodLevel = lodLevel;
            // G14: skinned item -> skinning program (GLSL 430 palette SSBO) when enabled+supported
            const anim::GpuSkinner* skin =
                (skins && i < skins->size()) ? (*skins)[i] : nullptr;
            if (skin && skin->isReady() && skinAvailable) {
                fuhgl::Program& sp = im.gbufferSkinMat.program();
                sp.use();
                sp.setUniform("uViewProj", viewProj);
                sp.setUniform("uPrevViewProj", prevViewProj);
                sp.setUniform("uCamPos", scene.camera->eye()); // POM view ray
                sp.setUniform("uResolution", fuhgl::math::Vec2(static_cast<float>(internalWidth_),
                                                               static_cast<float>(internalHeight_)));
                setSpecAA(sp);
                setItemUniforms(sp, skinLocs, item, i, 0);
                skin->bindPalette();
                skin->draw();
                ++profiler_.counters().drawCalls;
                ++profiler_.counters().instances;
                curProg = &sp; // the plain item below re-selects its program
                continue;
            }
            const ItemLocs* locs = nullptr;
            fuhgl::Program& pp = plainFor(
                featureMask(item.material, simBound && simTint && i < simTint->size() && (*simTint)[i]), locs);
            if (curProg != &pp) {
                pp.use();
                curProg = &pp;
            }
            setItemUniforms(pp, *locs, item, i, mesh->instanceCount() > 0 ? 1 : 0);
            mesh->draw();
            {   // Milestone A counters (triangle estimate: indexed or plain triangle lists)
                FrameCounters& c = profiler_.counters();
                const std::uint64_t inst = mesh->instanceCount() > 0 ? static_cast<std::uint64_t>(mesh->instanceCount()) : 1u;
                const std::uint64_t prims = static_cast<std::uint64_t>(mesh->indexCount() > 0 ? mesh->indexCount() : mesh->vertexCount()) / 3u;
                ++c.drawCalls;
                c.instances += static_cast<std::uint32_t>(inst);
                c.triangles += prims * inst;
            }
        }

    };
    const bool haveBatches = instanceBatches_ && !instanceBatches_->empty();
    const bool impostorsOn = effectEnabled(Effect::Impostors) && im.impostorProgramReady;
    // --- C1: instance batches — culled per frame, one (indirect) instanced draw each ---
    auto cullBatches = [&]() {
        // cull first: the GPU path dispatches a compute program (changes the current program)
        // P5: Hi-Z pyramid of the occluders drawn so far (regular items) for the GPU-path batches
        const HiZPyramid* occlusion = nullptr;
        if (occlusionCullingEnabled_ && msaa_ == 0) {
            bool anyGpu = false;
            for (const InstanceBatch* batch : *instanceBatches_)
                anyGpu = anyGpu || (batch && batch->instanceCount() > 0 && batch->path() == InstanceBatch::Path::Gpu);
            if (anyGpu && im.hiz.create(internalWidth_, internalHeight_, shaderLib_)) {
                im.hiz.build(im.texDepth);
                occlusion = &im.hiz;
            }
        }
        for (InstanceBatch* batch : *instanceBatches_)
            if (batch && batch->instanceCount() > 0) {
                batch->setImpostorsActive(impostorsOn, impostors.distanceScale); // P4
                batch->cull(viewProj, scene.camera->eye(), occlusion);
            }
    };
    auto drawBatches = [&]() {
        prog.use();
        curProg = &prog;
        const fuhgl::math::Mat4 identity{};
        for (std::size_t b = 0; b < instanceBatches_->size(); ++b) {
            InstanceBatch* batch = (*instanceBatches_)[b];
            if (!batch || batch->instanceCount() <= 0) continue;
            const ItemLocs* bl = nullptr;
            fuhgl::Program& bp = plainFor(featureMask(batch->material, false), bl);
            if (curProg != &bp) {
                bp.use();
                curProg = &bp;
            }
            bp.setUniform(bl->model, identity);
            bp.setUniform(bl->instanced, 1);
            bp.setUniform(bl->mover, 0);
            bp.setUniform(bl->moved, 0);
            bp.setUniform(bl->materialId, batch->materialId);
            const bool preset = batch->material && batch->material->builtinShader;
            bp.setUniform(bl->sss, preset ? batch->subsurface : 0.f);
            bp.setUniform(bl->simTint, 0); // 12d: batches opt out (vegetation handles burns on the CPU)
            bp.setUniform(bl->wind, windOn && batch->wind > 0.f ? batch->wind : itemWind(batch->materialId)); // P4
            bp.setUniform(bl->cloth, itemCloth(batch->materialId)); // P6
            bp.setUniform(bl->atlas, inDetailAtlas(batch->materialId) ? detailAtlasGrid : 0);
            mats.bind(batchSlot[b]);
            if (preset) {
                bindTex(0, fuhgl::render::kTextureUnitAlbedo, batch->material->albedoTexture);
                bindTex(1, fuhgl::render::kTextureUnitNormalMap, batch->material->normalMap);
                bindTex(2, fuhgl::render::kTextureUnitHeightMap, batch->material->heightMap);
                bindTex(3, kTextureUnitScanOrm, batch->material->surfaceMap);
                bindTex(6, fuhgl::render::kTextureUnitEmissiveMap, batch->material->emissiveMap);
            }
            applyScan(bp, *bl, batch->material); // P8
            batch->draw();
            FrameCounters& c = profiler_.counters();
            ++c.drawCalls;
            ++c.instanceBatches;
            c.instances += static_cast<std::uint32_t>(batch->instanceCount()); // submitted (pre-cull)
        }
        // P4: far instances of impostor batches as baked camera-facing quads
        bool impBound = false;
        for (std::size_t b = 0; impostorsOn && b < instanceBatches_->size(); ++b) {
            InstanceBatch* batch = (*instanceBatches_)[b];
            if (!batch || batch->instanceCount() <= 0 || !batch->impostorsActive()) continue;
            const Impostor* ip = batch->impostor();
            fuhgl::Program& p = im.impostorMat.program();
            if (!impBound) {
                p.use();
                curProg = &p;
                p.setUniform("uViewProj", viewProj);
                p.setUniform("uPrevViewProj", prevViewProj);
                p.setUniform("uCamPos", scene.camera->eye());
                p.setUniform("uResolution", fuhgl::math::Vec2(static_cast<float>(internalWidth_),
                                                              static_cast<float>(internalHeight_)));
                p.setUniform(p.uniformLocation("uSrgbAlbedo"), lighting.srgbAlbedo ? 1 : 0);
                p.setUniform(p.uniformLocation("uImpAlbedo"), fuhgl::render::kTextureUnitAlbedo);
                p.setUniform(p.uniformLocation("uImpNormal"), fuhgl::render::kTextureUnitNormalMap);
                fuhgl::gl::disable(fuhgl::gl::Cap::CullFace);
                impBound = true;
            }
            p.setUniform("uImpSphere", ip->sphere());
            p.setUniform(p.uniformLocation("uImpViews"), ip->views());
            p.setUniform(p.uniformLocation("uMaterialId"), batch->materialId);
            const bool preset = batch->material && batch->material->builtinShader;
            p.setUniform("uSss", preset ? batch->subsurface : 0.f);
            mats.bind(batchSlot[b]);
            ip->albedo().bind(fuhgl::gl::GL_TEXTURE0 + fuhgl::render::kTextureUnitAlbedo);
            ip->normal().bind(fuhgl::gl::GL_TEXTURE0 + fuhgl::render::kTextureUnitNormalMap);
            boundTex[0] = boundTex[1] = ~0u;
            batch->drawImpostors();
            FrameCounters& c = profiler_.counters();
            ++c.drawCalls;
        }
        if (impBound) fuhgl::gl::enable(fuhgl::gl::Cap::CullFace);
    };

    // WG1: pass 0 writes all six targets (or albedo/normal/pbr/emissive on the split fallback)
    drawItems();
    if (haveBatches) {
        cullBatches(); // once per frame: pass 1 draws the same visible set
        drawBatches();
    }
    if (gBufferSplit_) {
        // WG1 pass 1: motion + material ID into gbufferB, depth-tested against pass 0 (equal
        // geometry and shaders -> equal depth), no depth writes
        auto passUniform = [&](fuhgl::Program& p) {
            p.use();
            p.setUniform(p.uniformLocation("uGBufferPass"), 1);
        };
        passUniform(prog);
        for (Impl::GbufferVariant& v : im.gbufferVariants)
            if (v.state == 1) passUniform(v.mat.program());
        if (skinAvailable) passUniform(im.gbufferSkinMat.program());
        if (im.impostorProgramReady) passUniform(im.impostorMat.program());
        curProg = nullptr;
        im.gbufferB.bind();
        const fuhgl::gl::GLenum bufsB[2] = {fuhgl::gl::GL_COLOR_ATTACHMENT0, fuhgl::gl::GL_COLOR_ATTACHMENT1};
        fuhgl::gl::drawBuffers(2, bufsB);
        fuhgl::gl::clearBufferfv(fuhgl::gl::GL_COLOR, 0, clearZero);
        fuhgl::gl::clearBufferfv(fuhgl::gl::GL_COLOR, 1, clearZero);
        fuhgl::gl::depthFunc(fuhgl::gl::CompareFunc::LessEqual);
        fuhgl::gl::depthMask(false);
        drawItems();
        if (haveBatches) drawBatches();
        fuhgl::gl::depthMask(true);
        fuhgl::gl::depthFunc(fuhgl::gl::CompareFunc::Less);
        for (fuhgl::Program* p : {&prog, skinAvailable ? &im.gbufferSkinMat.program() : &prog,
                                  im.impostorProgramReady ? &im.impostorMat.program() : &prog}) {
            p->use();
            p->setUniform(p->uniformLocation("uGBufferPass"), 0);
        }
        for (Impl::GbufferVariant& v : im.gbufferVariants)
            if (v.state == 1) {
                v.mat.program().use();
                v.mat.program().setUniform(v.mat.program().uniformLocation("uGBufferPass"), 0);
            }
        im.gbuffer.bind();
    }

    // --- P7 voxel GI: voxelize the draw items around the camera, then light the voxels ---
    if (voxelGiEnabled_ && im.vxgi.create(voxelGi.resolution, shaderLib_, kMaterialBlockBinding)) {
        const VoxelGrid grid = voxelGridAround(voxelGi.followCamera ? scene.camera->eye() : voxelGi.center, voxelGi.extent, im.vxgi.resolution());
        const bool moved = grid.origin.x != im.vxGrid.origin.x || grid.origin.y != im.vxGrid.origin.y ||
                           grid.origin.z != im.vxGrid.origin.z || grid.voxelSize != im.vxGrid.voxelSize;
        const std::uint64_t interval = static_cast<std::uint64_t>(std::max(voxelGi.updateInterval, 1));
        if (!im.vxgi.hasRadiance() || moved || im.vxFrame % interval == 0) {
            fuhgl::Program& vp = im.vxgi.beginVoxelize(grid);
            vp.setUniform(vp.uniformLocation("uMatTex"), fuhgl::render::kTextureUnitAlbedo);
            vp.setUniform(vp.uniformLocation("uEmissiveTex"), fuhgl::render::kTextureUnitEmissiveMap);
            vp.setUniform(vp.uniformLocation("uSrgbAlbedo"), lighting.srgbAlbedo ? 1 : 0);
            const fuhgl::gl::GLint lModel = vp.uniformLocation("uModel"), lInst = vp.uniformLocation("uInstanced");
            boundTex[0] = boundTex[6] = ~0u;
            for (int axis = 0; axis < 3; ++axis) {
                im.vxgi.setAxis(axis);
                for (std::size_t i = 0; i < scene.items.size(); ++i) {
                    const fuhgl::render::DrawItem& item = scene.items[i];
                    if (curWater_ && item.mesh == &curWater_->mesh()) continue;
                    if (skins && i < skins->size() && (*skins)[i]) continue; // skinned: not voxelized
                    const fuhgl::render::Mesh* mesh = fuhgl::render::resolveLodMesh(item, scene.camera->eye(), scene.lodEnabled, nullptr);
                    if (!mesh) continue;
                    if (mesh->instanceCount() == 0 && !voxelGridTouches(grid, fuhgl::math::transformSphere(item.model, mesh->boundingSphere()))) continue;
                    vp.setUniform(lModel, item.model);
                    vp.setUniform(lInst, mesh->instanceCount() > 0 ? 1 : 0);
                    mats.bind(itemSlot[i]);
                    if (item.material && item.material->builtinShader) {
                        bindTex(0, fuhgl::render::kTextureUnitAlbedo, item.material->albedoTexture);
                        bindTex(6, fuhgl::render::kTextureUnitEmissiveMap, item.material->emissiveMap);
                    }
                    mesh->draw();
                }
            }
            im.vxgi.endVoxelize();
            im.vxGrid = grid;
        }
        ++im.vxFrame;
        VoxelGi::InjectInputs vin;
        vin.lights = &scene.lights;
        vin.cascades = scene.cascades;
        vin.shadowLight = scene.cascades ? scene.shadowLightIndex : -1;
        vin.ambient = scene.ambient;
        vin.settings = &voxelGi;
        im.vxgi.inject(vin);
        // back to the G-buffer state
        im.gbuffer.bind();
        fuhgl::gl::viewport(0, 0, internalWidth_, internalHeight_);
        fuhgl::gl::cullFace(fuhgl::gl::Face::Back);
        fuhgl::gl::frontFace(true);
        fuhgl::gl::depthFunc(fuhgl::gl::CompareFunc::Less);
    }

    // --- MSAA resolve: one blit per color attachment + one depth blit ---
    if (msaa_ > 0) {
        f.glBindFramebuffer(fuhgl::gl::GL_READ_FRAMEBUFFER, im.gbuffer.id());
        f.glBindFramebuffer(fuhgl::gl::GL_DRAW_FRAMEBUFFER, im.resolve.id());
        for (int i = 0; i < 6; ++i) {
            const fuhgl::gl::GLenum att = fuhgl::gl::GL_COLOR_ATTACHMENT0 + i;
            f.glReadBuffer(att); // applies to the bound READ framebuffer (gbuffer)
            const fuhgl::gl::GLenum dst[1] = {att};
            fuhgl::gl::drawBuffers(1, dst); // applies to the bound DRAW framebuffer (resolve)
            f.glBlitFramebuffer(0, 0, internalWidth_, internalHeight_, 0, 0, internalWidth_, internalHeight_,
                                fuhgl::gl::GL_COLOR_BUFFER_BIT, fuhgl::gl::GL_NEAREST);
        }
        f.glBlitFramebuffer(0, 0, internalWidth_, internalHeight_, 0, 0, internalWidth_, internalHeight_,
                            fuhgl::gl::GL_DEPTH_BUFFER_BIT, fuhgl::gl::GL_NEAREST);
        f.glBindFramebuffer(fuhgl::gl::GL_READ_FRAMEBUFFER, 0);
        f.glBindFramebuffer(fuhgl::gl::GL_DRAW_FRAMEBUFFER, 0);
    }

    // --- G8 decals: project into gAlbedo/gNormal (after the MSAA resolve when MSAA) ---
    if (effectEnabled(Effect::Decals) && curDecals_ && !curDecals_->empty()) drawDecals(scene);
}

// G8 decal pass: draw each decal box (depth-tested, front faces) and let the decal shader
// rewrite attachments 0 (albedo) + 1 (normal) where the G-buffer surface lies inside the
// box and matches the decal's material-ID mask. Sorted back-to-front, capped at
// kMaxDecals; with direct overwrite the nearest decal wins.
void DeferredRenderer::drawDecals(const fuhgl::render::SceneView& scene) {
    Impl& im = *impl_;
    auto& f = fuhgl::gl::functions();
    std::vector<const Decal*> sorted;
    sorted.reserve(curDecals_->size());
    for (const Decal& d : *curDecals_) sorted.push_back(&d);
    const fuhgl::math::Vec3 eye = scene.camera->eye();
    std::sort(sorted.begin(), sorted.end(), [&](const Decal* a, const Decal* b) {
        const fuhgl::math::Vec4 ca = a->world * fuhgl::math::Vec4{0.f, 0.f, 0.f, 1.f};
        const fuhgl::math::Vec4 cb = b->world * fuhgl::math::Vec4{0.f, 0.f, 0.f, 1.f};
        const fuhgl::math::Vec3 da{ca.x - eye.x, ca.y - eye.y, ca.z - eye.z};
        const fuhgl::math::Vec3 db{cb.x - eye.x, cb.y - eye.y, cb.z - eye.z};
        return fuhgl::math::lengthSq(da) > fuhgl::math::lengthSq(db); // farthest first
    });
    if (sorted.size() > static_cast<std::size_t>(kMaxDecals)) {
        static bool warned = false;
        if (!warned) {
            std::fprintf(stderr, "fuhglgraphics::DeferredRenderer: %zu decals > kMaxDecals=%d, farthest dropped\n",
                         sorted.size(), kMaxDecals);
            warned = true;
        }
        sorted.resize(static_cast<std::size_t>(kMaxDecals));
    }


    // The existing WG1 copy path is required on desktop too, including MSAA:
    // reading an attached draw texture is undefined, even if its writes are
    // disabled. A dedicated two-color draw FBO also excludes material ID.
    if (!im.decalCopyAttempted) {
        im.decalCopyAttempted = true;
        const int iw = internalWidth_, ih = internalHeight_;
        makeTarget(im.decalSrcAlbedo, fuhgl::gl::GL_RGBA8, iw, ih, 0);
        makeTarget(im.decalSrcNormal, kNormalFormat, iw, ih, 0);
        makeTarget(im.decalSrcDepth, fuhgl::gl::GL_DEPTH_COMPONENT24, iw, ih, 0);
        im.decalCopyFbo.create();
        im.decalCopyFbo.setSize(iw, ih);
        im.decalCopyFbo.bind();
        im.decalCopyFbo.attachTexture2D(0, im.decalSrcAlbedo);
        im.decalCopyFbo.attachTexture2D(1, im.decalSrcNormal);
        im.decalCopyFbo.attachTexture2D(fuhgl::Framebuffer::Attachment::Depth, im.decalSrcDepth);
        im.decalFbo.create();
        im.decalFbo.setSize(iw, ih);
        im.decalFbo.bind();
        im.decalFbo.attachTexture2D(0, msaa_ > 0 ? im.rAlbedo : im.texAlbedo);
        im.decalFbo.attachTexture2D(1, msaa_ > 0 ? im.rNormal : im.texNormal);
        im.decalFbo.attachTexture2D(fuhgl::Framebuffer::Attachment::Depth, im.texDepth);
        im.decalCopy = im.decalCopyFbo.isComplete() && im.decalFbo.isComplete();
        if (im.decalCopy) {
            namespace gpu = fuhglgraphics::gpu;
            using C = gpu::ResourceCategory;
            auto& registry = *gpuRegistry_;
            im.tracked.push_back(gpu::trackTexture(registry, im.decalSrcAlbedo, "FGG.gbuffer.decal_src.albedo", C::GBuffer, fuhgl::gl::GL_RGBA8, iw, ih, 1, 1, 0));
            im.tracked.push_back(gpu::trackTexture(registry, im.decalSrcNormal, "FGG.gbuffer.decal_src.normal", C::GBuffer, kNormalFormat, iw, ih, 1, 1, 0));
            im.tracked.push_back(gpu::trackTexture(registry, im.decalSrcDepth, "FGG.gbuffer.decal_src.depth", C::GBuffer, fuhgl::gl::GL_DEPTH_COMPONENT24, iw, ih, 1, 1, 0));
        } else {
            // No fallback to a feedback loop, and no retry until the Impl is recreated.
            std::fprintf(stderr, "fuhglgraphics::DeferredRenderer: decal copy targets incomplete, decals omitted\n");
            im.decalFbo = {};
            im.decalCopyFbo = {};
            im.decalSrcAlbedo = fuhgl::Texture(fuhgl::Texture::Target::Tex2D);
            im.decalSrcNormal = fuhgl::Texture(fuhgl::Texture::Target::Tex2D);
            im.decalSrcDepth = fuhgl::Texture(fuhgl::Texture::Target::Tex2D);
            fuhgl::Framebuffer::unbind();
        }
    }
    if (!im.decalCopy) return;

    fuhgl::Framebuffer& target = im.decalFbo;
    const fuhgl::Texture& gAlbedo = im.decalSrcAlbedo;
    const fuhgl::Texture& gNormal = im.decalSrcNormal;
    const fuhgl::Texture& gMatId = msaa_ > 0 ? im.rMatId : im.texMatId;
    const fuhgl::Texture& gDepth = im.decalSrcDepth;
    // Capture the original geometry once, preserving the existing WG1 overlap
    // rule (later marks replace earlier ones on overlapping pixels).
    const auto& source = msaa_ > 0 ? im.resolve : im.gbuffer;
    f.glBindFramebuffer(fuhgl::gl::GL_READ_FRAMEBUFFER, source.id());
    f.glBindFramebuffer(fuhgl::gl::GL_DRAW_FRAMEBUFFER, im.decalCopyFbo.id());
    for (int i = 0; i < 2; ++i) {
        const fuhgl::gl::GLenum att = fuhgl::gl::GL_COLOR_ATTACHMENT0 + static_cast<fuhgl::gl::GLenum>(i);
        f.glReadBuffer(att);
        const fuhgl::gl::GLenum dst[2] = {i == 0 ? att : fuhgl::gl::GL_NONE, i == 1 ? att : fuhgl::gl::GL_NONE};
        fuhgl::gl::drawBuffers(2, dst);
        f.glBlitFramebuffer(0, 0, internalWidth_, internalHeight_, 0, 0, internalWidth_, internalHeight_,
                            fuhgl::gl::GL_COLOR_BUFFER_BIT, fuhgl::gl::GL_NEAREST);
    }
    f.glBlitFramebuffer(0, 0, internalWidth_, internalHeight_, 0, 0, internalWidth_, internalHeight_,
                        fuhgl::gl::GL_DEPTH_BUFFER_BIT, fuhgl::gl::GL_NEAREST);
    f.glReadBuffer(fuhgl::gl::GL_COLOR_ATTACHMENT0);
    f.glBindFramebuffer(fuhgl::gl::GL_READ_FRAMEBUFFER, 0);
    f.glBindFramebuffer(fuhgl::gl::GL_DRAW_FRAMEBUFFER, 0);
    target.bind();
    const fuhgl::gl::GLenum decalBufs[2] = {fuhgl::gl::GL_COLOR_ATTACHMENT0, fuhgl::gl::GL_COLOR_ATTACHMENT1};
    fuhgl::gl::drawBuffers(2, decalBufs);
    fuhgl::gl::viewport(0, 0, internalWidth_, internalHeight_);
    fuhgl::gl::depthMask(false); // decals must not write depth
    fuhgl::gl::disable(fuhgl::gl::Cap::Blend); // the shader outputs the already-mixed color

    // G-buffer samplers for the decal shader
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + 0);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_2D, gAlbedo.id());
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + 1);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_2D, gNormal.id());
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + 5);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_2D, gDepth.id());
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + 6);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_2D, gMatId.id());

    fuhgl::Program& p = im.decalMat.program();
    p.use();
    const auto decalViewProjection = fuhgl::math::jitterViewProj(scene.camera->viewProj(scene.aspect), scene.jitter);
    p.setUniform("uViewProj", decalViewProjection);
    p.setUniform("uInvViewProj", decalViewProjection.inverse());
    p.setUniform("uResolution", fuhgl::math::Vec2(static_cast<float>(internalWidth_),
                                                  static_cast<float>(internalHeight_)));
    p.setUniform(p.uniformLocation("uGAlbedo"), 0);
    p.setUniform(p.uniformLocation("uGNormal"), 1);
    p.setUniform(p.uniformLocation("uDecalTex"), fuhgl::render::kTextureUnitAlbedo);
    p.setUniform(p.uniformLocation("uDecalNormal"), fuhgl::render::kTextureUnitNormalMap);
    p.setUniform(p.uniformLocation("uGDepth"), 5);
    p.setUniform(p.uniformLocation("uGMatId"), 6);
    for (const Decal* d : sorted) {
        p.setUniform("uDecalWorld", d->world);
        p.setUniform("uInvDecalWorld", d->world.inverse());
        p.setUniform("uHalfExtents", d->halfExtents);
        p.setUniform("uAlbedo", d->albedo);
        p.setUniform("uOpacity", d->opacity);
        p.setUniform(p.uniformLocation("uMatIdMask"), d->materialIdMask);
        p.setUniform(p.uniformLocation("uUseTex"), d->albedoTexture ? 1 : 0);
        if (d->albedoTexture) {
            fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + fuhgl::render::kTextureUnitAlbedo);
            f.glBindTexture(static_cast<fuhgl::gl::GLenum>(d->albedoTexture->target()), d->albedoTexture->id());
        }
        p.setUniform(p.uniformLocation("uUseNormalMap"), d->normalMap ? 1 : 0);
        if (d->normalMap) {
            fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + fuhgl::render::kTextureUnitNormalMap);
            f.glBindTexture(static_cast<fuhgl::gl::GLenum>(d->normalMap->target()), d->normalMap->id());
        }
        im.decalBox.draw();
    }

    // Only the dedicated two-color FBO was bound; the G-buffer draw
    // attachments are untouched. Restore depth writes for subsequent passes.
    fuhgl::gl::depthMask(true);
    fuhgl::Framebuffer::unbind();
}

// G13: planar reflection pass — sky cubemap background (seen by the mirrored camera) plus
// cheap forward shading (lambert + blinn + fog, no shadows) of all non-water items. Items
// below the water plane are clipped in the reflection vertex shader; the mirrored camera
// flips the winding, so frontFace is inverted for this pass.
void DeferredRenderer::renderReflection(const fuhgl::render::SceneView& s,
                                        const fuhgl::math::Mat4& reflViewProj,
                                        const fuhgl::math::Vec4& clipPlane,
                                        const fuhgl::math::Vec3& reflEye) {
    Impl& im = *impl_;
    auto& f = fuhgl::gl::functions();
    im.reflFbo.bind();
    const fuhgl::gl::GLenum buf[1] = {fuhgl::gl::GL_COLOR_ATTACHMENT0};
    fuhgl::gl::drawBuffers(1, buf);
    fuhgl::gl::viewport(0, 0, im.reflW, im.reflH);
    const float clear[4] = {s.fogColor.x, s.fogColor.y, s.fogColor.z, 0.f}; // alpha 0 = sky
    fuhgl::gl::clearBufferfv(fuhgl::gl::GL_COLOR, 0, clear);
    fuhgl::gl::clear(fuhgl::gl::ClearBit::Depth);
    fuhgl::gl::enable(fuhgl::gl::Cap::DepthTest);
    fuhgl::gl::depthFunc(fuhgl::gl::CompareFunc::Less);
    fuhgl::gl::depthMask(true);
    fuhgl::gl::disable(fuhgl::gl::Cap::Blend);

    // sun = first directional light (sky disk + geometry shading)
    fuhgl::math::Vec3 sunDir{0.f, 1.f, 0.f};
    fuhgl::math::Vec3 sunIrr{0.f, 0.f, 0.f};
    for (const fuhgl::render::Light& l : s.lights)
        if (l.type == fuhgl::render::LightType::Directional) {
            sunDir = -fuhgl::math::normalize(l.direction);
            sunIrr = l.color * l.intensity;
            break;
        }

    // sky cubemap + sun disk for the reflection background (unit kTextureUnitSkyCube)
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + kTextureUnitSkyCube);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_CUBE_MAP, skyCube_ ? skyCube_->id() : im.dummyCube.id());
    drawFs(im.reflSkyMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uSkyCube"), kTextureUnitSkyCube);
        const ReflSky rs = reflectionSky();
        p.setUniform(p.uniformLocation("uUseSkyCube"), rs.useCube ? 1 : 0);
        p.setUniform("uInvViewProj", reflViewProj.inverse());
        p.setUniform("uCamPos", reflEye);
        p.setUniform("uSkyTop", rs.top);
        p.setUniform("uSkyBottom", rs.bottom);
        p.setUniform("uSunDir", sunDir);
        p.setUniform("uSunColor", sunIrr * 4.f);
        p.setUniform("uSunCos", s.sunCos);
        p.setUniform("uSkyScale", rs.scale);
    });

    // scene geometry, mirrored
    fuhgl::gl::enable(fuhgl::gl::Cap::CullFace);
    fuhgl::gl::cullFace(fuhgl::gl::Face::Back);
    fuhgl::gl::frontFace(false); // mirrored camera flips the winding
    fuhgl::Program& prog = im.reflMat.program();
    prog.use();
    prog.setUniform("uViewProj", reflViewProj);
    prog.setUniform("uClipPlane", clipPlane);
    prog.setUniform("uCamPos", reflEye);
    prog.setUniform("uAmbient", s.ambient);
    prog.setUniform("uSunDir", sunDir);
    prog.setUniform("uSunIrradiance", sunIrr);
    prog.setUniform("uFogColor", s.fogColor);
    prog.setUniform("uFogDensity", s.fogDensity);
    {
        const ReflSky rsGeo = reflectionSky();
        prog.setUniform("uSkyTop", rsGeo.top);
        prog.setUniform("uSkyBottom", rsGeo.bottom);
        prog.setUniform("uSkyScale", rsGeo.scale);
    }
    for (const fuhgl::render::DrawItem& item : s.items) {
        if (curWater_ && item.mesh == &curWater_->mesh()) continue; // no water in its own reflection
        const fuhgl::render::Mesh* mesh = fuhgl::render::resolveLodMesh(item, s.camera->eye(), s.lodEnabled);
        if (!mesh) continue;
        prog.setUniform("uModel", item.model);
        const fuhgl::render::Material* preset =
            (item.material && item.material->builtinShader) ? item.material : nullptr;
        if (preset) {
            prog.setUniform("uAlbedo", preset->albedo);
            prog.setUniform(prog.uniformLocation("uUseTex"), preset->albedoTexture ? 1 : 0);
            prog.setUniform("uAlphaCutoff", preset->alphaCutoff);
            if (preset->albedoTexture) {
                fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + fuhgl::render::kTextureUnitAlbedo);
                f.glBindTexture(static_cast<fuhgl::gl::GLenum>(preset->albedoTexture->target()),
                                preset->albedoTexture->id());
                prog.setUniform(prog.uniformLocation("uMatTex"), fuhgl::render::kTextureUnitAlbedo);
            }
        } else {
            prog.setUniform("uAlbedo", fuhgl::math::Vec3{1.f, 1.f, 1.f});
            prog.setUniform(prog.uniformLocation("uUseTex"), 0);
        }
        mesh->draw();
    }
    fuhgl::gl::frontFace(true);
    fuhgl::Framebuffer::unbind();
}

// A5: body of the "shadows" graph pass — CSM (first directional light), single map or point
// cube; reads the per-frame inputs render() stored in frame_ and publishes the shadow state
// (cascades / map / light index) on the frame's SceneView copy for the G-buffer + lighting.
void DeferredRenderer::renderShadows() {
    fuhgl::render::SceneView& s = *frame_.scene;
    const fuhgl::render::SceneView* shadowView = frame_.shadowView;
    // (F45 kit: cascade VPs are texel-snapped when shadowSnapToTexels is set)
    if (csmEnabled_ && impl_->csm.cascadeCount() > 0) {
        impl_->csm.snapToTexels = shadowSnapToTexels;
        for (std::size_t i = 0; i < s.lights.size(); ++i) {
            if (s.lights[i].type == fuhgl::render::LightType::Directional) {
                if (frame_.casterChoice) renderCascades(*shadowView, s.lights[i]);
                else impl_->csm.render(*shadowView, *s.camera, s.lights[i], shadowCenter_, shadowRadius_, shadowZNear_, shadowZFar_);
                s.cascades = &impl_->csm;
                s.shadowLightIndex = static_cast<int>(i);
                s.shadowStrength = shadowStrength_;
                break;
            }
        }
    } else if (shadows_ && impl_->shadowMap.size() > 0) {
        for (std::size_t i = 0; i < s.lights.size(); ++i) {
            if (s.lights[i].type == fuhgl::render::LightType::Directional ||
                s.lights[i].type == fuhgl::render::LightType::Spot) {
                s.lightVP = fuhgl::render::lightViewProj(s.lights[i], shadowCenter_, shadowRadius_);
                impl_->shadowMap.render(*shadowView, s.lightVP);
                s.shadowMap = &impl_->shadowMap;
                s.shadowLightIndex = static_cast<int>(i);
                s.shadowStrength = shadowStrength_;
                break;
            }
        }
    }

    // --- F46: point-light cube shadow (first point light, or the requested index) ---
    if (pointShadows_ && pointShadowMap_.size() > 0) {
        for (std::size_t i = 0; i < s.lights.size(); ++i) {
            const bool match = pointShadowLightIndex_ >= 0
                                   ? static_cast<int>(i) == pointShadowLightIndex_
                                   : s.lights[i].type == fuhgl::render::LightType::Point;
            if (match && s.lights[i].type == fuhgl::render::LightType::Point) {
                pointShadowMap_.render(*shadowView, s.lights[i], pointShadowNear_, pointShadowFar_);
                activePointShadowLightIndex_ = static_cast<int>(i);
                break;
            }
        }
    }
    renderLampShadows();
    showAllPlaces();
}

const fuhgl::render::Mesh* DeferredRenderer::placesWithin(const fuhgl::render::Mesh* mesh,
                                                          const std::function<bool(const fuhgl::math::Vec4&)>& reaches,
                                                          fuhgl::math::Vec4* around) {
    const auto found = itemPlaces_ ? itemPlaces_->find(mesh) : ItemPlaces::const_iterator{};
    if (!itemPlaces_ || found == itemPlaces_->end() || found->second.empty()) return mesh; // unknown: all
    const std::vector<fuhgl::math::Mat4>& places = found->second;
    placesFound_.clear();
    fuhgl::math::Vec3 low{1e30f, 1e30f, 1e30f}, high = low * -1.f;
    for (std::size_t i = 0; i < places.size(); ++i) {
        const fuhgl::math::Vec4 ball = fuhgl::math::transformSphere(places[i], mesh->boundingSphere());
        if (!reaches(ball)) continue;
        placesFound_.push_back(static_cast<int>(i));
        low = {std::min(low.x, ball.x - ball.w), std::min(low.y, ball.y - ball.w), std::min(low.z, ball.z - ball.w)};
        high = {std::max(high.x, ball.x + ball.w), std::max(high.y, ball.y + ball.w), std::max(high.z, ball.z + ball.w)};
    }
    if (placesFound_.empty()) return nullptr;
    if (around) {
        const fuhgl::math::Vec3 middle = (low + high) * 0.5f;
        *around = {middle.x, middle.y, middle.z, fuhgl::math::length(high - low) * 0.5f};
    }
    const auto shown = placesShown_.find(mesh); // none = still all of them
    if (shown == placesShown_.end() ? placesFound_.size() == places.size() : shown->second == placesFound_) return mesh;
    placesUpload_.clear();
    for (const int i : placesFound_) placesUpload_.push_back(places[static_cast<std::size_t>(i)]);
    const_cast<fuhgl::render::Mesh*>(mesh)->setInstanceData(placesUpload_.data(), static_cast<int>(placesUpload_.size()), fuhgl::Buffer::Usage::StreamDraw);
    placesShown_[mesh] = placesFound_;
    return mesh;
}

void DeferredRenderer::showAllPlaces() {
    for (const auto& [mesh, shown] : placesShown_) {
        const std::vector<fuhgl::math::Mat4>& places = itemPlaces_->at(mesh);
        if (shown.size() != places.size())
            const_cast<fuhgl::render::Mesh*>(mesh)->setInstanceData(places.data(), static_cast<int>(places.size()), fuhgl::Buffer::Usage::StreamDraw);
    }
    placesShown_.clear();
}

// Effect::ShadowCulling with cascades: each one draws only what lies inside its own light view. What is
// left out would have been clipped anyway, so the picture is the same.
void DeferredRenderer::renderCascades(const fuhgl::render::SceneView& all, const fuhgl::render::Light& sun) {
    struct Caster { const fuhgl::render::DrawItem* item; const fuhgl::render::Mesh* mesh; fuhgl::math::Vec4 ball; };
    std::vector<Caster> casters;
    casters.reserve(all.items.size());
    for (const fuhgl::render::DrawItem& item : all.items) {
        const fuhgl::render::Mesh* mesh = fuhgl::render::resolveLodMesh(item, all.camera->eye(), all.lodEnabled);
        if (!mesh) continue;
        // many places at once (scene::ItemBatcher) have no single sphere
        casters.push_back({&item, mesh, mesh->instanceCount() > 0 ? fuhgl::math::Vec4{0.f, 0.f, 0.f, -1.f}
                                                                 : fuhgl::math::transformSphere(item.model, mesh->boundingSphere())});
    }
    fuhgl::render::SceneView view = all;
    impl_->csm.render(all, *all.camera, sun, shadowCenter_, shadowRadius_, shadowZNear_, shadowZFar_,
                      [&](int cascade, const fuhgl::math::Mat4& vp) -> const fuhgl::render::SceneView* {
        const fuhgl::math::Frustum box = fuhgl::math::Frustum::fromViewProj(vp);
        // rows of an orthographic matrix: clip units per world unit; the map is size() texels = 2 units wide
        const float perUnit = std::max(fuhgl::math::length({vp(0, 0), vp(0, 1), vp(0, 2)}), fuhgl::math::length({vp(1, 0), vp(1, 1), vp(1, 2)}));
        const float minRadius = shadowMinTexels / std::max(perUnit * static_cast<float>(impl_->csm.size()), 1e-6f);
        view.items.clear();
        const auto reaches = [&](const fuhgl::math::Vec4& ball) { return ball.w >= minRadius && box.containsSphere({ball.x, ball.y, ball.z}, ball.w); };
        for (const Caster& c : casters)
            if (c.ball.w < 0.f ? placesWithin(c.mesh, reaches) != nullptr : reaches(c.ball))
                view.items.push_back({c.mesh, c.item->material, c.item->model, nullptr});
        if (instanceBatches_)
            for (InstanceBatch* b : *instanceBatches_) {
                if (!b || !b->castShadow || b->instanceCount() <= 0 || !b->mesh()) continue;
                const int level = b->levelAt(impl_->csm.splits()[static_cast<std::size_t>(cascade)]) + shadowLodBias;
                if (const fuhgl::render::Mesh* mesh = b->selectShadowCastersIn(vp, level, minRadius))
                    view.items.push_back({mesh, b->material, fuhgl::math::Mat4{}, nullptr});
            }
        profiler_.counters().shadowItems += static_cast<std::uint32_t>(view.items.size());
        return &view;
    });
}

// Lamp shadows: the nearest point lights keep a slot as long as they stay in place, so their maps can be
// reused; the oldest maps are drawn again, new ones first.
void DeferredRenderer::renderLampShadows() {
    lampCount_ = 0;
    fuhgl::render::SceneView& s = *frame_.scene;
    if (lampShadows_ <= 0 || lampShadowMap_.size() <= 0 || shadowFilter == fuhgl::render::ShadowFilter::Vsm) return;
    ++lampFrame_;
    const float near0 = std::max(0.02f, lampShadowNear);
    std::vector<int> lamps;
    for (std::size_t i = 0; i < s.lights.size(); ++i) {
        const fuhgl::render::Light& l = s.lights[i];
        if (l.type == fuhgl::render::LightType::Point && l.range > near0 * 2.f && l.range <= 60.f && l.intensity > 1e-3f)
            lamps.push_back(static_cast<int>(i));
    }
    const auto near = [&](int i) { return fuhgl::math::length(s.lights[static_cast<std::size_t>(i)].position - lampShadowFocus); };
    std::sort(lamps.begin(), lamps.end(), [&](int a, int b) { return near(a) < near(b); });
    if (static_cast<int>(lamps.size()) > lampShadows_) lamps.resize(static_cast<std::size_t>(lampShadows_));
    for (LampShadow& slot : lampSlots_) slot.light = -1;
    std::vector<int> fresh;
    for (int i : lamps) { // the same place keeps its map
        const fuhgl::render::Light& l = s.lights[static_cast<std::size_t>(i)];
        LampShadow* found = nullptr;
        for (int k = 0; k < lampShadows_ && !found; ++k) {
            LampShadow& slot = lampSlots_[static_cast<std::size_t>(k)];
            if (slot.light < 0 && slot.drawn > 0 && fuhgl::math::length(slot.position - l.position) < 0.05f && std::fabs(slot.reach - l.range) < 0.05f)
                found = &slot;
        }
        if (found) found->light = i;
        else fresh.push_back(i);
    }
    for (int i : fresh)
        for (int k = 0; k < lampShadows_; ++k) {
            LampShadow& slot = lampSlots_[static_cast<std::size_t>(k)];
            if (slot.light >= 0) continue;
            const fuhgl::render::Light& l = s.lights[static_cast<std::size_t>(i)];
            slot = LampShadow{};
            slot.position = l.position;
            slot.reach = l.range;
            slot.light = i;
            break;
        }
    for (int n = 0; n < std::max(1, lampShadowUpdates); ++n) {
        int oldest = -1;
        for (int k = 0; k < lampShadows_; ++k) {
            const LampShadow& slot = lampSlots_[static_cast<std::size_t>(k)];
            if (slot.light < 0 || slot.drawn == lampFrame_) continue;
            if (oldest < 0 || slot.drawn < lampSlots_[static_cast<std::size_t>(oldest)].drawn) oldest = k;
        }
        if (oldest < 0) break;
        LampShadow& slot = lampSlots_[static_cast<std::size_t>(oldest)];
        // Only what the lamp can reach is drawn, per cube face only what lies in its pyramid.
        struct Caster { fuhgl::render::DrawItem item; fuhgl::math::Vec3 at; float radius; };
        std::vector<Caster> casters;
        const auto batchOf = [&](const fuhgl::render::Mesh* mesh) -> InstanceBatch* {
            if (instanceBatches_ && mesh)
                for (InstanceBatch* b : *instanceBatches_) if (b && b->mesh() == mesh) return b;
            return nullptr;
        };
        for (const fuhgl::render::DrawItem& item : frame_.shadowView->items) {
            if (batchOf(item.mesh)) continue; // below
            const fuhgl::render::Mesh* mesh = fuhgl::render::resolveLodMesh(item, slot.position, s.lodEnabled);
            if (!mesh) continue;
            if (mesh->instanceCount() > 0) { // many places (scene::ItemBatcher): no single sphere
                fuhgl::math::Vec4 around{0.f, 0.f, 0.f, 1e9f};
                const auto inReach = [&](const fuhgl::math::Vec4& ball) { return fuhgl::math::length(fuhgl::math::Vec3{ball.x, ball.y, ball.z} - slot.position) <= ball.w + slot.reach; };
                if (placesWithin(mesh, inReach, &around))
                    casters.push_back({item, around.w > 1e8f ? fuhgl::math::Vec3{0.f, 0.f, 0.f} : fuhgl::math::Vec3{around.x, around.y, around.z} - slot.position, around.w});
                continue;
            }
            const fuhgl::math::Vec4 ball = fuhgl::math::transformSphere(item.model, mesh->boundingSphere());
            const fuhgl::math::Vec3 at = fuhgl::math::Vec3{ball.x, ball.y, ball.z} - slot.position;
            if (fuhgl::math::length(at) <= ball.w + slot.reach) casters.push_back({item, at, ball.w});
        }
        if (instanceBatches_)
            for (InstanceBatch* b : *instanceBatches_) {
                if (!b || !b->castShadow || b->instanceCount() <= 0 || !b->mesh()) continue;
                const int level = b->levelAt(fuhgl::math::length(s.camera->eye() - slot.position)) + shadowLodBias; // no more leaves than are shown
                if (const fuhgl::render::Mesh* mesh = b->selectShadowCastersNear(slot.position, slot.reach, level))
                    casters.push_back({fuhgl::render::DrawItem{mesh, b->material, fuhgl::math::Mat4{}, nullptr}, {0.f, 0.f, 0.f}, 1e9f});
            }
        const auto faces = fuhgl::render::pointLightFaceVPs(slot.position, near0, slot.reach);
        fuhgl::render::SceneView view = *frame_.shadowView;
        for (int face = 0; face < 6; ++face) {
            const int axis = face / 2;
            const float sign = face % 2 == 0 ? 1.f : -1.f;
            view.items.clear();
            for (const Caster& c : casters) {
                const float v[3] = {c.at.x, c.at.y, c.at.z};
                const float along = v[axis] * sign, u = std::fabs(v[(axis + 1) % 3]), w = std::fabs(v[(axis + 2) % 3]);
                const float margin = c.radius * 1.4142136f; // distance to the pyramid's sides at 45 degrees
                if (along + margin >= u && along + margin >= w && along + c.radius > 0.f) view.items.push_back(c.item);
            }
            lampShadowMap_.render(view, faces[static_cast<std::size_t>(face)], oldest * 6 + face);
        }
        slot.drawn = lampFrame_;
    }
    for (int k = 0; k < lampShadows_; ++k) {
        LampShadow& slot = lampSlots_[static_cast<std::size_t>(k)];
        if (slot.light < 0 || slot.drawn == 0) continue;
        slot.shown = std::min(1.f, slot.shown + frameDt_ * 3.f + (lampFrame_ < 8 ? 1.f : 0.f)); // the first frames show it at once
        ++lampCount_;
    }
}

// A5: body of the "gbuffer" graph pass (MSAA + depth G-buffer, own FBO).
void DeferredRenderer::renderGBufferPass() {
    fuhgl::render::SceneView& s = *frame_.scene;
    // sky sun disk from the first directional light — unless a WeatherSystem drives the sky:
    // it already set the sun (and at night the directional key light is the MOON, which
    // would otherwise put a "sun" in the night sky and render a day sky). Applied here, after
    // the reflection pass, exactly where render() used to do it.
    for (const fuhgl::render::Light& l : s.lights) {
        if (curWeather_) break;
        if (l.type == fuhgl::render::LightType::Directional) {
            s.sunDirection = -fuhgl::math::normalize(l.direction);
            s.sunColor = l.color * (l.intensity * 4.f);
            break;
        }
    }

    // TAA: Halton subpixel jitter in NDC units, applied by the G-buffer pass
    if (effectEnabled(Effect::Taa)) {
        // a camera cut (teleport / violent turn) makes the history meaningless: start fresh
        const fuhgl::math::Mat4 vwc = s.camera->view();
        temporal_.observeCamera(s.camera->eye(), {-vwc(0, 2), -vwc(1, 2), -vwc(2, 2)}, temporalConfig);
        s.jitter = taaJitterNdc(temporal_.frameIndex(), internalWidth_, internalHeight_);
    } else {
        s.jitter = {0.f, 0.f};
        if (temporal_.frameIndex() != 0) temporal_.reset(TemporalReset::Disabled);
    }

    curScene_ = &s;
    renderGBuffer(s, frame_.materialIds, frame_.skins, frame_.subsurface, frame_.simTint); // G14 skins + G33 SSS + 12d sim tint
    // remember this frame's (jittered) viewProj for next frame's motion vectors
    temporal_.setPrevViewProj(fuhgl::math::jitterViewProj(s.camera->viewProj(s.aspect), s.jitter));
}

void DeferredRenderer::renderFrame(const FrameInputs& in) {
    if (!in.scene) return;
    render(*in.scene, in.materialIds, in.castShadow, in.particleSystems, in.lightProbes, in.decals, in.water,
           in.skins, in.subsurface, in.weather, in.simTint, in.ribbons);
}

void DeferredRenderer::render(const fuhgl::render::SceneView& scene,
                              const std::vector<std::uint32_t>* materialIds,
                              const std::vector<bool>* castShadow,
                              const std::vector<const particles::ParticleSystem*>* particleSystems,
                              const probes::LightProbeGrid* lightProbes,
                              const std::vector<Decal>* decals,
                              const water::WaterSurface* water,
                              const std::vector<const anim::GpuSkinner*>* skins,
                              const std::vector<float>* subsurface,
                              const weather::WeatherSystem* weather,
                              const std::vector<bool>* simTint,
                              const std::vector<RibbonDraw>* ribbons) {
    if (!scene.camera || width_ <= 0) return;
    const auto t0 = std::chrono::steady_clock::now();
    { // P1: frame interval for the eye adaptation (wall clock between render() calls)
        const double nowSec = std::chrono::duration<double>(t0.time_since_epoch()).count();
        const double dt = lastRenderSec_ >= 0.0 ? nowSec - lastRenderSec_ : 1.0 / 60.0;
        frameDt_ = static_cast<float>(dt < 0.0 ? 0.0 : (dt > 0.25 ? 0.25 : dt));
        lastRenderSec_ = nowSec;
        windPrevTime_ = windTime; // P4 wind clock (motion vectors use last frame's time)
        windTime += frameDt_;
        if (!effectEnabled(Effect::AutoExposure)) exposureReset_ = true; // re-enabling starts without stale history
    }
    fuhgl::render::SceneView s = scene;
    applyCapabilities();
    profiler_.beginFrame(); // Milestone A: frame scopes + counters
    for (RenderGraphInfo::Pass& p : graphDecl_.passes) p.ranLastFrame = false;

    // G38 weather: push the state onto the frame copy (sun/ambient/fog/directional light),
    // remember it for the passes below, and add the lightning flash as a temporary point
    // light at the bolt while Effect::Lightning is on and a strike is active
    curWeather_ = weather;
    if (curWeather_) {
        curWeather_->applyTo(s);
        const float flash = effectEnabled(Effect::Lightning) ? curWeather_->lightningFlash() : 0.f;
        if (flash > 0.01f && s.lights.size() < static_cast<std::size_t>(fuhgl::render::kMaxLights)) {
            const fuhgl::math::Vec3 boltDir = curWeather_->lightningDirection();
            const fuhgl::math::Vec3 boltPos = s.camera->eye() - boltDir * 55.f;
            s.lights.push_back(fuhgl::render::Light::point(
                // tint x intensity (the old color * 60 on top of the intensity blew the frame white)
                boltPos, fuhgl::math::Vec3{0.75f, 0.82f, 1.0f}, flash * 220.f, 220.f));
        }
    }
    // P3 atmosphere: directional lights take the colour of the transmitted sun (relative to the
    // zenith), the flat ambient becomes the sky irradiance, the clouds get matching colours
    if (effectEnabled(Effect::Atmosphere)) {
        const AtmosphereSettings& as = atmosphere;
        const float camY = s.camera->eye().y;
        fuhgl::math::Vec3 sunDir = s.sunDirection;
        if (!curWeather_)
            for (const fuhgl::render::Light& l : s.lights)
                if (l.type == fuhgl::render::LightType::Directional) {
                    sunDir = -fuhgl::math::normalize(l.direction);
                    break;
                }
        if (as.tintSunLight)
            for (fuhgl::render::Light& l : s.lights)
                if (l.type == fuhgl::render::LightType::Directional) {
                    const fuhgl::math::Vec3 tint = atmLightTint(-fuhgl::math::normalize(l.direction), camY, as);
                    l.color = {l.color.x * tint.x, l.color.y * tint.y, l.color.z * tint.z};
                }
        const fuhgl::math::Vec3 skyAmb = atmSkyAmbient(sunDir, camY, as);
        if (as.ambientFromSky) {
            // at night the sky ambient fades out; keep a share of the scene's (moonlit) ambient
            const float t = std::clamp((sunDir.y + 0.1f) / 0.2f, 0.f, 1.f);
            const float day = t * t * (3.f - 2.f * t);
            s.ambient = skyAmb + s.ambient * (1.f - day);
        }
        const fuhgl::math::Vec3 tCloud = atmTransmittance(atmAltitudeKm(1800.f, as), sunDir.y, as);
        const float k = as.sunIntensity * 0.42f;
        atmCloudLit_ = {tCloud.x * k, tCloud.y * k, tCloud.z * k};
        atmCloudShade_ = skyAmb * 2.2f;
    }
    curParticles_ = particleSystems;
    curRibbons_ = ribbons;
    curProbes_ = lightProbes;
    curDecals_ = decals;
    curSkins_ = skins; // G14

    // --- G13 water: resolve the active surface + its world plane, render the planar
    // reflection from the mirrored camera (clipped at the plane) before the G-buffer ---
    curWater_ = (water && water->isReady() && effectEnabled(Effect::Water)) ? water : nullptr;
    waterModel_ = fuhgl::math::Mat4{};
    if (curWater_) {
        for (const fuhgl::render::DrawItem& item : s.items)
            if (item.mesh == &curWater_->mesh()) {
                waterModel_ = item.model;
                break;
            }
        float planeD = 0.f;
        water::waterPlaneFromModel(waterModel_, waterPlaneN_, planeD);
        waterClipPlane_ = {waterPlaneN_.x, waterPlaneN_.y, waterPlaneN_.z, planeD};
        const fuhgl::math::Mat4 refl = water::reflectionMatrix(waterPlaneN_, planeD);
        const fuhgl::math::Mat4 reflViewProj = s.camera->projection(s.aspect) * s.camera->view() * refl;
        const fuhgl::math::Vec3 eye = s.camera->eye();
        const fuhgl::math::Vec4 reflEye = refl * fuhgl::math::Vec4{eye.x, eye.y, eye.z, 1.f};
        frame_.reflViewProj = reflViewProj; // rendered by the "reflection" graph pass
        frame_.reflEye = {reflEye.x, reflEye.y, reflEye.z};
    }

    if (s.env && !effectEnabled(Effect::Ibl)) {
        s.env = nullptr; // gated in applyCapabilities() with a one-time warning
    }

    // per-item shadow casting (G9): the depth pass only draws items flagged castShadow
    frame_.casterChoice = shadowCullingEnabled_ && csmEnabled_ && impl_->csm.cascadeCount() > 0 && !pointShadows_ && s.camera;
    fuhgl::render::SceneView shadowScene;
    const fuhgl::render::SceneView* shadowView = &s;
    const bool haveBatches = instanceBatches_ && !instanceBatches_->empty();
    if ((castShadow && !castShadow->empty()) || curWater_ || haveBatches) {
        shadowScene = s;
        std::vector<fuhgl::render::DrawItem> items;
        items.reserve(s.items.size());
        for (std::size_t i = 0; i < s.items.size(); ++i) {
            if (curWater_ && s.items[i].mesh == &curWater_->mesh()) continue; // water: no shadow
            if (castShadow && !castShadow->empty() && (i >= castShadow->size() || !(*castShadow)[i])) continue;
            items.push_back(s.items[i]);
        }
        // C1: instance batches cast with all their instances (the mesh's own instance data).
        // P5 Effect::ShadowCulling: only the instances whose shadow can reach the view — for the
        // directional shadow (CSM / single map); point and spot shadows and the planar water
        // reflection (mirrored view) keep every caster.
        if (haveBatches) {
            const fuhgl::render::Light* sun = nullptr;
            bool otherShadow = curWater_ != nullptr;
            if (csmEnabled_ && impl_->csm.cascadeCount() > 0) {
                for (const fuhgl::render::Light& l : s.lights)
                    if (l.type == fuhgl::render::LightType::Directional) {
                        sun = &l;
                        break;
                    }
            } else if (shadows_ && impl_->shadowMap.size() > 0) {
                for (const fuhgl::render::Light& l : s.lights)
                    if (l.type == fuhgl::render::LightType::Directional || l.type == fuhgl::render::LightType::Spot) {
                        if (l.type == fuhgl::render::LightType::Directional) sun = &l;
                        else otherShadow = true;
                        break;
                    }
            }
            if (pointShadows_ && pointShadowMap_.size() > 0)
                for (const fuhgl::render::Light& l : s.lights)
                    otherShadow = otherShadow || l.type == fuhgl::render::LightType::Point;
            const bool cullCasters = shadowCullingEnabled_ && sun && !otherShadow &&
                                     fuhgl::math::length(sun->direction) > 1e-6f;
            const fuhgl::math::Mat4 camVP = s.camera->projection(s.aspect) * s.camera->view();
            for (InstanceBatch* b : *instanceBatches_) {
                if (!b || !b->castShadow || b->instanceCount() <= 0 || !b->mesh()) continue;
                if (frame_.casterChoice) { // chosen again for each cascade
                    const fuhgl::math::Vec3 dir = cullCasters ? fuhgl::math::normalize(sun->direction) : fuhgl::math::Vec3{0.f, -1.f, 0.f};
                    profiler_.counters().shadowBatchInstances += static_cast<std::uint32_t>(b->prepareShadowCasters(camVP, cullCasters ? &dir : nullptr));
                    continue;
                }
                if (cullCasters) b->cullShadowCasters(camVP, fuhgl::math::normalize(sun->direction));
                else b->resetShadowCasters();
                if (b->shadowCasterCount() <= 0) continue;
                profiler_.counters().shadowBatchInstances += static_cast<std::uint32_t>(b->shadowCasterCount());
                items.push_back(fuhgl::render::DrawItem{b->mesh(), b->material, fuhgl::math::Mat4{}, nullptr});
            }
        }
        shadowScene.items = std::move(items);
        shadowView = &shadowScene;
    }

    // shadows (CSM / single map / point cube) run in the "shadows" graph pass: renderShadows()
    activePointShadowLightIndex_ = -1;
    frame_.scene = &s;
    frame_.shadowView = shadowView;
    frame_.materialIds = materialIds;
    frame_.skins = skins;
    frame_.subsurface = subsurface;
    frame_.simTint = simTint;

    const bool taaOn = effectEnabled(Effect::Taa);
    // sun disk, TAA jitter, curScene_ and the G-buffer itself: the "gbuffer" graph pass
    // (renderGBufferPass()) — after the reflection/shadow passes, as before
    // G32/G34: skip the ca/gi passes entirely when off (the consumers then read the
    // upstream resource directly) — a fullscreen copy pass still costs frame time
    // G44/G45: skip the glass/fire/haze passes entirely when nothing uses them this frame
    glassActive_ = effectEnabled(Effect::Glass) && glass_ && !glass_->empty();
    flowWaterActive_ = effectEnabled(Effect::Water) && flowWater_ && !flowWater_->empty();
    {
        bool anyVisible = false;
        if (fires_)
            for (const FireSource& f : *fires_) anyVisible = anyVisible || f.visible;
        fireActive_ = effectEnabled(Effect::Fire) && anyVisible;
        hazeActive_ = effectEnabled(Effect::HeatHaze) && fires_ && !fires_->empty();
    }
    updatePassRouting(); // A2/A5: enable/bypass every graph pass (frame + post) + resolve the aliases
    postScopeOpen_ = false;
    impl_->post.execute(); // reflection -> shadows -> gbuffer -> post chain (one graph)
    if (postScopeOpen_) { // the first post pass opened the "post" scope
        profiler_.pop();
        postScopeOpen_ = false;
    }
    scene.lastLodLevel = s.lastLodLevel; // G20: propagate the resolved LOD level (F41) to the caller
    refreshGpuTracking(); // A4: graph pool re-plans / shadow map (re)creation
    {
        FrameCounters& c = profiler_.counters();
        const std::uint32_t total =
            static_cast<std::uint32_t>(graphDecl_.passes.size()); // A5: whole frame
        c.passesSkipped = total > c.passesRun ? total - c.passesRun : 0u;
    }
    // G10 HUD: drawn after the post graph (into the output, over the tonemapped frame)
    if (effectEnabled(Effect::DebugHud) && hud_.isCreated()) {
        ProfileScopeGuard hudScope(&profiler_, "hud");
        drawHud();
    }
    if (taaOn) temporal_.advance();
    const auto t1 = std::chrono::steady_clock::now();
    lastFrameMs_ = std::chrono::duration<float, std::milli>(t1 - t0).count();
    hud_.frame(std::chrono::duration<double>(t1.time_since_epoch()).count());
    profiler_.endFrame();
    curScene_ = nullptr;
    frame_ = FrameData{}; // no dangling pointers to this frame's locals
    curParticles_ = nullptr;
    curRibbons_ = nullptr;
    curProbes_ = nullptr;
    curDecals_ = nullptr;
    curSkins_ = nullptr;
    curWater_ = nullptr;
    curWeather_ = nullptr;
}

// G5 particles post pass: copy hdr -> hdrP, then draw each system's instanced billboards
// (blended, depth-tested against the G-buffer depth) into hdrP.
// G13 water post pass: hdrS -> hdrW. Always starts from the lighting/SSR result; with an active
// water surface the mesh is shaded on top (Gerstner waves + planar reflection + refraction +
// foam). The post FBO has no depth attachment, so the fragment shader does the occlusion
// test manually against the G-buffer depth (uGDepth).
DeferredRenderer::ReflSky DeferredRenderer::reflectionSky() const {
    ReflSky r;
    r.useCube = skyCube_ != nullptr;
    r.top = skyTop;
    r.bottom = skyBottom;
    if (curWeather_ && effectEnabled(Effect::Sky)) {
        // the visible sky is the procedural weather sky: mirror its gradient (night: dark
        // blue, dusk: warm horizon) instead of the static daytime cubemap
        const weather::WeatherParams& w = curWeather_->params();
        const float shade = (1.f - 0.75f * w.cloudCoverage * w.cloudDensity) * (1.f - 0.4f * w.stormIntensity);
        const SkyGradient g = skyGradient(curWeather_->sunDirection().y, shade);
        r.useCube = false;
        r.top = g.zenith;
        r.bottom = g.horizon;
        r.scale = 1.f;
    } else if (curWeather_) {
        r.scale = curWeather_->environmentLightScale(); // static sky probe dims like the IBL
    }
    return r;
}

void DeferredRenderer::drawWater(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("hdrS")); // G16: lighting + screen-space reflections
    ctx.bindInput(1, "gDepth");
    Impl& im = *impl_;
    drawFs(im.copyMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uSrc"), 0);
        p.setUniform("uExactPixels", 0);
    });
    if (!curWater_ || !curScene_) return;
    auto& f = fuhgl::gl::functions();
    const fuhgl::render::SceneView& s = *curScene_;
    const water::WaterSurface& w = *curWater_;
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + 2);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_2D, im.reflColor.id());
    // sky cubemap for the sharp sky-mirror term in the water shader (unit kTextureUnitSkyCube)
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + kTextureUnitSkyCube);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_CUBE_MAP, skyCube_ ? skyCube_->id() : im.dummyCube.id());
    fuhgl::gl::disable(fuhgl::gl::Cap::DepthTest);
    fuhgl::gl::disable(fuhgl::gl::Cap::Blend);
    fuhgl::gl::enable(fuhgl::gl::Cap::CullFace);
    fuhgl::gl::cullFace(fuhgl::gl::Face::Back);
    fuhgl::gl::frontFace(true);
    fuhgl::Program& p = im.waterMat.program();
    p.use();
    p.setUniform(p.uniformLocation("uSceneHdr"), 0);
    p.setUniform(p.uniformLocation("uGDepth"), 1);
    p.setUniform(p.uniformLocation("uReflTex"), 2);
    p.setUniform(p.uniformLocation("uSkyCube"), kTextureUnitSkyCube);
    const ReflSky rs = reflectionSky();
    p.setUniform(p.uniformLocation("uUseSkyCube"), rs.useCube ? 1 : 0);
    p.setUniform("uSkyTop", rs.top);
    p.setUniform("uSkyBottom", rs.bottom);
    p.setUniform("uSunCos", s.sunCos);
    p.setUniform("uModel", waterModel_);
    // one uViewProj for VS (position) and FS (depth test): the G-buffer was rendered with
    // the same jittered viewProj, so the depth comparison uses the same quantization
    p.setUniform("uViewProj", fuhgl::math::jitterViewProj(s.camera->viewProj(s.aspect), s.jitter));
    p.setUniform("uInvViewProj", s.camera->viewProj(s.aspect).inverse());
    p.setUniform("uCamPos", s.camera->eye());
    p.setUniform("uResolution", fuhgl::math::Vec2(static_cast<float>(internalWidth_),
                                                   static_cast<float>(internalHeight_)));
    p.setUniform("uTime", w.time);
    p.setUniform("uPlaneN", waterPlaneN_);
    p.setUniform("uDeepColor", w.deepColor);
    p.setUniform("uShallowColor", w.shallowColor);
    p.setUniform("uFoamColor", w.foamColor);
    {
        // night / overcast: the static sky in the reflection and the light on the foam follow
        // the weather (environmentLightScale ~0.03 + moonlight at night, 1 on a clear day)
        const float sky = curWeather_ ? curWeather_->environmentLightScale() : 1.f;
        p.setUniform("uSkyScale", rs.scale);
        p.setUniform("uFoamLight", std::min(1.f, std::max(sky, curWeather_ ? curWeather_->sunIntensity() / 3.f : 1.f)));
    }
    p.setUniform("uFresnelF0", w.fresnelF0);
    p.setUniform("uReflectionStrength", w.reflectionStrength);
    p.setUniform("uDistortion", w.distortion);
    p.setUniform("uRefractionDistortion", w.refractionDistortion);
    p.setUniform("uFoamCrestStart", w.foamCrestStart);
    p.setUniform("uFoamCrestSoftness", w.foamCrestSoftness);
    p.setUniform("uShoreFoamWidth", w.shoreFoamWidth);
    p.setUniform("uFoamStrength", w.foamStrength);
    p.setUniform("uGlintPower", w.glintPower);
    p.setUniform("uDetailScale", w.detailNormalScale);
    // G43 sea state shading: whitecaps from the folding Jacobian + crest transmission
    p.setUniform("uWhitecap", w.whitecapCoverage);
    p.setUniform("uBottomlessDepth", w.bottomlessDepth);
    p.setUniform("uDetailFade", w.detailFadeDistance);
    p.setUniform("uFoamJStart", w.foamJacobianStart);
    p.setUniform("uSssStrength", w.sssStrength);
    p.setUniform("uSssColor", w.sssColor);
    {
        int pc = 0;
        for (const fuhgl::render::Light& l : s.lights) {
            if (w.pointLightGlitter <= 0.f) break;
            if (pc >= 4) break;
            if (l.type != fuhgl::render::LightType::Point) continue;
            char nP[32], nC[32];
            std::snprintf(nP, sizeof(nP), "uPointPos[%d]", pc);
            std::snprintf(nC, sizeof(nC), "uPointCol[%d]", pc);
            p.setUniform(p.uniformLocation(nP), l.position);
            p.setUniform(p.uniformLocation(nC), l.color * (l.intensity * w.pointLightGlitter));
            ++pc;
        }
        p.setUniform(p.uniformLocation("uPointCount"), pc);
    }
    p.setUniform("uSunDir", s.sunDirection);
    p.setUniform("uSunColor", s.sunColor);
    p.setUniform("uFogColor", s.fogColor);
    p.setUniform("uFogDensity", s.fogDensity);
    const int waveCount = std::min(static_cast<int>(w.waves.size()), water::WaterSurface::kMaxWaves);
    p.setUniform(p.uniformLocation("uWaveCount"), waveCount);
    for (int i = 0; i < water::WaterSurface::kMaxWaves; ++i) {
        char nameA[16], nameB[16];
        std::snprintf(nameA, sizeof(nameA), "uWaveA[%d]", i);
        std::snprintf(nameB, sizeof(nameB), "uWaveB[%d]", i);
        if (i < waveCount) {
            const water::GerstnerWave& g = w.waves[static_cast<std::size_t>(i)];
            const fuhgl::math::Vec2 d = fuhgl::math::normalize(g.direction);
            const float k = 2.f * fuhgl::math::kPi / std::max(g.wavelength, 1e-3f);
            const float q = g.steepness / std::max(k * g.amplitude * static_cast<float>(waveCount), 1e-6f);
            p.setUniform(p.uniformLocation(nameA), fuhgl::math::Vec4{d.x, d.y, g.amplitude, k});
            p.setUniform(p.uniformLocation(nameB), fuhgl::math::Vec4{k * g.speed, q, g.phase, 0.f});
        } else {
            p.setUniform(p.uniformLocation(nameA), fuhgl::math::Vec4{0.f, 0.f, 0.f, 0.f});
            p.setUniform(p.uniformLocation(nameB), fuhgl::math::Vec4{0.f, 0.f, 0.f, 0.f});
        }
    }
    w.mesh().draw();
}

// Water 2.0 flowing-water pass: hdrW -> hdrFw. Copies the lit scene (+ the planar water),
// then shades every river ribbon / waterfall curtain on top (back to front): flow-mapped
// ripples, screen-space + sky reflection, refraction absorbed along the real water thickness,
// foam. Manual depth test against gDepth like the water pass (the post FBO has no depth).
void DeferredRenderer::drawFlowWater(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("hdrW"));
    ctx.bindInput(1, "gDepth");
    Impl& im = *impl_;
    drawFs(im.copyMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uSrc"), 0);
        p.setUniform("uExactPixels", 0);
    });
    if (!flowWaterActive_ || !curScene_) return;
    auto& f = fuhgl::gl::functions();
    const fuhgl::render::SceneView& s = *curScene_;
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + kTextureUnitSkyCube);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_CUBE_MAP, skyCube_ ? skyCube_->id() : im.dummyCube.id());
    fuhgl::gl::disable(fuhgl::gl::Cap::DepthTest);
    fuhgl::gl::disable(fuhgl::gl::Cap::Blend);
    fuhgl::gl::disable(fuhgl::gl::Cap::CullFace); // curtains are seen from both sides
    fuhgl::Program& p = im.flowWaterMat.program();
    p.use();
    p.setUniform(p.uniformLocation("uSceneHdr"), 0);
    p.setUniform(p.uniformLocation("uGDepth"), 1);
    p.setUniform(p.uniformLocation("uSkyCube"), kTextureUnitSkyCube);
    const ReflSky rs = reflectionSky();
    p.setUniform(p.uniformLocation("uUseSkyCube"), rs.useCube ? 1 : 0);
    p.setUniform("uSkyTop", rs.top);
    p.setUniform("uSkyBottom", rs.bottom);
    p.setUniform("uSkyScale", rs.scale);
    p.setUniform("uSunCos", s.sunCos);
    p.setUniform("uSunDir", s.sunDirection);
    p.setUniform("uSunColor", s.sunColor);
    p.setUniform("uAmbient", s.ambient);
    p.setUniform("uFogColor", s.fogColor);
    p.setUniform("uFogDensity", s.fogDensity);
    {
        const float sky = curWeather_ ? curWeather_->environmentLightScale() : 1.f;
        p.setUniform("uFoamLight", std::min(1.f, std::max(sky, curWeather_ ? curWeather_->sunIntensity() / 3.f : 1.f)));
    }
    const fuhgl::math::Mat4 vp = s.camera->viewProj(s.aspect);
    p.setUniform("uViewProj", fuhgl::math::jitterViewProj(vp, s.jitter));
    p.setUniform("uViewProjPlain", vp);
    p.setUniform("uInvViewProj", vp.inverse());
    const fuhgl::math::Vec3 eye = s.camera->eye();
    p.setUniform("uCamPos", eye);
    p.setUniform("uResolution", fuhgl::math::Vec2(static_cast<float>(internalWidth_),
                                                   static_cast<float>(internalHeight_)));
    std::vector<const water::FlowWaterItem*> order;
    for (const water::FlowWaterItem& it : *flowWater_)
        if (it.mesh) order.push_back(&it);
    auto dist2 = [&](const water::FlowWaterItem* it) {
        const fuhgl::math::Vec3 o{it->model(3, 0), it->model(3, 1), it->model(3, 2)};
        const fuhgl::math::Vec3 d = o - eye;
        return fuhgl::math::dot(d, d);
    };
    std::stable_sort(order.begin(), order.end(),
                     [&](const water::FlowWaterItem* a, const water::FlowWaterItem* b) { return dist2(a) > dist2(b); });
    for (const water::FlowWaterItem* it : order) {
        const water::FlowWaterMaterial& m = it->material;
        p.setUniform("uModel", it->model);
        p.setUniform("uNormalMat", fuhgl::math::Mat3{it->model}.inverse().transpose());
        p.setUniform("uTime", it->time);
        p.setUniform("uShallowColor", m.shallowColor);
        p.setUniform("uDeepColor", m.deepColor);
        p.setUniform("uExtinction", m.extinction);
        p.setUniform("uFoamColor", m.foamColor);
        p.setUniform("uFresnelF0", m.fresnelF0);
        p.setUniform("uReflectionStrength", m.reflectionStrength);
        p.setUniform("uRippleScale", m.rippleScale);
        p.setUniform("uNormalStrength", m.normalStrength);
        p.setUniform("uFlowCycle", std::max(m.flowCycle, 0.05f));
        p.setUniform("uSpeedScale", m.speedScale);
        p.setUniform("uFoamStrength", m.foamStrength);
        p.setUniform("uEdgeFade", std::max(m.edgeFade, 1e-3f));
        p.setUniform("uRefractionDistortion", m.refractionDistortion);
        p.setUniform("uGlintPower", m.glintPower);
        p.setUniform(p.uniformLocation("uSsrSteps"), std::clamp(m.ssrSteps, 0, 64));
        const water::FlowWaterAnimation& an = it->anim;
        p.setUniform(p.uniformLocation("uIsCurtain"), an.curtain ? 1 : 0);
        p.setUniform("uFlowRate", an.flowRate);
        p.setUniform("uStandingWaves", an.standingWaves);
        p.setUniform("uCurtainWobble", an.curtainWobble);
        p.setUniform("uCurtainFront", std::min(an.curtainFront, 1e6f));
        p.setUniform("uCurtainTail", an.curtainTail);
        p.setUniform("uFrontRagged", an.frontRagged);
        it->mesh->draw();
    }
}

// G45 glass pass: (hdrH | hdrFi | hdrP) -> hdrGl. Copies the lit scene (+ water, particles,
// fire, haze), then shades every glass item (back to front) on top: refraction samples the
// copy, so glass refracts everything behind it. Manual depth test against gDepth like the water pass (the post FBO has no depth).
void DeferredRenderer::drawGlass(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("hdrH")); // scene + water + particles + fire + haze
    ctx.bindInput(1, "gDepth");
    Impl& im = *impl_;
    drawFs(im.copyMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uSrc"), 0);
        p.setUniform("uExactPixels", 0);
    });
    if (!glassActive_ || !curScene_) return;
    auto& f = fuhgl::gl::functions();
    const fuhgl::render::SceneView& s = *curScene_;
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + kTextureUnitSkyCube);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_CUBE_MAP, skyCube_ ? skyCube_->id() : im.dummyCube.id());
    fuhgl::gl::disable(fuhgl::gl::Cap::DepthTest);
    fuhgl::gl::disable(fuhgl::gl::Cap::Blend);
    fuhgl::gl::disable(fuhgl::gl::Cap::CullFace); // the FS culls by the normal (winding-independent)
    fuhgl::Program& p = im.glassMat.program();
    p.use();
    p.setUniform(p.uniformLocation("uSceneHdr"), 0);
    p.setUniform(p.uniformLocation("uGDepth"), 1);
    p.setUniform(p.uniformLocation("uSkyCube"), kTextureUnitSkyCube);
    p.setUniform(p.uniformLocation("uUseSkyCube"), skyCube_ ? 1 : 0);
    p.setUniform("uSkyTop", skyTop);
    p.setUniform("uSkyBottom", skyBottom);
    p.setUniform("uAmbient", s.ambient);
    p.setUniform("uViewProj", fuhgl::math::jitterViewProj(s.camera->viewProj(s.aspect), s.jitter));
    p.setUniform("uViewProjPlain", s.camera->viewProj(s.aspect));
    p.setUniform("uInvViewProj", s.camera->viewProj(s.aspect).inverse());
    const fuhgl::math::Vec3 eye = s.camera->eye();
    p.setUniform("uCamPos", eye);
    p.setUniform("uResolution", fuhgl::math::Vec2(static_cast<float>(internalWidth_),
                                                   static_cast<float>(internalHeight_)));
    p.setUniform("uSunDir", s.sunDirection);
    p.setUniform("uSunColor", s.sunColor);
    int lc = 0;
    for (const fuhgl::render::Light& l : s.lights) {
        if (lc >= 8) break;
        if (l.type == fuhgl::render::LightType::Directional) continue;
        char nP[32], nC[32];
        std::snprintf(nP, sizeof(nP), "uLightPos[%d]", lc);
        std::snprintf(nC, sizeof(nC), "uLightCol[%d]", lc);
        p.setUniform(p.uniformLocation(nP), l.position);
        p.setUniform(p.uniformLocation(nC), l.color * l.intensity);
        ++lc;
    }
    p.setUniform(p.uniformLocation("uLightCount"), lc);
    // P4: with clustered lighting active the glass sees every point/spot light of its cluster
    // (not just the first 8); the cluster textures of this frame are still bound on units 26..28
    const bool glassClustered = clusterStats_.active && !fewSamplers(); // it reads three separate tables
    p.setUniform(p.uniformLocation("uClustered"), glassClustered ? 1 : 0);
    p.setUniform(p.uniformLocation("uClLights"), 26);
    p.setUniform(p.uniformLocation("uClTable"), 27);
    p.setUniform(p.uniformLocation("uClIndex"), 28);
    if (glassClustered) {
        const LightClusters& cl = im.clusters;
        const fuhgl::math::Mat4 vw = s.camera->view();
        p.setUniform(p.uniformLocation("uClNx"), cl.nx());
        p.setUniform(p.uniformLocation("uClTilePx"), cl.tilePx());
        p.setUniform(p.uniformLocation("uClSlices"), cl.nz());
        p.setUniform(p.uniformLocation("uClGlobalCount"), cl.globalCount());
        p.setUniform("uClZNear", cl.zNear());
        p.setUniform("uClLogRatio", std::log(cl.zFar() / cl.zNear()));
        p.setUniform("uClViewZ", fuhgl::math::Vec4{vw(0, 2), vw(1, 2), vw(2, 2), vw(3, 2)});
    }
    // back to front by the distance of the item origin
    std::vector<const GlassItem*> order;
    for (const GlassItem& g : *glass_)
        if (g.mesh) order.push_back(&g);
    auto dist2 = [&](const GlassItem* g) {
        const fuhgl::math::Vec3 o{g->model(3, 0), g->model(3, 1), g->model(3, 2)};
        const fuhgl::math::Vec3 d = o - eye;
        return fuhgl::math::dot(d, d);
    };
    std::sort(order.begin(), order.end(),
              [&](const GlassItem* a, const GlassItem* b) { return dist2(a) > dist2(b); });
    for (const GlassItem* g : order) {
        const GlassMaterial& m = g->material;
        p.setUniform("uModel", g->model);
        p.setUniform("uNormalMat", fuhgl::math::Mat3{g->model}.inverse().transpose());
        p.setUniform("uIor", dispersionIors(m));
        p.setUniform(p.uniformLocation("uSolid"), m.solid ? 1 : 0);
        p.setUniform("uThickness", m.thickness);
        p.setUniform("uCenter", fuhgl::math::Vec3{g->model(3, 0), g->model(3, 1), g->model(3, 2)});
        const fuhgl::math::Vec3 t1 = glassTransmittance(m, 1.f); // transmittance per meter
        p.setUniform("uSigma", fuhgl::math::Vec3{-std::log(std::max(t1.x, 1e-30f)),
                                                 -std::log(std::max(t1.y, 1e-30f)),
                                                 -std::log(std::max(t1.z, 1e-30f))});
        p.setUniform("uRoughness", m.roughness);
        p.setUniform("uTint", m.tint);
        p.setUniform("uEmissive", m.emissive);
        g->mesh->draw();
    }
}

// G44: fire uniforms shared by the fire volume and the heat-haze pass (first 4 fires)
void DeferredRenderer::setFireUniforms(fuhgl::Program& p, bool haze) const {
    int n = 0;
    if (fires_) {
        for (const FireSource& f : *fires_) {
            if (n >= 4) break;
            if (!haze && !f.visible) continue;
            char a[32], b[32], c[32];
            std::snprintf(a, sizeof(a), "uFirePos[%d]", n);
            std::snprintf(b, sizeof(b), "uFireA[%d]", n);
            std::snprintf(c, sizeof(c), "uFireB[%d]", n);
            p.setUniform(p.uniformLocation(a), fuhgl::math::Vec4{f.position.x, f.position.y, f.position.z, f.radius});
            const float seed = static_cast<float>(f.seed % 101u);
            if (haze) {
                p.setUniform(p.uniformLocation(b), fuhgl::math::Vec4{f.height, f.temperature, f.ambient, f.plumeHeight});
                p.setUniform(p.uniformLocation(c), fuhgl::math::Vec4{f.hazeStrength, std::max(f.eddyScale, 0.005f), f.time, seed});
            } else {
                p.setUniform(p.uniformLocation(b), fuhgl::math::Vec4{f.height, f.temperature, f.ambient, f.intensity});
                p.setUniform(p.uniformLocation(c), fuhgl::math::Vec4{f.turbulence, f.soot, f.time, seed});
            }
            ++n;
        }
    }
    p.setUniform(p.uniformLocation("uFireCount"), n);
    p.setUniform("uFrame", static_cast<float>(temporal_.frameIndex() % 64));
}

// G44 volumetric fire: hdrP -> hdrFi (raymarched blackbody emission, see fx_glsl.hpp)
void DeferredRenderer::drawFire(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("hdrP"));
    ctx.bindInput(1, "gDepth");
    const fuhgl::render::SceneView& s = *curScene_;
    Impl& im = *impl_;
    drawFs(im.fireMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uHdr"), 0);
        p.setUniform(p.uniformLocation("uGDepth"), 1);
        p.setUniform("uInvViewProj", s.camera->viewProj(s.aspect).inverse());
        p.setUniform("uCamPos", s.camera->eye());
        for (int i = 0; i < 32; ++i) {
            char a[32], b[32];
            std::snprintf(a, sizeof(a), "uBBColor[%d]", i);
            std::snprintf(b, sizeof(b), "uBBLum[%d]", i);
            p.setUniform(p.uniformLocation(a), im.bbColor[i]);
            p.setUniform(p.uniformLocation(b), im.bbLum[i]);
        }
        setFireUniforms(p, false);
    });
}

// G44 heat haze: (hdrFi | hdrP) -> hdrH, refraction by the turbulent plume of every fire
void DeferredRenderer::drawHaze(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("hdrFi"));
    ctx.bindInput(1, "gDepth");
    const fuhgl::render::SceneView& s = *curScene_;
    const fuhgl::math::Mat4 invView = s.camera->view().inverse();
    const fuhgl::math::Mat4 proj = s.camera->projection(s.aspect);
    drawFs(impl_->hazeMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uHdr"), 0);
        p.setUniform(p.uniformLocation("uGDepth"), 1);
        p.setUniform("uInvViewProj", s.camera->viewProj(s.aspect).inverse());
        p.setUniform("uCamPos", s.camera->eye());
        p.setUniform("uCamRight", fuhgl::math::normalize(fuhgl::math::Vec3{invView(0, 0), invView(0, 1), invView(0, 2)}));
        p.setUniform("uCamUp", fuhgl::math::normalize(fuhgl::math::Vec3{invView(1, 0), invView(1, 1), invView(1, 2)}));
        p.setUniform("uTanHalfFov", 1.f / std::max(proj(1, 1), 1e-4f));
        p.setUniform("uAspect", s.aspect);
        setFireUniforms(p, true);
    });
}

void DeferredRenderer::drawParticles(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("hdrFw")); // lighting + G13 water + Water 2.0 rivers
    ctx.bindInput(1, "gDepth");
    Impl& im = *impl_;
    drawFs(im.copyMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uSrc"), 0);
        // hdrP and its upstream HDR source have the same internal size.
        p.setUniform("uExactPixels", 1);
    });
    if (!effectEnabled(Effect::Particles) || !curScene_) return;
    const fuhgl::render::SceneView& s = *curScene_;
    // the pass target hdrP has no depth attachment — occlusion is done in the billboard
    // shader against uSceneDepth (unit 1 = gDepth), with a soft-particle distance fade
    if (curParticles_) {
        for (const particles::ParticleSystem* ps : *curParticles_) {
            if (!ps || !ps->isReady()) continue;
            ps->beginPass(*s.camera, s.aspect, internalWidth_, internalHeight_, 1);
            if (ps->emitter().blend == particles::BlendMode::Additive)
                fuhgl::gl::blendFunc(fuhgl::gl::BlendFactor::One, fuhgl::gl::BlendFactor::One);
            else
                fuhgl::gl::blendFunc(fuhgl::gl::BlendFactor::SrcAlpha, fuhgl::gl::BlendFactor::OneMinusSrcAlpha);
            fuhgl::gl::enable(fuhgl::gl::Cap::Blend);
            ps->drawPass();
            fuhgl::gl::disable(fuhgl::gl::Cap::Blend);
        }
    }
    if (!curRibbons_ || curRibbons_->empty()) return;
    if (!im.ribbonCreateAttempted) {
        im.ribbonCreateAttempted = true;
        im.ribbons.create();
    }
    if (!im.ribbons.isReady()) return;
    // Rebind after the particle shaders; match the opaque pass's actual
    // jittered view-projection and internal resolution. No depth attachment
    // on hdrP, so this is not framebuffer feedback.
    ctx.bindInput(1, "gDepth");
    const auto count = std::min(maxFrameRibbons, curRibbons_->size());
    for (std::size_t i = 0; i < count; ++i) {
        const auto& ribbon = (*curRibbons_)[i];
        im.ribbons.drawDepthSampled(*s.camera, s.aspect, s.jitter,
                                    ribbon.points, ribbon.count, ribbon.blend, ribbon.texture);
    }
}

void DeferredRenderer::drawFs(fuhgl::render::Material& mat,
                              const std::function<void(fuhgl::Program&)>& setUniforms) {
    fuhgl::gl::disable(fuhgl::gl::Cap::DepthTest);
    fuhgl::gl::disable(fuhgl::gl::Cap::Blend);
    mat.bind();
    if (setUniforms) setUniforms(mat.program());
    impl_->fsVao.bind();
    fuhgl::gl::drawArrays(fuhgl::gl::Primitive::Triangles, 0, 3);
}

// G15 SSAO pass: G-buffer normal + depth -> AO factor (resource "ssao", R16F). Runs before
// the lighting pass; writes 1.0 everywhere when Effect::Ssao is off so the lighting pass
// can sample the resource unconditionally.
void DeferredRenderer::drawSsao(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, "gNormal");
    ctx.bindInput(1, "gDepth");
    const fuhgl::render::SceneView& s = *curScene_;
    Impl& im = *impl_;
    const bool on = effectEnabled(Effect::Ssao);
    const int samples = std::min(std::max(ssaoSamples, 1), static_cast<int>(im.ssaoKernel.size()));
    drawFs(im.ssaoMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uGNormal"), 0);
        p.setUniform(p.uniformLocation("uGDepth"), 1);
        p.setUniform(p.uniformLocation("uSsaoEnabled"), on ? 1 : 0);
        ssaoNeutral_ = !on; // A2: the target now holds 1.0 -> later off-frames skip the pass
        p.setUniform("uInvViewProj", s.camera->viewProj(s.aspect).inverse());
        p.setUniform("uViewProj", s.camera->viewProj(s.aspect)); // non-jittered
        p.setUniform("uResolution", fuhgl::math::Vec2(static_cast<float>(internalWidth_),
                                                       static_cast<float>(internalHeight_)));
        const int ksize = std::min(static_cast<int>(im.ssaoKernel.size()), 64);
        for (int i = 0; i < ksize; ++i) {
            char name[16];
            std::snprintf(name, sizeof(name), "uKernel[%d]", i);
            p.setUniform(name, im.ssaoKernel[static_cast<std::size_t>(i)]);
        }
        p.setUniform(p.uniformLocation("uKernelSize"), ksize);
        p.setUniform("uRadius", ssaoRadius);
        p.setUniform("uBias", ssaoBias);
        p.setUniform("uIntensity", ssaoIntensity);
        p.setUniform(p.uniformLocation("uSamples"), samples);
        p.setUniform("uRotSeed", static_cast<float>(temporal_.frameIndex() % 64) * 0.7f); // per-frame rotation
        p.setUniform("uZNear", s.camera->zNear());
        p.setUniform("uZFar", s.camera->zFar());
    });
}

// G31 HBAO pass: G-buffer normal + depth -> horizon-based AO factor (resource "hbao",
// RG16F). Runs before lighting next to G15 SSAO; writes 1.0 everywhere when Effect::Hbao is
// off so the lighting pass can sample the resource unconditionally. March mirrors the CPU
// twin render/hbao.hpp.
void DeferredRenderer::drawHbao(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, "gNormal");
    ctx.bindInput(1, "gDepth");
    const fuhgl::render::SceneView& s = *curScene_;
    const bool on = effectEnabled(Effect::Hbao);
    drawFs(impl_->hbaoMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uGNormal"), 0);
        p.setUniform(p.uniformLocation("uGDepth"), 1);
        p.setUniform(p.uniformLocation("uHbaoEnabled"), on ? 1 : 0);
        hbaoNeutral_ = !on;
        p.setUniform("uInvViewProj", s.camera->viewProj(s.aspect).inverse());
        p.setUniform("uViewProj", s.camera->viewProj(s.aspect)); // non-jittered
        p.setUniform("uRadius", hbaoRadius);
        p.setUniform("uBias", hbaoBias);
        p.setUniform(p.uniformLocation("uDirs"), std::min(std::max(hbaoDirections, 1), 16));
        p.setUniform(p.uniformLocation("uSteps"), std::min(std::max(hbaoSteps, 1), 8));
        p.setUniform("uPower", hbaoPower);
        p.setUniform("uRotSeed", static_cast<float>(temporal_.frameIndex() % 64) * 0.7f); // per-frame rotation
    });
}

void DeferredRenderer::drawLighting(fuhgl::render::RenderGraph::PassContext& ctx) {
    const fuhgl::render::SceneView& s = *curScene_;
    Impl& im = *impl_;
    auto& f = fuhgl::gl::functions();
    ctx.bindInput(0, "gAlbedo");
    ctx.bindInput(1, "gNormal");
    ctx.bindInput(2, "gPbr");
    ctx.bindInput(3, "gEmissive");
    ctx.bindInput(5, "gDepth");
    const bool few = fewSamplers();
    ctx.bindInput(6, few && effectEnabled(Effect::Hbao) ? "hbao" : "ssao"); // G15
    ctx.bindInput(24, "hbao"); // G31 (unit 24: sky cube = 16, probes = 17..23)
    ctx.bindInput(25, "gMatId"); // G31 weathering: material-ID gate (unit 25 is free here)
    // shadow samplers (units 4 / 10; dummies when off)
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + fuhgl::render::kTextureUnitShadowMap);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_2D, s.shadowMap ? s.shadowMap->textureId() : im.dummyShadowTex.id());
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + fuhgl::render::kTextureUnitShadowMapArray);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_2D_ARRAY,
                    s.cascades ? s.cascades->textureId() : im.dummyShadowArrayTex.id());
    // F46 VSM moments (units 11/12; dummies when the filter is not VSM)
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + fuhgl::render::kTextureUnitShadowMoments);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_2D,
                    s.shadowMap && s.shadowMap->moments() ? s.shadowMap->momentsTextureId() : im.dummyMomentsTex.id());
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + fuhgl::render::kTextureUnitShadowMomentsArray);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_2D_ARRAY,
                    s.cascades && s.cascades->moments() ? s.cascades->momentsTextureId()
                    : lampCount_ > 0 ? lampShadowMap_.textureId() // lamp shadows borrow the unit, see enableLampShadows()
                                     : im.dummyMomentsArrayTex.id());
    // F46 point-light cube shadow (units 13/14; dummies when off)
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + fuhgl::render::kTextureUnitShadowCube);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_CUBE_MAP,
                    activePointShadowLightIndex_ >= 0 ? pointShadowMap_.textureId() : im.dummyShadowCubeTex.id());
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + fuhgl::render::kTextureUnitShadowCubeMoments);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_CUBE_MAP,
                    activePointShadowLightIndex_ >= 0 && pointShadowMap_.moments()
                        ? pointShadowMap_.momentsTextureId()
                        : im.dummyCubeMomentsTex.id());
    // IBL samplers (units 7/8/9; dummies when off)
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + fuhgl::render::kTextureUnitIrradiance);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_CUBE_MAP, s.env ? s.env->irradianceMap().id() : im.dummyCube.id());
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + fuhgl::render::kTextureUnitPrefilter);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_CUBE_MAP, s.env ? s.env->prefilterMap().id() : im.dummyCube.id());
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + fuhgl::render::kTextureUnitBrdfLut);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_2D, s.env ? s.env->brdfLut().id() : im.dummy2D.id());
    // sky cubemap (unit 16; dummy when off)
    fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + kTextureUnitSkyCube);
    f.glBindTexture(fuhgl::gl::GL_TEXTURE_CUBE_MAP, skyCube_ ? skyCube_->id() : im.dummyCube.id());
    // G7 light probes: seven RGBA16F 3D textures on units 17..23 (lazy upload, needs
    // the current GL context — render() guarantees one); a dummy when off
    bool probesOn = !few && effectEnabled(Effect::LightProbes) && curProbes_ && curProbes_->valid();
    if (probesOn) probesOn = curProbes_->ensureUploaded();
    for (int i = 0; i < probes::LightProbeGrid::kTextureCount; ++i) {
        fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + probes::LightProbeGrid::kFirstTextureUnit + i);
        f.glBindTexture(fuhgl::gl::GL_TEXTURE_3D,
                        probesOn ? curProbes_->texture(i).id() : im.dummy3D.id());
    }
    // P7 voxel GI radiance volume: unit 30 when the fragment stage has it, else it shares a
    // probe unit (both sampler3D) and the effect stays dark in the lighting pass
    {
        const bool unitOk = fragmentSamplers() > kVoxelGiUnit;
        vxUnit_ = unitOk ? kVoxelGiUnit : probes::LightProbeGrid::kFirstTextureUnit;
        vxLightingOn_ = unitOk && voxelGiEnabled_ && im.vxgi.ready() && im.vxgi.hasRadiance();
        if (unitOk) {
            fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + kVoxelGiUnit);
            f.glBindTexture(fuhgl::gl::GL_TEXTURE_3D, vxLightingOn_ ? im.vxgi.radiance().id() : im.dummy3D.id());
        }
    }

    // P4 clustered lighting: bin the lights, upload three RGBA32F data textures (units 26..28)
    constexpr int kClUnitLights = 26, kClUnitTable = 27, kClUnitIndex = 28;
    bool clusterOn = false;
    int clBase[2] = {0, 0};
    clusterStats_ = ClusterStats{};
    if (lighting.clusteredLights && !s.lights.empty()) {
        clusterOn = true; // with few samplers all three tables share one texture
    }
    if (clusterOn) {
        const auto t0 = std::chrono::steady_clock::now();
        LightClusterConfig ccfg;
        ccfg.tilePx = lighting.clusterTilePx;
        ccfg.slices = lighting.clusterSlices;
        ccfg.maxLights = std::min(lighting.maxClusteredLights, 4096);
        im.clusters.build(s.lights, s.camera->view(), s.camera->projection(s.aspect), s.camera->zNear(), s.camera->zFar(),
                          internalWidth_, internalHeight_, ccfg);
        auto upload = [&](fuhgl::Texture& t, int unit, const std::vector<float>& data, int w, int h) {
            t.bind(fuhgl::gl::GL_TEXTURE0 + unit); // Texture::bind(unit) activates the unit itself
            t.setImage2D(0, fuhgl::gl::GL_RGBA32F, w, h, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_FLOAT, data.data());
            if (!im.clCreated) {
                t.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_NEAREST);
                t.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_NEAREST);
                t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
                t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
            }
        };
        const LightClusters& cl = im.clusters;
        if (few) {
            constexpr std::size_t row = 1024 * 4;
            auto& all = im.clShared;
            all = cl.lightTexels();
            const auto table = all.size() / 4;
            all.insert(all.end(), cl.tableTexels().begin(), cl.tableTexels().end());
            const auto index = all.size() / 4;
            all.insert(all.end(), cl.indexTexels().begin(), cl.indexTexels().end());
            all.resize((all.size() + row - 1) / row * row);
            clBase[0] = int(table), clBase[1] = int(index);
            upload(im.clLights, kClUnitLights, all, 1024, int(all.size() / row));
        } else {
        upload(im.clLights, kClUnitLights, cl.lightTexels(), LightClusters::kTexelsPerLight, std::max(1, cl.lightCount()));
        upload(im.clTable, kClUnitTable, cl.tableTexels(), cl.nx() * cl.ny(), cl.nz());
        upload(im.clIndex, kClUnitIndex, cl.indexTexels(), LightClusters::kIndexTexelsPerRow, cl.indexRows());
        }
        im.clCreated = true;
        const LightClusters::Stats& st = cl.stats();
        clusterStats_ = {true, st.lights, st.globalLights, st.clusters, st.entries, st.maxPerCluster, st.avgPerCluster,
                         std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count()};
    } else {
        for (int u : {kClUnitLights, kClUnitTable, kClUnitIndex}) {
            fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + u);
            f.glBindTexture(fuhgl::gl::GL_TEXTURE_2D, im.dummy2D.id());
        }
    }

    drawFs(im.lightingMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uGAlbedo"), 0);
        p.setUniform(p.uniformLocation("uGNormal"), 1);
        p.setUniform(p.uniformLocation("uGPbr"), 2);
        p.setUniform(p.uniformLocation("uGEmissive"), 3);
        p.setUniform(p.uniformLocation("uGDepth"), 5);
        // G15 SSAO (unit 6)
        p.setUniform(p.uniformLocation("uSsao"), 6);
        p.setUniform(p.uniformLocation("uSsaoEnabled"), effectEnabled(Effect::Ssao) ? 1 : 0);
        p.setUniform(p.uniformLocation("uHbao"), 24); // G31
        p.setUniform(p.uniformLocation("uHbaoEnabled"), effectEnabled(Effect::Hbao) ? 1 : 0);
        // G33 subsurface scattering
        p.setUniform(p.uniformLocation("uSssEnabled"), effectEnabled(Effect::Subsurface) ? 1 : 0);
        p.setUniform("uSssDistortion", sssDistortion);
        p.setUniform("uSssPower", sssPower);
        p.setUniform("uSssScale", sssScale);
        p.setUniform("uSssThickness", sssThickness);
        setWetnessUniforms(p); // G22 / G38 surface-dependent wetness
        // G31 weathering
        p.setUniform(p.uniformLocation("uGMatId"), 25);
        p.setUniform(p.uniformLocation("uWeatheringEnabled"), effectEnabled(Effect::Weathering) ? 1 : 0);
        p.setUniform("uWeatherStrength", weatherStrength);
        p.setUniform("uWeatherHumidity", weatherHumidity);
        p.setUniform("uWeatherBaseY", weatherBaseY);
        p.setUniform("uWeatherRainStreaks", weatherRainStreaks);
        p.setUniform("uWeatherSoil", weatherSoilColor);
        p.setUniform("uWeatherMoss", weatherMossColor);
        p.setUniform("uWeatherBrick", weatherBrickColor);
        // P3 atmosphere + cloud shadows
        {
            const AtmosphereSettings& as = atmosphere;
            p.setUniform(p.uniformLocation("uAtmEnabled"), effectEnabled(Effect::Atmosphere) ? 1 : 0);
            p.setUniform("uAtmParams", fuhgl::math::Vec4{std::max(as.rayleigh, 0.f), std::max(as.haze, 0.f),
                                                         std::max(as.ozone, 0.f), std::clamp(as.mieG, 0.f, 0.95f)});
            p.setUniform("uAtmMs", std::max(as.multiScatter, 0.f));
            p.setUniform("uAtmSunScale", as.sunIntensity * as.skyExposure);
            p.setUniform("uAtmCamH", atmAltitudeKm(curScene_ && curScene_->camera ? curScene_->camera->eye().y : 0.f, as));
            p.setUniform("uAtmAerialScale", std::max(as.aerialScale, 0.f));
            p.setUniform("uAtmAerialStrength", as.aerialStrength);
            p.setUniform(p.uniformLocation("uAtmSkySteps"), as.skySteps);
            p.setUniform(p.uniformLocation("uAtmAerialSteps"), as.aerialSteps);
            p.setUniform("uAtmCloudLit", atmCloudLit_);
            p.setUniform("uAtmCloudShade", atmCloudShade_);
            p.setUniform(p.uniformLocation("uCloudShadowsEnabled"),
                         (effectEnabled(Effect::CloudShadows) && effectEnabled(Effect::Sky) && volumetricClouds) ? 1 : 0);
            p.setUniform("uCloudShadowStrength", cloudShadows.strength);
            p.setUniform(p.uniformLocation("uCloudShadowSamples"), cloudShadows.samples);
        }
        // P2 terrain layers + surface wear (colors authored sRGB -> linear like the G-buffer albedo)
        {
            auto lin = [](fuhgl::math::Vec3 c) {
                return fuhgl::math::Vec3{std::pow(std::max(c.x, 0.f), 2.2f), std::pow(std::max(c.y, 0.f), 2.2f),
                                         std::pow(std::max(c.z, 0.f), 2.2f)};
            };
            const TerrainLayerSettings& tl = terrainLayers;
            p.setUniform(p.uniformLocation("uTerrainLayersEnabled"), effectEnabled(Effect::TerrainLayers) ? 1 : 0);
            p.setUniform("uTlMatId", static_cast<float>(tl.materialId));
            p.setUniform("uTlGrass", lin(tl.grassColor));
            p.setUniform("uTlDirt", lin(tl.dirtColor));
            p.setUniform("uTlRock", lin(tl.rockColor));
            p.setUniform("uTlMud", lin(tl.mudColor));
            p.setUniform("uTlRough", tl.roughness);
            p.setUniform("uTlScale", std::max(tl.scale, 1e-3f));
            p.setUniform("uTlRockSlope", fuhgl::math::Vec2(tl.rockSlopeStart, std::max(tl.rockSlopeEnd, tl.rockSlopeStart + 1e-3f)));
            p.setUniform("uTlMudLevel", tl.mudLevel);
            p.setUniform("uTlMudBand", tl.mudBand);
            p.setUniform("uTlDirtAmount", tl.dirtAmount);
            p.setUniform("uTlBlendDepth", tl.blendDepth);
            p.setUniform("uTlDetail", tl.detail);
            p.setUniform("uTlBaseTint", tl.baseTint);
            p.setUniform("uTlFadeDist", std::max(tl.detailFadeDistance, 1e-3f));
            // P6 hair / cloth lighting
            p.setUniform(p.uniformLocation("uHairShadingEnabled"), effectEnabled(Effect::HairShading) ? 1 : 0);
            p.setUniform("uHairParams", fuhgl::math::Vec4(std::max(hairShading.roughness, 0.05f), hairShading.shift,
                                                          std::max(hairShading.specular, 0.f), std::max(hairShading.backlit, 0.f)));
            p.setUniform("uHairScatter", std::clamp(hairShading.scatter, 0.f, 1.f));
            p.setUniform(p.uniformLocation("uClothShadingEnabled"), effectEnabled(Effect::ClothShading) ? 1 : 0);
            p.setUniform("uClothParams", fuhgl::math::Vec4(std::max(clothShading.sheen, 0.f),
                                                           std::clamp(clothShading.sheenRoughness, 0.07f, 1.f),
                                                           std::clamp(clothShading.sheenTint, 0.f, 1.f),
                                                           std::clamp(clothShading.wrap, 0.f, 1.f)));
            p.setUniform("uClothSpecular", std::max(clothShading.specular, 0.f));
            // P7 voxel GI (radiance volume on unit kVoxelGiUnit, bound with the probes)
            const bool vxOn = vxLightingOn_;
            p.setUniform(p.uniformLocation("uVxEnabled"), vxOn ? 1 : 0);
            p.setUniform(p.uniformLocation("uVxRadiance"), vxUnit_);
            if (vxOn) {
                const VoxelGrid& g = impl_->vxgi.grid();
                p.setUniform("uVxGrid", fuhgl::math::Vec4(g.origin.x, g.origin.y, g.origin.z, g.extent()));
                p.setUniform("uVxParams", fuhgl::math::Vec4(g.voxelSize, std::max(voxelGi.coneAperture, 0.05f),
                                                            std::max(voxelGi.maxDistance, 0.05f) * g.extent(),
                                                            std::max(voxelGi.normalOffset, 0.f)));
                p.setUniform("uVxLevels", static_cast<float>(impl_->vxgi.levels()));
                p.setUniform("uVxShade", fuhgl::math::Vec4(std::max(voxelGi.intensity, 0.f), std::clamp(voxelGi.occlusion, 0.f, 1.f),
                                                           std::max(voxelGi.specular, 0.f), 0.f));
            }
            const SurfaceWearSettings& sw = surfaceWear;
            p.setUniform(p.uniformLocation("uSurfaceWearEnabled"), effectEnabled(Effect::SurfaceWear) ? 1 : 0);
            p.setUniform("uSwMask", static_cast<unsigned>(sw.materialMask));
            p.setUniform("uSwEdge", sw.edge);
            p.setUniform("uSwGrime", sw.grime);
            p.setUniform("uSwMoss", sw.moss);
            p.setUniform("uSwDust", sw.dust);
            p.setUniform("uSwRadius", std::max(sw.radius, 1e-4f));
            p.setUniform("uSwGrimeColor", lin(sw.grimeColor));
            p.setUniform("uSwMossColor", lin(sw.mossColor));
            p.setUniform("uSwDustColor", lin(sw.dustColor));
            p.setUniform("uSwTexel", fuhgl::math::Vec2(1.f / static_cast<float>(internalWidth_),
                                                       1.f / static_cast<float>(internalHeight_)));
            float pixelAngle = 0.001f;
            if (curScene_ && curScene_->camera) {
                const float p11 = curScene_->camera->projection(curScene_->aspect)(1, 1);
                if (p11 > 1e-6f) pixelAngle = 2.f / (p11 * static_cast<float>(internalHeight_));
            }
            p.setUniform("uSwPixelAngle", pixelAngle);
        }
        // G38 bridge waterline (wet algae band just above the water on bridge matId 10)
        p.setUniform("uWaterLevelWorld", waterLevelWorld);
        p.setUniform("uBridgeWaterline",
                     effectEnabled(Effect::Weathering) ? bridgeWaterlineStrength : 0.f);
        p.setUniform(p.uniformLocation("uShadowMap"), fuhgl::render::kTextureUnitShadowMap);
        p.setUniform(p.uniformLocation("uShadowMapArray"), fuhgl::render::kTextureUnitShadowMapArray);
        p.setUniform(p.uniformLocation("uShadowMoments"), fuhgl::render::kTextureUnitShadowMoments);
        p.setUniform(p.uniformLocation("uShadowMomentsArray"), fuhgl::render::kTextureUnitShadowMomentsArray);
        p.setUniform(p.uniformLocation("uShadowCube"), fuhgl::render::kTextureUnitShadowCube);
        p.setUniform(p.uniformLocation("uShadowCubeMoments"), fuhgl::render::kTextureUnitShadowCubeMoments);
        p.setUniform(p.uniformLocation("uSceneDepth"), 5); // = uGDepth
        p.setUniform(p.uniformLocation("uIrradianceMap"), fuhgl::render::kTextureUnitIrradiance);
        p.setUniform(p.uniformLocation("uPrefilterMap"), fuhgl::render::kTextureUnitPrefilter);
        p.setUniform(p.uniformLocation("uBrdfLut"), fuhgl::render::kTextureUnitBrdfLut);
        p.setUniform(p.uniformLocation("uSkyCube"), kTextureUnitSkyCube);
        p.setUniform(p.uniformLocation("uUseSkyCube"), skyCube_ ? 1 : 0);
        // G7 light probes
        for (int i = 0; i < probes::LightProbeGrid::kTextureCount; ++i) {
            char name[16];
            std::snprintf(name, sizeof(name), "uProbe%d", i);
            p.setUniform(p.uniformLocation(name), probes::LightProbeGrid::kFirstTextureUnit + i);
        }
        p.setUniform(p.uniformLocation("uProbesEnabled"), probesOn ? 1 : 0);
        if (probesOn) {
            const fuhgl::math::Vec3 c = curProbes_->cell();
            p.setUniform("uProbeMin", curProbes_->min());
            p.setUniform("uProbeCellInv", fuhgl::math::Vec3{1.f / c.x, 1.f / c.y, 1.f / c.z});
            p.setUniform("uProbeMaxCoord",
                         fuhgl::math::Vec3{static_cast<float>(curProbes_->nx() - 1),
                                           static_cast<float>(curProbes_->ny() - 1),
                                           static_cast<float>(curProbes_->nz() - 1)});
        }
        p.setUniform("uProbeStrength", lightProbeStrength);
        p.setUniform("uInvViewProj", s.camera->viewProj(s.aspect).inverse());
        p.setUniform("uCamPos", s.camera->eye());
        p.setUniform("uAmbient", s.ambient);
        p.setUniform(p.uniformLocation("uMultiScatter"), lighting.multiScatter ? 1 : 0);
        p.setUniform(p.uniformLocation("uSpecOcclusion"), lighting.specularOcclusion ? 1 : 0);
        p.setUniform(p.uniformLocation("uHemiAmbient"), lighting.hemisphereAmbient ? 1 : 0);
        p.setUniform("uHemiGround", lighting.hemisphereGround);
        p.setUniform("uMinRoughness", lighting.minRoughness);
        p.setUniform("uLightCount", static_cast<int>(std::min(s.lights.size(), static_cast<std::size_t>(fuhgl::render::kMaxLights))));
        p.setUniform(p.uniformLocation("uClLights"), kClUnitLights);
        p.setUniform(p.uniformLocation("uClTable"), kClUnitTable);
        p.setUniform(p.uniformLocation("uClIndex"), kClUnitIndex);
        p.setUniform(p.uniformLocation("uClustered"), clusterOn ? 1 : 0);
        if (clusterOn) {
            const LightClusters& cl = im.clusters;
            const fuhgl::math::Mat4 vw = s.camera->view();
            p.setUniform(p.uniformLocation("uClNx"), cl.nx());
            p.setUniform(p.uniformLocation("uClCells"), cl.nx() * cl.ny());
            p.setUniform(p.uniformLocation("uClTableAt"), clBase[0]);
            p.setUniform(p.uniformLocation("uClIndexAt"), clBase[1]);
            p.setUniform(p.uniformLocation("uClTilePx"), cl.tilePx());
            p.setUniform(p.uniformLocation("uClSlices"), cl.nz());
            p.setUniform(p.uniformLocation("uClGlobalCount"), cl.globalCount());
            p.setUniform("uClZNear", cl.zNear());
            p.setUniform("uClLogRatio", std::log(cl.zFar() / cl.zNear()));
            p.setUniform("uClViewZ", fuhgl::math::Vec4{vw(0, 2), vw(1, 2), vw(2, 2), vw(3, 2)});
        }
        p.setUniform("uSkyTop", skyTop);
        p.setUniform("uSkyBottom", skyBottom);
        p.setUniform("uFogColor", s.fogColor);
        p.setUniform("uFogDensity", s.fogDensity);
        p.setUniform("uSunDir", s.sunDirection);
        p.setUniform("uSunColor", s.sunColor);
        p.setUniform("uSunCos", s.sunCos);
        // G38 weather block for the procedural sky (Effect::Sky) + lightning sky flash;
        // without an active WeatherSystem the default (clear) params are used
        {
            const weather::WeatherParams defW;
            const weather::WeatherParams& w = curWeather_ ? curWeather_->params() : defW;
            p.setUniform(p.uniformLocation("uSkyEnabled"), effectEnabled(Effect::Sky) ? 1 : 0);
            p.setUniform("uCloudCoverage", w.cloudCoverage);
            p.setUniform("uCloudDensity", w.cloudDensity);
            p.setUniform("uStormIntensity", w.stormIntensity);
            p.setUniform("uWindSpeed", w.windSpeed);
            p.setUniform("uWindDir", w.windDirection);
            p.setUniform("uSkyTime", skyTime);
            p.setUniform("uSunVisibility", w.sunVisibility);
            const float flash = (curWeather_ && effectEnabled(Effect::Lightning))
                                    ? curWeather_->lightningFlash() : 0.f;
            p.setUniform(p.uniformLocation("uLightningEnabled"), effectEnabled(Effect::Lightning) ? 1 : 0);
            p.setUniform("uLightningFlash", flash);
            p.setUniform("uFlashTint", fuhgl::math::Vec3{0.75f, 0.82f, 1.0f});
            // night sky: moon + stars from the weather state (none without a weather system)
            p.setUniform("uMoonDir", curWeather_ ? curWeather_->moonDirection() : fuhgl::math::Vec3{0.f, -1.f, 0.f});
            p.setUniform("uMoonIllum", curWeather_ ? curWeather_->moonIllumination() * curWeather_->nightFactor() : 0.f);
            p.setUniform("uStarVis", curWeather_ ? curWeather_->starVisibility() : 0.f);
            p.setUniform(p.uniformLocation("uCloudVolumetric"), volumetricClouds ? 1 : 0);
            p.setUniform(p.uniformLocation("uCloudSteps"), volumetricCloudSteps);
        }
        p.setUniform(p.uniformLocation("uEnvEnabled"), (s.env && effectEnabled(Effect::Ibl)) ? 1 : 0);
        p.setUniform("uPrefilterMaxLod", s.env ? static_cast<float>(s.env->prefilterMaxLod()) : 0.f);
        // G38: a static (daytime) sky probe follows the weather's sky brightness (night, clouds)
        p.setUniform("uEnvIntensity", (s.env ? s.env->intensity : 1.f) *
                                          (curWeather_ ? curWeather_->environmentLightScale() : 1.f));
        const bool csm = s.cascades && s.cascades->cascadeCount() > 0;
        if (s.shadowMap || csm) {
            p.setUniform(p.uniformLocation("uShadowEnabled"), 1);
            p.setUniform("uShadowStrength", s.shadowStrength);
            if (csm) {
                p.setUniform(p.uniformLocation("uShadowMode"), 1);
                p.setUniform(p.uniformLocation("uCascadeCount"), s.cascades->cascadeCount());
                p.setUniform(p.uniformLocation("uCascadeSplits"), s.cascades->cascadeCount() + 1,
                             s.cascades->splits().data());
                p.setUniform(p.uniformLocation("uLightVPs"), s.cascades->cascadeCount(), &s.cascades->cascadeVP(0));
            } else {
                p.setUniform(p.uniformLocation("uShadowMode"), 0);
                p.setUniform("uLightVP", s.lightVP);
            }
        } else {
            p.setUniform(p.uniformLocation("uShadowEnabled"), 0);
            p.setUniform(p.uniformLocation("uShadowMode"), 0);
        }
        // --- F45 shadow-kit filter/params (GLSL: fuhgl::render::kSkFuncs) ---
        p.setUniform(p.uniformLocation("uShadowFilterMode"), static_cast<int>(shadowFilter));
        p.setUniform("uShadowBlend", shadowCascadeBlend);
        p.setUniform("uLightSize", shadowLightSize);
        p.setUniform("uShadowWorldWidth", shadowRadius_ * 2.f);
        p.setUniform("uMinVariance", shadowMinVariance);
        p.setUniform("uPcfRadius", shadowPcfRadius);
        p.setUniform("uShadowRotation", static_cast<float>(temporal_.frameIndex() % 64) * 0.7f);
        const float mapSize = csm ? static_cast<float>(s.cascades->size())
                                  : static_cast<float>(s.shadowMap ? s.shadowMap->size() : 1024);
        p.setUniform("uNormalOffset", shadowNormalOffset * (shadowRadius_ * 2.f / mapSize));
        // point-light cube shadow (F46)
        if (activePointShadowLightIndex_ >= 0 && activePointShadowLightIndex_ < static_cast<int>(s.lights.size())) {
            p.setUniform(p.uniformLocation("uPointShadows"), 1);
            p.setUniform(p.uniformLocation("uPointShadowLightIndex"), activePointShadowLightIndex_);
            p.setUniform("uPointShadowStrength", pointShadowStrength_);
            p.setUniform("uPointShadowRadius", shadowLightSize * 0.02f + 0.01f);
            p.setUniform("uLightPos", s.lights[static_cast<std::size_t>(activePointShadowLightIndex_)].position);
            p.setUniform("uShadowFar", pointShadowMap_.farPlane());
            p.setUniform("uShadowNear", pointShadowMap_.nearPlane());
        } else {
            p.setUniform(p.uniformLocation("uPointShadows"), 0);
        }
        { // lamp shadows: which light uses which layers
            int n = 0;
            for (int k = 0; lampCount_ > 0 && k < lampShadows_; ++k) {
                const LampShadow& slot = lampSlots_[static_cast<std::size_t>(k)];
                if (slot.light < 0 || slot.drawn == 0) continue;
                const std::string at = "[" + std::to_string(n++) + "]";
                p.setUniform(("uLampShadowSlot" + at).c_str(), fuhgl::math::Vec3{static_cast<float>(slot.light), static_cast<float>(k * 6), slot.shown * lampShadowStrength});
                p.setUniform(("uLampShadowAt" + at).c_str(), fuhgl::math::Vec4{slot.position.x, slot.position.y, slot.position.z, slot.reach});
            }
            p.setUniform(p.uniformLocation("uLampShadows"), n);
            p.setUniform("uLampShadowNear", std::max(0.02f, lampShadowNear));
            p.setUniform("uLampShadowSoft", lampShadowSoftness / static_cast<float>(std::max(1, lampShadowMap_.size())));
        }
        // contact shadows (F46): raymarch against the G-buffer depth in the lighting pass
        // (also without any shadow map: the view and the light must be known then too)
        p.setUniform("uView", s.camera->view());
        p.setUniform(p.uniformLocation("uShadowLightIndex"), s.shadowLightIndex);
        p.setUniform(p.uniformLocation("uContactShadows"), contactShadowsEnabled ? 1 : 0);
        p.setUniform("uContactShadowStrength", contactShadowStrength);
        p.setUniform("uContactShadowMaxDist", contactShadowMaxDist);
        p.setUniform("uContactShadowThickness", contactShadowThickness);
        p.setUniform(p.uniformLocation("uContactShadowSteps"), contactShadowSteps);
        p.setUniform("uProj", s.camera->projection(s.aspect));
        p.setUniform("uCsZNear", s.camera->zNear());
        p.setUniform("uCsZFar", s.camera->zFar());
    });
}

// G16 SSR pass: raymarch the reflection vector against the G-buffer depth, add the hit HDR
// color masked by fresnel/roughness/edge-fade. Plain copy when Effect::Ssr is off.
// G34 screen-space GI pass: lit HDR + albedo + G-buffer -> HDR + single-bounce indirect
// (hdr -> hdrG, which the SSR pass then consumes). Plain copy when Effect::Gi is off.
void DeferredRenderer::drawGi(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, "hdr");
    ctx.bindInput(1, "gAlbedo");
    ctx.bindInput(2, "gNormal");
    ctx.bindInput(3, "gDepth");
    const fuhgl::render::SceneView& s = *curScene_;
    const bool on = effectEnabled(Effect::Gi);
    drawFs(impl_->giMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uHdr"), 0);
        p.setUniform(p.uniformLocation("uGAlbedo"), 1);
        p.setUniform(p.uniformLocation("uGNormal"), 2);
        p.setUniform(p.uniformLocation("uGDepth"), 3);
        p.setUniform(p.uniformLocation("uGiEnabled"), on ? 1 : 0);
        p.setUniform("uInvViewProj", s.camera->viewProj(s.aspect).inverse());
        p.setUniform("uViewProj", s.camera->viewProj(s.aspect)); // non-jittered
        p.setUniform("uStrength", giStrength);
        p.setUniform(p.uniformLocation("uCones"), std::min(std::max(giCones, 1), 4));
        p.setUniform(p.uniformLocation("uSteps"), std::min(std::max(giSteps, 1), 32));
        p.setUniform("uMaxDist", giMaxDist);
        p.setUniform("uThickness", giThickness);
        p.setUniform("uRotSeed", static_cast<float>(temporal_.frameIndex() % 64) * 0.7f);
    });
}

// G22 / G38 wetness uniforms (kLightFragWetness) — shared by the lighting and the SSR pass, so
// the reflections see the same wet roughness / puddles as the shading
void DeferredRenderer::setWetnessUniforms(fuhgl::Program& p) const {
    // G22 wetness (G38: the lagged ground wetness of the weather state wins when set)
    float wetAmt = wetnessAmount;
    if (curWeather_) wetAmt = std::max(wetAmt, curWeather_->params().wetness);
    p.setUniform(p.uniformLocation("uWetnessEnabled"), effectEnabled(Effect::Wetness) ? 1 : 0);
    p.setUniform("uWetness", wetAmt);
    p.setUniform("uWetnessPuddle", wetnessPuddle);
    p.setUniform("uWetnessNoiseScale", wetnessNoiseScale);
    // per-pixel wetness from the sim field atlas (unit 29; falls back to the global amount)
    {
        constexpr int kWetSimUnit = 29;
        bool simOn = false;
        if (wetnessFromSimField && simFields_ && simFields_->texture() != nullptr) {
            auto& f = fuhgl::gl::functions();
            fuhgl::gl::GLint maxUnits = 0;
            f.glGetIntegerv(fuhgl::gl::GL_MAX_TEXTURE_IMAGE_UNITS, &maxUnits);
            simOn = maxUnits > kWetSimUnit;
            if (simOn) {
                fuhgl::gl::activeTexture(fuhgl::gl::GL_TEXTURE0 + kWetSimUnit);
                f.glBindTexture(fuhgl::gl::GL_TEXTURE_2D, simFields_->texture()->id());
                p.setUniform("uWetSimGrid", simFields_->gridSize());
                p.setUniform("uWetSimOriginCell", fuhgl::math::Vec3(simFields_->origin().x, simFields_->origin().y,
                                                                    simFields_->cellSize()));
            }
        }
        p.setUniform(p.uniformLocation("uWetSim"), simOn ? kWetSimUnit : 0);
        p.setUniform(p.uniformLocation("uWetSimOn"), simOn ? 1 : 0);
    }
    {
        float ws[kWetSurfaceSlots * 3];
        for (int i = 0; i < kWetSurfaceSlots; ++i) {
            ws[i * 3] = wetSurfaces_[i].gloss;
            ws[i * 3 + 1] = wetSurfaces_[i].darken;
            ws[i * 3 + 2] = wetSurfaces_[i].puddle;
        }
        p.setUniform(p.uniformLocation("uWetSurf"), kWetSurfaceSlots * 3, ws);
        p.setUniform(p.uniformLocation("uWetVegAuto"), wetnessVegetationFromAlbedo ? 1 : 0);
    }
}

void DeferredRenderer::drawSsr(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("hdrG")); // G34: hdr + GI (or hdr when the gi pass was bypassed)
    ctx.bindInput(1, "gNormal");
    ctx.bindInput(2, "gDepth");
    ctx.bindInput(3, "gPbr");
    ctx.bindInput(4, "gAlbedo"); // G38: wetness (vegetation by albedo)
    ctx.bindInput(5, "gMatId");  // G38: wetness per material ID
    const fuhgl::render::SceneView& s = *curScene_;
    const bool on = effectEnabled(Effect::Ssr);
    drawFs(impl_->ssrMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uHdr"), 0);
        p.setUniform(p.uniformLocation("uGNormal"), 1);
        p.setUniform(p.uniformLocation("uGDepth"), 2);
        p.setUniform(p.uniformLocation("uGPbr"), 3);
        p.setUniform(p.uniformLocation("uGAlbedoW"), 4);
        p.setUniform(p.uniformLocation("uGMatIdW"), 5);
        setWetnessUniforms(p);
        p.setUniform(p.uniformLocation("uSsrEnabled"), on ? 1 : 0);
        p.setUniform("uInvViewProj", s.camera->viewProj(s.aspect).inverse());
        p.setUniform("uViewProj", s.camera->viewProj(s.aspect)); // non-jittered
        p.setUniform("uCamPos", s.camera->eye());
        p.setUniform(p.uniformLocation("uMaxSteps"), std::min(std::max(ssrMaxSteps, 1), 128));
        p.setUniform("uThickness", ssrThickness);
        p.setUniform("uMaxDist", ssrMaxDist);
        // G22: wetness adds reflection strength on top of the manual ssrWetnessBoost
        // (G38: the weather's lagged ground wetness counts too)
        float wetAmtSsr = wetnessAmount;
        if (curWeather_) wetAmtSsr = std::max(wetAmtSsr, curWeather_->params().wetness);
        const float wetBoost = ssrWetnessBoost + (effectEnabled(Effect::Wetness) ? wetAmtSsr : 0.f);
        p.setUniform("uStrength", ssrStrength * (1.f + wetBoost));
        p.setUniform("uZNear", s.camera->zNear());
        p.setUniform("uZFar", s.camera->zFar());
    });
}

// G21 volumetric fog/clouds pass: raymarch the view ray through the 3D-noise volume
// (height falloff + fBm), accumulate transmittance + Henyey-Greenstein sun scattering and
// ambient, output hdr * T + inscatter (hdrP -> hdrV, which bloom then consumes). Plain copy
// when Effect::VolumetricFog is off.
void DeferredRenderer::drawVolumetric(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("hdrGl")); // G44/G45 transparents
    ctx.bindInput(1, "gDepth");
    const fuhgl::render::SceneView& s = *curScene_;
    const bool on = effectEnabled(Effect::VolumetricFog);
    // the volume scatters the sky ambient: the weather's (day/dusk/night) when one is active,
    // else the static sky gradient
    const fuhgl::math::Vec3 ambient = curWeather_ ? s.ambient : (skyTop + skyBottom) * 0.25f;
    // G38: an active WeatherSystem drives the volume coverage/density (storm clouds build
    // up in the volume too) via the same mapping as WeatherSystem::applyTo(EffectParams)
    float weatherDensity = volumetricDensity;
    float weatherCloudiness = volumetricCloudiness;
    float weatherStrength = volumetricStrength;
    if (curWeather_) curWeather_->applyVolumetricParams(weatherDensity, weatherCloudiness, weatherStrength);
    drawFs(impl_->volumetricMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uHdr"), 0);
        p.setUniform(p.uniformLocation("uGDepth"), 1);
        p.setUniform(p.uniformLocation("uFogEnabled"), on ? 1 : 0);
        p.setUniform("uInvViewProj", s.camera->viewProj(s.aspect).inverse());
        p.setUniform("uCamPos", s.camera->eye());
        p.setUniform("uSunDir", s.sunDirection);
        p.setUniform("uSunColor", s.sunColor);
        p.setUniform("uAmbient", ambient);
        p.setUniform("uDensity", weatherDensity);
        p.setUniform("uCloudiness", weatherCloudiness);
        p.setUniform("uHeightFalloff", volumetricHeightFalloff);
        p.setUniform("uNoiseScale", volumetricNoiseScale);
        p.setUniform("uAnisotropy", volumetricAnisotropy);
        p.setUniform("uMaxDist", volumetricMaxDist);
        p.setUniform("uStrength", weatherStrength);
        p.setUniform(p.uniformLocation("uSteps"), std::min(std::max(volumetricSteps, 1), 64));
        p.setUniform("uTime", volumetricTime);
        // G38: lightning flash lights the fog volume (sky flash would be attenuated by T)
        const float flash = (curWeather_ && effectEnabled(Effect::Lightning))
                                ? curWeather_->lightningFlash() : 0.f;
        p.setUniform("uLightningFlash", flash);
        p.setUniform("uFlashTint", fuhgl::math::Vec3{0.75f, 0.82f, 1.0f});
        { // G44: the first 4 point lights scatter in the volume (opt-in: volumetricPointLights > 0)
            int pc = 0;
            for (const fuhgl::render::Light& l : s.lights) {
                if (volumetricPointLights <= 0.f) break;
                if (pc >= 4) break;
                if (l.type != fuhgl::render::LightType::Point) continue;
                char nP[32], nC[32];
                std::snprintf(nP, sizeof(nP), "uPointPos[%d]", pc);
                std::snprintf(nC, sizeof(nC), "uPointCol[%d]", pc);
                p.setUniform(p.uniformLocation(nP), l.position);
                p.setUniform(p.uniformLocation(nC), l.color * (l.intensity * volumetricPointLights));
                ++pc;
            }
            p.setUniform(p.uniformLocation("uPointCount"), pc);
        }
        p.setUniform("uZNear", s.camera->zNear());
        p.setUniform("uZFar", s.camera->zFar());
    });
}

// G17 bloom pass: bright-pass + 9-tap blur + add on the HDR image (hdrV -> hdrB, which the
// TAA pass then blends temporally). Plain copy when Effect::Bloom is off.
void DeferredRenderer::drawBloom(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("hdrV"));
    const bool on = effectEnabled(Effect::Bloom);
    drawFs(impl_->bloomMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uSrc"), 0);
        p.setUniform(p.uniformLocation("uBloomEnabled"), on ? 1 : 0);
        p.setUniform("uThreshold", bloomThreshold);
        p.setUniform("uStrength", bloomStrength);
        p.setUniform("uRadius", bloomRadius);
        p.setUniform("uTexel", fuhgl::math::Vec2(1.f / static_cast<float>(internalWidth_),
                                                  1.f / static_cast<float>(internalHeight_)));
        // lightning glare: wide halo around the (very hot) bolt, strength follows the flash
        const float glare = (on && curWeather_ && effectEnabled(Effect::Lightning)) ? curWeather_->lightningFlash() : 0.f;
        p.setUniform("uGlare", glare);
        p.setUniform("uGlareRadius", 0.07f * static_cast<float>(internalHeight_));
    });
}

// G30 lens flare + anamorphic streaks pass: hdrB -> hdrF (the TAA pass blends hdrF). The
// sun's screen position comes from projecting SceneView::sunDirection at infinity
// (w = 0 direction; valid when the sun is in front of the camera). Plain copy when both
// Effect::LensFlare and Effect::Anamorphic are off.
void DeferredRenderer::drawFlare(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("hdrB"));
    const fuhgl::render::SceneView& s = *curScene_;
    const fuhgl::math::Mat4 vp = s.camera->viewProj(s.aspect); // non-jittered
    const fuhgl::math::Vec4 clip = vp * fuhgl::math::Vec4(s.sunDirection, 0.f);
    const bool sunValid = clip.w > 1e-3f;
    const fuhgl::math::Vec2 sunUV =
        sunValid ? fuhgl::math::Vec2(clip.x / clip.w * 0.5f + 0.5f, clip.y / clip.w * 0.5f + 0.5f)
                 : fuhgl::math::Vec2(0.f, 0.f);
    drawFs(impl_->flareMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uSrc"), 0);
        p.setUniform("uTexel", fuhgl::math::Vec2(1.f / static_cast<float>(internalWidth_),
                                                  1.f / static_cast<float>(internalHeight_)));
        p.setUniform("uSunUV", sunUV);
        p.setUniform(p.uniformLocation("uSunValid"), sunValid ? 1 : 0);
        p.setUniform(p.uniformLocation("uFlareEnabled"), effectEnabled(Effect::LensFlare) ? 1 : 0);
        p.setUniform(p.uniformLocation("uAnamorphicEnabled"), effectEnabled(Effect::Anamorphic) ? 1 : 0);
        p.setUniform("uFlareStrength", lensFlareStrength);
        p.setUniform("uFlareTint", lensFlareTint);
        p.setUniform("uAnamorphicStrength", anamorphicStrength);
        p.setUniform("uAnamorphicStretch", anamorphicStretch);
        p.setUniform("uAnamorphicThreshold", anamorphicThreshold);
        p.setUniform("uAnamorphicTint", anamorphicTint);
    });
}

void DeferredRenderer::drawTaa(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("hdrF")); // lighting + water + particles + G17 bloom + G30 flare/anamorphic
    ctx.bindInput(1, "gMotion");
    ctx.bindInput(2, "taa");
    ctx.bindInput(3, "gAlbedo");
    const bool taaOn = effectEnabled(Effect::Taa);
    const float alpha = (temporal_.frameIndex() == 0 || !taaOn) ? 1.f : taaBlend;
    drawFs(impl_->taaMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uCur"), 0);
        p.setUniform(p.uniformLocation("uMotion"), 1);
        p.setUniform(p.uniformLocation("uHist"), 2);
        p.setUniform(p.uniformLocation("uStill"), 3);
        p.setUniform("uMovingAlpha", taaMovingBlend);
        p.setUniform("uAlpha", alpha);
        p.setUniform("uTexel", fuhgl::math::Vec2(1.f / static_cast<float>(internalWidth_),
                                                  1.f / static_cast<float>(internalHeight_)));
    });
}

void DeferredRenderer::drawUpscale(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("taa"));
    const bool active = effectEnabled(Effect::Upscale) && renderScale_ < 1.f;
    drawFs(impl_->upscaleMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uSrc"), 0);
        p.setUniform("uSrcSize", fuhgl::math::Vec2(static_cast<float>(internalWidth_),
                                                   static_cast<float>(internalHeight_)));
        p.setUniform("uSharpen", upscaleSharpness);
        p.setUniform(p.uniformLocation("uMode"), active ? 1 : 0);
    });
}

// G10 DoF pass: hexagonal bokeh gather on the upscaled HDR image ("up" -> "dof"),
// CoC from the G-buffer depth; plain copy when Effect::Dof is off.
// G32 chromatic aberration pass: upscaled HDR -> ca (output resolution, feeds DoF).
// Radial R/B split around caCenter. Plain copy when Effect::ChromaticAberration is off.
void DeferredRenderer::drawCa(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("up"));
    const bool on = effectEnabled(Effect::ChromaticAberration);
    drawFs(impl_->caMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uSrc"), 0);
        p.setUniform(p.uniformLocation("uCaEnabled"), on ? 1 : 0);
        p.setUniform("uCaStrength", caStrength);
        p.setUniform("uCaCenter", caCenter);
    });
}

void DeferredRenderer::drawDof(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("ca")); // G32 output (or up when the ca pass was bypassed)
    ctx.bindInput(1, "gDepth");
    const bool on = effectEnabled(Effect::Dof);
    drawFs(impl_->dofMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uSrc"), 0);
        p.setUniform(p.uniformLocation("uGDepth"), 1);
        p.setUniform(p.uniformLocation("uDofEnabled"), on ? 1 : 0);
        if (curScene_ && curScene_->camera) {
            p.setUniform("uZNear", curScene_->camera->zNear());
            p.setUniform("uZFar", curScene_->camera->zFar());
        } else {
            p.setUniform("uZNear", 0.1f);
            p.setUniform("uZFar", 100.f);
        }
        p.setUniform("uFocusDist", dofFocusDist);
        p.setUniform("uDofStrength", dofStrength);
        p.setUniform("uMaxCoC", dofMaxCoC);
        p.setUniform("uBokehAngle", 0.35f);
        p.setUniform("uTexel", fuhgl::math::Vec2(width_ > 0 ? 1.f / static_cast<float>(width_) : 1.f,
                                                  height_ > 0 ? 1.f / static_cast<float>(height_) : 1.f));
    });
}

// G10 HUD: draws the debug panel (fps / frame ms / effect toggles) into the output.
// Called from render() after the post graph (not as a graph pass — see createInternal).
void DeferredRenderer::drawHud() {
    if (!effectEnabled(Effect::DebugHud) || !hud_.isCreated()) return;
    fuhgl::Framebuffer& out = impl_->output;
    out.bind();
    const fuhgl::gl::GLenum buf[1] = {fuhgl::gl::GL_COLOR_ATTACHMENT0};
    fuhgl::gl::drawBuffers(1, buf);
    fuhgl::gl::viewport(0, 0, width_, height_);
    hud_.draw(width_, height_, lastFrameMs_, *this);
    fuhgl::Framebuffer::unbind();
}

// P1 eye adaptation: HDR after TAA -> 1x1 "exposure" (feedback: previous value as uPrev).
// Center-weighted log2 luminance average, adapted with speedUp/speedDown per second.
void DeferredRenderer::drawExposure(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("taa"));
    ctx.bindInput(1, "exposure");
    const float dt = autoExposure.deltaTime >= 0.f ? autoExposure.deltaTime : frameDt_;
    const bool reset = exposureReset_;
    exposureReset_ = false;
    drawFs(impl_->exposureMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uHdr"), 0);
        p.setUniform(p.uniformLocation("uPrev"), 1);
        p.setUniform("uDt", dt);
        p.setUniform("uSpeedUp", autoExposure.speedUp);
        p.setUniform("uSpeedDown", autoExposure.speedDown);
        p.setUniform(p.uniformLocation("uReset"), reset ? 1 : 0);
        p.setUniform("uMinLog", kExposureMinLog);
        p.setUniform("uMaxLog", kExposureMaxLog);
    });
}

// G40: the tonemap pass now writes the graph resource "ldr" (output res); the graph binds
// the pass FBO + viewport, so this callback only binds inputs and draws the fullscreen pass.
// The "present" pass copies the final chain end (usually "ldr") into output().
void DeferredRenderer::drawTonemap(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainSource("dof")); // upscaled + G10 DoF
    ctx.bindInput(1, "gDepth"); // for the god-ray occlusion
    ctx.bindInput(2, "exposure"); // P1 adapted luminance (only read while autoExposure is on)
    // sun screen position for the god rays (behind the camera -> rays off)
    float rayStrength = 0.f;
    fuhgl::math::Vec2 sunScreen{-10.f, -10.f};
    if (godRays.enabled && curScene_ && curScene_->camera) {
        const fuhgl::render::SceneView& s = *curScene_;
        const fuhgl::math::Vec4 clip =
            s.camera->viewProj(s.aspect) * fuhgl::math::Vec4{s.sunDirection.x, s.sunDirection.y, s.sunDirection.z, 0.f};
        if (clip.w > 0.f) {
            sunScreen = {clip.x / clip.w * 0.5f + 0.5f, clip.y / clip.w * 0.5f + 0.5f};
            rayStrength = godRays.strength;
        }
    }
    drawFs(impl_->tonemapMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uHdr"), 0);
        p.setUniform(p.uniformLocation("uGDepth"), 1);
        // G38: an active WeatherSystem scales the exposure (storms darken the frame)
        p.setUniform("uExposure", exposure * (curWeather_ ? curWeather_->exposureScale() : 1.f));
        p.setUniform(p.uniformLocation("uUseTonemap"), effectEnabled(Effect::Tonemap) ? 1 : 0);
        p.setUniform(p.uniformLocation("uOperator"), static_cast<int>(tonemapOperator)); // G23
        p.setUniform("uSunScreen", sunScreen);
        p.setUniform("uRayStrength", rayStrength);
        p.setUniform("uRayDecay", godRays.decay);
        p.setUniform("uRaySamples", godRays.samples);
        // P1 camera post: eye adaptation, vignette, film grain
        p.setUniform(p.uniformLocation("uExposureTex"), 2);
        p.setUniform(p.uniformLocation("uAutoExposure"), effectEnabled(Effect::AutoExposure) ? 1 : 0);
        p.setUniform("uAeKeyLog", std::log2(std::max(autoExposure.key, 1e-6f)));
        p.setUniform("uAeMinEv", autoExposure.minEv);
        p.setUniform("uAeMaxEv", std::max(autoExposure.maxEv, autoExposure.minEv));
        p.setUniform("uVignette", effectEnabled(Effect::Vignette) ? std::clamp(cameraLook.vignette, 0.f, 1.f) : 0.f);
        p.setUniform("uAspect", static_cast<float>(width_) / static_cast<float>(std::max(height_, 1)));
        p.setUniform("uGrain", effectEnabled(Effect::FilmGrain) ? std::max(cameraLook.grain, 0.f) : 0.f);
        p.setUniform("uFrame", static_cast<unsigned>(++grainFrame_));
    });
}

// G40 comic/cel look pass: previous final-chain output -> "comic" (Effect::ComicLook).
// Posterized colors + ink edges from the G-buffer normal/depth; plain copy when off.
void DeferredRenderer::drawComic(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, chainInputBefore(customPasses_.size())); // previous chain pass output, or "ldr"
    ctx.bindInput(1, "gNormal");
    ctx.bindInput(2, "gDepth");
    ctx.bindInput(3, "gPbr");
    ctx.bindInput(4, "gMatId");
    drawFs(impl_->comicMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uGMatId"), 4);
        p.setUniform("uFigureIds", fuhgl::math::Vec2(static_cast<float>(comicFigureFirst), static_cast<float>(std::max(comicFigureFirst, comicFigureLast))));
        p.setUniform("uFigureLook", fuhgl::math::Vec2(std::clamp(comicFigureInk, 0.f, 1.f), std::max(comicFigureLift, 0.f)));
        p.setUniform("uFigureRim", comicFigureRim);
        p.setUniform(p.uniformLocation("uGPbr"), 3);
        p.setUniform("uPlantInk", std::clamp(comicPlantInk, 0.f, 1.f));
        p.setUniform("uInkFade", std::max(comicInkFade, 0.f));
        p.setUniform(p.uniformLocation("uKeepHue"), comicKeepHue ? 1 : 0);
        p.setUniform(p.uniformLocation("uSrc"), 0);
        p.setUniform(p.uniformLocation("uGNormal"), 1);
        p.setUniform(p.uniformLocation("uGDepth"), 2);
        p.setUniform(p.uniformLocation("uComicEnabled"), effectEnabled(Effect::ComicLook) ? 1 : 0);
        p.setUniform("uLevels", std::max(comicLevels, 2.f));
        p.setUniform("uEdgeStrength", comicEdgeStrength);
        p.setUniform("uEdgeThreshold", comicEdgeThreshold);
        p.setUniform("uSaturation", comicSaturation);
        p.setUniform("uInkColor", comicInkColor);
        fuhgl::math::Vec3 rim{0.f, 0.f, 0.f};
        fuhgl::math::Vec2 rimStep{0.f, 0.f};
        if (curScene_ && curScene_->camera && comicRimWidth > 0.f) {
            // Direction of the light on screen; none when it stands behind the viewer's axis.
            const auto view = curScene_->camera->view();
            const auto& l = curScene_->sunDirection;
            const float x = view(0, 0) * l.x + view(0, 1) * l.y + view(0, 2) * l.z;
            const float y = view(1, 0) * l.x + view(1, 1) * l.y + view(1, 2) * l.z;
            const float len = std::sqrt(x * x + y * y);
            if (len > 0.05f) {
                rim = comicRimColor;
                rimStep = {x / len * comicRimWidth / std::max(1.f, static_cast<float>(internalWidth_)),
                           y / len * comicRimWidth / std::max(1.f, static_cast<float>(internalHeight_))};
            }
        }
        p.setUniform("uRimColor", rim);
        p.setUniform("uRimStep", rimStep);
        p.setUniform("uTexelG", fuhgl::math::Vec2(internalWidth_ > 0 ? 1.f / static_cast<float>(internalWidth_) : 1.f,
                                                  internalHeight_ > 0 ? 1.f / static_cast<float>(internalHeight_) : 1.f));
        if (curScene_ && curScene_->camera) {
            p.setUniform("uZNear", curScene_->camera->zNear());
            p.setUniform("uZFar", curScene_->camera->zFar());
        } else {
            p.setUniform("uZNear", 0.1f);
            p.setUniform("uZFar", 100.f);
        }
    });
}

// G40 "present" pass: no outputs — copies the final chain end (finalChainOutput()) into the
// LDR output() FBO. Declared after every chain writer, so it runs last.
void DeferredRenderer::drawPresent(fuhgl::render::RenderGraph::PassContext& ctx) {
    ctx.bindInput(0, finalChainOutput());
    fuhgl::Framebuffer& out = impl_->output;
    out.bind();
    const fuhgl::gl::GLenum buf[1] = {fuhgl::gl::GL_COLOR_ATTACHMENT0};
    fuhgl::gl::drawBuffers(1, buf);
    fuhgl::gl::viewport(0, 0, width_, height_);
    drawFs(impl_->copyMat, [&](fuhgl::Program& p) {
        p.setUniform(p.uniformLocation("uSrc"), 0);
        p.setUniform("uExactPixels", 0); // present may resample to the output size
    });
    fuhgl::Framebuffer::unbind();
}

// --- accessors -----------------------------------------------------------------------
fuhgl::Framebuffer& DeferredRenderer::output() { return impl_->output; }
const fuhgl::Texture& DeferredRenderer::texAlbedo() const { return msaa_ > 0 ? impl_->rAlbedo : impl_->texAlbedo; }
const fuhgl::Texture& DeferredRenderer::texNormal() const { return msaa_ > 0 ? impl_->rNormal : impl_->texNormal; }
const fuhgl::Texture& DeferredRenderer::texPbr() const { return msaa_ > 0 ? impl_->rPbr : impl_->texPbr; }
const fuhgl::Texture& DeferredRenderer::texEmissive() const { return msaa_ > 0 ? impl_->rEmissive : impl_->texEmissive; }
const fuhgl::Texture& DeferredRenderer::texMotion() const { return msaa_ > 0 ? impl_->rMotion : impl_->texMotion; }
const fuhgl::Texture& DeferredRenderer::texMaterialId() const { return msaa_ > 0 ? impl_->rMatId : impl_->texMatId; }
const fuhgl::Texture& DeferredRenderer::texDepth() const { return impl_->texDepth; }
const fuhgl::Texture& DeferredRenderer::hdrTexture() const { return *impl_->post.texture("hdr"); }
const fuhgl::Texture& DeferredRenderer::texSsao() const { return *impl_->post.texture("ssao"); }
const fuhgl::Texture& DeferredRenderer::reflectionTexture() const { return impl_->reflColor; }
fuhgl::render::RenderGraph& DeferredRenderer::postGraph() { return impl_->post; }

// --- G40: custom post passes -----------------------------------------------------------
void DeferredRenderer::setTransientAliasing(bool on) {
    transientAliasing_ = on;
#ifdef FUHGL_RENDER_GRAPH_F48
    if (impl_ && width_ > 0) impl_->post.setAliasingEnabled(on); // re-planned at the next frame
#endif
}

bool DeferredRenderer::transientAliasing() const {
#ifdef FUHGL_RENDER_GRAPH_F48
    return transientAliasing_;
#else
    return false; // FuhGLCore without F48: one texture per resource
#endif
}

RenderGraphInfo DeferredRenderer::postGraphInfo() const {
    RenderGraphInfo info = graphDecl_;
    info.order = impl_ ? impl_->post.order() : std::vector<int>{};
#ifdef FUHGL_RENDER_GRAPH_F48
    if (impl_ && !info.passes.empty()) {
        info.allocatedTextures = impl_->post.allocatedTextureCount();
        info.allocatedBytes = impl_->post.allocatedTextureBytes();
        info.undeclaredReads = impl_->post.undeclaredReadCount();
        info.aliasing = impl_->post.aliasingEnabled();
    }
#endif
    const ProfileAccumulator& avg = profiler_.averages();
    for (RenderGraphInfo::Pass& p : info.passes) {
        if (const ScopeAverage* a = avg.find(p.name)) {
            p.cpuMs = a->cpuMs;
            p.gpuMs = a->gpuMs;
        }
    }
    return info;
}

RenderGraphInfo DeferredRenderer::frameGraphInfo() const {
    return postGraphInfo(); // A5: one graph — reflection/shadows/gbuffer are passes of it
}

bool DeferredRenderer::addPostPass(const PostPass& pass) {
    if (pass.name.empty() || pass.output.empty() || !pass.fn) {
        std::fprintf(stderr, "fuhglgraphics::DeferredRenderer::addPostPass: needs name, output and fn\n");
        return false;
    }
    for (const PostPass& p : customPasses_)
        if (p.name == pass.name || p.output == pass.output) {
            std::fprintf(stderr, "fuhglgraphics::DeferredRenderer::addPostPass: name/output of '%s' already registered\n",
                         pass.name.c_str());
            return false;
        }
    customPasses_.push_back(pass);
    if (width_ > 0) { // already created: structural change -> rebuild GL resources (like resize())
        temporal_.reset(TemporalReset::Resize);
        return createInternal();
    }
    return true;
}

bool DeferredRenderer::removePostPass(const std::string& name) {
    const auto it = std::find_if(customPasses_.begin(), customPasses_.end(),
                                 [&](const PostPass& p) { return p.name == name; });
    if (it == customPasses_.end()) return false;
    customPasses_.erase(it);
    if (width_ > 0) {
        temporal_.reset(TemporalReset::Resize);
        createInternal();
    }
    return true;
}

bool DeferredRenderer::setPostPassEnabled(const std::string& name, bool on) {
    for (PostPass& p : customPasses_)
        if (p.name == name) {
            p.enabled = on;
            if (width_ > 0) impl_->post.setPassEnabled(name, on); // runtime toggle, no rebuild
            return true;
        }
    return false;
}

const DeferredRenderer::PostPass* DeferredRenderer::postPass(const std::string& name) const {
    for (const PostPass& p : customPasses_)
        if (p.name == name) return &p;
    return nullptr;
}

std::vector<std::string> DeferredRenderer::postPassNames() const {
    std::vector<std::string> names;
    names.reserve(customPasses_.size());
    for (const PostPass& p : customPasses_) names.push_back(p.name);
    return names;
}

void DeferredRenderer::updatePassRouting() {
    chainAlias_.clear();
    for (RenderGraphInfo::Resource& r : graphDecl_.resources) r.aliasOf.clear();
    if (!impl_ || passRules_.size() != graphDecl_.passes.size()) return;
    for (int pi : impl_->post.order()) { // execution order: upstream aliases exist already
        const std::size_t k = static_cast<std::size_t>(pi);
        const PassRule& rule = passRules_[k];
        const bool on = !rule.active || rule.active();
        const RenderGraphInfo::Pass& p = graphDecl_.passes[k];
        impl_->post.setPassEnabled(p.name, on);
        if (!on && rule.passthrough && !p.outputs.empty() && !p.inputs.empty()) {
            const std::string src = chainSource(p.inputs[0]);
            chainAlias_[p.outputs[0]] = src;
            if (RenderGraphInfo::Resource* r = findDeclaredResource(p.outputs[0])) r->aliasOf = src;
        }
    }
}

std::string DeferredRenderer::chainSource(const std::string& name) const {
    std::string cur = name;
    for (int guard = 0; guard < 64; ++guard) { // alias chains are acyclic (built in order)
        const auto it = chainAlias_.find(cur);
        if (it == chainAlias_.end()) break;
        cur = it->second;
    }
    return cur;
}

RenderGraphInfo::Resource* DeferredRenderer::findDeclaredResource(const std::string& name) {
    for (RenderGraphInfo::Resource& r : graphDecl_.resources)
        if (r.name == name) return &r;
    return nullptr;
}

std::string DeferredRenderer::chainInputBefore(std::size_t index) const {
    for (std::size_t i = index; i-- > 0;)
        if (customPasses_[i].enabled) return customPasses_[i].output;
    return "ldr";
}

std::string DeferredRenderer::finalChainOutput() const {
    if (comicEnabled_ && effectSupported(Effect::ComicLook)) return "comic";
    return chainInputBefore(customPasses_.size());
}

void DeferredRenderer::setWaterReflectionScale(float scale) {
    const float s = scale < 0.1f ? 0.1f : (scale > 1.f ? 1.f : scale);
    if (s == waterReflectionScale || width_ <= 0) {
        waterReflectionScale = s;
        return;
    }
    waterReflectionScale = s;
    temporal_.reset(TemporalReset::Resize);
    createInternal();
}

// --- effects (F39/F40-style gating) ---------------------------------------------------
void DeferredRenderer::gate(Effect e, bool& flag) {
    if (flag && !effectSupported(e)) {
        const std::uint64_t bit = std::uint64_t{1} << static_cast<int>(e);
        if (!(warnedMask_ & bit)) {
            warnUnsupported("fuhglgraphics::DeferredRenderer", e, glMajor_, glMinor_);
            warnedMask_ |= bit;
        }
        flag = false;
    }
}

void DeferredRenderer::applyCapabilities() {
    gate(Effect::Taa, taaEnabled_);
    gate(Effect::Upscale, upscaleEnabled_);
    gate(Effect::Tonemap, tonemapEnabled_);
    gate(Effect::Shadows, shadows_);
    gate(Effect::CsmShadows, csmEnabled_);
    gate(Effect::Ibl, iblEnabled_);
    gate(Effect::PointShadows, pointShadows_);
    gate(Effect::ContactShadows, contactShadowsEnabled);
    gate(Effect::Particles, particlesEnabled_);
    gate(Effect::LightProbes, lightProbesEnabled_);
    gate(Effect::Decals, decalsEnabled_);
    gate(Effect::Dof, dofEnabled_);
    gate(Effect::DebugHud, hudEnabled_);
    gate(Effect::Water, waterEnabled_);
    gate(Effect::GpuSkinning, gpuSkinningEnabled_);
    gate(Effect::Ssao, ssaoEnabled_);
    gate(Effect::Ssr, ssrEnabled_);
    gate(Effect::Bloom, bloomEnabled_);
    gate(Effect::VolumetricFog, volumetricEnabled_);
    gate(Effect::Wetness, wetnessEnabled_);
    gate(Effect::LensFlare, lensFlareEnabled_);
    gate(Effect::Anamorphic, anamorphicEnabled_);
    gate(Effect::Hbao, hbaoEnabled_);
    gate(Effect::ChromaticAberration, caEnabled_);
    gate(Effect::Subsurface, sssEnabled_);
    gate(Effect::Gi, giEnabled_);
    gate(Effect::Weathering, weatheringEnabled_);
    gate(Effect::Sky, skyEnabled_);
    gate(Effect::Lightning, lightningEnabled_);
    gate(Effect::ComicLook, comicEnabled_);
    gate(Effect::AutoExposure, autoExposureEnabled_);
    gate(Effect::Vignette, vignetteEnabled_);
    gate(Effect::FilmGrain, filmGrainEnabled_);
    gate(Effect::TerrainLayers, terrainLayersEnabled_);
    gate(Effect::SurfaceWear, surfaceWearEnabled_);
    gate(Effect::Atmosphere, atmosphereEnabled_);
    gate(Effect::CloudShadows, cloudShadowsEnabled_);
    gate(Effect::VegetationWind, vegetationWindEnabled_);
    gate(Effect::Impostors, impostorsEnabled_);
    gate(Effect::OcclusionCulling, occlusionCullingEnabled_);
    gate(Effect::ShadowCulling, shadowCullingEnabled_);
    gate(Effect::HairShading, hairShadingEnabled_);
    gate(Effect::ClothShading, clothShadingEnabled_);
    gate(Effect::VoxelGi, voxelGiEnabled_);
    gate(Effect::ScanMaterials, scanMaterialsEnabled_);
}

void DeferredRenderer::setEffectEnabled(Effect e, bool on) {
    switch (e) {
        case Effect::Taa: taaEnabled_ = on; break;
        case Effect::Upscale: upscaleEnabled_ = on; break;
        case Effect::Tonemap: tonemapEnabled_ = on; break;
        case Effect::Ibl: iblEnabled_ = on; break;
        case Effect::Shadows: shadows_ = on; break;
        case Effect::CsmShadows: csmEnabled_ = on; break;
        case Effect::PointShadows:
            // the cube map itself is allocated by enablePointShadow() (needs a GL context)
            pointShadows_ = on;
            break;
        case Effect::ContactShadows: contactShadowsEnabled = on; break;
        case Effect::Particles: particlesEnabled_ = on; break;
        case Effect::LightProbes: lightProbesEnabled_ = on; break;
        case Effect::Decals: decalsEnabled_ = on; break;
        case Effect::Dof: dofEnabled_ = on; break;
        case Effect::DebugHud: hudEnabled_ = on; break;
        case Effect::Water: waterEnabled_ = on; break;
        case Effect::GpuSkinning: gpuSkinningEnabled_ = on; break;
        case Effect::Ssao: ssaoEnabled_ = on; break;
        case Effect::Ssr: ssrEnabled_ = on; break;
        case Effect::Bloom: bloomEnabled_ = on; break;
        case Effect::VolumetricFog: volumetricEnabled_ = on; break;
        case Effect::Wetness: wetnessEnabled_ = on; break;
        case Effect::LensFlare: lensFlareEnabled_ = on; break;
        case Effect::Anamorphic: anamorphicEnabled_ = on; break;
        case Effect::Hbao: hbaoEnabled_ = on; break;
        case Effect::ChromaticAberration: caEnabled_ = on; break;
        case Effect::Subsurface: sssEnabled_ = on; break;
        case Effect::Gi: giEnabled_ = on; break;
        case Effect::Weathering: weatheringEnabled_ = on; break;
        case Effect::Sky: skyEnabled_ = on; break;
        case Effect::Lightning: lightningEnabled_ = on; break;
        case Effect::ComicLook: comicEnabled_ = on; break;
        case Effect::Glass: glassEnabled_ = on; break;
        case Effect::Fire: fireEnabled_ = on; break;
        case Effect::HeatHaze: hazeEnabled_ = on; break;
        case Effect::AutoExposure: autoExposureEnabled_ = on; break;
        case Effect::Vignette: vignetteEnabled_ = on; break;
        case Effect::FilmGrain: filmGrainEnabled_ = on; break;
        case Effect::TerrainLayers: terrainLayersEnabled_ = on; break;
        case Effect::SurfaceWear: surfaceWearEnabled_ = on; break;
        case Effect::Atmosphere: atmosphereEnabled_ = on; break;
        case Effect::CloudShadows: cloudShadowsEnabled_ = on; break;
        case Effect::VegetationWind: vegetationWindEnabled_ = on; break;
        case Effect::Impostors: impostorsEnabled_ = on; break;
        case Effect::OcclusionCulling: occlusionCullingEnabled_ = on; break;
        case Effect::ShadowCulling: shadowCullingEnabled_ = on; break;
        case Effect::HairShading: hairShadingEnabled_ = on; break;
        case Effect::ClothShading: clothShadingEnabled_ = on; break;
        case Effect::VoxelGi: voxelGiEnabled_ = on; break;
        case Effect::ScanMaterials: scanMaterialsEnabled_ = on; break;
        case Effect::Msaa:
            // MSAA is a create() parameter (multisampled G-buffer), not runtime-toggleable
            if (on != (msaa_ > 0))
                std::fprintf(stderr, "fuhglgraphics::DeferredRenderer: MSAA is set via create(w, h, msaaSamples)\n");
            break;
    }
    if (on && e != Effect::Msaa && !effectSupported(e) && !((warnedMask_ >> static_cast<int>(e)) & 1u)) {
        warnUnsupported("fuhglgraphics::DeferredRenderer", e, glMajor_, glMinor_);
        warnedMask_ |= std::uint64_t{1} << static_cast<int>(e);
    }
    applyCapabilities();
}

bool DeferredRenderer::effectEnabled(Effect e) const {
    if (!effectSupported(e)) return false;
    switch (e) {
        case Effect::Taa: return taaEnabled_;
        case Effect::Upscale: return upscaleEnabled_;
        case Effect::Tonemap: return tonemapEnabled_;
        case Effect::Msaa: return msaa_ > 0;
        case Effect::Shadows: return shadows_;
        case Effect::CsmShadows: return csmEnabled_;
        case Effect::Ibl: return iblEnabled_;
        case Effect::PointShadows: return pointShadows_;
        case Effect::ContactShadows: return contactShadowsEnabled;
        case Effect::Particles: return particlesEnabled_;
        case Effect::LightProbes: return lightProbesEnabled_;
        case Effect::Decals: return decalsEnabled_;
        case Effect::Dof: return dofEnabled_;
        case Effect::DebugHud: return hudEnabled_;
        case Effect::Water: return waterEnabled_;
        case Effect::GpuSkinning: return gpuSkinningEnabled_;
        case Effect::Ssao: return ssaoEnabled_;
        case Effect::Ssr: return ssrEnabled_;
        case Effect::Bloom: return bloomEnabled_;
        case Effect::VolumetricFog: return volumetricEnabled_;
        case Effect::Wetness: return wetnessEnabled_;
        case Effect::LensFlare: return lensFlareEnabled_;
        case Effect::Anamorphic: return anamorphicEnabled_;
        case Effect::Hbao: return hbaoEnabled_;
        case Effect::ChromaticAberration: return caEnabled_;
        case Effect::Subsurface: return sssEnabled_;
        case Effect::Gi: return giEnabled_;
        case Effect::Weathering: return weatheringEnabled_;
        case Effect::Sky: return skyEnabled_;
        case Effect::Lightning: return lightningEnabled_;
        case Effect::ComicLook: return comicEnabled_;
        case Effect::Glass: return glassEnabled_;
        case Effect::Fire: return fireEnabled_;
        case Effect::HeatHaze: return hazeEnabled_;
        case Effect::AutoExposure: return autoExposureEnabled_;
        case Effect::Vignette: return vignetteEnabled_;
        case Effect::FilmGrain: return filmGrainEnabled_;
        case Effect::TerrainLayers: return terrainLayersEnabled_;
        case Effect::SurfaceWear: return surfaceWearEnabled_;
        case Effect::Atmosphere: return atmosphereEnabled_;
        case Effect::CloudShadows: return cloudShadowsEnabled_;
        case Effect::VegetationWind: return vegetationWindEnabled_;
        case Effect::Impostors: return impostorsEnabled_;
        case Effect::OcclusionCulling: return occlusionCullingEnabled_;
        case Effect::ShadowCulling: return shadowCullingEnabled_;
        case Effect::HairShading: return hairShadingEnabled_;
        case Effect::ClothShading: return clothShadingEnabled_;
        case Effect::VoxelGi: return voxelGiEnabled_;
        case Effect::ScanMaterials: return scanMaterialsEnabled_;
    }
    return false;
}

void DeferredRenderer::setAllEffects(bool on) {
    taaEnabled_ = upscaleEnabled_ = tonemapEnabled_ = iblEnabled_ = shadows_ = csmEnabled_ = on;
    pointShadows_ = contactShadowsEnabled = particlesEnabled_ = lightProbesEnabled_ = decalsEnabled_ = waterEnabled_ = on;
    dofEnabled_ = hudEnabled_ = gpuSkinningEnabled_ = ssaoEnabled_ = ssrEnabled_ = bloomEnabled_ = on;
    volumetricEnabled_ = on;
    wetnessEnabled_ = on;
    lensFlareEnabled_ = anamorphicEnabled_ = hbaoEnabled_ = on;
    caEnabled_ = sssEnabled_ = giEnabled_ = on;
    skyEnabled_ = lightningEnabled_ = on;
    comicEnabled_ = on;
    autoExposureEnabled_ = vignetteEnabled_ = filmGrainEnabled_ = on;
    terrainLayersEnabled_ = surfaceWearEnabled_ = on;
    atmosphereEnabled_ = cloudShadowsEnabled_ = on;
    vegetationWindEnabled_ = impostorsEnabled_ = on;
    occlusionCullingEnabled_ = shadowCullingEnabled_ = on;
    hairShadingEnabled_ = clothShadingEnabled_ = voxelGiEnabled_ = on;
    scanMaterialsEnabled_ = on;
    applyCapabilities();
}

void DeferredRenderer::setScanMaterial(const fuhgl::render::Material* material, const ScanMaterial& scan) {
    if (!material) return;
    if (scanFeatureMask(scan) == 0) {
        scanMaterials_.erase(material);
        return;
    }
    scanMaterials_[material] = scan;
}

// --- shadows (on the FuhGLCore F45 shadow kit) -----------------------------------------
void DeferredRenderer::enableShadows(int mapSize) {
    if (mapSize <= 0) return;
    shadowSize_ = mapSize;
    impl_->shadowMap.create(mapSize, shadowFilter == fuhgl::render::ShadowFilter::Vsm);
    shadows_ = true;
}

void DeferredRenderer::enableCsmShadows(int mapSize, int cascades) {
    if (mapSize <= 0 || cascades <= 0) return;
    csmSize_ = mapSize;
    csmCascades_ = cascades;
    impl_->csm.create(mapSize, cascades, shadowFilter == fuhgl::render::ShadowFilter::Vsm);
    impl_->csm.snapToTexels = shadowSnapToTexels;
    csmEnabled_ = true;
}

void DeferredRenderer::setShadowFilter(fuhgl::render::ShadowFilter f) {
    if (f == shadowFilter) return;
    const bool hadMoments = shadowFilter == fuhgl::render::ShadowFilter::Vsm;
    const bool wantMoments = f == fuhgl::render::ShadowFilter::Vsm;
    shadowFilter = f;
    // VSM needs the RGBA32F moments attachment — recreate the targets when it toggles
    if (hadMoments != wantMoments && impl_) {
        if (shadows_ && shadowSize_ > 0) impl_->shadowMap.create(shadowSize_, wantMoments);
        if (csmEnabled_ && csmSize_ > 0) impl_->csm.create(csmSize_, csmCascades_, wantMoments);
        if (pointShadows_ && pointShadowSize_ > 0) pointShadowMap_.create(pointShadowSize_, wantMoments);
    }
}

void DeferredRenderer::enableLampShadows(int lamps, int mapSize) {
    lamps = std::clamp(lamps, 1, kMaxLampShadows);
    mapSize = std::clamp(mapSize, 64, 2048);
    for (LampShadow& slot : lampSlots_) slot = {};
    lampFrame_ = 0;
    lampShadowSize_ = mapSize;
    lampShadows_ = lampShadowMap_.create(fuhgl::render::ShadowTargetKind::Tex2DArray, mapSize, lamps * 6) ? lamps : 0;
}

void DeferredRenderer::enablePointShadow(int lightIndex, int mapSize) {
    if (mapSize <= 0) return;
    pointShadowLightIndex_ = lightIndex;
    pointShadowSize_ = mapSize;
    pointShadowMap_.create(mapSize, shadowFilter == fuhgl::render::ShadowFilter::Vsm);
    pointShadows_ = true;
}

} // namespace fuhglgraphics::render
