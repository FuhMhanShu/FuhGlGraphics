#pragma once

/// @file grass.hpp
/// @brief G37 grass: eco-driven grass tufts + world scatter for GPU instancing.
///
/// Grass is part of the vegetation system: the same environment vector (temperature,
/// humidity, wind, shade) that shapes trees and shrubs decides what grows on the ground —
/// tall lush dark-green grass in warm wet places, a flowering meadow in the temperate zone,
/// short straw-yellow tufts in dry steppe, short blue-green alpine grass in the cold.
///
/// `makeGrassTuft()` builds one tuft mesh (curved, tapered, double-sided blades with a
/// root-to-tip color gradient, optional blossoms; normals bent towards +y for soft
/// lighting). `scatterGrass()` samples the generated world (jittered grid at `density` tufts
/// per m^2) and keeps a tuft where the ground is grassland: splatmap grass weight, above the
/// water line, not too steep, off roads / house pads / city plates (they already zero the
/// grass weight), thinned in the shade under tree crowns. Every tuft gets a transform (terrain
/// height, random yaw, size from the local climate) in the layer of its grass type, so the app
/// draws each layer with ONE instanced draw call (scene::InstanceLayout::Explicit).
/// Pure CPU, deterministic per seed, no GL.

#include "vegetation.hpp"
#include "worldgen.hpp"

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

/// @brief Grass type picked from the local climate.
enum class GrassKind { Meadow = 0, Lush, Dry, Alpine };

/// @brief Grass type of an environment: Alpine when cold, Dry when dry, Lush when warm + wet,
/// Meadow otherwise.
GrassKind grassKindFor(const EcoEnvironment& eco);

/// @brief One grass tuft (local space, base at y = 0): `blades` curved tapered blades,
/// double-sided, root-dark -> tip-light gradient in the kind's palette, meadows get a few
/// blossoms. Height ~0.15 m (alpine/dry) .. 0.7 m (lush).
fuhgl::render::MeshData makeGrassTuft(GrassKind kind, unsigned seed, int blades = 11);

/// @brief A disc where grass is generated (e.g. around the camera views); outside of all
/// discs nothing is placed. Empty list = the whole world.
struct GrassFocus {
    fuhgl::math::Vec2 center{0.f, 0.f};
    float radius = 40.f;
};

/// @brief Parameters of scatterGrass().
struct GrassParams {
    float density = 3.f;            ///< tufts per m^2 on ideal grassland
    int maxTufts = 60000;           ///< cap over all layers (density is thinned uniformly to fit)
    std::vector<GrassFocus> focus;  ///< generation areas (empty = whole world)
    float treeShadeRadius = 3.2f;   ///< grass thins out under tree crowns (shade)
    unsigned seed = 1;
};

/// @brief One grass type: its tuft mesh + the instance transforms (one instanced draw).
struct GrassLayer {
    GrassKind kind = GrassKind::Meadow;
    std::string name;                           ///< "meadow" / "lush" / "dry" / "alpine"
    fuhgl::render::MeshData tuft;               ///< local tuft mesh
    std::vector<fuhgl::math::Mat4> transforms;  ///< world transforms of the tufts
};

/// @brief Result of scatterGrass(): one layer per grass kind that occurs.
struct GrassField {
    std::vector<GrassLayer> layers;
    std::size_t total = 0;          ///< tufts over all layers
};

/// @brief Scatters grass tufts over a generated landscape / world (see file doc). Uses the
/// world's heightmap, splatmap (grass weight), temperature / humidity maps and tree
/// positions. Deterministic per params.seed.
GrassField scatterGrass(const GeneratedWorld& world, const GrassParams& params);

} // namespace fuhglgraphics::procedural
