// PI-5 — hardware tiers: what scales with the device and what never does (principle P10).
//
// Scales (per tier): streaming radius / upload budget / LOD distances / draw distances / worker
// threads / CPU cache / decorative density (grass, clutter) / texture size and codec.
// Never scales: everything gameplay reads — terrain, rivers, climate, settlements, roads, buildings
// (stages Terrain..Settlements of generateWorld), tree/bush/rock placement, simulation. The same
// seed gives the same gameplay world on every tier; tests/test_tier_profile.cpp pins that with the
// per-stage hashes of WorldGenReport.
//
// ALL NUMBERS ARE PROVISIONAL: they were derived from the requirement tiers (docs/requirements.md
// §8.1) and the cost of the preset world on a desktop CPU, NOT measured on a Raspberry Pi.
#pragma once

#include "streaming.hpp"
#include "../procedural/worldgen.hpp"

#include <fuhgl/gl/info.hpp>

#include <cstddef>

namespace fuhglgraphics::world {

/// @brief Device class. Low = Pi 4/5 class (GL 3.1 / GLES 3.1), Mid = ~2020 PC (GL 3.3 - 4.2),
/// High = GL 4.3+ with compute. Detection gives the *capability* tier; an app or settings menu may
/// pick a lower one (a 2020 PC with GL 4.6 is detected High and may still run Mid).
enum class HardwareTier { Low, Mid, High };
const char* hardwareTierName(HardwareTier t);

/// @brief Capability tier from version + feature flags only (the GL loader is desktop GL: a GLES 3.1
/// context reports its version too and lands in Low) (pure, no GL calls, unit-testable).
HardwareTier detectHardwareTier(const fuhgl::gl::Version& version, const fuhgl::gl::Features& f);

/// @brief Texture codec a device can sample directly. Raw = uncompressed RGBA8 (always works).
/// Only the *choice* is implemented here; there is no ETC2/ASTC encoder yet, so on ARM the
/// character/terrain textures still ship as Raw until one exists.
enum class TextureCodec { Raw, Bc, Etc2, Astc };
const char* textureCodecName(TextureCodec c);

/// @brief Best compressed codec of the device: BC (desktop) > ASTC > ETC2 > Raw.
TextureCodec chooseTextureCodec(const fuhgl::gl::Features& f);

struct TierProfile {
    HardwareTier tier = HardwareTier::High;
    StreamParams stream;          ///< streaming radius, budgets, LOD, draw distances, threads, cache
    float decorDensity = 1.f;     ///< multiplier for decorative-only counts (clutter, grass blades)
    int maxTextureSize = 4096;    ///< longest texture edge shipped to the GPU
    int terrainGridCap = 0;       ///< 0 = unlimited; > 0 clamps *render* LOD resolution only (data is unchanged)
};

/// @brief Profile of a tier. @p base is the app's own StreamParams (chunksPerSide, drawDistance
/// array, flags) — the tier only overrides the fields it owns.
TierProfile tierProfile(HardwareTier tier, const StreamParams& base = StreamParams{});

/// @brief Applies the tier to world generation parameters. Only decorative counts change
/// (clutterCount, grassBlades) — never a field that a gameplay stage reads. Returns @p params
/// unchanged for High.
procedural::WorldGenParams applyTierToWorldGen(const procedural::WorldGenParams& params, const TierProfile& profile);

} // namespace fuhglgraphics::world
