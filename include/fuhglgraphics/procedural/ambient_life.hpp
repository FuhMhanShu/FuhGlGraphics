#pragma once

/// @file ambient_life.hpp
/// @brief G39c: drop-in ambient life runtime. Turns the LifeZone descriptors of a generated
/// world into running G39b sims (bird flocks, fish schools, butterfly swarms, fireflies,
/// biome particles) driven by ONE shared WindField and a fixed-step accumulator, and builds
/// their per-frame render geometry as plain vertex-colored MeshData:
///
///   - birds: body + two wings that beat with BoidsSim::flapPhases() (glide when diving),
///     banked into turns
///   - fish: slim body + wiggling tail fin, oriented along the swim direction
///   - butterflies: two flapping wing pairs, per-insect color
///   - fireflies: separate glow mesh (attach with an emissive material), size ~ blink
///   - ambient particles: tumbling leaves, seeds, pollen, snow, sand, spray; fade in/out
///
/// Usage (app side, per frame):
/// @code
///   auto life = procedural::AmbientLifeSystem::fromWorld(world);
///   life.update(frameDt);                  // fixed 1/60 s steps internally, deterministic
///   life.setViewer(cam.position);          // optional: particle volumes follow the camera
///   fuhgl::render::MeshData body, glow;
///   life.buildMesh(body, glow, cam.position);
///   lifeMesh.setMeshData(body);  glowMesh.setMeshData(glow);
/// @endcode
/// Everything is pure CPU and deterministic per seed (unit-testable headless).

#include "lifegen.hpp"

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

#include <vector>

namespace fuhglgraphics::procedural {

struct GeneratedWorld;

/// @brief Knobs of the ambient life runtime.
struct AmbientLifeParams {
    unsigned seed = 1;
    float fixedDt = 1.f / 60.f;   ///< sim step
    int maxSubsteps = 8;          ///< per update() call (avoid spiral of death on hitches)
    float warmup = 6.f;           ///< seconds pre-simulated at construction (flocks formed,
                                  ///< particles spread out) — first frame already looks alive
    bool birds = true, fish = true, insects = true, fireflies = true, particles = true;
    float birdScale = 1.f;        ///< size multipliers of the rendered geometry
    float fishScale = 1.f;
    float insectScale = 1.f;
    float particleScale = 1.f;
    float particleDensity = 3.f;  ///< LifeZone::count multiplier for ambient particles
    float particleRadius = 24.f;  ///< half extent of each particle volume
    float particleHeight = 10.f;  ///< height of the particle volume above the ground
    /// Particle volumes stay at their (biome-matched) zone by default. true: every volume is
    /// re-centered on the viewer (one global weather-like layer, e.g. a snow-only world).
    bool particlesFollowViewer = false;
    float maxDrawDistance = 220.f; ///< critters farther from the viewer are not emitted
    float nearCullDistance = 1.2f; ///< critters closer than this are skipped (no wing
                                   ///< filling the lens when one flies into the camera)
};

class AmbientLifeSystem {
public:
    /// @param zones       LifeZones (GeneratedWorld::lifeZones or hand-made)
    /// @param wind        shared wind (GeneratedWorld::windParams)
    /// @param ground      terrain height callback (may be empty = flat 0)
    /// @param waterLevel  world-space water surface (fish stay below, -1e9 = no water)
    AmbientLifeSystem(const std::vector<LifeZone>& zones, const WindFieldParams& wind,
                      GroundHeightFn ground, float waterLevel, const AmbientLifeParams& p = {});

    /// @brief Convenience: zones, wind, terrain and water level from a generated world.
    /// The world must outlive the system (the ground callback references its heightmap).
    static AmbientLifeSystem fromWorld(const GeneratedWorld& world, const AmbientLifeParams& p = {});

    /// @brief Advances by frameDt using fixed steps (accumulator). Deterministic.
    void update(float frameDt);
    /// @brief Viewer position: with particlesFollowViewer the particle volumes follow it
    /// (toroidal wrap); otherwise a no-op.
    void setViewer(const fuhgl::math::Vec3& pos);

    /// @brief Builds this frame's geometry. `body`: opaque vertex-colored critters and
    /// particles (11-float MeshData, double-sided triangles). `glow`: firefly sparks for an
    /// emissive entry. Both are cleared first.
    void buildMesh(fuhgl::render::MeshData& body, fuhgl::render::MeshData& glow,
                   const fuhgl::math::Vec3& viewer) const;

    float time() const { return t_; }
    const WindField& wind() const { return wind_; }
    const std::vector<BoidsSim>& birdFlocks() const { return birds_; }
    const std::vector<BoidsSim>& fishSchools() const { return fish_; }
    const std::vector<InsectSwarm>& insectSwarms() const { return insects_; }
    const std::vector<InsectSwarm>& fireflySwarms() const { return fireflies_; }
    const std::vector<AmbientParticleSim>& particleSims() const { return particles_; }
    /// @brief Total simulated entities (all flocks, swarms and particles).
    int entityCount() const;

private:
    void stepOnce();
    AmbientLifeParams p_;
    WindField wind_;
    GroundHeightFn ground_;
    float waterLevel_;
    float t_ = 0.f, acc_ = 0.f;
    std::vector<BoidsSim> birds_, fish_;
    std::vector<InsectSwarm> insects_, fireflies_;
    std::vector<unsigned> fireflySeeds_;
    std::vector<AmbientParticleSim> particles_;
};

} // namespace fuhglgraphics::procedural
