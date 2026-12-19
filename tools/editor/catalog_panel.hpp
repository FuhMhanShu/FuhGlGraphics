#pragma once

/// @file catalog_panel.hpp
/// @brief Editor "Catalog" tab (roadmap PA-3b): pick a generator of the asset catalog (props of three
/// eras, dungeon and cave levels), a kind, a seed and its parameters, and put the asset into the scene.
/// The rows come from `procedural::assetGenerators()` (type, range, default, documentation), so the panel
/// has no parameter list of its own. Creating goes through the MCP tool `asset_generate` with the document's
/// command stack: one undo step per asset, the same validation as the console and the C++ API.

#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/procedural/asset_catalog.hpp>
#include <fuhglgraphics/scene/scene.hpp>

#include <memory>
#include <string>
#include <vector>

namespace fuhgl {
class Camera;
namespace render {
class Mesh;
struct MeshData;
} // namespace render
} // namespace fuhgl

namespace fuhglgraphics::scene {
struct FrameData;
}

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
    /// @brief Per frame: applies deferred grid rebuilds (a widget must not be destroyed by its own handler)
    /// and, 0.2 s after the last change, regenerates the live preview.
    void tick(float dt);
    /// @brief Adds the preview to the frame (only while the Catalog tab is shown).
    void appendToFrame(scene::FrameData& frame, const fuhgl::Camera& cam, int w, int h);
    /// @brief Frees the preview's GL meshes (call while the GL context is alive).
    void release();

    // --- live preview -------------------------------------------------------------------------
    /// The current definition drawn in the viewport, in a private scene: it is not part of the document, has no
    /// undo step and disappears with *Create* (the real asset takes its place) or when another tab is shown.
    bool previewEnabled() const { return previewOn_; }
    void setPreviewEnabled(bool on);
    /// @brief True while a preview is held (generated and not yet cleared).
    bool previewActive() const { return previewHas_; }
    /// @brief Number of mesh nodes of the preview (0 = none).
    int previewMeshCount() const;
    /// @brief Regenerates now instead of waiting for the delay. False when the definition is invalid or
    /// there is no GL mesh resolver (the old preview is removed).
    bool flushPreview();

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
    void markPreviewDirty();
    void clearPreview();
    bool tabShown() const;
    void frameCamera(const io::Json& result);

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
    std::string roleError_; ///< text of the roomTypes row that could not be parsed
    bool dirty_ = false;
    // live preview
    scene::Scene previewScene_;
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> previewMeshes_;
    std::vector<std::unique_ptr<fuhgl::render::MeshData>> previewData_;
    bool previewOn_ = true;
    bool previewHas_ = false;
    bool previewDirty_ = false;
    bool previewSuppressed_ = false; ///< after Create: wait for a change before drawing a preview again
    bool previewFrame_ = true; ///< frame the camera on the next preview (new generator / kind)
    float previewTimer_ = 0.f;
};

} // namespace fuhglgraphics::editor
