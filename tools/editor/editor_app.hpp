#pragma once

/// @file editor_app.hpp
/// @brief Editor 2.0 (Qt-free) application: window + G41 UI + G3 renderer on top of the
/// editor::EditorDocument core. Layout: menu bar, left scene tree, centre 3D viewport (the
/// renderer shows the scene behind the transparent ViewportView), right inspector / log tabs,
/// status bar. Every edit goes through the document's command stack (undo/redo, edit log).

#include "asset_thumbnailer.hpp"
#include "viewport_view.hpp"
#include "catalog_panel.hpp"
#include "effects_panel.hpp"
#include "world_panels.hpp"

#include <fuhglgraphics/editor/document.hpp>
#include <fuhglgraphics/editor/gizmo.hpp>
#include <fuhglgraphics/render/deferred_renderer.hpp>
#include <fuhglgraphics/ui/i18n.hpp>
#include <fuhglgraphics/ui/ui_root.hpp>
#include <fuhglgraphics/ui/window_input.hpp>

#include <fuhgl/window.hpp>

#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::ui {
class MenuBar;
class TreeView;
class PropertyGrid;
class TextArea;
class Label;
class Panel;
class TabView;
class ListBox;
class LineEdit;
class Image;
} // namespace fuhglgraphics::ui

namespace fuhglgraphics::editor {

class EditorApp {
public:
    EditorApp();
    ~EditorApp();
    EditorApp(const EditorApp&) = delete;
    EditorApp& operator=(const EditorApp&) = delete;

    /// @brief Creates renderer + UI at `width` x `height` (current GL context required).
    /// `window` != nullptr attaches mouse/keyboard input (interactive mode); nullptr = headless.
    bool init(int width, int height, fuhgl::Window* window);
    /// @brief Loads a project given on the command line (empty = demo scene).
    bool openStartup(const std::string& path);
    void resize(int width, int height);
    /// @brief One frame: sync panels, update the UI, render scene + UI into the renderer output.
    void frame(float dt);
    /// @brief Presents the last frame in the default framebuffer.
    void present();
    bool shouldQuit() const { return quit_; }

    EditorDocument& document() { return doc_; }
    ui::UiRoot& ui() { return ui_; }
    ViewportView& viewport() { return *viewport_; }
    render::DeferredRenderer& renderer() { return *renderer_; }
    ui::TreeView& sceneTree() { return *tree_; }
    ui::PropertyGrid& inspector() { return *inspector_; }
    ui::TextArea& log() { return *log_; }
    ui::TextArea& profilerText() { return *profile_; }

    /// @brief Appends a line to the log tab (and the status bar).
    void logMessage(const std::string& s);

