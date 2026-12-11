#pragma once

/// @file cave_fauna.hpp
/// @brief PA-3e: procedural cave dwellers. Four kinds share one pipeline with the
/// creature generator (creature.hpp / creaturegen.hpp):
///
/// 1. **Joints**: a rig skeleton per kind (bat: arm and five finger chains per
///    wing, legs, tail; spider: cephalothorax, abdomen, eight four-segment legs,
///    chelicerae, palps; olm: a spine chain with tiny limbs and gill tufts; cave
///    fish: a spine chain with fins). Proportions live only here.
/// 2. **Bone / muscle / skin**: the layered anatomy SDF (`anatomySdf`) derives
///    bone anchors, muscle strands and the skin hull from the joints; bat wings
///    are `Skeleton::Membrane` skin sheets spanned over the finger joints.
/// 3. **Coloring** last: fur / cuticle / skin colors, keratin claws, eyes, red
///    gills and translucent fins from the nearest joint, with dark creases.
///
/// `populateCave()` places creatures in a generated CaveLevel: roosting bats under
/// ceilings (flying ones in open chambers), spiders on the floor near walls, olms
/// in pools and the stream, blind fish in the stream. CPU only, deterministic per
/// seed. Units: meters, Y up, creature forward = +Z.

#include "cave_level.hpp"
#include "creature.hpp"

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::procedural {

inline constexpr unsigned kCaveFaunaGeneratorVersion = 1;

/// Stable order; append only.
enum class CaveCreatureKind { Bat = 0, Spider, Olm, CaveFish };
inline constexpr int kCaveCreatureKindCount = 4;
/// "bat", "spider", "olm", "cave_fish".
const char* caveCreatureKindName(CaveCreatureKind kind);

/// Bat: Flying (wings spread) or Roosting (wings folded, hanging head down from
/// its feet). The other kinds ignore the pose (spider stands, olm crawls with an
/// S-curve, the fish swims with a tail beat).
enum class CaveCreaturePose { Default = 0, Flying, Roosting };

struct CaveCreatureParams {
    CaveCreatureKind kind = CaveCreatureKind::Bat;
    unsigned seed = 1;
    float scale = 1;            ///< .25..6, 1 = natural size (bat span ~.36 m, spider leg span ~.16 m, olm ~.28 m, fish ~.12 m)
    CaveCreaturePose pose = CaveCreaturePose::Default; ///< Default = Flying for bats
    float phase = 0;            ///< 0..1 gait / wing / tail-beat phase
    int resolution = 128;       ///< 32..320 marching-cubes cells along the longest side
};

/// One generated creature. The mesh is vertex-colored (fur, skin, keratin, eyes,
/// gills), indexed, in creature space: origin = the point that touches the world
/// (roosting bat: the feet on the ceiling; spider: the ground between the feet;
/// olm: the belly; fish and flying bat: the body center).
struct CaveCreature {
    CaveCreatureKind kind = CaveCreatureKind::Bat;
    CaveCreaturePose pose = CaveCreaturePose::Default;
    Skeleton skeleton;               ///< rig in model units (meters = model * modelScale)
    float modelScale = .1f;          ///< mesh = skeleton space * modelScale (and moved to the origin above)
    fuhgl::render::MeshData mesh;
    float roughness = .6f;           ///< suggested PBR roughness (wet olm/fish: glossy)
    fuhgl::math::Vec3 boundsMin{0, 0, 0}, boundsMax{0, 0, 0};
    std::uint64_t contentHash = 0;
};

/// False (and `err`) on invalid parameters.
bool generateCaveCreature(const CaveCreatureParams& params, CaveCreature& out,
                          std::string* err = nullptr);

/// Where one creature lives in a cave level.
struct CaveCreaturePlacement {
    CaveCreatureKind kind = CaveCreatureKind::Bat;
    CaveCreaturePose pose = CaveCreaturePose::Default;
    unsigned seed = 1;
    float scale = 1;
    fuhgl::math::Vec3 position{0, 0, 0}; ///< world position of the creature origin
    float yaw = 0;                       ///< rotation about +Y (radians), applied before translation
    unsigned chamber = 0;
};

struct CaveFaunaParams {
    unsigned seed = 11;
    float density = .6f;        ///< 0..1 overall abundance
    float bats = 1, spiders = 1, olms = 1, fish = 1; ///< 0..2 per-kind multipliers
    float scale = 1;            ///< .25..6, size multiplier (game readability: 2..3)
};

/// Places creatures in a generated cave. Roosting bats hang where a ceiling is
/// found above a chamber floor (otherwise they fly 2..3.5 m above it), spiders sit
/// on the floor close to walls, olms lie in pools and the stream, fish swim in the
/// stream. Everything keeps clear of props and the other creatures. Deterministic.
bool populateCave(const CaveLevel& level, const CaveFaunaParams& params,
                  std::vector<CaveCreaturePlacement>& out, std::string* err = nullptr);

/// Convenience: generate the creature of a placement (pose, seed, scale) at the
/// given resolution.
bool generatePlacedCreature(const CaveCreaturePlacement& placement, int resolution,
                            CaveCreature& out, std::string* err = nullptr);

} // namespace fuhglgraphics::procedural
