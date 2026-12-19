#pragma once

/// @file catalog_panel.hpp
/// @brief Editor "Catalog" tab (roadmap PA-3b): pick a generator of the asset catalog (props of three
/// eras, dungeon and cave levels), a kind, a seed and its parameters, and put the asset into the scene.
/// The rows come from `procedural::assetGenerators()` (type, range, default, documentation), so the panel
/// has no parameter list of its own. Creating goes through the MCP tool `asset_generate` with the document's
/// command stack: one undo step per asset, the same validation as the console and the C++ API.

#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/procedural/asset_catalog.hpp>

#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::ui {
class TabView;
class PropertyGrid;
class Label;
} // namespace fuhglgraphics::ui

namespace fuhglgraphics::editor {

class EditorApp;

class CatalogPanel {
public:
    explicit CatalogPanel(EditorApp& app);
    ~CatalogPanel();
    CatalogPanel(const CatalogPanel&) = delete;
    CatalogPanel& operator=(const CatalogPanel&) = delete;

    /// @brief Adds the "Catalog" page to `outer`.
    int build(ui::TabView& outer);
    /// @brief Shows the page.
    void show();
    /// @brief Per frame: applies deferred grid rebuilds (a widget must not be destroyed by its own handler).
    void tick();

    // --- state -----------------------------------------------------------------------------------
    int generatorCount() const;
    int generatorIndex() const { return generator_; }
    int kindIndex() const { return kind_; }
    unsigned seed() const { return seed_; }
    /// @brief Switches the generator (kind and parameters go back to the defaults).
    void setGenerator(int index);
    void setKind(int index);
    void setSeed(unsigned seed);
    /// @brief Sets one parameter by key (a number for int / float, bool, or the enum name). Out-of-range
    /// values are kept and reported by status() — they are never clamped.
    void setParam(const std::string& key, const io::Json& value);
    void resetParams();
    void randomSeed();

    /// @brief The definition of the current state (the catalog's file layout, all parameters).
    procedural::AssetDefinition definition() const;
    /// @brief "ok: prop.medieval:chest" or the catalog's validation message.
    const std::string& status() const { return status_; }

    // --- actions ---------------------------------------------------------------------------------
    /// @brief Generates the asset and adds it as one undoable group node; selects it. False + message in the
    /// log when the definition is invalid.
    bool create();
    /// @brief Writes the definition as `<name>.fgasset` into the asset browser's folder.
    bool saveDefinition();

private:
    void rebuildGrid();
    void revalidate();
    std::string uniqueNodeName(const std::string& base) const;
    void say(const std::string& s);

    EditorApp& app_;
    ui::PropertyGrid* grid_ = nullptr;
    ui::Label* info_ = nullptr;
    ui::TabView* outer_ = nullptr;
    int outerIndex_ = 0;
    int generator_ = 0;
    int kind_ = 0;
    unsigned seed_ = 1;
    io::Json values_;      ///< object: every parameter of the current generator
    std::string status_;
    bool dirty_ = false;
};

} // namespace fuhglgraphics::editor
