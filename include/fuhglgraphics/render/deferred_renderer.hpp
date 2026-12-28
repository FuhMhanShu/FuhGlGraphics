#pragma once

/// @file deferred_renderer.hpp
/// @brief G3 deferred renderer — a new deferred renderer on top of FuhGLCore
/// (docs/project/requirements.md G3) with an "AAA-style" feature set on the GL 3.3 baseline:
///
/// - extended G-buffer (GBufferAttachment): albedo+normal, metallic/roughness/AO,
///   HDR emissive, motion vectors (for TAA), material ID (for G8 decals), optional MSAA
/// - PBR lighting pass reusing FuhGLCore lights (LightBlock UBO), shadows and IBL
///   (render::Environment); shadows run on the FuhGLCore F45 shadow kit
///   (ShadowTarget/ShadowMap/CascadeShadowMap/CubeShadowMap, texel snapping, poisson/PCSS/VSM
///   filters, cascade cross-fade, point-light cube shadows, contact shadows  —  GLSL snippets
///   from fuhgl/render/shadow_glsl.hpp)
/// - own post chain on fuhgl::render::RenderGraph: TAA -> FSR1-style upscaling
///   (EASU+RCAS) -> ACES tonemap, each with a per-effect toggle
/// - F39/F40-style capability gating: unsupported effects are refused with a warning
///
/// Conventions like FuhGLCore: PIMPL, no exceptions for domain errors (bool + log),
/// namespace fuhglgraphics::render.

#include "debug_hud.hpp"
#include "decals.hpp"
#include "effects.hpp"
#include "frame_renderer.hpp"
#include "temporal.hpp"
#include "fire.hpp"
#include "glass.hpp"
#include "gbuffer.hpp"
#include "gpu_profiler.hpp"
#include "material_block.hpp"
#include "instance_batch.hpp"
#include "../gpu/gpu_resources.hpp"
#include "../shader/shader_library.hpp"
#include "render_graph_info.hpp"
#include "camera_exposure.hpp"
#include "atmosphere.hpp"
#include "impostor.hpp"
#include "hair_cloth.hpp"
#include "voxel_gi.hpp"
#include "scan_material.hpp"
#include "vegetation_wind.hpp"
#include "surface_layers.hpp"
#include "tonemap.hpp"
#include "wetness.hpp"

#include <fuhgl/math.hpp>
#include <fuhgl/gl/framebuffer.hpp>
#include <fuhgl/gl/texture.hpp>
#include <fuhgl/render/graph.hpp>
#include <fuhgl/render/material.hpp>
#include <fuhgl/render/scene.hpp>
#include <fuhgl/render/shadow.hpp>
#include <fuhgl/render/shadow_kit.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace fuhglgraphics::anim {
class GpuSkinner;
}

namespace fuhglgraphics::particles {
class ParticleSystem;
}

namespace fuhglgraphics::probes {
class LightProbeGrid;
}

namespace fuhglgraphics::water {
class WaterSurface;
struct FlowWaterItem;
}

namespace fuhglgraphics::gpu {
class SimFieldTexture;
}

namespace fuhglgraphics::weather {
class WeatherSystem;
}

namespace fuhglgraphics::render {

/// @brief Texture unit of the optional sky cubemap in the lighting pass. 16 because the
/// F46 shadow kit occupies units 11..15 (moments 2D/array, point cube depth/moments,
/// scene depth); FuhGLCore's built-in pipelines use units 3..10.
/// @brief WG1: geometry passes the G-buffer needs: 1 when the device can bind all six targets
/// (GL_MAX_DRAW_BUFFERS and GL_MAX_COLOR_ATTACHMENTS >= 6, optionally capped by `cap` > 0),
/// else 2 (four targets, then motion + material ID). Pure; unit-tested.
inline int gBufferPassesFor(int maxDrawBuffers, int maxColorAttachments, int cap = 0) {
    int n = maxDrawBuffers < maxColorAttachments ? maxDrawBuffers : maxColorAttachments;
    if (cap > 0 && cap < n) n = cap;
    return n >= 6 ? 1 : 2;
}
inline constexpr int kTextureUnitSkyCube = 16;

/// @brief 12d: G-buffer pass-local unit for the live simulation field atlas. Unit 2 is free
/// in that pass (materials sit on 3/4/5; the shadow units are lighting-pass-only), so no
/// GL 3.3-max combined-unit budget is exceeded.
inline constexpr int kTextureUnitSimFields = 2;

/// @brief P7: lighting-pass unit of the voxel GI radiance volume (above the wetness atlas, 29).
inline constexpr int kVoxelGiUnit = 30;

/// @brief G3 deferred renderer. Usage: create(w, h) once with a current GL context,
/// then per frame fill a fuhgl::render::SceneView and call render(scene).
/// The frame lands LDR-tonemapped in output(); the extended G-buffer and the HDR
/// image are exposed for inspection and for later features (G8 decals, ...).
class DeferredRenderer : public IFrameRenderer {
public:
    DeferredRenderer();
    ~DeferredRenderer() override;

    DeferredRenderer(const DeferredRenderer&) = delete;
    DeferredRenderer& operator=(const DeferredRenderer&) = delete;
    DeferredRenderer(DeferredRenderer&&) noexcept;
    DeferredRenderer& operator=(DeferredRenderer&&) noexcept;

    /// @brief Creates the G-buffer + post chain at `width` x `height` output size.
    /// `msaaSamples` > 0 enables a multisampled G-buffer with resolve (Effect::Msaa).
    /// Needs a current GL context with GL >= 3.3.
    bool create(int width, int height, int msaaSamples = 0) override;
    /// @brief Recreates all targets at a new output size (MSAA setting is kept).
    void resize(int width, int height) override;

    /// @brief Renders one full frame into output(): shadow depth pass (if enabled)
    /// -> G-buffer -> MSAA resolve -> post graph (lighting -> TAA -> upscale -> tonemap).
    /// @param materialIds optional, parallel to scene.items: per-item material ID
    /// written into the G-buffer MaterialId attachment (default 0) — used by G8 decals.
    /// @param castShadow optional, parallel to scene.items: per-item flag whether the
    /// item is drawn into the shadow depth pass (G9 scene graph sets this per node;
    /// missing entries default to true).
    /// @param particleSystems optional G5 particle systems (e.g. FrameData::particleSystems
    /// from ParticleEmitterComponents) — drawn in the "particles" post pass when
    /// Effect::Particles is enabled. Call ParticleSystem::update(dt) yourself per frame.
    /// @param lightProbes optional G7 SH light-probe grid (e.g. FrameData::lightProbes from
    /// a LightProbeComponent) — sampled in the lighting pass when Effect::LightProbes is
    /// enabled; the grid's 3D textures are uploaded lazily on the first render with it.
    /// @param decals optional G8 decal list (e.g. FrameData::decals from DecalComponents) —
    /// projected into the G-buffer (albedo + normal) after the geometry pass when
    /// Effect::Decals is enabled; limited to render::kMaxDecals, sorted back-to-front.
    /// @param skins optional G14 GPU-skinning bindings (e.g. FrameData::skins), parallel to
    /// scene.items: when set for an item and Effect::GpuSkinning is enabled (GL >= 4.3), the
    /// item is drawn with the skinning vertex shader (matrix-palette SSBO) instead of the
    /// plain mesh — otherwise the plain mesh is drawn (CPU-skinning fallback, G6).
    /// @param weather optional G38 weather state (e.g. FrameData::weather from a
    /// scene::WeatherComponent): applied to the frame copy (sun/ambient/fog/lights via
    /// WeatherSystem::applyTo), drives the Effect::Sky procedural sky + the weather uniform
    /// block, the Effect::VolumetricFog coverage (G21), the G22 wetness coupling, the
    /// exposure in the tonemap pass, and - while Effect::Lightning is on - a temporary
    /// point light + sky flash during a lightning strike.
    void render(const fuhgl::render::SceneView& scene,
                const std::vector<std::uint32_t>* materialIds = nullptr,
                const std::vector<bool>* castShadow = nullptr,
                const std::vector<const particles::ParticleSystem*>* particleSystems = nullptr,
                const probes::LightProbeGrid* lightProbes = nullptr,
                const std::vector<Decal>* decals = nullptr,
                const water::WaterSurface* water = nullptr, // G13 water surface (FrameData::water)
                const std::vector<const anim::GpuSkinner*>* skins = nullptr, // G14 (FrameData::skins)
                const std::vector<float>* subsurface = nullptr, // G33 SSS factors, parallel to scene.items (FrameData::subsurface)
                const weather::WeatherSystem* weather = nullptr, // G38 (FrameData::weather)
                const std::vector<bool>* simTint = nullptr, // 12d sim-field tint opt-in, parallel to scene.items
                const std::vector<RibbonDraw>* ribbons = nullptr); // optional borrowed G5 ribbons, maxFrameRibbons

