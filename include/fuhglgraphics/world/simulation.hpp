#pragma once

/// @file simulation.hpp
/// @brief Phase 12: coupled world simulation — one shared, coarse world state (a grid over
/// the generated terrain) on which weather, soil moisture, surface wetness, vegetation and
/// fire act on each other instead of living side by side.
///
/// Couplings (all per cell, fixed time step):
/// - Weather -> water:   rain wets the surface (fast) and soaks the soil (slow); sun, air
///   temperature (climate map + time of day) and wind evaporate both.
/// - Water -> water:     soil water above field capacity runs off downhill (D8 steepest
///   descent), so valleys and river channels stay wetter; lake/pond/river cells are
///   permanent water (moisture 1, never burn).
/// - Water -> vegetation: biomass grows towards the biome's carrying capacity with soil
///   moisture and temperature; drought makes it wilt.
/// - Vegetation -> water: a canopy shades the soil (less evaporation).
/// - Weather -> fire:    lightning strikes ignite a seeded cell; wind tilts the spread
///   downwind and accelerates it; rain extinguishes.
/// - Vegetation/water -> fire: fuel = biomass, dry fuel ignites, wet fuel does not.
/// - Fire -> vegetation/water/render: burning consumes biomass, dries the neighbourhood
///   (radiant heat), leaves char; burning cells become render::FireSource lights/flames.
/// - World -> renderer:  local surface wetness at the camera drives the G22 wetness effect.
///
/// Pure CPU, no GL, no threads, no allocation per step. Every update is written as a "pull"
/// (each cell reads the previous state of its neighbours and writes only itself, double
/// buffered), so the result does not depend on iteration order. Randomness is a hash of
/// (seed, step, cell) — the same inputs give bit-identical states on every run (hash()).

#include <fuhgl/math.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::procedural { struct GeneratedWorld; }
namespace fuhglgraphics::weather { class WeatherSystem; }
namespace fuhglgraphics::scene { struct EffectParams; }
namespace fuhglgraphics::render { struct FireSource; }

namespace fuhglgraphics::world {

/// @brief Tuning of the coupled simulation. Rates are per simulated second.
struct SimParams {
    int resolution = 128;          ///< max cells along the longer world axis (grid is downsampled)
    float fixedDt = 0.5f;          ///< internal fixed step in s (step() accumulates)
    std::uint32_t seed = 1u;       ///< ignition / spread randomness

    // water
    float rainSoak = 0.010f;       ///< soil moisture gain per s at rain 1 (on dry soil)
    float surfaceWetRate = 0.33f;  ///< surface wetness approach rate per s at rain 1 (~3 s)
    float surfaceDryRate = 0.022f; ///< surface drying rate per s at full sun/heat (~45 s)
    float evaporation = 0.0015f;   ///< soil moisture loss per s at full sun/heat (bare soil)
    float fieldCapacity = 0.65f;   ///< soil moisture above this runs off downhill
    float runoffRate = 0.08f;      ///< fraction of the excess moved per s
    float channelMoisture = 0.9f;  ///< moisture floor of a cell with flowmap 1 (river bed)
    float canopyShade = 0.6f;      ///< evaporation reduction at full vegetation

    // vegetation
    float growthRate = 0.002f;     ///< logistic growth per s at ideal moisture/temperature
    float wiltMoisture = 0.12f;    ///< below this soil moisture the biomass dies back
    float wiltRate = 0.001f;       ///< die-back per s at zero moisture

    // fire
    float ignitionMoisture = 0.45f; ///< fuel with soil moisture >= this cannot burn
    float spreadRate = 0.35f;      ///< ignition probability per s from one fully burning neighbour
    float windSpread = 0.25f;      ///< downwind spread boost per (m/s of wind)
    float burnRate = 0.05f;        ///< biomass consumed per s at full intensity
    float heatDrying = 0.004f;     ///< moisture removed per s from neighbours of a full fire
    float minFuel = 0.05f;         ///< fires go out below this biomass
};

/// @brief External drivers of one step (usually fromWeather()).
struct SimInputs {
    float rain = 0.f;              ///< rain intensity 0..1
    float windSpeed = 0.f;         ///< m/s
    float windDirection = 0.f;     ///< radians in XZ, 0 = +Z, direction the wind blows toward
    float sun = 1.f;               ///< drying power 0..1 (sun height * sun visibility)
    float airTemperature = 0.5f;   ///< 0..1 global offset (0.5 neutral; night colder)
    float lightningFlash = 0.f;    ///< flash envelope; a rising edge over 0.5 is one strike

