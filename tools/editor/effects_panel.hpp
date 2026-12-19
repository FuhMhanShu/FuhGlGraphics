#pragma once

/// @file effects_panel.hpp
/// @brief Editor "Effects" tab: switches for the renderer effects of the scene (root effect stack) and the main
/// parameters of the common ones, grouped by what they do. Every change is one undoable command — the same
/// `SetEffectEnabledCommand` / `SetEffectParamCommand` as the MCP tools `scene_set_effect` and
/// `scene_set_effect_param`, so console, AI and panel are interchangeable.

#include <fuhglgraphics/render/effects.hpp>

#include <string>
#include <vector>

namespace fuhglgraphics::ui {
class TabView;
class PropertyGrid;
} // namespace fuhglgraphics::ui

namespace fuhglgraphics::editor {

class EditorApp;

class EffectsPanel {
public:
    explicit EffectsPanel(EditorApp& app);

    /// @brief Adds the "Effects" page to `outer`; returns its index.
    int build(ui::TabView& outer);
    void show();
    /// @brief Per frame: while the tab is shown, the rows follow undo / redo / console changes.
    void tick();

    // --- actions (also used by tests) -------------------------------------------------------------
    /// @brief Switches one effect of the root effect stack on or off (one undo step). False when the command
    /// fails (for example an effect this GL version cannot run is refused).
    bool setEffectEnabled(render::Effect e, bool on);
    /// @brief Applies an effect look (`scene::looks()`, for example "comic") to the root stack as one undo step.
    bool applyLook(const std::string& name);
    /// @brief Sets one effect parameter of the root stack by its name (one undo step).
    bool setParam(const std::string& name, double value);

    // --- queries ----------------------------------------------------------------------------------
    bool effectEnabled(render::Effect e) const;
    /// @brief Number of effect switches in the panel.
    int switchCount() const { return switches_; }
    int paramCount() const { return params_; }
    const std::vector<std::string>& paramNames() const { return shownParams_; }
    ui::PropertyGrid& grid() { return *grid_; }

private:
    struct Param {
        const char* name;
        const char* label;
        double min, max;
        bool isInt;
    };
    void rebuild();
    void refresh();

    EditorApp& app_;
    ui::TabView* outer_ = nullptr;
    ui::PropertyGrid* grid_ = nullptr;
    int outerIndex_ = 0;
    int switches_ = 0, params_ = 0;
    std::vector<render::Effect> shown_;     ///< effects that have a row
    std::vector<std::string> shownParams_;  ///< parameter names that have a row
    bool built_ = false;
};

} // namespace fuhglgraphics::editor