    /// @brief LDR output target (RGBA8, tonemapped when Effect::Tonemap is on).
    fuhgl::Framebuffer& output() override;
    int width() const override { return width_; }
    int height() const override { return height_; }
    int msaaSamples() const { return msaa_; }
    /// @brief WG1: caps the draw buffers the G-buffer may use (0 = the device limit, the
    /// default). The six G-buffer targets need GL_MAX_DRAW_BUFFERS and GL_MAX_COLOR_ATTACHMENTS
    /// >= 6; below that (WebGL 2 guarantees only four) the geometry is drawn in two passes
    /// (albedo/normal/pbr/emissive, then motion/material ID; MSAA is off). The image is the same.
    /// Takes effect at the next create()/resize(); also forces the fallback for tests.
    void setMaxGBufferDrawBuffers(int n) { maxGBufferDrawBuffers_ = n > 0 ? n : 0; }
    int maxGBufferDrawBuffers() const { return maxGBufferDrawBuffers_; }
    /// @brief Geometry passes per frame for the G-buffer: 1, or 2 on the WG1 fallback.
    int gBufferPasses() const { return gBufferSplit_ ? 2 : 1; }
    /// @brief WG1: why the last create() failed ("" after a successful create), e.g. missing
    /// float render targets (EXT_color_buffer_float) on GLES / WebGL 2.
    const std::string& createError() const { return createError_; }
    /// @brief Internal (pre-upscale) resolution = output size * renderScale.
    /// @brief Statistics of the last clustered-lighting build (zeros while it is off or unused).
    struct ClusterStats {
        bool active = false;
        int lights = 0, globalLights = 0, clusters = 0, entries = 0, maxPerCluster = 0;
        float avgPerCluster = 0.f;
        double buildMs = 0.0; ///< CPU time of the binning + packing
    };
    const ClusterStats& clusterStats() const { return clusterStats_; }
    int internalWidth() const { return internalWidth_; }
    int internalHeight() const { return internalHeight_; }

    // --- extended G-buffer accessors (resolved textures when MSAA is on) ------------
    const fuhgl::Texture& texAlbedo() const;     ///< GBufferAttachment::Albedo
    const fuhgl::Texture& texNormal() const;     ///< GBufferAttachment::Normal
    const fuhgl::Texture& texPbr() const;        ///< GBufferAttachment::Pbr (r=metallic, g=roughness, b=ao)
    const fuhgl::Texture& texEmissive() const;   ///< GBufferAttachment::Emissive (HDR)
    const fuhgl::Texture& texMotion() const;     ///< GBufferAttachment::Motion (prevUV - curUV)
    const fuhgl::Texture& texMaterialId() const; ///< GBufferAttachment::MaterialId
    const fuhgl::Texture& texDepth() const;      ///< depth attachment as texture
    /// @brief Lit HDR scene before the post chain (graph resource "hdr").
    const fuhgl::Texture& hdrTexture() const;
    /// @brief G15: screen-space AO factor (graph resource "ssao", R16F, 1 = unoccluded),
    /// computed from the G-buffer and sampled by the lighting pass on unit 6.
    const fuhgl::Texture& texSsao() const;
    /// @brief G13: planar-reflection target (RGBA16F, internal size * waterReflectionScale),
    /// rendered from the mirrored camera before the G-buffer when a water surface is active.
    const fuhgl::Texture& reflectionTexture() const;
    /// @brief The post-processing render graph (passes "lighting", "taa", "upscale", "tonemap",
    /// plus the final chain "tonemap" -> [custom passes] -> "comic" -> "present").
    /// A2: passes whose effect is off (or that have nothing to draw) are bypassed each frame
    /// and their output resource is NOT written — readers are redirected to the upstream
    /// resource (see postGraphInfo(): Resource::aliasOf). Read chain resources through
    /// postGraphInfo() or chainResource(); custom PostPass inputs are redirected automatically.
    /// Pass enables set directly on this graph are overridden by render().
    fuhgl::render::RenderGraph& postGraph();
    /// @brief A2: name of the resource that actually holds chain resource `name` in the last
    /// frame (`name` itself when its writer ran, else the upstream source it aliases).
    std::string chainResource(const std::string& name) const { return chainSource(name); }

    // --- G40: custom post passes (user-defined final passes after the tonemap) ------------
    /// @brief A user-defined post pass appended to the final chain of the post graph
    /// (after "tonemap", before the built-in "comic"/"present" passes). The pass reads
    /// graph resources and writes one owned output resource; the next pass in the chain
    /// reads that output, so the execution order follows from the resource dependencies.
    struct PostPass {
        std::string name;                 ///< unique pass name (also the graph pass name)
        std::vector<std::string> inputs;  ///< resources bound at units 0..n-1 before fn runs;
                                          ///< the placeholder "@chain" resolves to the output of the
                                          ///< previous (enabled) pass in the final chain ("ldr" first)
        std::string output;               ///< owned output resource name (required, unique)
        /// @brief Internal format of the output resource. 0 = default RGBA16F (resolved in
        /// the .cpp — the header must not spell GL_* constants: Qt's qopengl.h defines them
        /// as macros and would break every Qt TU including this header).
        fuhgl::gl::GLenum outputFormat = 0;
        bool atOutputSize = true;         ///< true: output-size resource (like "up"/"dof"), false: internal render-scale size
        bool enabled = true;              ///< runtime toggle (see setPostPassEnabled)
        /// @brief Draw callback. All declared inputs are already bound at units 0..n-1
        /// ("@chain" resolved at runtime), so fn only sets uniforms and draws a fullscreen
        /// triangle via drawFs() with its own material.
        fuhgl::render::RenderGraph::PassFn fn;
    };

    /// @brief Registers a custom post pass at the end of the final chain (before the built-in
    /// "comic" pass). When the renderer is already created the GL resources are rebuilt
    /// (same path as resize()). Fails (false + log) on empty name/output/fn or duplicate
    /// name/output resource. Needs a current GL context only when called after create().
    bool addPostPass(const PostPass& pass);
    /// @brief Removes a custom post pass by name (rebuilds GL resources when created).
    bool removePostPass(const std::string& name);
    /// @brief Runtime toggle of a custom post pass (no rebuild). When a chain pass is disabled,
    /// its successors automatically read the previous enabled output ("@chain" resolution) —
    /// declare "@chain" as the first input to get the fallback for free.
    bool setPostPassEnabled(const std::string& name, bool on);
    /// @brief Looks up a registered custom post pass by name (nullptr when unknown).
    const PostPass* postPass(const std::string& name) const;
    /// @brief Names of all registered custom post passes in chain order.
    std::vector<std::string> postPassNames() const;
    /// @brief Draws the fullscreen triangle of the current pass with `mat` (for custom pass
    /// callbacks): disables depth test + blend, binds the material, applies `setUniforms`,
    /// draws 3 vertices of impl's fsVao.
    void drawFs(fuhgl::render::Material& mat, const std::function<void(fuhgl::Program&)>& setUniforms);

    // --- G44/G45: per-frame fire volumes + glass items -------------------------------
    /// @brief G45: glass items drawn by the next render() calls (Effect::Glass). The vector
    /// must stay alive until render() returns; nullptr / empty = no glass. Glass meshes must
    /// NOT also be in SceneView::items (they are not written into the G-buffer).
    void setGlass(const std::vector<GlassItem>* items) { glass_ = items; }
    /// @brief G44: fires of the next render() calls (Effect::Fire volume + Effect::HeatHaze
    /// plume, max 4 used per frame). Add a render::fireLight() to the scene lights yourself
    /// (scene::FireComponent does both).
    void setFires(const std::vector<FireSource>* fires) { fires_ = fires; }
    /// @brief Water 2.0: flowing-water items (rivers, rapids, waterfall curtains) of the next
    /// render() calls, shaded by the "flowWater" pass right after the planar water when
    /// Effect::Water is on. The vector must stay alive until render() returns; the meshes must
    /// NOT also be in SceneView::items (they are not written into the G-buffer).
    void setFlowWater(const std::vector<water::FlowWaterItem>* items) { flowWater_ = items; }
    /// @brief B2: per-item material instances of the next render() calls, parallel to
    /// SceneView::items (nullptr entries / a shorter vector = the item's material as is). An
    /// instance overrides parameters of its `base` (or, when `base` is nullptr, of the item's
    /// material); textures always come from the item's material. The vector must stay alive
    /// until render() returns.
    void setMaterialInstances(const std::vector<const MaterialInstance*>* instances) { materialInstances_ = instances; }
    /// @brief C1: instance batches of the next render() calls — frustum-culled per frame (GPU
    /// compute + indirect draw on GL >= 4.3, CPU fallback below) and drawn into the G-buffer;
    /// casters are drawn in full by the shadow passes. Not drawn in the water reflection.
    /// The vector and the batches must stay alive until render() returns.
    void setInstanceBatches(const std::vector<InstanceBatch*>* batches) { instanceBatches_ = batches; }
    /// @brief 12d: live simulation field atlas (gpu::SimFieldTexture) sampled in the G-buffer
    /// pass for the items that opted in (MeshEntry::simTint — terrain): the drought/burn-scar
    /// tint of WorldSimulation::surfaceTint() applied in-shader instead of baked into the albedo
    /// texture. The texture must stay alive (and updated per frame) until render() returns.
    void setSimFields(const gpu::SimFieldTexture* sim) { simFields_ = sim; }

