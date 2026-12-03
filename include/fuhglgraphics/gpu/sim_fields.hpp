#pragma once

/// @file sim_fields.hpp
/// @brief 12d — live simulation fields on the GPU: one RGBA16F texture over the
/// WorldSimulation cell grid, re-uploaded (whole-image sub-image) when the simulation
/// advanced. Channels: R = soil moisture, G = surface wetness, B = vegetation (biomass),
/// A = char (burn scar). Fire is not in the atlas — its GPU representation is the
/// existing G44 FireSource volume/light system; the atlas carries the four fields that
/// modulate the ground. The terrain G-buffer samples the atlas (per-item opt-in via
/// `scene::MeshEntry::simTint`, `DeferredRenderer::setSimFields()`) and applies the same
/// drought/ash tint as `WorldSimulation::surfaceTint()` — replacing the once-per-shot
/// bake with a live sampling.

#include <fuhgl/gl/texture.hpp>
#include <fuhgl/math/vec.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::world {
class WorldSimulation;
}

namespace fuhglgraphics::gpu {

/// @brief Packs one float (expected 0..1) into an IEEE 754 half (round-to-nearest-even);
/// values beyond the half range clamp to +-max, NaN becomes 0. Declared for the unit
/// tests of `packSimFields()`.
std::uint16_t packHalfFloat(float value);

/// @brief Interleaves the simulation fields into half floats ready for one
/// `glTexSubImage2D` (RGBA16F, row-major, x fastest, R = moisture, G = surfaceWet,
/// B = vegetation, A = char). Empty when the simulation is uninitialized. Pure CPU —
/// unit-testable without a GL context, deterministic like the fields themselves.
std::vector<std::uint16_t> packSimFields(const world::WorldSimulation& sim);

/// @brief GL-thread owner of the live field atlas (PIMPL). `create()` allocates and
/// uploads; `update()` re-uploads when the simulation's `stepCount()` or grid geometry
/// changed since the last upload (one whole-image sub-image — small: the grid is coarse,
/// e.g. 128 x 128 cells = 128 KiB as RGBA16F).
class SimFieldTexture {
public:
    SimFieldTexture();
    ~SimFieldTexture();
    SimFieldTexture(const SimFieldTexture&) = delete;
    SimFieldTexture& operator=(const SimFieldTexture&) = delete;

    /// @brief Creates the atlas over the simulation's grid and uploads the current
    /// fields. False (+ `err`) without a GL context / current context or when the
    /// simulation is uninitialized; the previous state is kept on failure.
    bool create(const world::WorldSimulation& sim, std::string* err = nullptr);

    /// @brief Re-uploads the fields when the simulation advanced (stepCount/geometry
    /// changed) — call once per frame on the GL thread. True when resident and current.
    bool update(const world::WorldSimulation& sim);

    void clear(); ///< releases the GL texture (needs the current context)

    bool valid() const { return static_cast<bool>(impl_); }
    const fuhgl::Texture* texture() const; ///< RGBA16F, linear filtered, clamp to edge
    fuhgl::math::Vec2 gridSize() const;    ///< cells (w, h) — feeds the uSimGrid uniform
    fuhgl::math::Vec2 origin() const;      ///< world x/z of the grid's left/top edge
    float cellSize() const;                ///< cell edge length in m — feeds uSimOriginCell.z

    /// @brief Measurement: sub-image uploads performed and bytes uploaded (12d budget).
    std::uint64_t uploads() const;
    std::uint64_t uploadBytes() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fuhglgraphics::gpu