    // --- actions (menu + MCP/tests) -------------------------------------------------------
    /// Console tab: `help`, `tools`, `<tool> {json}` through the in-process MCP catalog.
    void runCommand(const std::string& line);
    /// Shows right-hand tab `index` (0 Inspector, 1 World, 2 Assets, 3 Animation, 4 Profiler, 5 Console, 6 Log, 7 Catalog, 8 Effects;
    /// clamped). Used by `--tab` of the headless screenshot mode.
    void showRightTab(int index);
    ui::TextArea& consoleOutput() { return *consoleOut_; }
    /// Asset browser: lists the current directory (folders first, ".." = parent); files shown are
    /// .fasset/.glb/.gltf/.png/.jpg. The directory follows the project when it changes.
    void refreshAssets();
    void browseTo(const std::string& dir);   ///< changes the browsed directory (false-safe: ignores non-dirs)
    const std::string& browseDir() const { return browseDir_; }
    /// Entry `index`: folder -> enter it, .fasset -> open, glTF -> import, image -> no-op (false).
    bool openAsset(int index);
    /// @brief Files dropped onto the window (Window::setDropCallback): the first .fasset is opened,
    /// every .glb/.gltf is imported under the selection, the first .png/.jpg becomes the albedo texture of the selected
    /// mesh, other types are ignored (logged).
    /// @return the number of files that were opened or imported
    int dropFiles(const std::vector<std::string>& paths);
    /// Shows the thumbnail of entry `index` in the preview (nullptr texture for folders/unsupported).
    void previewAsset(int index);
    bool assetIsDir(int index) const;
    std::string assetPath(int index) const;
    const fuhgl::Texture* previewTexture() const;
    ui::ListBox& assetList() { return *assets_; }
    /// World tab: CSG recipe, world generator + population, weather, ambient life.
    WorldPanels& worldPanels() { return *panels_; }
    /// Catalog tab: generators of the asset catalog (props, dungeon and cave levels) as undoable scene groups.
    CatalogPanel& catalogPanel() { return *catalog_; }
    /// Effects tab: renderer effects of the root stack as undoable switches and parameters.
    EffectsPanel& effectsPanel() { return *effects_; }
    // --- animation tab (clips of imported glTF assets) ---
    ui::ListBox& clipList() { return *clips_; }
    bool actionPlayClip(const std::string& name);  ///< plays on the selected asset(s); false = unknown clip
    void actionTogglePause();
    void actionStopAnimation();
    void actionNew();
    void actionOpenDialog();
    void actionSaveInteractive();
    void actionUndo();
    void actionRedo();
    /// Global Ctrl+Z/Y/S/O/N/Q (also wired to WindowInput::onUnhandled); true when handled.
    bool handleShortcut(const ui::Event& e);
    bool actionOpen(const std::string& path);
    bool actionSave();
    bool actionSaveAs(const std::string& path);
    bool actionImportGltf(const std::string& path);
    /// Adds the asset of a `.fgasset` definition file as one group node (one undo step), selects it.
    bool actionAddGenerated(const std::string& path);
    /// Inspector "Material": sets material values of one mesh entry of the node at `path` as ONE undoable
    /// command (the same `SetMaterialCommand` as the MCP `scene_set_material`). A null pointer keeps the value.
    bool actionSetMaterial(const std::string& path, int entry, const float* albedo, const float* metallic,
                           const float* roughness, const float* ao, const float* emissive);
    /// Applies a material preset (index into `materialPresetNames()`, 0 = "Preset..." does nothing).
    bool actionMaterialPreset(const std::string& path, int entry, int preset);
    static const std::vector<std::string>& materialPresetNames();
    /// Sets the albedo texture (`normalMap == false`) or normal map of mesh entry `entry` of the node at `path` from an
    /// image file (PNG/JPEG) as ONE undoable command (the same `SetTextureCommand` as the MCP `scene_set_texture`).
    /// An empty file name or "none" removes the texture. False + log line when the file cannot be loaded.
    bool actionSetTexture(const std::string& path, int entry, bool normalMap, const std::string& file);
    /// Assets tab buttons: applies the selected image of the asset list to the selected node's current mesh entry.
    bool actionUseSelectedImage(bool normalMap);
    int materialEntry() const { return materialEntry_; }
    void setMaterialEntry(int entry);
    bool actionExportGlb(const std::string& path);
    void actionDelete();
    void actionAddShape(const std::string& shape);
    void actionAddLight(const std::string& type);
    void actionFocusSelected();
    /// @brief Switches the UI language (menus, panels, labels re-texted in place).
    void setLanguage(ui::Language l);
    void actionQuit() { quit_ = true; }
    /// @brief Selects a node by name path ("" = scene root).
    void selectNode(const std::string& path) { selectPath(path); }

private:
    void buildUi();
    void buildMenus();
    void syncFromDocument();
    void syncTree();
    void syncInspector(bool forceRebuild);
    void rebuildInspector(scene::Node* n, const std::string& path);
    void refreshInspectorValues(scene::Node* n);
    void syncLog();
    void syncMenus();
    void selectPath(const std::string& path);
    void showPathDialog(const std::string& title, const std::string& initial, std::function<void(const std::string&)> ok);
    void commitTransform(const std::string& path, const fuhgl::math::Vec3* t, const fuhgl::math::Quat* r,
                         const fuhgl::math::Vec3* s);
    void updateTitle();

    EditorDocument doc_;
    GizmoOverlay gizmo_;
    std::unique_ptr<WorldPanels> panels_;
    std::unique_ptr<CatalogPanel> catalog_;
    std::unique_ptr<EffectsPanel> effects_;
    std::unique_ptr<render::DeferredRenderer> renderer_;
    ui::UiRoot ui_;
    std::unique_ptr<ui::WindowInput> input_;
    fuhgl::Window* window_ = nullptr;
    int width_ = 0, height_ = 0;
    bool glReady_ = false, quit_ = false;

    ui::MenuBar* menuBar_ = nullptr;
    ui::TreeView* tree_ = nullptr;
    ui::PropertyGrid* inspector_ = nullptr;
    ui::TextArea* log_ = nullptr;
    ui::TextArea* profile_ = nullptr;
    float profileTimer_ = 1e9f;
    ui::Label* status_ = nullptr;
    ui::TabView* rightTabs_ = nullptr;
    ui::ListBox* assets_ = nullptr;
    ui::TextArea* consoleOut_ = nullptr;
    ui::LineEdit* consoleIn_ = nullptr;
    struct AssetEntry {
        std::string path;
        bool dir = false;
    };
    std::vector<AssetEntry> assetEntries_;
    std::string browseDir_;
    ui::Label* browseLabel_ = nullptr;
    ui::Image* preview_ = nullptr;
    ui::ListBox* clips_ = nullptr;
    ui::Label* animLabel_ = nullptr;
    std::vector<std::string> clipNames_;
    void refreshClips();
    std::unique_ptr<AssetThumbnailer> thumbs_;
    std::string assetsFor_; ///< project path the asset list was scanned for
    ViewportView* viewport_ = nullptr;
    ui::Panel* dialog_ = nullptr;
    ui::Panel* pendingClose_ = nullptr;

    std::uint64_t seenRevision_ = ~0ull;
    std::uint64_t seenLog_ = 0;
    std::string seenSelection_;
    std::string inspectedPath_;
    bool inspectedLight_ = false;
    int inspectedMeshCount_ = 0;
    bool materialDirty_ = false;
    int materialEntry_ = 0; ///< which mesh entry the Inspector's Material rows edit
    bool syncing_ = false;
    std::vector<std::string> treePaths_;   ///< tree id -> node path (id 0 = root)
    std::vector<std::string> treeShape_;   ///< structure signature of the last tree build
    std::string lastTitle_;
};

} // namespace fuhglgraphics::editor