    // --- settings --------------------------------------------------------------------
    /// @brief Render scale in (0, 1]: G-buffer/lighting/TAA run at output*scale and are
    /// upscaled to the output size (Effect::Upscale, FSR1-style EASU+RCAS). 1 = off.
    void setRenderScale(float scale);
    float renderScale() const { return renderScale_; }
    float exposure = 1.f;             ///< HDR exposure before tonemapping
    /// @brief G23: tonemapping operator of the final pass (`uOperator` in kTonemapFrag);
    /// pure CPU twins in render/tonemap.hpp. Default ACES (previous behavior).
    TonemapOperator tonemapOperator = TonemapOperator::Aces;
    float taaBlend = 0.1f;            ///< weight of the current frame in the TAA blend (1 on the first frame)
    float taaMovingBlend = 0.4f;      ///< least weight where a mover moved or changed its mesh (setMovers): old pictures of it do not shine through
    float upscaleSharpness = 0.6f;    ///< RCAS sharpening amount of the FSR1-style upscale (0..1)
    fuhgl::math::Vec3 skyTop{0.25f, 0.45f, 0.9f};    ///< sky gradient, used for background pixels
    fuhgl::math::Vec3 skyBottom{0.85f, 0.88f, 0.95f}; ///< (replaced by the sky cubemap when set)

    /// @brief Optional sky cubemap: when set, background pixels in the lighting pass sample
    /// it by view-ray direction instead of the skyTop/skyBottom gradient (unit kTextureUnitSkyCube).
    void setSkyCubemap(const fuhgl::Texture* cube) { skyCube_ = cube; }
    const fuhgl::Texture* skyCubemap() const { return skyCube_; }

    /// @brief God rays (crepuscular rays) toward the sun, added in the tonemap pass: a radial
    /// blur from each pixel toward the sun's screen position on the HDR image (cheap
    /// approximation without occlusion). The sun disk itself is drawn by the lighting pass
    /// (SceneView::sunColor, derived from the first directional light). Off by default.
    struct GodRays {
        bool enabled = false;
        float strength = 0.8f; ///< scale of the added ray light
        float decay = 0.95f;   ///< per-sample decay along the ray
        int samples = 32;      ///< radial blur samples (max 64)
    };
    GodRays godRays;

    /// @brief P1 eye adaptation settings (Effect::AutoExposure, off by default): the "exposure"
    /// feedback pass meters the frame after TAA and adapts over time; the tonemap pass multiplies
    /// `exposure` (now exposure compensation) by key / adapted luminance. CPU twins: camera_exposure.hpp.
    AutoExposure autoExposure;
    /// @brief P1 lens vignette + film grain strengths of the tonemap pass (Effect::Vignette /
    /// Effect::FilmGrain, both off by default).
    CameraLook cameraLook;
    /// @brief P1: the adapted log2 average luminance is reset (no history) on the next frame,
    /// e.g. after a level load or a teleport between very bright and very dark places.
    void resetAutoExposure() { exposureReset_ = true; }

    // --- effects: uniform toggle API + capability gating (F39/F40-style) -------------
    /// @brief Enables/disables one effect. Unsupported effects are refused with a
    /// warning and stay off (graceful degradation). Effect::Msaa is a create()
    /// parameter and cannot be toggled at runtime.
    void setEffectEnabled(Effect e, bool on) override;
    /// @brief True when the effect is both requested and supported by the current GPU.
    bool effectEnabled(Effect e) const;
    /// @brief Enables/disables all effects at once (still capability-gated).
    void setAllEffects(bool on);
    /// @brief True when the current GPU can run this effect at all (pure mapping, F39).
    bool effectSupported(Effect e) const override { return render::effectSupported(e, glMajor_, glMinor_); }

    /// @brief PI-4: IFrameRenderer entry point — forwards FrameInputs to render().
    void renderFrame(const FrameInputs& in) override;
    RendererKind kind() const override { return RendererKind::Deferred; }

    // --- shadows on the FuhGLCore F45 shadow kit (ShadowMap/CascadeShadowMap are thin
    // wrappers over ShadowTarget there; CubeShadowMap covers point lights) -------------
    void enableShadows(int mapSize = 2048);
    void disableShadows() { shadows_ = false; }
    bool shadowsEnabled() const { return shadows_; }
    /// @brief CSM instead of the single ShadowMap: one depth-array layer per cascade.
    void enableCsmShadows(int mapSize = 2048, int cascades = 4);
    void disableCsmShadows() { csmEnabled_ = false; }
    bool csmShadowsEnabled() const { return csmEnabled_; }
    void setShadowSceneBounds(const fuhgl::math::Vec3& center, float radius) {
        shadowCenter_ = center;
        shadowRadius_ = radius;
    }
    void setShadowStrength(float s) { shadowStrength_ = s; }
    /// @brief Camera depth range the cascades cover; default 0.5 .. 200.
    void setShadowZRange(float zn, float zf) { shadowZNear_ = zn; shadowZFar_ = zf; }

    /// @brief Shadow sampling filter of the shadow light (F46 ShadowFilter): legacy 3x3
    /// PCF (default, bit-identical to before), poisson-disk PCF, PCSS (blocker search +
    /// penumbra-sized kernel, needs shadowLightSize) or VSM (renders RGBA32F moments into
    /// an extra attachment  —  recreated automatically when the filter changes).
    fuhgl::render::ShadowFilter shadowFilter = fuhgl::render::ShadowFilter::Pcf3x3;
    void setShadowFilter(fuhgl::render::ShadowFilter f);
    /// @brief Snap each cascade light VP to the shadow-map texel grid (F45
    /// snapLightVPToTexels inside CascadeShadowMap)  —  kills sub-texel shadow swimming.
    bool shadowSnapToTexels = true;
    /// @brief CSM cross-fade fraction of a cascade span near the split (0 = hard switch).
    float shadowCascadeBlend = 0.f;
    float shadowLightSize = 1.f;     ///< PCSS: world-space light size (penumbra width)
    float shadowMinVariance = 5e-4f;  ///< VSM: min-variance clamp against light bleeding
    float shadowNormalOffset = 0.f;  ///< normal-offset bias, in shadow-map texels
    float shadowPcfRadius = 2.f;      ///< poisson-PCF kernel radius in texels

    /// @brief Cube shadow map for one point light (F46 CubeShadowMap, Effect::PointShadows).
    /// `lightIndex` = index into SceneView::lights, -1 = the first point light of the frame.
    void enablePointShadow(int lightIndex = -1, int mapSize = 1024);
    void disablePointShadow() { pointShadows_ = false; }
    bool pointShadowEnabled() const { return pointShadows_; }
    fuhgl::render::CubeShadowMap* pointShadowMap() { return pointShadows_ ? &pointShadowMap_ : nullptr; }
    /// @brief Depth range of the point-light cube map.
    void setPointShadowRange(float zn, float zf) { pointShadowNear_ = zn; pointShadowFar_ = zf; }
    void setPointShadowStrength(float s) { pointShadowStrength_ = s; }

    /// @brief Items and batches with this material ID take their textures from a material atlas, see
    /// procedural/detail_materials.hpp (relief for models with vertex colours). 0 = off.
    std::uint32_t detailAtlasMaterialId = 0;
    std::uint32_t detailAtlasMaterialLast = 0; ///< end of a range of such IDs, 0 = only the one above
    float detailGlow = 1.f; ///< emission of DetailMaterial::Glow (times its colour); high values bloom
    int detailAtlasGrid = 4; ///< cells per side, as procedural::kDetailGrid