    /// @brief Rain, wind, sun and lightning of the current weather state.
    static SimInputs fromWeather(const weather::WeatherSystem& w);
};

/// @brief Aggregates of the current state (tests, HUD, MCP).
struct SimStats {
    std::uint64_t steps = 0;
    int cells = 0, waterCells = 0;
    int burningCells = 0, burntCells = 0;  ///< burnt = char > 0.5
    int strikes = 0, ignitions = 0;        ///< lightning strikes / cells that caught fire
    float meanMoisture = 0.f;              ///< land cells
    float meanSurfaceWet = 0.f;
    float meanVegetation = 0.f;
};

/// @brief The coupled world state + its fixed-step update.
class WorldSimulation {
public:
    /// @brief Builds the grid over a landscape world (heights, flow, temperature, humidity,
    /// biome, pond mask, lake level). False when the world has no landscape maps.
    bool init(const procedural::GeneratedWorld& world, const SimParams& params = {});
    /// @brief Synthetic init (tests / non-generated scenes): flat `w` x `h` cells of
    /// `cellSize` m, uniform moisture/vegetation/temperature, no water.
    void initUniform(int w, int h, float cellSize, float moisture, float vegetation, float temperature = 0.5f,
                     const SimParams& params = {});

    /// @brief Advances by `dt` seconds (internally in SimParams::fixedDt steps).
    void step(const SimInputs& in, float dt);

    /// @brief Ignites the cell at world (x, z) if it carries dry fuel; true when it caught.
    bool ignite(float x, float z);
    /// @brief Turns the cell at (x, z) into permanent water (e.g. a dug pond / firebreak tests).
    void setWater(float x, float z, bool water);

    // --- queries (world space, bilinear over cells; outside -> nearest edge) -------------
    float moistureAt(float x, float z) const;
    float surfaceWetAt(float x, float z) const;
    float vegetationAt(float x, float z) const;
    float fireAt(float x, float z) const;  ///< burning intensity 0..1
    float charAt(float x, float z) const;  ///< burn scar 0..1
    bool isWater(float x, float z) const;

    // --- outputs --------------------------------------------------------------------------
    /// @brief Fires as render::FireSource (burning cells merged in blocks of `block` x
    /// `block` cells, strongest first, at most `maxCount`); y from the terrain height.
    std::vector<render::FireSource> fireSources(int maxCount = 16, int block = 4) const;
    /// @brief 12b: vegetation relative to its state at init at (x, z), 0..1 (1 where there
    /// was none) — 1 = untouched (or regrown), 0 = burnt / withered.
    float vegetationHealth(float x, float z) const;
    /// @brief 12b: does placed vegetation `id` at (x, z) survive the current state? Seeded
    /// per id: a cell at health h keeps about h of its trees/bushes (none below 0.15, all
    /// above 0.75), so a burnt area thins out instead of vanishing on a hard edge.
    bool survives(float x, float z, std::uint32_t id) const;
    /// @brief 12b: terrain albedo under the simulation: burn scars darken to ash, drought
    /// turns green ground (green-dominant albedo) to straw. Bake into the terrain texture or
    /// mirror in a terrain shader.
    fuhgl::math::Vec3 surfaceTint(const fuhgl::math::Vec3& albedo, float x, float z) const;
    /// @brief G22 wetness at the camera: the local surface wetness replaces the weather's
    /// global wetness (dry under a fire, wet in a river valley after rain has stopped).
    void applyTo(scene::EffectParams& params, const fuhgl::math::Vec3& cameraPos) const;

