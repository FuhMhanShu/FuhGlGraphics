/// @file terrain_commands.cpp
/// @brief Phase 13f — implementation of the terrain brush command (see the header).

#include <fuhglgraphics/command/terrain_commands.hpp>

#include <fuhglgraphics/scene/node.hpp>

#include <fuhgl/gl/loader.hpp>

#include <cmath>

namespace fuhglgraphics::command {

TerrainBrushCommand::TerrainBrushCommand(scene::TerrainComponent& terrain, float x, float z,
                                         float radius, TerrainBrushMode mode, float amount,
                                         float targetHeight, float falloff)
    : terrain_(&terrain), x_(x), z_(z), radius_(radius), mode_(mode), amount_(amount),
      targetHeight_(targetHeight), falloff_(falloff > 0.5f ? falloff : 0.5f) {
    // capture the affected disc + the OLD heights, and compute the NEW ones once —
    // execute()/redo() replay these exact values (stable, recomputable, deterministic)
    const int w = terrain.gridW, h = terrain.gridH;
    if (w <= 0 || h <= 0 || terrain.heights.size() != static_cast<std::size_t>(w) * h) return;
    // node-local coords are CENTERED at the node origin (heightAt: u = x/sizeX + 0.5)
    const auto cellPos = [&](int i, int j) {
        return std::pair<float, float>{
            w > 1 ? (static_cast<float>(i) / static_cast<float>(w - 1) - 0.5f) * terrain.sizeX : 0.f,
            h > 1 ? (static_cast<float>(j) / static_cast<float>(h - 1) - 0.5f) * terrain.sizeZ : 0.f};
    };
    // scan a bounding box of the disc (cell steps); grid cell world size ~ size/(n-1)
    const int stepsX = w > 1 ? static_cast<int>(std::ceil(radius * w / std::max(terrain.sizeX, 1e-6f))) + 1 : 1;
    const int stepsZ = h > 1 ? static_cast<int>(std::ceil(radius * h / std::max(terrain.sizeZ, 1e-6f))) + 1 : 1;
    const auto centerCell = [&](float wx, float gz) {
        const float fx = terrain.sizeX > 0.f ? (wx / terrain.sizeX + 0.5f) * static_cast<float>(w - 1) : 0.f;
        const float fz = terrain.sizeZ > 0.f ? (gz / terrain.sizeZ + 0.5f) * static_cast<float>(h - 1) : 0.f;
        return std::pair<int, int>{static_cast<int>(std::lround(fx)), static_cast<int>(std::lround(fz))};
    };
    const auto [ci, cj] = centerCell(x_, z_);
    for (int j = std::max(0, cj - stepsZ); j <= std::min(h - 1, cj + stepsZ); ++j) {
        for (int i = std::max(0, ci - stepsX); i <= std::min(w - 1, ci + stepsX); ++i) {
            const auto [cx, cz] = cellPos(i, j);
            const float dx = cx - x_, dz = cz - z_;
            const float dist = std::sqrt(dx * dx + dz * dz);
            if (dist > radius_) continue;
            const float falloff01 = 1.f - dist / radius_; // 1 at the center, 0 at the edge
            const float weight = std::pow(falloff01, falloff_);
            const std::size_t idx = static_cast<std::size_t>(i) + static_cast<std::size_t>(w) * j;
            const float old = terrain.heights[idx];
            float target = old;
            switch (mode_) {
            case TerrainBrushMode::Raise: target = old + amount_ * weight; break;
            case TerrainBrushMode::Lower: target = old - amount_ * weight; break;
            case TerrainBrushMode::Flatten: target = old + (targetHeight_ - old) * weight; break;
            case TerrainBrushMode::Set: target = old + (amount_ - old) * weight; break;
            }
            target = std::min(1.f, std::max(0.f, target));
            indices_.push_back(static_cast<int>(idx));
            old_.push_back(old);
            new_.push_back(target);
        }
    }
}

bool TerrainBrushCommand::validate(std::string* err) const {
    if (terrain_ == nullptr) {
        if (err) *err = "terrainBrush: no terrain";
        return false;
    }
    if (indices_.empty()) {
        if (err) *err = "terrainBrush: brush disc is empty (radius/position off the heightmap?)";
        return false;
    }
    return true;
}

bool TerrainBrushCommand::applyAndRebuild(const std::vector<float>& values, std::string* err) {
    for (std::size_t k = 0; k < indices_.size(); ++k)
        terrain_->heights[static_cast<std::size_t>(indices_[k])] = values[k];
    // best-effort re-upload — ONLY with an initialized GL context: rebuildLod() builds
    // meshes (vao bind is unguarded), so without a context it would crash. The CPU
    // heightmap is correct either way; a later rebuildLod() picks the edit up.
    if (fuhgl::gl::isInitialized() && !terrain_->rebuildLod() && err)
        *err = "terrainBrush: rebuildLod failed";
    if (terrain_->node()) terrain_->node()->touch(); // B3c: the terrain's bounds follow the heightmap
    return true;
}

bool TerrainBrushCommand::execute(std::string* err) {
    if (!validate(err)) return false;
    const bool ok = applyAndRebuild(new_, err);
    applied_ = true;
    return ok;
}

void TerrainBrushCommand::undo() {
    if (!applied_) return;
    for (std::size_t k = 0; k < indices_.size(); ++k)
        terrain_->heights[static_cast<std::size_t>(indices_[k])] = old_[k];
    if (fuhgl::gl::isInitialized()) terrain_->rebuildLod(); // best-effort; heightmap restored
    if (terrain_->node()) terrain_->node()->touch();
    applied_ = false;
}

} // namespace fuhglgraphics::command