    /// @brief Shadows of several point lights at once (lanterns, torches): the `lamps` (1..8) nearest to
    /// `lampShadowFocus` get six depth layers each in one array. Only `lampShadowUpdates` lamps are drawn
    /// again per frame, so moving casters lag by a few frames; a new lamp fades its shadow in. Lights
    /// with a range above 60 or no range never take part. Not together with ShadowFilter::Vsm, whose
    /// texture unit it uses. Combines with the directional shadow and enablePointShadow().
    void enableLampShadows(int lamps = 6, int mapSize = 256);
    void disableLampShadows() { lampShadows_ = 0; }
    int lampShadows() const { return lampShadows_; }
    /// @brief Lamps whose shadow showed in the last frame.
    int activeLampShadows() const { return lampCount_; }
    fuhgl::math::Vec3 lampShadowFocus{0.f, 0.f, 0.f};
    int lampShadowUpdates = 2;
    float lampShadowStrength = 1.f;
    /// Places of the items with instances (scene::ItemBatcher::places()): cascades and lamp shadows then draw
    /// only the instances within their reach. nullptr = all of them. Must outlive render().
    using ItemPlaces = std::unordered_map<const fuhgl::render::Mesh*, std::vector<fuhgl::math::Mat4>>;
    void setItemPlaces(const ItemPlaces* places) { itemPlaces_ = places; }
    /// Which items move, parallel to scene.items (scene::FrameData::movers): a key that stays the same from frame to
    /// frame, or null for scenery. Movers get motion vectors from their last model matrix, and TAA mixes less of the
    /// earlier picture into them. Merged items (scene::ItemBatcher) only get the latter. Must outlive render().
    void setMovers(const std::vector<const void*>* movers) { movers_ = movers; }
    /// @name Effect::ShadowCulling with cascades: finer choice of what casts a sun shadow
    /// @{
    float shadowMinTexels = 0.f;     ///< casters smaller than this on the map of a cascade are left out (0 = none)
    int shadowLodBias = 0;           ///< instance batches cast with a level this much coarser than they are shown
    /// @}
    bool cullItems = true;           ///< leaves items outside the view out of the G-buffer (same picture, fewer calls)
    float lampShadowNear = 0.3f;     ///< nearer casters, e.g. the lantern around the flame, throw no shadow
    float lampShadowSoftness = 1.6f; ///< width of the soft edge in texels

    /// @brief Screen-space contact shadows on the shadow light (F46, Effect::ContactShadows):
    /// raymarched in the lighting pass against the G-buffer depth. Off by default.
    bool contactShadowsEnabled = false;
    float contactShadowStrength = 1.f;
    float contactShadowMaxDist = 3.f;    ///< raymarch length in world units
    float contactShadowThickness = 0.2f; ///< depth thickness treated as occluder
    int contactShadowSteps = 16;         ///< raymarch steps

    /// @brief Lighting quality (rendering 2.0, step 1). All on by default; switch a term off
    /// to compare against the previous model.
    struct LightingParams {
        /// Multiple-scattering energy compensation (Fdez-Aguera 2019): rough metals no longer
        /// lose up to ~60 % of their specular energy (direct lights + IBL).
        bool multiScatter = true;
        /// Specular occlusion from the material/screen-space AO (Lagarde 2014): cavities stop
        /// reflecting the sky.
        bool specularOcclusion = true;
        /// Geometric specular anti-aliasing in the G-buffer pass (Tokuyoshi/Kaplanyan): the
        /// screen-space normal variance widens the roughness, so dense normal detail and
        /// distant geometry stop sparkling. `specularAAVariance` scales it, `specularAAMax`
        /// caps the added alpha^2.
        bool specularAA = true;
        float specularAAVariance = 0.25f;
        float specularAAMax = 0.18f;
        /// Without IBL: sky/ground hemisphere ambient (the scene ambient, brighter from above,
        /// darker from below) plus a cheap hemisphere specular — metals and glossy surfaces
        /// no longer turn black outside the direct light. Mean diffuse ambient unchanged.
        bool hemisphereAmbient = true;
        float hemisphereGround = 0.45f; ///< ground ambient relative to the sky (0..1)
        /// Lower bound of the shading roughness (avoids the GGX singularity / fireflies of
        /// perfectly smooth surfaces under point lights).
        float minRoughness = 0.045f;
        /// Decode albedo (material color x vertex color x texture) from sRGB to linear in the
        /// G-buffer pass. Authored colors are sRGB; lighting them as linear values and gamma-
        /// encoding again washed scenes out (low contrast/saturation).
        bool srgbAlbedo = true;
        /// Clustered lighting (P4): the lighting pass loops the lights of the pixel's cluster
        /// (screen tile x depth slice, CPU-binned, render/light_clusters.hpp) instead of all
        /// lights, and lifts the 64-light UBO limit to `maxClusteredLights`. Off by default
        /// (the UBO path stays bit-identical); needs 29 fragment texture units.
        bool clusteredLights = false;
        int clusterTilePx = 64;
        int clusterSlices = 16;
        int maxClusteredLights = 1024;
    } lighting;

    /// @brief G7: strength of the light-probe diffuse indirect term in the lighting pass
    /// (Effect::LightProbes). Set per frame via scene::EffectParams::lightProbeStrength.
    float lightProbeStrength = 1.f;

    /// @brief G13: resolution scale of the planar-reflection target relative to the
    /// internal render size (0, 1]; applied on the next create()/resize()/setWaterReflectionScale().
    float waterReflectionScale = 0.75f;
    /// @brief Recreates the reflection target at the new scale.
    void setWaterReflectionScale(float scale);

    // --- G10 DoF (Effect::Dof): bokeh depth of field, post pass after the upscale --------
    float dofFocusDist = 8.f;   ///< world-space focus distance (view depth)
    float dofStrength = 12.f;   ///< CoC scale: blur radius per unit of focus error
    float dofMaxCoC = 24.f;     ///< max circle of confusion in output pixels

    /// @brief G15 SSAO (Effect::Ssao): the "ssao" post pass runs before lighting and writes
    /// the AO factor into the "ssao" resource (RG16F, .r); the lighting pass multiplies the material AO
    /// by it. Off by default (costs a fullscreen pass + kernel loop).
    float ssaoRadius = 1.5f;    ///< world-space sampling radius
    float ssaoIntensity = 1.4f; ///< occlusion strength
    float ssaoBias = 0.03f;     ///< depth bias in world units
    int ssaoSamples = 24;       ///< hemisphere kernel samples (max 64)

    /// @brief G16 SSR (Effect::Ssr): the "ssr" post pass runs after lighting and raymarches
    /// the reflection vector against the G-buffer depth (inputs hdr/gNormal/gDepth/gPbr ->
    /// hdrS), adding the reflected HDR color with an edge/roughness/fresnel mask. Off by
    /// default (costs a raymarch pass). G22 wetness raises the effective strength.
    int ssrMaxSteps = 32;       ///< raymarch steps
    float ssrThickness = 0.4f;  ///< hit thickness in world units
    float ssrMaxDist = 30.f;    ///< max march distance in world units
    float ssrStrength = 0.8f;   ///< reflection intensity
    float ssrWetnessBoost = 0.f; ///< G22: extra strength on wet surfaces (0..1 added to strength)

    /// @brief G17 bloom (Effect::Bloom): the "bloom" post pass runs after particles and
    /// before TAA — bright-pass above `bloomThreshold`, 9-tap blur, added with `bloomStrength`
    /// (output resource "hdrB", consumed by the TAA pass). Off by default.
    float bloomThreshold = 1.0f;
    float bloomStrength = 0.6f;
    float bloomRadius = 1.0f;

    /// @brief G21 volumetric fog / clouds (Effect::VolumetricFog): the "volumetric" post pass
    /// runs after particles and before bloom — it raymarches each pixel's view ray through a
    /// 3D-noise volume (height falloff + fBm clouds, Henyey–Greenstein phase for the sun),
    /// ending at the G-buffer depth for geometry or `volumetricMaxDist` for sky (inputs
    /// hdrP/gDepth -> hdrV, consumed by bloom). Off by default. Pure twins of the formulas:
    /// render/volumetric.hpp.
    float volumetricDensity = 0.02f;      ///< fog density at ground level (per world unit)
    float volumetricCloudiness = 0.6f;     ///< 0 = uniform fog, 1 = fully noise-driven clouds
    float volumetricHeightFalloff = 8.f;   ///< scale height of the exponential falloff
    float volumetricNoiseScale = 6.f;      ///< world units per 3D-noise cell
    float volumetricAnisotropy = 0.6f;     ///< Henyey–Greenstein g
    float volumetricMaxDist = 120.f;       ///< march end for sky pixels
    float volumetricStrength = 1.f;        ///< in-scatter scale
    int volumetricSteps = 24;              ///< march samples (max 64)
    float volumetricTime = 0.f;            ///< noise field drift (world units/frame step)
    float volumetricPointLights = 0.f;     ///< G44: in-scatter of the first 4 point lights (0 = off, 1 = physical; fire glow in cave air)

    /// @brief G38 Effect::Sky: cloud-field drift time in seconds (advance per frame; the
    /// wind itself scrolls via the weather block).
    float skyTime = 0.f;
    /// @brief G38 cloud model of Effect::Sky: true = raymarched volumetric cloud layer
    /// (1.2-2.6 km slab, thunderstorms tower to ~6 km, self-shadowed, wind-driven), false = the
    /// flat 2D fBm layer (cheaper; CPU twin render/sky.hpp).
    bool volumetricClouds = true;
    int volumetricCloudSteps = 28; ///< primary raymarch steps (8..64)

