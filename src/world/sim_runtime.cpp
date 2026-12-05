#include "fuhglgraphics/world/sim_runtime.hpp"

#include "fuhglgraphics/gpu/sim_fields.hpp"
#include "fuhglgraphics/scene/component.hpp"
#include "fuhglgraphics/scene/node.hpp"

#include <algorithm>
#include <string>

namespace fuhglgraphics::world {

void SimulationRuntime::bind(WorldSimulation* sim, scene::Node* fireParent, weather::WeatherSystem* weather,
                             gpu::SimFieldTexture* atlas) {
    // rebinding drops the fire nodes of the previous parent (they belong to that graph)
    if (fireParent_) {
        for (scene::Node* n : fireNodes_) fireParent_->removeChild(n);
    }
    fireNodes_.clear();
    sim_ = sim;
    fireParent_ = fireParent;
    weather_ = weather;
    atlas_ = atlas;
    accum_ = 0.f;
    firesAtStep_ = ~std::uint64_t(0);
    stats_ = Stats{};
}

void SimulationRuntime::update(float dt) {
    if (!sim_) return;
    stats_.stepsLast = 0;
    if (!sim_->paused() && dt > 0.f) {
        accum_ += std::min(dt, params_.maxFrameDt);
        const float fixedDt = std::max(sim_->params().fixedDt, 1e-4f);
        SimInputs in;
        if (useManual_) in = manual_;
        else if (weather_) in = SimInputs::fromWeather(*weather_);
        int steps = 0;
        while (accum_ >= fixedDt && steps < params_.maxStepsPerUpdate) {
            sim_->step(in, fixedDt);
            accum_ -= fixedDt;
            ++steps;
        }
        if (accum_ >= fixedDt) { // hit the cap: drop the backlog, keep the sub-step remainder
            accum_ = std::min(accum_, fixedDt * 0.999f);
            ++stats_.droppedBacklogs;
        }
        stats_.stepsLast = steps;
        stats_.stepsTotal += static_cast<std::uint64_t>(steps);
    }
    if (atlas_) {
        if (atlas_->update(*sim_)) ++stats_.atlasUploads;
    }
    syncFires(dt);
}

void SimulationRuntime::syncFires(float dt) {
    if (!fireParent_) return;
    if (firesAtStep_ != sim_->stepCount()) {
        firesAtStep_ = sim_->stepCount();
        const std::vector<render::FireSource> fires = sim_->fireSources(params_.maxFires, params_.fireBlock);
        while (fireNodes_.size() > fires.size()) { // structural change only when the count changes
            fireParent_->removeChild(fireNodes_.back());
            fireNodes_.pop_back();
        }
        while (fireNodes_.size() < fires.size()) {
            scene::Node& n = fireParent_->createChild("simfire" + std::to_string(fireNodes_.size()));
            n.attach<scene::FireComponent>();
            fireNodes_.push_back(&n);
        }
        for (std::size_t i = 0; i < fires.size(); ++i) {
            scene::FireComponent* fc = fireNodes_[i]->find<scene::FireComponent>();
            const float time = fc->fire.time; // keep the flame animation running across refreshes
            fc->fire = fires[i];
            fc->fire.time = time;
            fc->fire.radius = std::min(fc->fire.radius, params_.fireRadiusCap);
            fc->fire.height = 3.f + 5.f * fires[i].intensity;
            fc->fire.intensity = 1.5f + fires[i].intensity;
            fc->fire.plumeHeight = 3.f * fc->fire.height;
            fc->fire.hazeStrength = 0.4f; // keep the burn scar behind the plume readable
            fc->emitLight = static_cast<int>(i) < params_.fireLights;
            fc->lightIntensity = 40.f;
            fc->lightRange = 18.f;
        }
        stats_.fires = static_cast<int>(fires.size());
    }
    for (scene::Node* n : fireNodes_)
        if (scene::FireComponent* fc = n->find<scene::FireComponent>()) fc->update(dt);
}

} // namespace fuhglgraphics::world
