#pragma once

/// @file wildflowers.hpp
/// @brief Wild flowers in the grass: clumps of six kinds that grow in patches.
///
/// `makeWildflowers()` builds one clump (thin stems, open blossoms that face the sky, normals upwards like the
/// meadow around). `scatterWildflowers()` lets them grow where scatterGrass() would put grass: patches of about
/// 8 m with one or two leading kinds, a few single clumps between them, none on roads, fields of other land
/// use, steep ground, below the water line or in deep shade. One layer per kind = one instanced draw call.
/// Pure CPU, deterministic per seed, no GL.

#include "grass.hpp"

namespace fuhglgraphics::procedural {

enum class WildflowerKind { Daisy = 0, Poppy, Cornflower, Buttercup, Bellflower, Clover, Count };
/// @brief "daisy", "poppy", ... ; nullptr for invalid values.
const char* wildflowerName(WildflowerKind kind);

/// @brief One clump, base at y = 0, about 1 m across and 0.35-0.75 m high. `fine` = false: about a third of
/// the triangles, for far away or slow graphics cards.
fuhgl::render::MeshData makeWildflowers(WildflowerKind kind, unsigned seed, bool fine = true);

struct WildflowerParams {
    int maxClumps = 8000;    ///< over all kinds; thinned evenly to fit
    float patchSize = 8.f;  ///< metres
    float share = 0.3f;      ///< part of the meadow covered by patches, 0..1
    float shadeRadius = 2.2f; ///< none this close to a trunk
    std::vector<GrassFocus> focus; ///< empty = whole world
    unsigned seed = 1;
};

struct WildflowerLayer {
    WildflowerKind kind = WildflowerKind::Daisy;
    std::vector<fuhgl::math::Mat4> transforms;
};

/// @brief Kinds without a clump are left out.
std::vector<WildflowerLayer> scatterWildflowers(const GeneratedWorld& world, const WildflowerParams& params);

} // namespace fuhglgraphics::procedural
