#pragma once
/// @file foliage.hpp
/// @brief Leaf cards: a full crown from few triangles. A tuft of crossed quads carries a tag in its texture
/// coordinates; the deferred renderer (G-buffer, impostors) cuts a dozen leaves or a fir twig out of each quad
/// (shaders/deferred/leaf_card.glsl). Needs no texture and no material. Other renderers show plain quads.
///
/// Pure CPU, deterministic, no GL.

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <cstddef>
#include <vector>

namespace fuhglgraphics::procedural {

enum class LeafCardKind { Broad = 0, Needles = 1 };

/// @brief One sprig: `out` points away from the wood that carries it.
struct LeafTuft {
    fuhgl::math::Vec3 center{};
    fuhgl::math::Vec3 out{0.f, 1.f, 0.f};
    fuhgl::math::Vec3 normal{0.f, 1.f, 0.f}; ///< for the light: of the crown, not of the quad, so the crown is lit as one body
    fuhgl::math::Vec3 color{0.2f, 0.4f, 0.15f};
    float size = 1.f;                        ///< edge length of the quads
    unsigned seed = 0;
};

/// Triangles of one card: both sides of a quad.
inline constexpr std::size_t kLeafCardTriangles = 4;

/// @brief Appends `cards` (1..4) crossed quads per tuft; they are always the last triangles of `out`.
void appendLeafTufts(fuhgl::render::MeshData& out, const std::vector<LeafTuft>& tufts, LeafCardKind kind, int cards = 3);

/// @brief Is the vertex with this u part of a leaf card?
inline bool isLeafCard(float u) { return u >= -24.25f && u <= -18.75f; }

/// @brief Cards in a mesh.
std::size_t leafCardCount(const fuhgl::render::MeshData& mesh);

/// @brief A lighter mesh for the distance: keeps about `share` of the cards, each larger, and all other triangles.
fuhgl::render::MeshData thinLeafCards(const fuhgl::render::MeshData& mesh, float share);

/// @brief CPU twin of the shader: is this place of a card covered, seen from near by?
bool leafCardCovers(float u, float v);

} // namespace fuhglgraphics::procedural
