#pragma once

/// @file hairgen.hpp
/// @brief G32 hair: strand geometry for procedural humans (and zombies). Guide strands are
/// rooted on the real scalp surface (ray-marched anatomy SDF, inside the same hairline the
/// skin paint uses), grown segment by segment with stiffness + comb direction + gravity and
/// kept outside the head/neck/shoulders by SDF collision (push-out along the gradient);
/// child strands are cloned around each guide with clumping toward the tip and optional curls;
/// every strand becomes a tapered ribbon lying on the hair surface (normals perpendicular to the tangent,
/// oriented outward, so the hair is lit like a volume). Styles: short (combed back from a side
/// part), long (center part, falls over the shoulders), bald fringe, infant fuzz, plus a
/// full beard for bearded men. Zombie looks thin the hair out in patches.
/// The result is a plain MeshData (vertex colors) that can be appended to the body mesh, so
/// `computeSkinWeights()` binds it to the head and it animates with the rig.
/// Texture coordinates: uv.x = side across the ribbon (0..1) + math::kHairUvTag (the P6
/// strand tag the deferred renderer's Effect::HairShading looks for), uv.y = 0 root .. 1 tip.

#include <fuhglgraphics/math/vertex_tags.hpp>
#include <fuhglgraphics/procedural/humangen.hpp>

namespace fuhglgraphics::procedural {

/// @brief Hair generation parameters; negative values = derived from the blueprint.
struct HairParams {
    int strands = 3000;       ///< upper bound on scalp ribbons (including wisps); 0 disables all hair
    int strandsPerClump = 5;  ///< children per guide strand
    float length = -1.f;      ///< strand length [m] (auto: style/sex/age)
    float curl = -1.f;        ///< 0 straight .. 1 tight curls (auto: seeded)
    float clump = 0.58f;      ///< 0 loose .. 1 strands converge into locks at the tips
    float width = -1.f;       ///< ribbon width at the root [m] (auto)
    bool beard = true;        ///< strands for a full beard (HumanBlueprint::facialHair >= 1)
};

/// @brief Generates hair strand ribbons for a human skeleton (rest pose or zombified).
/// Empty MeshData for a bald head without a fringe.
fuhgl::render::MeshData generateHair(const Skeleton& skel, const HumanBlueprint& bp,
                                     const HumanLook& look, const Anatomy& an,
                                     const HairParams& hp = {}, unsigned seed = 1u);

/// @brief Appends `src` to `dst` (11-float vertices, indices offset).
void appendMesh(fuhgl::render::MeshData& dst, const fuhgl::render::MeshData& src);

} // namespace fuhglgraphics::procedural
