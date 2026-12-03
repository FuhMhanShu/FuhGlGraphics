#pragma once

/// @file terrain_commands.hpp
/// @brief Phase 13f — terrain command set: brush edits on a scene::TerrainComponent
/// heightmap as undoable commands. The editor gizmo and the MCP terrain tools share
/// these (the same AI -> MCP -> Command -> Engine path as the scene commands); undo
/// restores the captured heightmap region bit-identically.

#include <fuhglgraphics/command/command.hpp>
#include <fuhglgraphics/scene/component.hpp>

#include <string>
#include <vector>

namespace fuhglgraphics::command {

/// @brief Brush modes of TerrainBrushCommand.
enum class TerrainBrushMode {
    Raise,   ///< heights += amount * falloff
    Lower,   ///< heights -= amount * falloff
    Flatten, ///< heights = lerp(height, targetHeight, falloff * strength)
    Set,     ///< heights = lerp(height, amount, falloff * strength) — smooth absolute brush
};

/// @brief One brush edit on a TerrainComponent heightmap. Captures the affected region
/// (a disc around the brush center) with the OLD heights at construction time — so this
/// supports the gizmo-drag flow as well: mutate live, then push. execute()/redo() apply
/// the captured NEW values (recomputable and stable); undo() restores the OLD ones
/// bit-identically. After either, rebuildLod() re-uploads the meshes best-effort
/// (false without a GL context — the CPU heightmap is still correct).
class TerrainBrushCommand : public Command {
public:
    /// @brief `terrain` must outlive the command (the command mutates its heightmap).
    /// The brush is a disc at node-local (x, z) with `radius` (world units) and a
    /// `falloff` exponent (>= 0.5, smooth edge). All values are in heightmap units:
    /// raise/lower take `amount` as a DELTA, flatten takes `targetHeight` as the
    /// absolute target, set blends towards `amount`. Not JSON-serializable (the old
    /// heights cannot be reconstructed from a record — the edit is still logged).
    TerrainBrushCommand(scene::TerrainComponent& terrain, float x, float z, float radius,
                        TerrainBrushMode mode, float amount, float targetHeight = 0.f,
                        float falloff = 2.f);

    std::string name() const override { return "terrainBrush"; }
    bool validate(std::string* err = nullptr) const override;
    bool execute(std::string* err = nullptr) override;
    void undo() override;

    std::size_t changedCells() const { return indices_.size(); }

private:
    /// @brief Applies `values` over the captured indices and rebuilds the LOD meshes.
    bool applyAndRebuild(const std::vector<float>& values, std::string* err);

    scene::TerrainComponent* terrain_ = nullptr;
    float x_ = 0.f, z_ = 0.f, radius_ = 0.f;
    TerrainBrushMode mode_ = TerrainBrushMode::Raise;
    float amount_ = 0.f, targetHeight_ = 0.f, falloff_ = 2.f;
    std::vector<int> indices_;     ///< flat heightmap indices in the brush disc
    std::vector<float> old_;       ///< heights before the brush (captured at construction)
    std::vector<float> new_;       ///< heights after the brush (computed at construction)
    bool applied_ = false;         ///< guards undo(): no-op before the first execute()
};

} // namespace fuhglgraphics::command