    /// @brief G22 wetness / rain (Effect::Wetness): modulates the PBR inputs in the lighting
    /// pass — up-facing surfaces get a glossy film (roughness toward 0.06), the albedo
    /// darkens ~35 % at full wetness, and a noise puddle mask deepens depressions. Also adds
    /// `wetnessAmount` to the SSR strength (wet surfaces reflect more). Off by default.
    float wetnessAmount = 0.8f;    ///< global rain amount 0..1
    float wetnessPuddle = 0.7f;    ///< puddle mask strength (0 = flat film, 1 = depressions only)
    float wetnessNoiseScale = 3.5f; ///< world units per puddle-noise cell
    /// @brief Surface-dependent wetness (G38): the rain response per G-buffer material ID
    /// (0..kWetSurfaceSlots-1; default WetSurface{} = the classic film everywhere). Sealed
    /// ground (cobble, asphalt) mirrors, porous ground darkens, vegetation stays matte.
    static constexpr int kWetSurfaceSlots = 32;
    void setWetSurface(std::uint32_t materialId, const WetSurface& s) {
        if (materialId < static_cast<std::uint32_t>(kWetSurfaceSlots)) wetSurfaces_[materialId] = s;
    }
    const WetSurface& wetSurface(std::uint32_t materialId) const {
        return wetSurfaces_[materialId < static_cast<std::uint32_t>(kWetSurfaceSlots) ? materialId : 0];
    }
    /// @brief Green-dominant albedo (grass, leaves on a splat-textured terrain) gets no film /
    /// puddles regardless of its material ID (render/wetness.hpp wetnessVegetation()).
    bool wetnessVegetationFromAlbedo = true;
    /// @brief Per-pixel rain wetness from the live simulation field (12d, setSimFields): inside the
    /// sim grid the surface-wetness channel replaces the global `wetnessAmount` / weather wetness
    /// for the film, darkening and puddles (dry under sheltered cells, wet near water or where it
    /// rained); outside the grid the global amount applies. Off by default; needs a bound atlas and
    /// 30 texture units (the atlas sits on unit 29 in the lighting and SSR passes).
    bool wetnessFromSimField = false;
    /// @brief Material permutations (B1): the G-buffer pass compiles one program per feature set
    /// of the drawn materials (albedo texture / normal map / height map / sim tint, up to 16),
    /// lazily on first use and through the program-binary cache, instead of one program with
    /// runtime branches. Materials without a height map skip the parallax march entirely. The
    /// image is identical; off by default. Skinned items keep the single skinning program.
    bool materialPermutations = false;
    /// @brief Number of compiled G-buffer permutations (0 while materialPermutations is off).
    int materialVariantCount() const;

    /// @brief G31 building weathering (Effect::Weathering): in the lighting pass, building
    /// materials (G-buffer material IDs 5..8: walls/roof/details) get moss/lichen on
    /// north-facing and upward surfaces (scaled by weatherHumidity), a soil-colored splash
    /// stain in the lowest ~2 m above weatherBaseY, and vertical rain streaks on walls.
    /// Off by default. Pure CPU twins: procedural/house.hpp (plinth), render/wetness.hpp.
    float weatherStrength = 0.8f;   ///< global weathering intensity 0..1
    float weatherHumidity = 0.5f;   ///< local humidity 0..1 -> moss + rain streaks
    float weatherBaseY = 0.f;        ///< ground level of the buildings (splash reference)
    float weatherRainStreaks = 0.6f; ///< strength of the vertical dirt streaks on walls 0..1
    fuhgl::math::Vec3 weatherSoilColor{0.36f, 0.29f, 0.21f}; ///< local soil (splash stain)
    fuhgl::math::Vec3 weatherMossColor{0.24f, 0.33f, 0.16f}; ///< moss/lichen color
    fuhgl::math::Vec3 weatherBrickColor{0.45f, 0.22f, 0.16f}; ///< masonry under chipped plaster

    /// @brief P2 terrain material layers (Effect::TerrainLayers, off by default): pixels of
    /// `terrainLayers.materialId` become grass / dirt / rock / mud by slope, height and moisture
    /// (sim field when wetnessFromSimField is on), with height blend and detail normal.
    TerrainLayerSettings terrainLayers;
    /// @brief P2 material weathering (Effect::SurfaceWear, off by default): edge wear, cavity
    /// grime, moss and dust on the materials of `surfaceWear.materialMask`.
    SurfaceWearSettings surfaceWear;
    /// @brief P3 physical atmosphere (Effect::Atmosphere, off by default): sky, aerial
    /// perspective, directional-light tint and sky ambient. CPU twins: render/atmosphere.hpp.
    AtmosphereSettings atmosphere;
    /// @brief P3 cloud shadows (Effect::CloudShadows, off by default): needs the volumetric
    /// cloud layer of Effect::Sky (volumetricClouds) and a cloud coverage (weather).
    CloudShadowSettings cloudShadows;
    /// @brief P4 vegetation wind (Effect::VegetationWind, off by default): bends batches with
    /// InstanceBatch::wind > 0 and draw items of `vegetationWind.materialMask`. CPU twin:
    /// render/vegetation_wind.hpp.
    VegetationWindSettings vegetationWind;
    /// @brief P4 impostors (Effect::Impostors, off by default): batches with an impostor
    /// (InstanceBatch::setImpostor) draw far instances as baked quads.
    ImpostorSettings impostors;
    /// @brief P6 strand hair (Effect::HairShading, off by default): ribbons tagged by
    /// procedural::generateHair are split into fibres and lit with a Marschner hair BSDF.
    HairShadingSettings hairShading;
    /// @brief P7 voxel cone traced GI (Effect::VoxelGi): volume size, strengths, bounce.
    VoxelGiSettings voxelGi;
    /// @brief P6 cloth (Effect::ClothShading, off by default): tagged garments and the material IDs of
    /// `clothShading.materialMask` get a weave normal and sheen/wrap fabric lighting.
    ClothShadingSettings clothShading;
    /// @brief P8 photogrammetry materials (Effect::ScanMaterials, off by default): registers the
    /// ORM + detail maps of `material` (items drawing with it, plain and batched). The textures
    /// must outlive the registration. A ScanMaterial without maps removes the entry.
    void setScanMaterial(const fuhgl::render::Material* material, const ScanMaterial& scan);
    /// @brief Removes the P8 entry of `material` (no-op when absent).
    void clearScanMaterial(const fuhgl::render::Material* material) { scanMaterials_.erase(material); }
    /// @brief The P8 entry of `material`, nullptr when none.
    const ScanMaterial* scanMaterial(const fuhgl::render::Material* material) const {
        auto it = scanMaterials_.find(material);
        return it == scanMaterials_.end() ? nullptr : &it->second;
    }
    /// @brief P4: wind clock in seconds (advanced by the frame time; set it for reproducible frames).
    float windTime = 0.f;

    /// @brief G38 bridge waterline (rides on Effect::Weathering): in the lighting pass, bridge
    /// meshes (G-buffer material ID 10) get a dark, wet (low roughness), algae/moss-covered band
    /// in the ~1.1 m just above `waterLevelWorld` (world y of the water plane; <= 0 disables).
    float waterLevelWorld = 0.f;        ///< world y of the water plane (0 = waterline effect off)
    float bridgeWaterlineStrength = 1.f; ///< strength of the waterline band 0..1

    /// @brief G31 HBAO (Effect::Hbao): the "hbao" post pass runs before lighting (next to G15
    /// SSAO) and writes the horizon-based AO factor into the "hbao" resource (RG16F, .r),
    /// sampled by the lighting pass on unit 24 when enabled (preferred over SSAO). Off by
    /// default. Pure CPU twin of the march: render/hbao.hpp.
    float hbaoRadius = 1.5f;     ///< world-space march radius
    float hbaoBias = 0.05f;      ///< height-above-plane bias (self-occlusion), world units
    int hbaoDirections = 8;      ///< tangent directions (clamped 1..16)
    int hbaoSteps = 4;           ///< march steps per direction (clamped 1..8)
    float hbaoPower = 1.6f;      ///< final exponent on the combined factor

    /// @brief G32 chromatic aberration (Effect::ChromaticAberration): the "ca" post pass runs
    /// after the upscale (up -> ca -> dof) and splits the R/B channels radially around
    /// `caCenter` (lens dispersion). Off by default.
    float caStrength = 0.006f;   ///< uv offset of R/B at the frame corners (r^2 = 0.5)
    fuhgl::math::Vec2 caCenter{0.5f, 0.5f}; ///< radial center (usually the frame center)

