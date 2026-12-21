#pragma once

/// @file cave_atmosphere.hpp
/// @brief Atmosphere: turns the effect data of a generated cave (drip spots, fog banks, light
/// shafts, dust and spore clouds) into particle emitters and fog hints. Pure CPU (no GL):
/// the result is a list of `EmitterConfig`s that the application creates `ParticleSystem`s
/// for (or attaches as `ParticleEmitterComponent`s), plus a look for the fog / volumetric
/// pass. Deterministic: equal caves and options give equal results.

#include <fuhglgraphics/particles/particle_system.hpp>
#include <fuhglgraphics/procedural/cave_level.hpp>

#include <string>
#include <vector>

namespace fuhglgraphics::world {

/// What an emitter stands for (for debugging and for choosing a material).
enum class CaveEffectKind { Drip = 0, Splash, Fog, Dust, Spores, ShaftHaze };

struct CaveEmitter {
    CaveEffectKind kind = CaveEffectKind::Dust;
    particles::EmitterConfig config;
    int maxParticles = 64;            ///< size for `ParticleSystem::create`
};

/// Fog and volumetric hints. The numbers mirror `render::EffectParams` / `Renderer::setFog`.
struct CaveAtmosphereLook {
    fuhgl::math::Vec3 fogColor{.04f, .05f, .065f};
    float fogDensity = .006f;         ///< for `Renderer::setFog`
    float volumetricDensity = .012f;
    float volumetricStrength = .6f;
    float volumetricAnisotropy = .45f; ///< forward scattering, higher with light shafts
    float volumetricHeightFalloff = 2.5f;
};

struct CaveAtmosphereOptions {
    float intensity = 1.f;            ///< 0..2 scales the emission rates
    int maxDrips = 16;                ///< drip spots turned into emitters (evenly spread)
    int maxFog = 12;                  ///< fog banks turned into emitters (largest first)
    int maxDust = 24;                 ///< dust and spore clouds
    bool drips = true, fog = true, dust = true, shafts = true;
};

struct CaveAtmosphere {
    std::vector<CaveEmitter> emitters;
    CaveAtmosphereLook look;
};

/// Builds the emitters for a cave. Empty data gives no emitters (and a plain look).
CaveAtmosphere caveAtmosphere(const procedural::CaveLevel& cave, const CaveAtmosphereOptions& options = {});

/// "drip", "splash", "fog", "dust", "spores", "shaft_haze".
const char* caveEffectKindName(CaveEffectKind kind);

} // namespace fuhglgraphics::world
