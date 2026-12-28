// PI-4 — the narrow interface an app needs from "a renderer", so the DeferredRenderer (Mid/High) and
// the LowRenderer (Pi 4 class, ForwardRenderer based) can be exchanged by tier.
//
// Deliberately small: create/resize, one render call, the LDR output, effect gating. Everything
// renderer specific (post graph, shadows setup, decals, fire, ...) stays on the concrete class; an
// app that needs it keeps a concrete pointer (or checks kind()).
#pragma once

#include "effects.hpp"
#include "hardware_tier.hpp"
#include "ribbon.hpp"

#include <fuhgl/render/scene.hpp>

#include <cstdint>
#include <vector>

namespace fuhgl { class Framebuffer; }

namespace fuhglgraphics::anim { class GpuSkinner; }
namespace fuhglgraphics::particles { class ParticleSystem; }
namespace fuhglgraphics::probes { class LightProbeGrid; }
namespace fuhglgraphics::water { class WaterSurface; }
namespace fuhglgraphics::weather { class WeatherSystem; }

namespace fuhglgraphics::render {

struct Decal;

enum class RendererKind { Deferred, Low };

/// @brief One frame worth of input. Everything but `scene` is optional and parallel to
/// scene->items where noted; a renderer ignores what its tier does not draw (the Low renderer has
/// no decals, probes, SSS or GPU skinning).
struct FrameInputs {
    const fuhgl::render::SceneView* scene = nullptr;
    const std::vector<std::uint32_t>* materialIds = nullptr;
    const std::vector<bool>* castShadow = nullptr;
    const std::vector<const particles::ParticleSystem*>* particleSystems = nullptr;
    const probes::LightProbeGrid* lightProbes = nullptr;
    const std::vector<Decal>* decals = nullptr;
    const water::WaterSurface* water = nullptr;
    const std::vector<const anim::GpuSkinner*>* skins = nullptr;
    const std::vector<float>* subsurface = nullptr;
    const weather::WeatherSystem* weather = nullptr;
    const std::vector<bool>* simTint = nullptr;
    /// Optional world-space ribbons, borrowed for this frame; Low ignores them.
    const std::vector<RibbonDraw>* ribbons = nullptr;
};

class IFrameRenderer {
public:
    virtual ~IFrameRenderer() = default;

    virtual RendererKind kind() const = 0;
    /// @brief Creates the render targets at the output size. Needs a current GL context.
    virtual bool create(int width, int height, int msaaSamples) = 0;
    virtual void resize(int width, int height) = 0;
    /// @brief Renders one frame into output(). No-op when `in.scene` is null.
    virtual void renderFrame(const FrameInputs& in) = 0;
    /// @brief LDR output target (RGBA8).
    virtual fuhgl::Framebuffer& output() = 0;
    virtual int width() const = 0;
    virtual int height() const = 0;
    /// @brief Can this renderer on this device run the effect (version gate + tier gate)?
    virtual bool effectSupported(Effect e) const = 0;
    virtual void setEffectEnabled(Effect e, bool on) = 0;
};

} // namespace fuhglgraphics::render
