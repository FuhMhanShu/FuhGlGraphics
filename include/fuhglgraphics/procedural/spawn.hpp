#pragma once

/// @file spawn.hpp
/// @brief Populates a generated world with humans and creatures: planSpawns() picks WHERE
/// (pure CPU, deterministic per seed + world) and buildSpawnPrototype() builds the few shared
/// meshes the placements instance (generating one SDF -> marching-cubes body per placement
/// would take minutes).
///
/// Placement rules (all from GeneratedWorld data, no GL):
///   - everywhere: above the water level (+margin), not on a pond / ocean / shore cell, slope
///     below `maxSlopeDeg`, never inside a house / rock / tree footprint, `minSpacing` apart;
///   - humans: inside settlements (cities, villages, hamlets; weighted by house count), road
///     cells preferred; without settlements they wander along the roads or anywhere on land;
///   - creatures: wild land away from settlements and roads, species by biome (grassland ->
///     savanna, forest -> temperate forest, jungle, taiga/tundra (polar), desert (arid),
///     rock -> mountains); every biome gets herbivore / omnivore / carnivore variants.
/// The plan lists distinct prototypes (SpawnPlan::prototypes) and the placements pointing at
/// them (SpawnPoint::prototype), so an app builds each prototype mesh once.

#include "creaturegen.hpp"

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

struct GeneratedWorld;

enum class SpawnKind { Human, Creature };

/// @brief Knobs of planSpawns().
struct SpawnParams {
    unsigned seed = 1;             ///< same world + seed -> same plan
    int humans = 12;               ///< humans to place (0..400)
    int creatures = 24;            ///< creatures to place (0..800)
    int humanVariants = 3;         ///< distinct human meshes (sex / age / skin / hair mix), 1..12
    int creatureVariants = 2;      ///< distinct creature meshes PER BIOME, 1..6
    int maxCreaturePrototypes = 12; ///< cap on all creature meshes (each costs generation time)
    float maxSlopeDeg = 32.f;      ///< steeper ground is skipped
    float waterMargin = 0.4f;      ///< min height above the water level (world units)
    float minSpacing = 2.0f;       ///< min distance between two placements
    float creatureSettlementDistance = 12.f; ///< creatures stay this far outside a settlement radius
    float creatureRoadDistance = 5.f;        ///< ... and this far from any road
};

/// @brief One mesh to build: a human or a creature of a biome (see buildSpawnPrototype()).
struct SpawnPrototype {
    SpawnKind kind = SpawnKind::Human;
    unsigned seed = 1;
    // human
    bool male = false;
    float ageYears = 30.f;
    float skinTone = 0.35f;
    float hairTone = 0.5f;
    // creature
    CreatureBiome biome = CreatureBiome::TemperateForest;
    Climate climate = Climate::Temperate;
    Diet diet = Diet::Omnivore;
    float massKg = 40.f;
    std::string label; ///< short description for node names / logs
};

/// @brief One placement: stands on the ground at `position`, turned by `rotY` (radians).
struct SpawnPoint {
    SpawnKind kind = SpawnKind::Human;
    fuhgl::math::Vec3 position{0.f, 0.f, 0.f};
    float rotY = 0.f;
    int prototype = 0; ///< index into SpawnPlan::prototypes
    int biome = -1;    ///< worldgen Biome cast at the spot (-1 unknown)
};

struct SpawnPlan {
    std::vector<SpawnPrototype> prototypes; ///< only prototypes that are actually used
    std::vector<SpawnPoint> points;
    int humansPlaced = 0, creaturesPlaced = 0;
};

/// @brief Plans the placements. Needs a heightmap world (Mode::Landscape / Mode::World); a
/// city-only world yields an empty plan. Deterministic.
SpawnPlan planSpawns(const GeneratedWorld& world, const SpawnParams& params);

/// @brief Builds the mesh of a prototype: vertex-colored (11 floats / vertex), +Y up, facing
/// +Z, standing on y = 0 and centered on x/z. `resolution` = voxels along the longest edge
/// (16..96; ~40 is a good crowd quality), `hair` adds strand hair to humans (slower).
fuhgl::render::MeshData buildSpawnPrototype(const SpawnPrototype& proto, int resolution = 40, bool hair = true);

} // namespace fuhglgraphics::procedural
