#pragma once

/// @file sim_runtime.hpp
/// @brief 12e: the per-frame glue of the live coupled simulation — what every app loop
/// (worldgen_screenshot, the editor, a game) used to hand-wire:
///
///   frame dt -> fixed-step accumulator -> WorldSimulation::step() (drivers from the weather
///   system, or manual) -> field atlas upload (gpu::SimFieldTexture) -> FireComponent nodes.
///
/// Determinism: the simulation advances in whole fixedDt steps only, so N seconds of frame time
/// always yield floor(N / fixedDt) steps however the frames are split (same drivers => same
/// hash — tested). The drivers are sampled once per update() (frame granularity); a frame-time
/// spike is clamped (maxFrameDt) and at most maxStepsPerUpdate steps run per update, the rest of
/// the backlog is dropped instead of spiralling.

#include "simulation.hpp"

#include <cstdint>
#include <vector>

namespace fuhglgraphics::scene {
class Node;
}
namespace fuhglgraphics::gpu {
class SimFieldTexture;
}

namespace fuhglgraphics::world {

struct SimRuntimeParams {
    float maxFrameDt = 0.25f;     ///< a longer frame advances the simulation by this much only
    int maxStepsPerUpdate = 16;   ///< hard cap of fixed steps per update() (backlog is dropped)
    int maxFires = 24;            ///< FireComponent nodes (WorldSimulation::fireSources count)
    int fireBlock = 4;            ///< burning cells merged per fire block (cells per side)
    int fireLights = 6;           ///< the strongest N fires also emit a light
    float fireRadiusCap = 2.5f;   ///< flame radius cap (blocks can be several cells wide)
};

class SimulationRuntime {
public:
    /// @brief Binds the pieces (none is owned; all must outlive the runtime or be rebound).
    /// `fireParent` receives one child node per fire ("simfire0", ...), `atlas` (optional,
    /// created by the app on the GL thread) is kept current, `weather` (optional) drives the
    /// simulation unless manual inputs are set.
    void bind(WorldSimulation* sim, scene::Node* fireParent = nullptr, weather::WeatherSystem* weather = nullptr,
              gpu::SimFieldTexture* atlas = nullptr);
    void setParams(const SimRuntimeParams& p) { params_ = p; }
    const SimRuntimeParams& params() const { return params_; }

    /// @brief Fixed drivers instead of the weather (tests, scripted scenes, MCP); clearManualInputs() undoes it.
    void setManualInputs(const SimInputs& in) { manual_ = in; useManual_ = true; }
    void clearManualInputs() { useManual_ = false; }

    /// @brief One frame: steps the simulation, uploads the atlas (GL thread) and refreshes the
    /// fire nodes when the state advanced. No-op without a bound simulation; a paused
    /// simulation takes no steps (fires/atlas stay as they are).
    void update(float dt);

    struct Stats {
        std::uint64_t stepsTotal = 0; ///< fixed steps taken through this runtime
        int stepsLast = 0;            ///< steps of the last update()
        int fires = 0;                ///< live fire nodes
        std::uint32_t droppedBacklogs = 0; ///< updates that hit maxStepsPerUpdate
        std::uint32_t atlasUploads = 0;    ///< update() calls where the atlas re-uploaded
    };
    const Stats& stats() const { return stats_; }
    float accumulator() const { return accum_; }

private:
    void syncFires(float dt);

    WorldSimulation* sim_ = nullptr;
    scene::Node* fireParent_ = nullptr;
    weather::WeatherSystem* weather_ = nullptr;
    gpu::SimFieldTexture* atlas_ = nullptr;
    SimRuntimeParams params_;
    SimInputs manual_;
    bool useManual_ = false;
    float accum_ = 0.f;
    std::uint64_t firesAtStep_ = ~std::uint64_t(0);
    std::vector<scene::Node*> fireNodes_;
    Stats stats_;
};

} // namespace fuhglgraphics::world