    SimStats stats() const;
    /// @brief FNV-1a over the quantized state (1e-4) — the determinism fingerprint.
    std::uint64_t hash() const;

    // --- 12c: serialization (reproducible save/load) --------------------------------------
    /// @brief Appends the complete state (params, grid geometry, static + dynamic fields,
    /// step/counters, the state hash as a trailing checksum) as a versioned binary blob
    /// ("FGSIM"). Randomness is derived from (seed, step, cell), so the restored
    /// simulation evolves bit-identically to the saved one given the same inputs.
    void serialize(std::vector<unsigned char>& out) const;
    /// @brief Restores a serialize() blob (magic + version + trailing hash checked); false
    /// + `err` on corrupt/incompatible input (the previous state is kept).
    bool deserialize(const std::vector<unsigned char>& bytes, std::string* err = nullptr);

    int width() const { return w_; }
    int height() const { return h_; }
    float cellSize() const { return cell_; }
    float originX() const { return originX_; } ///< world x of the cell-grid left edge
    float originZ() const { return originZ_; } ///< world z of the cell-grid top edge
    std::uint64_t stepCount() const { return steps_; } ///< fixed steps taken (12d: upload trigger)
    const SimParams& params() const { return p_; }
    /// @brief Replaces the tuning (13d MCP `sim_set_params`); takes effect on the next
    /// step. Does NOT reset the state.
    void setParams(const SimParams& p) { p_ = p; }
    /// @brief MCP/editor control: a paused simulation ignores step() calls (the state is
    /// untouched; unpausing continues exactly where it stopped).
    void setPaused(bool p) { paused_ = p; }
    bool paused() const { return paused_; }
    /// @brief Raw fields (row-major, x + width * z) for upload as textures / debugging.
    const std::vector<float>& moisture() const { return moist_; }
    /// @brief Bilinear field sample at a world position (13d MCP `sim_get_cell`),
    /// clamped to the grid. Read-only view over the private sample() helper.
    float fieldAt(const std::vector<float>& field, float x, float z) const {
        return sample(field, x, z);
    }
    const std::vector<float>& surfaceWet() const { return surf_; }
    const std::vector<float>& vegetation() const { return veg_; }
    const std::vector<float>& fire() const { return fire_; }
    const std::vector<float>& charMap() const { return char_; }

private:
    void substep(const SimInputs& in);
    void finishInit();
    bool paused_ = false; ///< 13d: set by setPaused(); step() early-returns
    int cellAt(float x, float z) const;
    float sample(const std::vector<float>& f, float x, float z) const;

    SimParams p_;
    int w_ = 0, h_ = 0;
    float cell_ = 1.f, originX_ = 0.f, originZ_ = 0.f;
    float accum_ = 0.f;
    float prevFlash_ = 0.f;
    std::uint64_t steps_ = 0;
    int strikes_ = 0, ignitions_ = 0;
    // static per cell
    std::vector<float> height_, temp_, capacity_, channel_, veg0_;
    std::vector<unsigned char> water_;
    std::vector<int> downhill_;        ///< D8 steepest-descent target (-1 = sink)
    std::vector<int> inflowStart_, inflow_; ///< CSR list of cells draining into each cell
    // dynamic per cell (+ back buffers)
    std::vector<float> moist_, surf_, veg_, fire_, char_;
    std::vector<float> moistN_, surfN_, vegN_, fireN_, charN_;
};

/// @brief 12c: saves simulation + weather as one reproducible world-state file
/// ("FGWS" container: sim blob + weather blob, both length-prefixed). The world itself
/// is NOT stored — it is regenerated from seed + params and verified via the world hash.
bool saveWorldState(const std::string& path, const WorldSimulation& sim,
                    const weather::WeatherSystem& weather, std::string* err = nullptr);
/// @brief Restores a saveWorldState() file into `sim` + `weather`; false + `err` on
/// corrupt/incompatible input (neither object is modified then).
bool loadWorldState(const std::string& path, WorldSimulation& sim,
                    weather::WeatherSystem& weather, std::string* err = nullptr);

} // namespace fuhglgraphics::world
