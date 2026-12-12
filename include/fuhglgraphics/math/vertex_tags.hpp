#pragma once

/// @file vertex_tags.hpp
/// @brief P6 vertex tags: the mesh-data convention between the generators that write tagged
/// vertices (procedural::generateHair, procedural::generateGarment, the character baker) and
/// the renderer that reads them (gbuffer.frag, render/hair_cloth.hpp re-exports these as
/// render::kHairUvTag ...). A tag is an offset on uv.x far outside the 0..1 texture range.
/// It lives in the GL-free base layer so that neither side has to depend on the other.

namespace fuhglgraphics::math {

/// @brief uv.x offset of hair ribbon vertices (uv.x in [kHairUvTag, kHairUvTag + 1]).
constexpr float kHairUvTag = -8.f;
/// @brief uv.x offset of garment vertices (uv.x in [kClothUvTag, kClothUvTag + 32)).
constexpr float kClothUvTag = -64.f;

inline bool isHairUv(float u) { return u >= kHairUvTag - 0.25f && u <= kHairUvTag + 1.25f; }
inline bool isClothUv(float u) { return u >= kClothUvTag - 0.25f && u < kClothUvTag + 32.f; }

} // namespace fuhglgraphics::math
