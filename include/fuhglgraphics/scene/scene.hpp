#pragma once

/// @file scene.hpp
/// @brief G9 scene graph: Scene owns the root Node, updates world transforms + world AABBs
/// and fills a FrameData (fuhgl::render::SceneView + parallel materialIds / castShadow
/// vectors + merged Effects) that is rendered by the G3 DeferredRenderer:
///
///   fuhglgraphics::scene::Scene scene;
///   ... build nodes, attach components ...
///   fuhglgraphics::scene::FrameData frame;
///   scene.fillFrame(frame, &camera, 1280, 720);
///   frame.effects.applyTo(renderer);
///   renderer.render(frame.view, &frame.materialIds, &frame.castShadow);

#include "../render/decals.hpp"
#include "../render/fire.hpp"
#include "../render/glass.hpp"
#include "../water/flow_water.hpp"
#include "effects.hpp"
#include "node.hpp"
#include "runtime_view.hpp"

#include <fuhgl/math/frustum.hpp>
#include <fuhgl/render/scene.hpp>

#include <cstdint>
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
}

namespace fuhglgraphics::weather {
class WeatherSystem;
}

namespace fuhglgraphics::scene {

/// @brief Everything one frame needs: the FuhGLCore SceneView plus the parallel per-item
/// vectors for the G3 renderer, the merged Effects of the whole graph, the G5 particle
/// systems collected from ParticleEmitterComponents (rendered when Effect::Particles is
/// on), the G7 light-probe grid of the first LightProbeComponent (rendered when
/// Effect::LightProbes is on) and the G8 decals of all DecalComponents (projected into the
/// G-buffer when Effect::Decals is on).
struct FrameData {
    fuhgl::render::SceneView view;          ///< items + lights + camera + size
    std::vector<std::uint32_t> materialIds; ///< parallel to view.items (G-buffer MaterialId)
    std::vector<bool> castShadow;           ///< parallel to view.items (shadow depth pass)
    Effects effects;                        ///< merged union of all node effects
    std::vector<const particles::ParticleSystem*> particleSystems; ///< G5 emitters
    const probes::LightProbeGrid* lightProbes = nullptr;           ///< G7 probe grid
    std::vector<render::Decal> decals;                              ///< G8 decals
    const water::WaterSurface* water = nullptr;                    ///< G13 water surface (first wins)
    std::vector<const anim::GpuSkinner*> skins;                    ///< G14 GPU skinning, parallel to view.items (MeshEntry::gpuSkin)
    std::vector<float> subsurface;                                 ///< G33 SSS factors, parallel to view.items (MeshEntry::subsurface)
    std::vector<bool> simTint;                                     ///< 12d sim-field tint opt-in, parallel to view.items (MeshEntry::simTint)
    std::vector<const void*> movers;                               ///< parallel to view.items: who moves (MeshEntry::moves, a key that lasts), null = scenery -> DeferredRenderer::setMovers
    const weather::WeatherSystem* weather = nullptr;               ///< G38 weather state (first WeatherComponent in the graph wins)
    std::vector<render::FireSource> fires;                         ///< G44 fires (FireComponent) -> DeferredRenderer::setFires
    std::vector<render::GlassItem> glass;                          ///< G45 glass items (GlassComponent) -> DeferredRenderer::setGlass
    std::vector<water::FlowWaterItem> flowWater;                   ///< Water 2.0 rivers/waterfalls (FlowWaterComponent) -> DeferredRenderer::setFlowWater
    std::vector<render::InstanceBatch*> instanceBatches;           ///< C2 culled instancing (Instancing::culled) -> DeferredRenderer::setInstanceBatches
};

/// @brief What fillFrame() takes along from outside the picture because its shadow falls into it. Without it a
/// shadow jumps into view together with its house. The renderer draws such items into the shadow maps only.
struct ShadowReach {
    fuhgl::math::Vec3 direction{0.f, -1.f, 0.f}; ///< the way of the light, normalized
    float length = 0.f;                          ///< longest shadow along it (height / -direction.y)
    float around = 0.f;                          ///< further margin to all sides, for shadows of lamps

    /// @brief `frustum` with its planes moved outwards: what touches it may cast a shadow into the picture.
    fuhgl::math::Frustum widened(fuhgl::math::Frustum frustum) const;
};

/// @brief The G9 scene graph (root node + frame filling with frustum culling).
class Scene {
public:
    Scene();

    Node& root() { return root_; }
    const Node& root() const { return root_; }

    /// @brief Recomputes world matrices and world AABBs of the whole graph.
    void updateWorldTransforms();

    /// @brief Fills `frame` from the graph: sets view.camera/width/height/aspect, traverses
    /// the nodes (frustum culling when `cull` and a camera is available), appends draw
    /// items + lights, fills materialIds/castShadow and merges all node Effects into
    /// frame.effects. G38: when a WeatherComponent was visited, its weather state is applied
    /// to frame.view (sun/ambient/fog/lights) and frame.effects.params (volumetric/wetness/
    /// exposure) after the traversal, and exposed as frame.weather for
    /// DeferredRenderer::render(..., frame.weather).
    /// @param camera explicit camera; when nullptr, the first CameraComponent in the graph
    /// is used (frame.view.camera stays nullptr when there is none).
    /// @param shadows with `cull`: also takes nodes outside the picture whose shadow reaches it.
    void fillFrame(FrameData& frame, const fuhgl::Camera* camera, int width, int height,
                   bool cull = true, const ShadowReach* shadows = nullptr);

    /// @brief B3b: the flat runtime view this scene fills frames from (records in pre-order,
    /// world matrices + node AABBs valid after updateWorldTransforms()/fillFrame()). Tests
    /// and future GPU-culling consumers read it; do not mutate the graph through it.
    const RuntimeView& runtimeView() const { return runtime_; }
    /// @brief B3c: opt-in incremental world-matrix/AABB updates. Off (default): every
    /// updateWorldTransforms()/fillFrame() recomputes all nodes, exactly as before. On: a
    /// frame without any Node::touch() costs O(1) and a touched node recomputes only itself,
    /// its subtree and its ancestors' AABBs — results are bit-identical to a full update
    /// **provided every edit of a node's transform / mesh entries / instancing is reported**
    /// with Node::touch() (the engine's commands, animation player and serializer do; code
    /// editing the public fields directly must).
    void setChangeTracking(bool on) { changeTracking_ = on; }
    bool changeTracking() const { return changeTracking_; }

private:
    void fillFlat(FrameData& frame, const fuhgl::math::Frustum* frustum) const; ///< B3b
    const fuhgl::Camera* findCameraFlat() const; ///< B3b: first CameraComponent, pre-order

    Node root_{"root"};
    RuntimeView runtime_; ///< B3b: flat pre-order cache, kept in sync via graphStamp()
    bool changeTracking_ = false; ///< B3c: incremental runtime-view updates (opt-in)
};

} // namespace fuhglgraphics::scene