    /// @brief G33 subsurface scattering (Effect::Subsurface): per-item factor rides in
    /// G-buffer pbr.a (set from the `subsurface` parallel array of render(), filled from
    /// scene::MeshEntry::subsurface); the lighting pass adds wrap diffuse + backlit
    /// translucency for those items. Off by default.
    float sssDistortion = 0.4f;  ///< translucency normal shift
    float sssPower = 3.f;        ///< translucency pow
    float sssScale = 1.f;        ///< translucency intensity
    float sssThickness = 1.f;    ///< effective object thickness

    /// @brief G34 screen-space GI (Effect::Gi): the "gi" post pass runs after lighting
    /// (hdr -> hdrG, which SSR then consumes) — cosine cones marched against the G-buffer
    /// depth, sampling the lit HDR as the single-bounce indirect source. Off by default.
    float giStrength = 0.6f;     ///< indirect intensity
    int giCones = 3;             ///< cones per pixel (clamped 1..4)
    int giSteps = 12;            ///< march steps per cone (clamped 1..32)
    float giMaxDist = 8.f;       ///< cone length in world units
    float giThickness = 0.3f;    ///< hit band in world units

    /// @brief G30 lens flare (Effect::LensFlare) + anamorphic streaks (Effect::Anamorphic):
    /// the "flare" post pass runs after bloom and before TAA (hdrB -> hdrF). The sun's screen
    /// position is derived from SceneView::sunDirection. Off by default.
    float lensFlareStrength = 0.8f;   ///< glow/ghost/streak intensity around the sun
    fuhgl::math::Vec3 lensFlareTint{1.f, 0.9f, 0.7f}; ///< warm flare tint
    float anamorphicStrength = 0.5f;  ///< streak intensity
    float anamorphicStretch = 10.f;   ///< horizontal blur width in texels per tap
    float anamorphicThreshold = 1.0f; ///< HDR luminance threshold of the streak source
    fuhgl::math::Vec3 anamorphicTint{0.55f, 0.7f, 1.f}; ///< cool blue streak tint

    /// @brief G40 comic/cel look (Effect::ComicLook): final post pass after the tonemap —
    /// posterized (cel) colors + Sobel ink edges from the G-buffer normal/depth. Off by default.
    float comicLevels = 6.f;          ///< posterize color levels (>= 2)
    float comicEdgeStrength = 1.4f;   ///< ink edge intensity (Sobel response scale)
    float comicEdgeThreshold = 0.06f; ///< Sobel response above which a pixel becomes an edge
    /// Ink left on and around thin materials (subsurface > 0: leaves, grass), 0..1. 1 = like
    /// everything else; lower keeps meadows and tree crowns from turning black.
    float comicPlantInk = 1.f;
    /// Distance in world units from which inner lines (creases, beams, window bars) fade; from three
    /// times that on a fifth is left. Silhouettes keep their outline. 0 = off.
    float comicInkFade = 0.f;
    /// true: the colour steps follow the brightest channel, so shaded colours keep their hue;
    /// false: every channel gets its own steps (harsher, colours shift).
    bool comicKeepHue = false;
    /// Rim light of the comic look: silhouettes facing SceneView::sunDirection get this colour
    /// (added after the cel steps). (0,0,0) = off.
    fuhgl::math::Vec3 comicRimColor{0.f, 0.f, 0.f};
    /// Figures that must stay readable: items with material IDs from first to last (first 0 = off). At game
    /// distance the ink covers a small figure completely, so it gets less, plus a rim on its whole silhouette.
    std::uint32_t comicFigureFirst = 0, comicFigureLast = 0;
    float comicFigureInk = 0.35f;                            ///< share of the ink inside a figure
    float comicFigureLift = 0.f;                             ///< opens the shadows on figures: gamma 1 + lift
    fuhgl::math::Vec3 comicFigureRim{0.f, 0.f, 0.f};         ///< added along the silhouette
    float comicRimWidth = 2.f; ///< width of the rim in pixels of the internal resolution
    float comicSaturation = 1.35f;    ///< cel color saturation boost (1 = unchanged)
    fuhgl::math::Vec3 comicInkColor{0.04f, 0.03f, 0.05f}; ///< ink/outline color

    /// @brief G10 debug HUD (Effect::DebugHud): fps / frame time / effect toggles panel.
    DebugHud& hud() { return hud_; }
    const DebugHud& hud() const { return hud_; }
    /// @brief Measured duration of the last render() call in milliseconds (for the HUD).
    float lastFrameMs() const { return lastFrameMs_; }

    // --- Milestone A: profiling + render-graph introspection ------------------------------
    /// @brief Frame profiler: top-level scopes "reflection", "shadows", "gbuffer", "post" (one child per
    /// executed post-graph pass) and "hud", GPU times via timestamp queries when available,
    /// draw/triangle/pass counters. Created by create(); enabled by default (setEnabled(false)
    /// turns it into a no-op). Results lag up to two frames (non-blocking readback).
    GpuProfiler& profiler() { return profiler_; }
    const GpuProfiler& profiler() const { return profiler_; }
    /// @brief Snapshot of the render graph (A5: the whole frame — reflection, shadows, gbuffer
    /// and the post chain are passes of one graph): declared resources (size/format/VRAM), passes with
    /// inputs/outputs, whether they ran last frame and their averaged CPU/GPU time, plus the
    /// compiled execution order. See renderGraphToDot()/renderGraphToJson().
    RenderGraphInfo postGraphInfo() const;
    /// @brief A5: identical to postGraphInfo() (kept for API compatibility) — the frame passes
    /// are part of the graph, so there is only one snapshot.
    RenderGraphInfo frameGraphInfo() const;
    /// @brief A3: share post-graph textures between resources whose lifetimes in the frame
    /// do not overlap (FuhGLCore F48 transient aliasing; default on). Only hdrTexture(),
    /// texSsao() and the "hbao" target stay readable after render(); other chain textures
    /// are reused within the frame. No-op (always off) with a FuhGLCore without F48.
    void setTransientAliasing(bool on);
    bool transientAliasing() const;
    /// @brief A4: registry all GPU resources of this renderer are registered in (debug label,
    /// category, size; see gpu/gpu_resources.hpp). Default: GpuResourceRegistry::shared().
    /// Registrations follow the GL objects (recreated on resize, removed on destruction);
    /// shadow maps and the post-graph pool are size-tracked aggregates refreshed per frame.
    void setGpuRegistry(fuhglgraphics::gpu::GpuResourceRegistry* registry);
    fuhglgraphics::gpu::GpuResourceRegistry& gpuRegistry() const { return *gpuRegistry_; }
    /// @brief B1: shader library the renderer builds all its programs with (default
    /// ShaderLibrary::shared()); set before create(). Its sources are registered under
    /// "deferred/...", "fx/...", "fuhgl/..." (see ShaderLibrary::sourceNames()).
    void setShaderLibrary(fuhglgraphics::shader::ShaderLibrary* library);
    fuhglgraphics::shader::ShaderLibrary& shaderLibrary() const { return *shaderLib_; }
    /// @brief B1: rebuilds all GL resources + programs (unchanged programs come from the binary
    /// cache). On a shader error the previous state is kept and false is returned (the mapped
    /// error is in shaderLibrary().lastError()).
    bool reloadShaders();
    /// @brief B1 hot reload: polls the library's override files; reloads when one changed.
    /// Returns true when a reload happened and succeeded.
    bool reloadShadersIfChanged();

    int glMajor() const { return glMajor_; }
    int glMinor() const { return glMinor_; }

