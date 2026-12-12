#pragma once

/// @file garment.hpp
/// @brief P6 garments: real cloth geometry over the finished skin (layer after the skin, before
/// the hair — see CLAUDE.md), draped by the cloth simulation (anim/cloth.hpp).
///
/// - Skirt / tunic hem: a closed tube pinned at the waist. Each row's cross section comes from
///   the skin (rays marched outward to the first skin exit; rows between the legs keep
///   the radius above, so the hem wraps both legs) plus `ease`; below the hips the tube never narrows and flares by `flare`.
/// - Cloak: an open sheet pinned around the back of the neck and over the shoulders
///   (+-`cloakAngle` around the back), falling to `length`.
/// - Draping: `settleSeconds` of simulation against the skin SDF at generation time, so the
///   returned mesh already hangs; `Garment::sim` keeps the state for runtime animation
///   (wind, `Garment::update`).
/// - Output: double-sided MeshData (outer color + darker lining) with the P6 cloth tag in the
///   UVs (uv.x = arc length [m] + render::kClothUvTag, uv.y = length down [m]), so the
///   deferred renderer's Effect::ClothShading weaves and shades it without a material mask.

#include <fuhglgraphics/anim/cloth.hpp>
#include <fuhglgraphics/procedural/creaturegen.hpp>
#include <fuhglgraphics/procedural/humangen.hpp>

#include <fuhgl/render/mesh.hpp>

#include <vector>

namespace fuhglgraphics::procedural {

enum class GarmentKind { Skirt, Cloak };

struct GarmentParams {
    GarmentKind kind = GarmentKind::Skirt;
    float length = -1.f;      ///< drop from the pinned edge [m] (auto: skirt to below the knee, cloak to mid-calf)
    float ease = 0.02f;       ///< gap between skin and cloth at the pinned edge [m]
    float flare = 0.25f;      ///< skirt: radius growth per metre of drop below the hips
    float cloakAngle = 2.0f;  ///< cloak: half opening angle around the back [rad] (pi = closed)
    float spacing = 0.04f;    ///< grid spacing [m]
    float settleSeconds = 2.f; ///< draping time at generation (0 = rest shape)
    fuhgl::math::Vec3 color{0.42f, 0.30f, 0.20f};  ///< outer fabric (authored sRGB, like vertex paint)
    fuhgl::math::Vec3 lining{0.30f, 0.26f, 0.22f}; ///< inner side
    anim::ClothParams cloth;  ///< simulation parameters (draping + runtime)
};

struct Garment {
    fuhgl::render::MeshData mesh;      ///< draped, double-sided, cloth-tagged UVs
    anim::ClothSim sim;                ///< runtime state (collides with a baked copy of the skin SDF)
    std::vector<fuhgl::math::Vec2> uvs; ///< per grid particle (tagged)
    fuhgl::math::Vec3 color, lining;
    float seamU = 0.f;                 ///< closed tubes: uv.x span of the seam column
    int pinJoint = -1;                 ///< skeleton joint the pinned edge belongs to (waist / neck)
    /// @brief Steps the simulation and rewrites `mesh`.
    void update(float dt) {
        sim.step(dt);
        sim.writeMesh(mesh, uvs, color, lining, seamU);
    }
};

/// @brief Builds and drapes a garment over the human's skin. `field` is the skin SDF; it is baked
/// into a 1.5 cm grid around the garment for the simulation, so it need not outlive the call.
Garment generateGarment(const Skeleton& skel, const HumanBlueprint& bp, const AnatomyField& field,
                        const GarmentParams& gp = {});

/// @brief Body capsules from the skeleton's torso / limb link prims (cheap colliders for
/// animated characters), inflated by `inflate` [m].
std::vector<anim::ClothCapsule> bodyCapsules(const Skeleton& skel, float inflate = 0.f);

} // namespace fuhglgraphics::procedural
