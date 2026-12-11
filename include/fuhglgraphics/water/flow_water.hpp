#pragma once

/// @file flow_water.hpp
/// @brief Water 2.0: flowing water (rivers, rapids, waterfall curtains) for the G3 deferred
/// renderer — the companion of the planar `WaterSurface` (lakes, sea).
///
/// A flowing-water item is an arbitrary mesh (a river ribbon, a waterfall sheet, a canal)
/// whose vertices carry the flow (`MeshData` layout, 11 floats/vertex): `color` = world flow
/// velocity in m/s, `uv.x` = foam 0..1, `uv.y` = water depth in m (`water::traceRiver()`
/// builds such meshes). The renderer shades it in its own forward pass right after the
/// planar water (`render::Effect::Water`):
///
/// - **flow-mapped ripples**: two phases of a procedural ripple normal are advected along the
///   local velocity and cross-faded (`flowPhase()`), so the surface streams with the current
///   without stretching; faster water gets rougher, choppier normals;
/// - **reflection**: screen-space march against the depth buffer (banks, trees, the sky
///   seen in the river) with the sky cubemap + sun as fallback, Fresnel-weighted;
/// - **refraction + absorption**: the scene behind is distorted by the normal and absorbed
///   along the real water thickness (Beer-Lambert per channel) — clear shallows, dark pools;
/// - **foam / white water**: vertex foam (rapids, plunge pools, curtains) broken up by
///   advected foam cells, streaks stretched along the flow on waterfalls, plus contact foam
///   where the water gets thin at the banks;
/// - **soft banks**: the edge fades with the water thickness (no hard intersection line).
///
/// Attach it via `scene::FlowWaterComponent`; `fillFrame()` collects the items in
/// `FrameData::flowWater` and `DeferredRenderer::setFlowWater()` hands them to the pass.

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

namespace fuhglgraphics::water {

/// @brief Look of a flowing-water mesh.
struct FlowWaterMaterial {
    fuhgl::math::Vec3 shallowColor{0.10f, 0.24f, 0.22f}; ///< in-scatter color of thin water
    fuhgl::math::Vec3 deepColor{0.010f, 0.045f, 0.055f}; ///< in-scatter color of deep pools
    fuhgl::math::Vec3 extinction{0.45f, 0.11f, 0.08f};   ///< Beer-Lambert extinction per meter (r, g, b)
    fuhgl::math::Vec3 foamColor{0.92f, 0.95f, 0.97f};
    float fresnelF0 = 0.02f;        ///< water ~0.02
    float reflectionStrength = 1.f; ///< 0 = no reflection
    float rippleScale = 1.4f;       ///< ripple frequency (1/m)
    float normalStrength = 0.8f;    ///< ripple normal amplitude (scaled up with the speed)
    float flowCycle = 1.6f;         ///< seconds per flow-map phase (two cross-faded phases)
    float speedScale = 1.f;         ///< multiplies the vertex velocity (slow motion / exaggeration)
    float foamStrength = 1.f;       ///< overall foam (0 = off)
    float edgeFade = 0.18f;         ///< water thickness (m) over which the banks fade in
    float refractionDistortion = 0.03f;
    float glintPower = 600.f;       ///< sun-glint exponent
    int ssrSteps = 20;              ///< screen-space reflection march steps (0 = sky only)
};

/// @brief One flowing-water draw for the renderer (filled by scene::FlowWaterComponent).
struct FlowWaterItem {
    const fuhgl::render::Mesh* mesh = nullptr;
    fuhgl::math::Mat4 model{};
    FlowWaterMaterial material;
    float time = 0.f; ///< animation time in seconds
};

/// @brief Two-phase flow-map timing (pure, mirrors the shader). For animation time `t` and a
/// phase length `cycle` returns the advection offsets (in seconds of flow) of both phases
/// and their blend weights: w0 + w1 = 1, a phase has weight 0 exactly when it wraps (so the
/// reset is invisible).
struct FlowPhase {
    float offset0 = 0.f, offset1 = 0.f;
    float weight0 = 1.f, weight1 = 0.f;
};
FlowPhase flowPhase(float t, float cycle);

/// @brief Flow-water mesh attributes of one vertex (decode helper for tests / tools).
struct FlowVertex {
    fuhgl::math::Vec3 pos, normal, velocity;
    float foam = 0.f, depth = 0.f;
};
FlowVertex flowVertex(const fuhgl::render::MeshData& mesh, std::size_t index);

} // namespace fuhglgraphics::water