    /// @brief Frames rendered with TAA so far (0 after reset) — introspection/tests.
    unsigned frameIndex() const { return temporal_.frameIndex(); }
    /// @brief Drops the TAA history (next frame starts fresh): call on a jump in lighting (e.g.
    /// switching the time of day) or a scene swap, else the old image ghosts in for a while.
    /// Camera cuts (teleports, violent turns) are detected automatically, see `temporalConfig`.
    void resetTemporalHistory() { temporal_.reset(TemporalReset::Manual); }
    /// @brief Shared temporal state (frame counter, previous viewProj, reset reasons): effects
    /// with a feedback resource query `valid()` / `prevViewProj()` here.
    const TemporalHistory& temporal() const { return temporal_; }
    /// @brief Camera-cut detection thresholds of the temporal history.
    TemporalConfig temporalConfig;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    bool createInternal(); ///< (re)builds all GL resources at the current sizes
    void registerGpuResources(); ///< A4: registers the Impl's textures/renderbuffers
    void refreshGpuTracking();   ///< A4: sizes of the shadow / post-graph aggregates
    /// @brief G40: (re)declares all post-graph resources + passes (built-in chain + custom
    /// passes + comic + present) and compiles the graph. Called from createInternal().
    bool buildPostGraph();
    void renderShadows();     ///< A5: body of the "shadows" graph pass (uses frame_)
    void renderGBufferPass(); ///< A5: body of the "gbuffer" graph pass (sun disk, jitter, G-buffer)
    void renderGBuffer(const fuhgl::render::SceneView& scene,
                       const std::vector<std::uint32_t>* materialIds,
                       const std::vector<const anim::GpuSkinner*>* skins,
                       const std::vector<float>* subsurface,
                       const std::vector<bool>* simTint);
    void drawDecals(const fuhgl::render::SceneView& scene);
    /// @brief G40: output of the previous pass in the final chain before custom pass `index`
    /// (resource "ldr" for index 0 / when none of them is enabled).
    std::string chainInputBefore(std::size_t index) const;
    /// @brief G40: the resource the final chain currently ends in (output of the last enabled
    /// custom pass / "comic", or "ldr") — what the "present" pass binds.
    std::string finalChainOutput() const;
    /// @brief G13: planar reflection of the scene (without the water mesh) from the
    /// mirrored camera into the reflection FBO, clipped at the water plane.
    void renderReflection(const fuhgl::render::SceneView& scene, const fuhgl::math::Mat4& reflViewProj,
                          const fuhgl::math::Vec4& clipPlane, const fuhgl::math::Vec3& reflEye);
    void drawSsao(fuhgl::render::RenderGraph::PassContext& ctx); ///< G15, runs before lighting
    void drawHbao(fuhgl::render::RenderGraph::PassContext& ctx); ///< G31, runs before lighting (next to SSAO)
    void drawGi(fuhgl::render::RenderGraph::PassContext& ctx);   ///< G34, runs after lighting (hdr -> hdrG)
    void setWetnessUniforms(fuhgl::Program& p) const;
    void drawSsr(fuhgl::render::RenderGraph::PassContext& ctx);   ///< G16, runs after lighting
    void drawBloom(fuhgl::render::RenderGraph::PassContext& ctx); ///< G17, after particles, before TAA
    void drawFlare(fuhgl::render::RenderGraph::PassContext& ctx); ///< G30, after bloom, before TAA
    void drawCa(fuhgl::render::RenderGraph::PassContext& ctx);    ///< G32, after upscale, before DoF
    void drawVolumetric(fuhgl::render::RenderGraph::PassContext& ctx); ///< G21, after particles, before bloom
    void drawLighting(fuhgl::render::RenderGraph::PassContext& ctx);
    void drawWater(fuhgl::render::RenderGraph::PassContext& ctx);
    void drawFlowWater(fuhgl::render::RenderGraph::PassContext& ctx); ///< Water 2.0, after the planar water
    void drawParticles(fuhgl::render::RenderGraph::PassContext& ctx);
    void drawGlass(fuhgl::render::RenderGraph::PassContext& ctx); ///< G45, after particles/fire/haze
    /// @brief A2: decides per frame which post passes run; bypassed pass-through passes
    /// alias their output to their (resolved) first input in chainAlias_.
    void updatePassRouting();
    /// @brief A2: the resource that really holds `name` this frame (follows the aliases of
    /// bypassed passes; `name` itself when it was written).
    std::string chainSource(const std::string& name) const;
    RenderGraphInfo::Resource* findDeclaredResource(const std::string& name);
    void drawFire(fuhgl::render::RenderGraph::PassContext& ctx);  ///< G44, after particles
    void drawHaze(fuhgl::render::RenderGraph::PassContext& ctx);  ///< G44, after fire, before volumetric
    void setFireUniforms(fuhgl::Program& p, bool haze) const;
    void drawTaa(fuhgl::render::RenderGraph::PassContext& ctx);
    void drawUpscale(fuhgl::render::RenderGraph::PassContext& ctx);
    void drawDof(fuhgl::render::RenderGraph::PassContext& ctx);
    void drawExposure(fuhgl::render::RenderGraph::PassContext& ctx);  ///< P1 eye adaptation (1x1 feedback)
    void drawTonemap(fuhgl::render::RenderGraph::PassContext& ctx);   ///< G40: writes the "ldr" resource now
    void drawComic(fuhgl::render::RenderGraph::PassContext& ctx);       ///< G40, final chain (Effect::ComicLook)
    void drawPresent(fuhgl::render::RenderGraph::PassContext& ctx);
    /// @brief Sky seen in mirror reflections (planar reflection + water): the procedural
    /// weather sky gradient when Effect::Sky is on, else the static sky dimmed by the weather.
    struct ReflSky { fuhgl::math::Vec3 top, bottom; bool useCube = false; float scale = 1.f; };
    ReflSky reflectionSky() const;     ///< G40: last pass, copies the chain end into output()
    void drawHud(); ///< G10 HUD, called from render() after the post graph
    void applyCapabilities();
    void gate(Effect e, bool& flag);

    int width_ = 0, height_ = 0, msaa_ = 0;
    int maxGBufferDrawBuffers_ = 0; ///< WG1: 0 = device limit
    bool gBufferSplit_ = false;     ///< WG1: two geometry passes (fewer than six draw buffers)
    int requestedMsaa_ = 0;         ///< MSAA asked for in create() (the split fallback turns it off)
    std::string createError_;
    int internalWidth_ = 0, internalHeight_ = 0;
    ClusterStats clusterStats_;
    float renderScale_ = 1.f;
    TemporalHistory temporal_;
    WetSurface wetSurfaces_[kWetSurfaceSlots]{};
    const fuhgl::render::SceneView* curScene_ = nullptr;

    bool taaEnabled_ = true;
    bool upscaleEnabled_ = true;
    bool tonemapEnabled_ = true;
    bool iblEnabled_ = true;
    bool particlesEnabled_ = true; ///< Effect::Particles
    const std::vector<const particles::ParticleSystem*>* curParticles_ = nullptr;
    const std::vector<RibbonDraw>* curRibbons_ = nullptr; ///< borrowed for one render only
    bool lightProbesEnabled_ = true; ///< Effect::LightProbes
    const probes::LightProbeGrid* curProbes_ = nullptr;
    bool waterEnabled_ = true;       ///< Effect::Water
    bool gpuSkinningEnabled_ = true; ///< Effect::GpuSkinning (GL >= 4.3, CPU fallback below)
    const std::vector<const anim::GpuSkinner*>* curSkins_ = nullptr; ///< G14 skins of this frame
    bool ssaoEnabled_ = false;   ///< Effect::Ssao (off by default)
    bool ssrEnabled_ = false;    ///< Effect::Ssr (off by default)
    bool bloomEnabled_ = false;  ///< Effect::Bloom (off by default)
    bool volumetricEnabled_ = false; ///< Effect::VolumetricFog (off by default)
    bool wetnessEnabled_ = false;    ///< Effect::Wetness (off by default)
    bool lensFlareEnabled_ = false;  ///< Effect::LensFlare (off by default)
    bool anamorphicEnabled_ = false; ///< Effect::Anamorphic (off by default)
    bool hbaoEnabled_ = false;       ///< Effect::Hbao (off by default)
    bool caEnabled_ = false;         ///< Effect::ChromaticAberration (off by default)
    bool sssEnabled_ = false;        ///< Effect::Subsurface (off by default)
    bool giEnabled_ = false;         ///< Effect::Gi (off by default)
    bool weatheringEnabled_ = false; ///< Effect::Weathering (off by default)
    bool skyEnabled_ = false;        ///< Effect::Sky (off by default)
    bool lightningEnabled_ = false;  ///< Effect::Lightning (off by default)
    bool comicEnabled_ = false;      ///< Effect::ComicLook (off by default)
    bool glassEnabled_ = false;      ///< Effect::Glass (off by default)
    bool fireEnabled_ = false;       ///< Effect::Fire (off by default)
    bool hazeEnabled_ = false;       ///< Effect::HeatHaze (off by default)
    bool autoExposureEnabled_ = false; ///< Effect::AutoExposure (off by default)
    bool vignetteEnabled_ = false;   ///< Effect::Vignette (off by default)
    bool filmGrainEnabled_ = false;  ///< Effect::FilmGrain (off by default)
    bool terrainLayersEnabled_ = false; ///< Effect::TerrainLayers (off by default)
    bool surfaceWearEnabled_ = false;   ///< Effect::SurfaceWear (off by default)
    bool atmosphereEnabled_ = false;    ///< Effect::Atmosphere (off by default)
    bool cloudShadowsEnabled_ = false;  ///< Effect::CloudShadows (off by default)
    bool vegetationWindEnabled_ = false; ///< Effect::VegetationWind (off by default)
    bool impostorsEnabled_ = false;      ///< Effect::Impostors (off by default)
    bool occlusionCullingEnabled_ = false; ///< Effect::OcclusionCulling (off by default)
    const ItemPlaces* itemPlaces_ = nullptr;
    std::unordered_map<const fuhgl::render::Mesh*, std::vector<int>> placesShown_; ///< chosen by placesWithin()
    std::vector<int> placesFound_;
    std::vector<fuhgl::math::Mat4> placesUpload_;
    bool shadowCullingEnabled_ = false;  ///< Effect::ShadowCulling (off by default)
    bool hairShadingEnabled_ = false;    ///< Effect::HairShading (off by default)
    bool voxelGiEnabled_ = false;        ///< Effect::VoxelGi (off by default)
    bool scanMaterialsEnabled_ = false;  ///< Effect::ScanMaterials (off by default)
    std::unordered_map<const fuhgl::render::Material*, ScanMaterial> scanMaterials_; ///< P8 registry
    bool vxLightingOn_ = false;          ///< P7: this frame's lighting pass samples the voxel volume
    int vxUnit_ = 30;                    ///< P7: texture unit of uVxRadiance in the lighting pass
    bool clothShadingEnabled_ = false;   ///< Effect::ClothShading (off by default)
    const std::vector<const void*>* movers_ = nullptr;
    struct MoverState { fuhgl::math::Mat4 model{}; const fuhgl::render::Mesh* mesh = nullptr; unsigned frame = 0; };
    std::unordered_map<const void*, MoverState> moverStates_; ///< of the last frame
    unsigned moverFrame_ = 0;
    float windPrevTime_ = 0.f;           ///< P4: wind clock of the previous frame (motion vectors)
    fuhgl::math::Vec3 atmCloudLit_{1.f, 1.f, 1.f};   ///< P3: per-frame cloud colours (CPU, render())
    fuhgl::math::Vec3 atmCloudShade_{0.3f, 0.33f, 0.4f};
    const std::vector<GlassItem>* glass_ = nullptr;  ///< G45 glass items (setGlass)
    const std::vector<FireSource>* fires_ = nullptr; ///< G44 fires (setFires)
    const std::vector<water::FlowWaterItem>* flowWater_ = nullptr; ///< Water 2.0 rivers/waterfalls (setFlowWater)
    bool flowWaterActive_ = false; ///< resolved per frame
    const std::vector<const MaterialInstance*>* materialInstances_ = nullptr; ///< B2 (setMaterialInstances)
    const std::vector<InstanceBatch*>* instanceBatches_ = nullptr; ///< C1 (setInstanceBatches)
    const gpu::SimFieldTexture* simFields_ = nullptr; ///< 12d live sim field atlas (setSimFields)
    bool glassActive_ = false, fireActive_ = false, hazeActive_ = false; ///< resolved per frame
    std::vector<PostPass> customPasses_; ///< G40: user post passes (survive createInternal/resize)
    const weather::WeatherSystem* curWeather_ = nullptr; ///< G38: active weather state this frame
    const water::WaterSurface* curWater_ = nullptr; ///< G13: active water surface this frame
    fuhgl::math::Mat4 waterModel_{};                 ///< its draw item's model matrix
    fuhgl::math::Vec4 waterClipPlane_{0.f, 1.f, 0.f, 0.f}; ///< world plane (n, d) for clipping
    fuhgl::math::Vec3 waterPlaneN_{0.f, 1.f, 0.f};
    bool decalsEnabled_ = true; ///< Effect::Decals
    const std::vector<Decal>* curDecals_ = nullptr;
    bool dofEnabled_ = false;    ///< Effect::Dof (off by default: costs a fullscreen pass)
    bool hudEnabled_ = false;    ///< Effect::DebugHud (off by default)
    DebugHud hud_;               ///< G10 HUD (created in createInternal)
    float lastFrameMs_ = 0.f;    ///< measured render() duration (HUD)
    unsigned grainFrame_ = 0;    ///< P1 film grain seed (advances per frame)
    bool exposureReset_ = true;  ///< P1: no valid adaptation history (first frame, re-enable, rebuild)
    double lastRenderSec_ = -1.0; ///< P1: steady-clock time of the previous render() (< 0 = none)
    float frameDt_ = 1.f / 60.f; ///< P1: seconds since the previous render() (clamped)
    GpuProfiler profiler_;       ///< Milestone A frame profiler (survives createInternal)
    RenderGraphInfo graphDecl_;  ///< post-graph declarations recorded by buildPostGraph()
    /// @brief A5: per-frame inputs of the frame passes (reflection/shadows/gbuffer). They are
    /// self-targeted passes of the render graph (FuhGLCore F50); render() fills this before
    /// executing the graph and clears it afterwards (the pointers refer to render()'s locals).
    struct FrameData {
        fuhgl::render::SceneView* scene = nullptr;            ///< frame copy (the shadow pass publishes on it)
        const fuhgl::render::SceneView* shadowView = nullptr; ///< shadow casters only
        bool casterChoice = false;                            ///< renderCascades() instead of all casters in each cascade
        fuhgl::math::Mat4 reflViewProj{};
        fuhgl::math::Vec3 reflEye{};
        const std::vector<std::uint32_t>* materialIds = nullptr;
        const std::vector<const anim::GpuSkinner*>* skins = nullptr;
        const std::vector<float>* subsurface = nullptr;
        const std::vector<bool>* simTint = nullptr;
    };
    FrameData frame_;
    bool postScopeOpen_ = false; ///< the profiler "post" scope is open (first post-chain pass opened it)
    /// @brief A2 routing rule of one post pass (parallel to graphDecl_.passes): `active`
    /// empty = always runs; `passthrough` = its off-path is an exact copy of input 0.
    struct PassRule {
        std::function<bool()> active;
        bool passthrough = false;
    };
    std::vector<PassRule> passRules_;
    std::unordered_map<std::string, std::string> chainAlias_; ///< bypassed output -> source
    bool ssaoNeutral_ = false, hbaoNeutral_ = false; ///< AO targets hold 1.0 (off) already
    bool transientAliasing_ = true; ///< A3 (needs FuhGLCore F48)
    fuhglgraphics::gpu::GpuResourceRegistry* gpuRegistry_ = &fuhglgraphics::gpu::GpuResourceRegistry::shared(); ///< A4
    fuhglgraphics::shader::ShaderLibrary* shaderLib_ = &fuhglgraphics::shader::ShaderLibrary::shared(); ///< B1
    std::uint64_t shaderGeneration_ = 0; ///< library generation the programs were built from
    bool shadows_ = false;
    bool csmEnabled_ = false;
    int shadowSize_ = 0;   ///< map size of the single ShadowMap (recreated on resize/scale change)
    int csmSize_ = 0;      ///< map size of the CascadeShadowMap (recreated on resize/scale change)
    int csmCascades_ = 0;
    float shadowZNear_ = 0.5f, shadowZFar_ = 200.f;
    fuhgl::math::Vec3 shadowCenter_{0.f, 0.f, 0.f};
    float shadowRadius_ = 10.f;
    float shadowStrength_ = 1.f;
    bool pointShadows_ = false;  ///< F46: point-light cube shadow requested
    int pointShadowLightIndex_ = -1;
    int activePointShadowLightIndex_ = -1; ///< resolved during render() (-1 = none this frame)
    int pointShadowSize_ = 1024;
    float pointShadowNear_ = 0.5f, pointShadowFar_ = 100.f;
    float pointShadowStrength_ = 1.f;
    fuhgl::render::CubeShadowMap pointShadowMap_; ///< F46: allocated when pointShadows_
    static constexpr int kMaxLampShadows = 8;
    struct LampShadow {
        fuhgl::math::Vec3 position{0.f, 0.f, 0.f};
        float reach = 0.f;      ///< far plane = range of the light
        int light = -1;         ///< index into this frame's lights, -1 = slot unused
        std::uint64_t drawn = 0;///< frame of the last update, 0 = never
        float shown = 0.f;      ///< 0..1 fade
    };
    const fuhgl::render::Mesh* placesWithin(const fuhgl::render::Mesh* mesh, const std::function<bool(const fuhgl::math::Vec4&)>& reaches,
                                            fuhgl::math::Vec4* around = nullptr); ///< nullptr = none
    void showAllPlaces(); ///< undoes placesWithin()
    void renderCascades(const fuhgl::render::SceneView& all, const fuhgl::render::Light& sun); ///< casters per cascade
    void renderLampShadows();   ///< chooses the lamps and redraws the oldest maps
    int lampShadows_ = 0, lampShadowSize_ = 256, lampCount_ = 0;
    std::uint64_t lampFrame_ = 0;
    std::array<LampShadow, kMaxLampShadows> lampSlots_{};
    fuhgl::render::ShadowTarget lampShadowMap_; ///< layers lamp * 6 + cube face

    const fuhgl::Texture* skyCube_ = nullptr;
    int glMajor_ = 0, glMinor_ = 0;
    std::uint64_t warnedMask_ = 0; ///< effects already warned about (bit = Effect index; > 32 effects)
};

} // namespace fuhglgraphics::render
