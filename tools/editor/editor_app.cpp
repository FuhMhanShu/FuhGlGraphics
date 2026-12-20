#include "editor_app.hpp"

#include "generated_asset_file.hpp"
#include "profiler.hpp"

#include <fuhglgraphics/command/command.hpp>
#include <fuhglgraphics/command/scene_commands.hpp>
#include <fuhglgraphics/editor/transform_math.hpp>
#include <fuhglgraphics/io/glb_export.hpp>
#include <fuhglgraphics/mcp/tool_catalog.hpp>
#include <fuhglgraphics/scene/component.hpp>
#include <fuhglgraphics/scene/node.hpp>
#include <fuhglgraphics/ui/containers.hpp>
#include <fuhglgraphics/ui/i18n.hpp>
#include <fuhglgraphics/ui/i18n.hpp>
#include <fuhglgraphics/ui/menu.hpp>
#include <fuhglgraphics/ui/overlay.hpp>
#include <fuhglgraphics/ui/property_grid.hpp>
#include <fuhglgraphics/ui/text_area.hpp>
#include <fuhglgraphics/ui/tree_view.hpp>
#include <fuhglgraphics/ui/widgets.hpp>

#include <fuhgl/gl/framebuffer.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <cstdio>
#include <functional>

namespace fuhglgraphics::editor {

using fuhgl::math::Quat;
using fuhgl::math::Vec3;

namespace {

constexpr float kDeg = 57.29577951308232f;
constexpr float kRad = 0.017453292519943295f;

void collectPaths(const scene::Scene& sc, scene::Node& n, std::vector<std::string>& paths, std::vector<std::string>& shape,
                  int depth) {
    paths.push_back(command::nodePath(sc, &n));
    shape.push_back(std::to_string(depth) + ":" + n.name());
    for (const auto& ch : n.children()) collectPaths(sc, *ch, paths, shape, depth + 1);
}

/// Root column of the editor: menu bar, split view, status bar are stacked by the box layout,
/// while floating panels (the path dialogs) keep the rect they were given. Without this the
/// column would squeeze a dialog to height 0 at the bottom edge.
class EditorRootLayout : public ui::VBoxLayout {
public:
    void arrange(ui::Container& c, ui::Rect area) override {
        std::vector<ui::Widget*> floating;
        for (auto& ch : c.children)
            if (ch->visible && dynamic_cast<ui::Panel*>(ch.get()) != nullptr) {
                ch->visible = false;
                floating.push_back(ch.get());
            }
        ui::VBoxLayout::arrange(c, area);
        for (ui::Widget* w : floating) w->visible = true;
    }
};

} // namespace

EditorApp::EditorApp() : panels_(std::make_unique<WorldPanels>(*this)), catalog_(std::make_unique<CatalogPanel>(*this)),
      effects_(std::make_unique<EffectsPanel>(*this)) {}

EditorApp::~EditorApp() {
    input_.reset();
    if (glReady_) {
        panels_->release();
        catalog_->release();
        panels_.reset(); // GL meshes of the ambient-life layer go while the context is still alive
        gizmo_.release();
    }
}

bool EditorApp::init(int width, int height, fuhgl::Window* window) {
    width_ = std::max(64, width);
    height_ = std::max(64, height);
    window_ = window;
    renderer_ = std::make_unique<render::DeferredRenderer>();
    if (!renderer_->create(width_, height_, 0)) {
        std::fprintf(stderr, "editor: DeferredRenderer::create failed (GL >= 3.3 needed)\n");
        return false;
    }
    renderer_->enableCsmShadows(1024, 4);
    renderer_->skyTop = {0.10f, 0.22f, 0.50f};
    renderer_->skyBottom = {0.98f, 0.80f, 0.58f};
    if (!gizmo_.create()) {
        std::fprintf(stderr, "editor: gizmo meshes failed\n");
        return false;
    }
    glReady_ = true;
    if (!ui_.create()) {
        std::fprintf(stderr, "editor: UiRoot::create failed\n");
        return false;
    }
    ui_.setSize(width_, height_);
    buildUi();
    if (ui::language() != ui::Language::English) ui::retranslate(ui_.root); // --lang before init
    if (!renderer_->addPostPass(ui::makeOverlayPass(ui_))) {
        std::fprintf(stderr, "editor: overlay pass failed\n");
        return false;
    }
    if (window_) {
        input_ = std::make_unique<ui::WindowInput>(ui_);
        input_->attach(*window_);
        input_->onResize = [this](int w, int h) { resize(w, h); };
        input_->onUnhandled = [this](const ui::Event& e) { handleShortcut(e); };
    }
    refreshAssets();
    viewport_->doc = &doc_;
    viewport_->gizmo = &gizmo_;
    ui_.layout();
    return true;
}

bool EditorApp::openStartup(const std::string& path) {
    if (path.empty()) {
        doc_.newDocument(true);
        logMessage("new scene");
        return true;
    }
    return actionOpen(path);
}

void EditorApp::setLanguage(ui::Language l) {
    ui::setLanguage(l);
    ui::retranslate(ui_.root);
    ui_.layout();
    logMessage(l == ui::Language::German ? "Sprache: Deutsch" : "language: English");
}

void EditorApp::resize(int width, int height) {
    width_ = std::max(64, width);
    height_ = std::max(64, height);
    if (renderer_) renderer_->resize(width_, height_);
    ui_.setSize(width_, height_);
}

void EditorApp::logMessage(const std::string& s) {
    if (log_) log_->append(s);
    if (status_) status_->text.set(s);
}

// ------------------------------------------------------------------------------ UI build

void EditorApp::buildUi() {
    ui::Container& root = ui_.root;
    root.padding = 0.f;
    auto col = std::make_unique<EditorRootLayout>();
    col->spacing = 0.f;
    root.setLayout(std::move(col));

    menuBar_ = &root.add<ui::MenuBar>();
    menuBar_->sizeHint.prefH = 22.f;
    buildMenus();

    auto& mainSplit = root.add<ui::SplitView>();
    mainSplit.sizeHint.stretch = 1.f;
    mainSplit.ratio = 0.2f;
    mainSplit.handle = 5.f;

    // left: scene tree
    auto& left = mainSplit.add<ui::Panel>();
    left.title = "Scene";
    left.setLayout(std::make_unique<ui::VBoxLayout>());
    tree_ = &left.add<ui::TreeView>();
    tree_->sizeHint.stretch = 1.f;
    tree_->selected.onChanged().connect([this] {
        if (syncing_) return;
        const std::int64_t id = tree_->selected.get();
        if (id >= 0 && static_cast<std::size_t>(id) < treePaths_.size()) selectPath(treePaths_[static_cast<std::size_t>(id)]);
    });

    // right of the tree: viewport | tabs
    auto& rightSplit = mainSplit.add<ui::SplitView>();
    rightSplit.ratio = 0.62f;
    rightSplit.handle = 5.f;
    viewport_ = &rightSplit.add<ViewportView>();
    rightTabs_ = &rightSplit.add<ui::TabView>();
    rightTabs_->background = ui_.theme.panelBg;
    rightTabs_->tabPadding = 5.f;
    inspector_ = &rightTabs_->addPage<ui::PropertyGrid>("Inspector");
    panels_->build(*rightTabs_);
    {
        auto& page = rightTabs_->addPage<ui::Container>("Assets");
        page.padding = 2.f;
        page.setLayout(std::make_unique<ui::VBoxLayout>());
        auto& bar = page.add<ui::Container>();
        bar.sizeHint.prefH = 22.f;
        bar.setLayout(std::make_unique<ui::HBoxLayout>());
        auto& up = bar.add<ui::Button>();
        up.text.set("Up");
        up.sizeHint.prefW = 40.f;
        up.clicked.connect([this] { browseTo(std::filesystem::path(browseDir_).parent_path().generic_string()); });
        auto& refresh = bar.add<ui::Button>();
        refresh.text.set("Refresh");
        refresh.sizeHint.prefW = 70.f;
        refresh.clicked.connect([this] { if (thumbs_) thumbs_->clear(); refreshAssets(); });
        browseLabel_ = &bar.add<ui::Label>();
        browseLabel_->sizeHint.stretch = 1.f;
        assets_ = &page.add<ui::ListBox>();
        assets_->sizeHint.stretch = 1.f;
        assets_->activated.connect([this] { openAsset(assets_->selected.get()); });
        assets_->selected.onChanged().connect([this] { previewAsset(assets_->selected.get()); });
        preview_ = &page.add<ui::Image>();
        preview_->sizeHint.prefH = static_cast<float>(AssetThumbnailer::kSize);
        auto& texBar = page.add<ui::Container>(); // selected image -> texture of the selected mesh
        texBar.sizeHint.prefH = 22.f;
        texBar.setLayout(std::make_unique<ui::HBoxLayout>());
        auto& useTex = texBar.add<ui::Button>();
        useTex.text.set("As texture");
        useTex.clicked.connect([this] { actionUseSelectedImage(false); });
        auto& useNormal = texBar.add<ui::Button>();
        useNormal.text.set("As normal map");
        useNormal.clicked.connect([this] { actionUseSelectedImage(true); });
        auto& noTex = texBar.add<ui::Button>();
        noTex.text.set("No texture");
        noTex.clicked.connect([this] { actionSetTexture(doc_.editor().selectedPath(), materialEntry_, false, ""); });
    }
    {
        auto& page = rightTabs_->addPage<ui::Container>("Animation");
        page.padding = 2.f;
        page.setLayout(std::make_unique<ui::VBoxLayout>());
        auto& bar = page.add<ui::Container>();
        bar.sizeHint.prefH = 22.f;
        bar.setLayout(std::make_unique<ui::HBoxLayout>());
        auto& play = bar.add<ui::Button>();
        play.text.set("Play");
        play.clicked.connect([this] {
            const int i = clips_->selected.get();
            if (i >= 0 && static_cast<std::size_t>(i) < clipNames_.size()) actionPlayClip(clipNames_[static_cast<std::size_t>(i)]);
        });
        auto& pause = bar.add<ui::Button>();
        pause.text.set("Pause");
        pause.clicked.connect([this] { actionTogglePause(); });
        auto& stop = bar.add<ui::Button>();
        stop.text.set("Stop");
        stop.clicked.connect([this] { actionStopAnimation(); });
        animLabel_ = &page.add<ui::Label>();
        animLabel_->sizeHint.prefH = 18.f;
        animLabel_->text.set(ui::tr("no clips (import a glTF with animations)"));
        clips_ = &page.add<ui::ListBox>();
        clips_->sizeHint.stretch = 1.f;
        clips_->activated.connect([this] {
            const int i = clips_->selected.get();
            if (i >= 0 && static_cast<std::size_t>(i) < clipNames_.size()) actionPlayClip(clipNames_[static_cast<std::size_t>(i)]);
        });
    }
    {
        auto& page = rightTabs_->addPage<ui::Container>("Profiler");
        page.padding = 2.f;
        page.setLayout(std::make_unique<ui::VBoxLayout>());
        profile_ = &page.add<ui::TextArea>();
        profile_->readOnly = true;
        profile_->sizeHint.stretch = 1.f;
    }
    {
        auto& page = rightTabs_->addPage<ui::Container>("Console");
        page.padding = 2.f;
        page.setLayout(std::make_unique<ui::VBoxLayout>());
        consoleOut_ = &page.add<ui::TextArea>();
        consoleOut_->readOnly = true;
        consoleOut_->stickToBottom = true;
        consoleOut_->maxLines = 1000;
        consoleOut_->sizeHint.stretch = 1.f;
        consoleIn_ = &page.add<ui::LineEdit>();
        consoleIn_->placeholder = "help | tools | <tool> {json}";
        consoleIn_->sizeHint.prefH = 22.f;
        consoleIn_->committed.connect([this] {
            if (!consoleIn_->focused) return; // blur commit: do not run
            const std::string line = consoleIn_->text.get();
            consoleIn_->text.set("");
            runCommand(line);
        });
        consoleOut_->append(ui::tr("MCP console - type 'help'"));
    }
    {
        auto& logPage = rightTabs_->addPage<ui::Container>("Log");
        logPage.padding = 2.f;
        logPage.setLayout(std::make_unique<ui::VBoxLayout>());
        log_ = &logPage.add<ui::TextArea>();
        log_->readOnly = true;
        log_->stickToBottom = true;
        log_->maxLines = 500;
        log_->sizeHint.stretch = 1.f;
    }
    catalog_->build(*rightTabs_); // last: keeps the indices of the tabs before it
    effects_->build(*rightTabs_);

    status_ = &root.add<ui::Label>();
    status_->sizeHint.prefH = 18.f;
    status_->text.set(ui::tr("ready"));

    viewport_->onPicked = [this](scene::Node* n) { selectPath(n ? command::nodePath(doc_.scene(), n) : std::string()); };
    viewport_->onStatus = [this](const std::string& s) { if (status_) status_->text.set(s); };
    viewport_->onDeleteRequested = [this] { actionDelete(); };
    viewport_->onFocusRequested = [this] { actionFocusSelected(); };
    viewport_->onGizmoCommitted = [this](scene::Node* n, const ViewportView::Trs& a, const ViewportView::Trs& b) {
        if (!n) return;
        const std::string path = command::nodePath(doc_.scene(), n);
        n->translation = a.t; // restore the start state: the command captures "before" from the node
        n->rotation = a.r;
        n->scale = a.s;
        commitTransform(path, &b.t, &b.r, &b.s);
    };
}

void EditorApp::buildMenus() {
    ui::MenuList& file = menuBar_->addMenu("File");
    file.add("New scene", [this] { actionNew(); }, "Ctrl+N");
    file.add("Open...", [this] { actionOpenDialog(); }, "Ctrl+O");
    file.add("Save", [this] { actionSaveInteractive(); }, "Ctrl+S");
    file.add("Save as...", [this] {
        showPathDialog(ui::tr("Save project as (.fasset)"), doc_.projectPath().empty() ? "scene.fasset" : doc_.projectPath(),
                       [this](const std::string& p) { actionSaveAs(p); });
    });
    file.addSeparator();
    file.add("Import glTF...", [this] {
        showPathDialog(ui::tr("Import glTF / GLB"), "model.glb", [this](const std::string& p) { actionImportGltf(p); });
    });
    file.add("Export glTF (.glb)...", [this] {
        showPathDialog(ui::tr("Export glTF binary (.glb)"), "scene.glb", [this](const std::string& p) { actionExportGlb(p); });
    });
    file.addSeparator();
    file.add("Quit", [this] { actionQuit(); }, "Ctrl+Q");

    ui::MenuList& edit = menuBar_->addMenu("Edit");
    edit.add("Undo", [this] { actionUndo(); }, "Ctrl+Z");
    edit.add("Redo", [this] { actionRedo(); }, "Ctrl+Y");
    edit.addSeparator();
    edit.add("Delete selected", [this] { actionDelete(); }, "Del");

    ui::MenuList& add = menuBar_->addMenu("Add");
    add.add("Empty node", [this] {
        std::string err;
        const std::string parent = doc_.editor().selectedPath();
        if (scene::Node* n = doc_.editor().createNode(parent, "node", &err)) {
            selectPath(command::nodePath(doc_.scene(), n));
            logMessage("added " + n->name());
        } else logMessage(err);
    });
    add.add("Box", [this] { actionAddShape("box"); });
    add.add("Sphere", [this] { actionAddShape("sphere"); });
    add.add("Quad", [this] { actionAddShape("quad"); });
    add.add("Cylinder", [this] { actionAddShape("cylinder"); });
    add.add("Cone", [this] { actionAddShape("cone"); });
    add.add("Torus", [this] { actionAddShape("torus"); });
    add.add("CSG shape", [this] {
        panels_->showTab(0);
        panels_->csgCreate();
    });
    add.addSeparator();
    add.add("Generate world...", [this] { panels_->showTab(1); });
    add.add("Weather...", [this] { panels_->showTab(2); });
    add.add("Asset from catalog...", [this] { catalog_->show(); });
    add.add("Effects...", [this] { effects_->show(); });
    add.addSeparator();
    add.add("Point light", [this] { actionAddLight("point"); });
    add.add("Directional light", [this] { actionAddLight("directional"); });
    add.add("Spot light", [this] { actionAddLight("spot"); });

    ui::MenuList& view = menuBar_->addMenu("View");
    view.add("Focus selected", [this] { actionFocusSelected(); }, "F");
    view.add("Reset camera", [this] { viewport_->orbit = ViewportView::Orbit{}; });
    ui::MenuItem& tr = view.add("Gizmo: translate", [this] { gizmo_.setMode(GizmoOverlay::Mode::Translate); }, "W");
    (void)tr;
    view.add("Gizmo: rotate", [this] { gizmo_.setMode(GizmoOverlay::Mode::Rotate); }, "E");
    view.add("Gizmo: scale", [this] { gizmo_.setMode(GizmoOverlay::Mode::Scale); }, "R");
    view.addSeparator();
    view.add("English", [this] { setLanguage(ui::Language::English); });
    view.add("Deutsch", [this] { setLanguage(ui::Language::German); });
}

// ------------------------------------------------------------------------------ actions

void EditorApp::actionOpenDialog() {
    showPathDialog(ui::tr("Open project (.fasset)"), doc_.projectPath(), [this](const std::string& p) { actionOpen(p); });
}

void EditorApp::actionSaveInteractive() {
    if (doc_.projectPath().empty())
        showPathDialog(ui::tr("Save project as (.fasset)"), "scene.fasset", [this](const std::string& p) { actionSaveAs(p); });
    else actionSave();
}

void EditorApp::actionUndo() {
    ui_.focus(nullptr); // a focused field would otherwise keep its stale text
    std::string e;
    if (!doc_.editor().undo(&e) && !e.empty()) logMessage(e);
}

void EditorApp::actionRedo() {
    ui_.focus(nullptr);
    std::string e;
    if (!doc_.editor().redo(&e) && !e.empty()) logMessage(e);
}

bool EditorApp::handleShortcut(const ui::Event& e) {
    if (e.type != ui::EventType::Key || !e.keyDown || !(e.modifiers & ui::ModCtrl)) return false;
    const int c = e.key >= 'A' && e.key <= 'Z' ? e.key - 'A' + 'a' : e.key;
    const bool shift = (e.modifiers & ui::ModShift) != 0;
    switch (c) {
    case 'z': if (shift) actionRedo(); else actionUndo(); return true;
    case 'y': actionRedo(); return true;
    case 's': actionSaveInteractive(); return true;
    case 'o': actionOpenDialog(); return true;
    case 'n': actionNew(); return true;
    case 'q': actionQuit(); return true;
    default: return false;
    }
}

void EditorApp::showRightTab(int index) {
    if (rightTabs_ && rightTabs_->pageCount() > 0) rightTabs_->current.set(std::max(0, std::min(index, rightTabs_->pageCount() - 1)));
}

void EditorApp::runCommand(const std::string& line) {
    auto out = [this](const std::string& t) { if (consoleOut_) consoleOut_->append(t); };
    std::size_t b = line.find_first_not_of(" \t");
    if (b == std::string::npos) return;
    std::string body = line.substr(b);
    while (!body.empty() && (body.back() == ' ' || body.back() == '\t')) body.pop_back();
    if (!body.empty() && body[0] == '/') body.erase(0, 1);
    out("> " + body);
    const std::size_t sp = body.find_first_of(" \t");
    const std::string name = body.substr(0, sp);
    if (name == "help") {
        out("  tools            list the MCP tools");
        out("  <tool> {json}    call a tool, e.g. scene_add_shape {\"shape\":\"box\"}");
        out("  Edits go through the command stack (Ctrl+Z undoes them).");
        return;
    }
    if (name == "tools") {
        const io::Json list = mcp::toolsListJson();
        std::string names;
        if (const io::Json* arr = list.find("tools"))
            for (const io::Json& t : arr->arr) names += (names.empty() ? "" : ", ") + t.at("name").asString();
        out("  " + names);
        return;
    }
    io::Json args;
    args.type = io::Json::Type::Object;
    if (sp != std::string::npos) {
        std::string perr;
        if (!io::parseJson(body.substr(sp + 1), args, &perr)) {
            out("  bad JSON: " + perr);
            return;
        }
    }
    if (!mcp::toolExists(name)) {
        out("  unknown tool (try 'tools')");
        return;
    }
    mcp::ToolHost host = doc_.makeToolHost();
    host.renderGraph = [this] { return renderer_->postGraphInfo(); };
    host.renderStats = [this] { return profileStatsJson(*renderer_); };
    std::string err;
    const io::Json res = mcp::callTool(name, args, host, &err);
    if (!err.empty()) out("  error: " + err);
    else out("  " + io::writeJson(res, 0));
    doc_.markChanged();
}

void EditorApp::refreshAssets() {
    if (!assets_) return;
    namespace fs = std::filesystem;
    if (browseDir_.empty()) browseDir_ = doc_.projectPath().empty() ? std::string(".") : doc_.projectDir();
    assetEntries_.clear();
    assets_->items.clear();
    std::vector<AssetEntry> dirs, files;
    std::error_code ec;
    const fs::path dir(browseDir_.empty() ? "." : browseDir_);
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().generic_string();
        if (name.empty() || name[0] == '.') continue;
        if (it->is_directory(ec)) { dirs.push_back({it->path().generic_string(), true}); continue; }
        if (!it->is_regular_file(ec) || !AssetThumbnailer::supported(name)) continue;
        files.push_back({it->path().generic_string(), false});
    }
    auto byName = [](const AssetEntry& a, const AssetEntry& b) { return a.path < b.path; };
    std::sort(dirs.begin(), dirs.end(), byName);
    std::sort(files.begin(), files.end(), byName);
    for (auto& d : dirs) assetEntries_.push_back(std::move(d));
    for (auto& f : files) assetEntries_.push_back(std::move(f));
    for (const AssetEntry& e : assetEntries_) {
        const std::string name = fs::path(e.path).filename().generic_string();
        assets_->items.push_back(e.dir ? "[" + name + "]" : name);
    }
    if (browseLabel_) browseLabel_->text.set(browseDir_);
    assets_->scroll = 0.f;
    assets_->selected.set(-1);
    previewAsset(-1);
}

void EditorApp::browseTo(const std::string& dir) {
    std::error_code ec;
    const std::string d = dir.empty() ? std::string(".") : dir;
    if (!std::filesystem::is_directory(d, ec)) return;
    browseDir_ = d;
    refreshAssets();
}

bool EditorApp::assetIsDir(int index) const {
    return index >= 0 && static_cast<std::size_t>(index) < assetEntries_.size() && assetEntries_[static_cast<std::size_t>(index)].dir;
}

std::string EditorApp::assetPath(int index) const {
    if (index < 0 || static_cast<std::size_t>(index) >= assetEntries_.size()) return {};
    return assetEntries_[static_cast<std::size_t>(index)].path;
}

const fuhgl::Texture* EditorApp::previewTexture() const { return preview_ ? preview_->tex : nullptr; }

void EditorApp::previewAsset(int index) {
    if (!preview_) return;
    preview_->tex = nullptr;
    if (index < 0 || static_cast<std::size_t>(index) >= assetEntries_.size() || assetEntries_[static_cast<std::size_t>(index)].dir ||
        !glReady_)
        return;
    if (!thumbs_) thumbs_ = std::make_unique<AssetThumbnailer>();
    preview_->tex = thumbs_->get(assetEntries_[static_cast<std::size_t>(index)].path);
}

bool EditorApp::openAsset(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= assetEntries_.size()) return false;
    const AssetEntry e = assetEntries_[static_cast<std::size_t>(index)];
    if (e.dir) {
        browseTo(e.path);
        return true;
    }
    const std::string& f = e.path;
    if (f.size() > 7 && f.compare(f.size() - 7, 7, ".fasset") == 0) return actionOpen(f);
    const bool glb = f.size() > 4 && f.compare(f.size() - 4, 4, ".glb") == 0;
    const bool gltf = f.size() > 5 && f.compare(f.size() - 5, 5, ".gltf") == 0;
    if (glb || gltf) return actionImportGltf(f);
    if (f.size() > 8 && f.compare(f.size() - 8, 8, ".fgasset") == 0) return actionAddGenerated(f);
    return false;
}

int EditorApp::dropFiles(const std::vector<std::string>& paths) {
    auto endsWith = [](const std::string& s, const char* ext) {
        const std::size_t n = std::char_traits<char>::length(ext);
        if (s.size() < n) return false;
        for (std::size_t i = 0; i < n; ++i)
            if (std::tolower(static_cast<unsigned char>(s[s.size() - n + i])) != ext[i]) return false;
        return true;
    };
    int handled = 0;
    bool opened = false;
    bool imageDropped = false;
    for (const std::string& p : paths) {
        if (endsWith(p, ".fasset")) {
            if (opened) continue; // one scene per drop
            opened = true;
            if (actionOpen(p)) ++handled;
        } else if (endsWith(p, ".glb") || endsWith(p, ".gltf")) {
            if (actionImportGltf(p)) ++handled;
        } else if (endsWith(p, ".fgasset")) {
            if (actionAddGenerated(p)) ++handled;
        } else if (endsWith(p, ".png") || endsWith(p, ".jpg") || endsWith(p, ".jpeg")) {
            if (!imageDropped) { // the first image becomes the texture of the selected mesh
                imageDropped = true;
                if (actionSetTexture(doc_.editor().selectedPath(), materialEntry_, false, p)) ++handled;
            }
        } else {
            logMessage("drop: unsupported file " + p);
        }
    }
    return handled;
}

void EditorApp::refreshClips() {
    if (!clips_) return;
    std::vector<std::string> names = doc_.animationClips();
    if (names == clipNames_) return;
    clipNames_ = std::move(names);
    clips_->items = clipNames_;
    clips_->selected.set(clipNames_.empty() ? -1 : 0);
    if (clipNames_.empty()) animLabel_->text.set(ui::tr("no clips (import a glTF with animations)"));
}

bool EditorApp::actionPlayClip(const std::string& name) {
    if (!doc_.playAnimation(name)) {
        logMessage("unknown clip " + name);
        return false;
    }
    logMessage("playing " + name);
    return true;
}

void EditorApp::actionTogglePause() {
    if (!doc_.animationPlaying()) return;
    doc_.pauseAnimation(!doc_.animationPaused());
}

void EditorApp::actionStopAnimation() {
    if (!doc_.animationPlaying()) return;
    doc_.stopAnimation();
    logMessage("animation stopped");
}

void EditorApp::actionNew() {
    doc_.newDocument(true);
    gizmo_.setTarget(nullptr);
    logMessage("new scene");
}

bool EditorApp::actionOpen(const std::string& path) {
    std::string err;
    if (!doc_.open(path, &err)) {
        logMessage("open failed: " + err);
        return false;
    }
    gizmo_.setTarget(nullptr);
    logMessage("opened " + path);
    return true;
}

bool EditorApp::actionSave() {
    std::string err;
    if (!doc_.save(&err)) {
        logMessage("save failed: " + (err.empty() ? std::string("no path") : err));
        return false;
    }
    logMessage("saved " + doc_.projectPath());
    return true;
}

bool EditorApp::actionSaveAs(const std::string& path) {
    std::string err;
    if (!doc_.save(path, &err)) {
        logMessage("save failed: " + err);
        return false;
    }
    logMessage("saved " + path);
    return true;
}

bool EditorApp::actionExportGlb(const std::string& path) {
    int skipped = 0;
    std::string err;
    if (!io::exportSceneGlb(doc_.scene(), path, &skipped, &err)) {
        logMessage("export failed: " + err);
        return false;
    }
    logMessage("exported " + path + " (" + std::to_string(skipped) + " mesh-less entries skipped)");
    return true;
}

bool EditorApp::actionAddGenerated(const std::string& path) {
    std::string name, err;
    if (!addGeneratedAssetFile(doc_, path, &name, &err)) {
        logMessage("add failed: " + err);
        return false;
    }
    doc_.markChanged();
    selectPath(name);
    logMessage("added " + name + " from " + path);
    return true;
}

bool EditorApp::actionImportGltf(const std::string& path) {
    std::string err;
    scene::Node* parent = doc_.editor().selected();
    if (!doc_.loadGltf(path, parent, &err)) {
        logMessage("import failed: " + err);
        return false;
    }
    logMessage("imported " + path);
    return true;
}

void EditorApp::actionDelete() {
    const std::string p = doc_.editor().selectedPath();
    if (p.empty()) {
        logMessage("nothing selected");
        return;
    }
    std::string err;
    if (!doc_.editor().deleteNode(p, &err)) logMessage("delete failed: " + err);
    else logMessage("deleted " + p);
}

void EditorApp::actionAddShape(const std::string& shape) {
    mcp::ToolHost host = doc_.makeToolHost();
    io::Json args;
    args.type = io::Json::Type::Object;
    io::Json s;
    s.type = io::Json::Type::String;
    s.str = shape;
    args.obj["shape"] = s;
    io::Json nm;
    nm.type = io::Json::Type::String;
    nm.str = shape;
    args.obj["name"] = nm;
    io::Json t;
    t.type = io::Json::Type::Array;
    for (double v : {0.0, 0.6, 0.0}) {
        io::Json n;
        n.type = io::Json::Type::Number;
        n.number = v;
        t.arr.push_back(n);
    }
    args.obj["translation"] = t;
    std::string err;
    mcp::callTool("scene_add_shape", args, host, &err);
    logMessage(err.empty() ? "added " + shape : "add failed: " + err);
}

void EditorApp::actionAddLight(const std::string& type) {
    mcp::ToolHost host = doc_.makeToolHost();
    io::Json args;
    args.type = io::Json::Type::Object;
    io::Json s;
    s.type = io::Json::Type::String;
    s.str = type;
    args.obj["type"] = s;
    io::Json nm;
    nm.type = io::Json::Type::String;
    nm.str = type + "_light";
    args.obj["name"] = nm;
    std::string err;
    mcp::callTool("scene_add_light", args, host, &err);
    logMessage(err.empty() ? "added " + type + " light" : "add failed: " + err);
}

void EditorApp::actionFocusSelected() {
    scene::Node* n = doc_.editor().selected();
    if (!n) return;
    doc_.scene().updateWorldTransforms();
    const fuhgl::math::Mat4 w = n->worldMatrix();
    viewport_->frame({w(3, 0), w(3, 1), w(3, 2)}, 2.f);
}

void EditorApp::commitTransform(const std::string& path, const Vec3* t, const Quat* r, const Vec3* s) {
    scene::Node* n = command::findNodeByPath(doc_.scene(), path);
    if (!n) return;
    std::string err;
    if (!doc_.editor().setTransform(path, t ? *t : n->translation, r ? *r : n->rotation, s ? *s : n->scale, &err))
        logMessage("edit failed: " + err);
}

void EditorApp::selectPath(const std::string& path) {
    doc_.editor().select(path);
    seenSelection_ = "\x01"; // force the panels to follow
}

// ------------------------------------------------------------------------------ dialogs

void EditorApp::showPathDialog(const std::string& title, const std::string& initial,
                               std::function<void(const std::string&)> ok) {
    if (dialog_) pendingClose_ = dialog_;
    auto& p = ui_.root.add<ui::Panel>();
    dialog_ = &p;
    p.title = title;
    p.movable = true;
    const float w = 480.f, h = 100.f;
    p.rect = {(static_cast<float>(width_) - w) * 0.5f, 80.f, w, h};
    p.setLayout(std::make_unique<ui::VBoxLayout>());
    auto& edit = p.add<ui::LineEdit>();
    edit.text.set(initial);
    edit.caret = edit.anchor = initial.size();
    auto& row = p.add<ui::Container>();
    row.padding = 0.f;
    row.sizeHint.prefH = 24.f;
    row.setLayout(std::make_unique<ui::HBoxLayout>());
    auto& okBtn = row.add<ui::Button>();
    okBtn.text.set("OK");
    auto& cancel = row.add<ui::Button>();
    cancel.text.set("Cancel");
    ui::Panel* self = &p;
    ui::LineEdit* editPtr = &edit;
    auto close = [this, self] { pendingClose_ = self; };
    okBtn.clicked.connect([this, editPtr, ok, close] {
        const std::string v = editPtr->text.get();
        close();
        if (!v.empty()) ok(v);
    });
    edit.committed.connect([this, editPtr, ok, close] {
        const std::string v = editPtr->text.get();
        close();
        if (!v.empty()) ok(v);
    });
    cancel.clicked.connect(close);
    ui_.layout();
    ui_.focus(&edit);
}

// ------------------------------------------------------------------------------ syncing

void EditorApp::syncMenus() {
    if (ui::MenuList* edit = menuBar_->menu(1)) {
        edit->items[0].enabled = doc_.editor().canUndo();
        edit->items[1].enabled = doc_.editor().canRedo();
        edit->items[3].enabled = !doc_.editor().selectedPath().empty();
    }
}

void EditorApp::syncTree() {
    std::vector<std::string> paths, shape;
    collectPaths(doc_.scene(), doc_.scene().root(), paths, shape, 0);
    if (shape != treeShape_) {
        // remember expansion by path, rebuild, restore
        std::vector<std::string> open;
        for (std::size_t i = 0; i < treePaths_.size(); ++i)
            if (const ui::TreeNode* tn = tree_->find(static_cast<std::int64_t>(i)))
                if (tn->expanded) open.push_back(treePaths_[i]);
        syncing_ = true;
        tree_->clear();
        treePaths_ = paths;
        std::vector<std::int64_t> parentStack;
        std::vector<int> depthStack;
        for (std::size_t i = 0; i < paths.size(); ++i) {
            const int d = shape[i][0] - '0' == 0 ? 0 : std::atoi(shape[i].c_str());
            while (!depthStack.empty() && depthStack.back() >= d) {
                depthStack.pop_back();
                parentStack.pop_back();
            }
            const std::string label = shape[i].substr(shape[i].find(':') + 1);
            tree_->add(parentStack.empty() ? -1 : parentStack.back(), static_cast<std::int64_t>(i), i == 0 ? "Scene" : label);
            parentStack.push_back(static_cast<std::int64_t>(i));
            depthStack.push_back(d);
            if (i == 0 || std::find(open.begin(), open.end(), paths[i]) != open.end())
                if (ui::TreeNode* tn = tree_->find(static_cast<std::int64_t>(i))) tn->expanded = true;
        }
        tree_->setDirty();
        treeShape_ = shape;
        syncing_ = false;
        seenSelection_ = "\x01";
    }
}

void EditorApp::syncInspector(bool force) {
    scene::Node* n = doc_.editor().selected();
    const std::string path = doc_.editor().selectedPath();
    const bool isRoot = path.empty();
    const bool hasLight = n && n->find<scene::LightComponent>() != nullptr;
    const scene::MeshComponent* mcNow = n ? n->find<scene::MeshComponent>() : nullptr;
    const int meshCount = mcNow ? static_cast<int>(mcNow->meshes.size()) : 0;
    if (force || materialDirty_ || path != inspectedPath_ || hasLight != inspectedLight_ || meshCount != inspectedMeshCount_) {
        materialDirty_ = false;
        if (path != inspectedPath_) materialEntry_ = 0;
        rebuildInspector(isRoot ? nullptr : n, path);
        inspectedPath_ = path;
        inspectedLight_ = hasLight;
        inspectedMeshCount_ = meshCount;
    }
    if (n && !isRoot) refreshInspectorValues(n);
}

void EditorApp::rebuildInspector(scene::Node* n, const std::string& path) {
    ui::PropertyGrid& g = *inspector_;
    g.clear();
    gizmo_.setTarget(n);
    if (!n) return;
    const Vec3 t = n->translation, s = n->scale;
    const Euler e = toEuler(n->rotation);
    const float rot[3] = {e.pitch * kDeg, e.yaw * kDeg, e.roll * kDeg};
    g.beginCategory("Node");
    g.addString("name", "Name", n->name(), nullptr);
    g.setReadOnly("name", true);
    g.beginCategory("Transform");
    const float tp[3] = {t.x, t.y, t.z}, sp[3] = {s.x, s.y, s.z};
    g.addVec3("t", "Position", tp, [this, path](const float* v) {
        const Vec3 nv{v[0], v[1], v[2]};
        commitTransform(path, &nv, nullptr, nullptr);
    });
    g.addVec3("r", "Rotation", rot, [this, path](const float* v) {
        const Quat q = fuhgl::math::fromEuler(v[1] * kRad, v[0] * kRad, v[2] * kRad);
        commitTransform(path, nullptr, &q, nullptr);
    });
    g.addVec3("s", "Scale", sp, [this, path](const float* v) {
        const Vec3 nv{v[0], v[1], v[2]};
        commitTransform(path, nullptr, nullptr, &nv);
    });
    if (auto* lc = n->find<scene::LightComponent>()) {
        g.beginCategory("Light");
        const float col[4] = {lc->light.color.x, lc->light.color.y, lc->light.color.z, 1.f};
        auto edit = [this, path](std::function<void(fuhgl::render::Light&)> fn) {
            scene::Node* node = command::findNodeByPath(doc_.scene(), path);
            auto* c = node ? node->find<scene::LightComponent>() : nullptr;
            if (!c) return;
            const fuhgl::render::Light before = c->light;
            fuhgl::render::Light after = before;
            fn(after);
            std::string err;
            doc_.editor().executeCommand(std::make_unique<command::LambdaCommand>(
                "edit light", [path, after, this](std::string*) {
                    if (auto* nn = command::findNodeByPath(doc_.scene(), path))
                        if (auto* cc = nn->find<scene::LightComponent>()) cc->light = after;
                    return true;
                },
                [path, before, this] {
                    if (auto* nn = command::findNodeByPath(doc_.scene(), path))
                        if (auto* cc = nn->find<scene::LightComponent>()) cc->light = before;
                }), &err);
        };
        g.addColor("lcolor", "Color", col, [edit](const float* v) {
            edit([v0 = v[0], v1 = v[1], v2 = v[2]](fuhgl::render::Light& l) { l.color = {v0, v1, v2}; });
        });
        g.addFloat("lint", "Intensity", lc->light.intensity, [edit](float v) { edit([v](fuhgl::render::Light& l) { l.intensity = v; }); }, 0.f, 10000.f);
        if (lc->light.type != fuhgl::render::LightType::Directional)
            g.addFloat("lrange", "Range", lc->light.range, [edit](float v) { edit([v](fuhgl::render::Light& l) { l.range = v; }); }, 0.f, 10000.f);
    }
    if (auto* mc = n->find<scene::MeshComponent>()) {
        g.beginCategory("Mesh");
        g.addInt("mcount", "Entries", static_cast<int>(mc->meshes.size()), nullptr);
        g.setReadOnly("mcount", true);
        if (!mc->meshes.empty()) {
            materialEntry_ = std::clamp(materialEntry_, 0, static_cast<int>(mc->meshes.size()) - 1);
            const scene::MeshEntry& me = mc->meshes[static_cast<std::size_t>(materialEntry_)];
            g.beginCategory("Material");
            if (mc->meshes.size() > 1)
                g.addInt("m.entry", "Mesh entry", materialEntry_, [this](int v) { setMaterialEntry(v); }, 0,
                         static_cast<int>(mc->meshes.size()) - 1);
            g.addEnum("m.preset", "Preset", materialPresetNames(), 0, [this, path](int v) {
                actionMaterialPreset(path, materialEntry_, v);
            });
            const float col[4] = {me.albedo.x, me.albedo.y, me.albedo.z, 1.f};
            g.addColor("m.albedo", "Color", col, [this, path](const float* v) {
                const float rgb[3] = {v[0], v[1], v[2]};
                actionSetMaterial(path, materialEntry_, rgb, nullptr, nullptr, nullptr, nullptr);
            });
            g.addFloat("m.metal", "Metallic", me.metallic, [this, path](float v) {
                actionSetMaterial(path, materialEntry_, nullptr, &v, nullptr, nullptr, nullptr);
            }, 0.f, 1.f);
            g.addFloat("m.rough", "Roughness", me.roughness, [this, path](float v) {
                actionSetMaterial(path, materialEntry_, nullptr, nullptr, &v, nullptr, nullptr);
            }, 0.f, 1.f);
            g.addFloat("m.ao", "Ambient occlusion", me.ao, [this, path](float v) {
                actionSetMaterial(path, materialEntry_, nullptr, nullptr, nullptr, &v, nullptr);
            }, 0.f, 1.f);
            const float em[3] = {me.emissive.x, me.emissive.y, me.emissive.z};
            g.addVec3("m.emis", "Emissive (glow)", em, [this, path](const float* v) {
                actionSetMaterial(path, materialEntry_, nullptr, nullptr, nullptr, nullptr, v);
            });
            if (me.material == nullptr) { // imported glTF materials keep their own textures
                g.addString("m.tex", "Texture file", me.albedoTexturePath,
                            [this, path](const std::string& v) { actionSetTexture(path, materialEntry_, false, v); });
                g.addString("m.ntex", "Normal map file", me.normalMapPath,
                            [this, path](const std::string& v) { actionSetTexture(path, materialEntry_, true, v); });
            }
        }
    }
}

void EditorApp::setMaterialEntry(int entry) {
    materialEntry_ = std::max(0, entry);
    materialDirty_ = true;     // rebuilt on the next frame: not from inside the row's own handler
    seenSelection_ = "\x01";   // makes syncFromDocument run the inspector sync
}

const std::vector<std::string>& EditorApp::materialPresetNames() {
    static const std::vector<std::string> n = {"Preset...", "Wood", "Stone", "Plastic (red)", "Iron", "Gold", "Rubber", "Glow"};
    return n;
}

bool EditorApp::actionSetMaterial(const std::string& path, int entry, const float* albedo, const float* metallic,
                                  const float* roughness, const float* ao, const float* emissive) {
    scene::Node* n = command::findNodeByPath(doc_.scene(), path);
    scene::MeshComponent* mc = n ? n->find<scene::MeshComponent>() : nullptr;
    if (!mc || entry < 0 || static_cast<std::size_t>(entry) >= mc->meshes.size()) return false;
    const scene::MeshEntry& me = mc->meshes[static_cast<std::size_t>(entry)];
    const Vec3 a = albedo ? Vec3{albedo[0], albedo[1], albedo[2]} : me.albedo;
    const Vec3 em = emissive ? Vec3{emissive[0], emissive[1], emissive[2]} : me.emissive;
    std::string err;
    const bool ok = doc_.editor().executeCommand(
        std::make_unique<command::SetMaterialCommand>(doc_.scene(), n, static_cast<std::size_t>(entry), a,
                                                      metallic ? *metallic : me.metallic, roughness ? *roughness : me.roughness,
                                                      ao ? *ao : me.ao, em, albedo != nullptr, metallic != nullptr,
                                                      roughness != nullptr, ao != nullptr, emissive != nullptr),
        &err);
    if (!ok) logMessage("material edit failed: " + err);
    return ok;
}

bool EditorApp::actionSetTexture(const std::string& path, int entry, bool normalMap, const std::string& file) {
    scene::Node* n = command::findNodeByPath(doc_.scene(), path);
    scene::MeshComponent* mc = n ? n->find<scene::MeshComponent>() : nullptr;
    if (!mc || entry < 0 || static_cast<std::size_t>(entry) >= mc->meshes.size()) {
        logMessage("texture: select a node with a mesh first");
        return false;
    }
    std::string f = file;
    while (!f.empty() && f.back() == ' ') f.pop_back();
    while (!f.empty() && f.front() == ' ') f.erase(f.begin());
    if (f == "none") f.clear();
    std::string err;
    const fuhgl::Texture* tex = nullptr;
    if (!f.empty()) {
        tex = doc_.resolveTexture(f, &err);
        if (!tex) {
            logMessage("texture failed: " + err);
            if (inspector_ && inspector_->has(normalMap ? "m.ntex" : "m.tex")) { // show the value that is really set
                const scene::MeshEntry& me = mc->meshes[static_cast<std::size_t>(entry)];
                inspector_->setString(normalMap ? "m.ntex" : "m.tex", normalMap ? me.normalMapPath : me.albedoTexturePath);
            }
            return false;
        }
    }
    const bool ok = doc_.editor().executeCommand(
        std::make_unique<command::SetTextureCommand>(doc_.scene(), n, static_cast<std::size_t>(entry),
                                                     normalMap ? command::TextureSlot::NormalMap : command::TextureSlot::Albedo, f, tex),
        &err);
    if (!ok) logMessage("texture failed: " + err);
    return ok;
}

bool EditorApp::actionUseSelectedImage(bool normalMap) {
    const int i = assets_ ? assets_->selected.get() : -1;
    const std::string p = assetPath(i);
    std::string lower = p;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const bool isImage = lower.size() > 4 && (lower.rfind(".png") == lower.size() - 4 || lower.rfind(".jpg") == lower.size() - 4 ||
                                              lower.rfind(".jpeg") == lower.size() - 5);
    if (!isImage) {
        logMessage("texture: select a PNG or JPG file in the list first");
        return false;
    }
    return actionSetTexture(doc_.editor().selectedPath(), materialEntry_, normalMap, p);
}

bool EditorApp::actionMaterialPreset(const std::string& path, int entry, int preset) {
    struct P { float rgb[3]; float metal, rough, emis[3]; };
    static const P presets[] = {
        {{0.52f, 0.34f, 0.18f}, 0.f, 0.75f, {0.f, 0.f, 0.f}},    // Wood
        {{0.48f, 0.47f, 0.45f}, 0.f, 0.95f, {0.f, 0.f, 0.f}},    // Stone
        {{0.85f, 0.10f, 0.08f}, 0.f, 0.35f, {0.f, 0.f, 0.f}},    // Plastic (red)
        {{0.56f, 0.57f, 0.58f}, 1.f, 0.40f, {0.f, 0.f, 0.f}},    // Iron
        {{1.00f, 0.77f, 0.34f}, 1.f, 0.25f, {0.f, 0.f, 0.f}},    // Gold
        {{0.08f, 0.08f, 0.08f}, 0.f, 0.90f, {0.f, 0.f, 0.f}},    // Rubber
        {{1.00f, 0.85f, 0.40f}, 0.f, 0.50f, {2.5f, 2.0f, 0.8f}}, // Glow
    };
    if (preset < 1 || preset > static_cast<int>(sizeof presets / sizeof presets[0])) return false;
    const P& p = presets[preset - 1];
    const float ao = 1.f;
    const bool ok = actionSetMaterial(path, entry, p.rgb, &p.metal, &p.rough, &ao, p.emis);
    if (inspector_) inspector_->setEnum("m.preset", 0); // the row is an action: back to "Preset..."
    return ok;
}

void EditorApp::refreshInspectorValues(scene::Node* n) {
    ui::PropertyGrid& g = *inspector_;
    const float tp[3] = {n->translation.x, n->translation.y, n->translation.z};
    const float sp[3] = {n->scale.x, n->scale.y, n->scale.z};
    const Euler e = toEuler(n->rotation);
    const float rot[3] = {e.pitch * kDeg, e.yaw * kDeg, e.roll * kDeg};
    g.setVec3("t", tp);
    g.setVec3("r", rot);
    g.setVec3("s", sp);
    if (auto* mc = n->find<scene::MeshComponent>()) {
        if (!mc->meshes.empty() && g.has("m.albedo")) {
            const scene::MeshEntry& me = mc->meshes[static_cast<std::size_t>(std::clamp(materialEntry_, 0, static_cast<int>(mc->meshes.size()) - 1))];
            const float col[4] = {me.albedo.x, me.albedo.y, me.albedo.z, 1.f};
            const float em[3] = {me.emissive.x, me.emissive.y, me.emissive.z};
            g.setColor("m.albedo", col);
            g.setFloat("m.metal", me.metallic);
            g.setFloat("m.rough", me.roughness);
            g.setFloat("m.ao", me.ao);
            g.setVec3("m.emis", em);
            if (g.has("m.tex")) {
                g.setString("m.tex", me.albedoTexturePath);
                g.setString("m.ntex", me.normalMapPath);
            }
        }
    }
    if (auto* lc = n->find<scene::LightComponent>()) {
        const float col[4] = {lc->light.color.x, lc->light.color.y, lc->light.color.z, 1.f};
        g.setColor("lcolor", col);
        g.setFloat("lint", lc->light.intensity);
        g.setFloat("lrange", lc->light.range);
    }
}

void EditorApp::syncLog() {
    for (const command::LogEntry& le : doc_.editor().commands().log()) {
        if (le.sequence < seenLog_) continue;
        seenLog_ = le.sequence + 1;
        const char* act = le.action == command::LogEntry::Action::Execute ? "do" : (le.action == command::LogEntry::Action::Undo ? "undo" : "redo");
        logMessage(std::string(act) + " " + le.command + (le.ok ? "" : " FAILED: " + le.err));
    }
}

void EditorApp::updateTitle() {
    const std::string t = std::string(doc_.dirty() ? "* " : "") + doc_.projectName() + " - FuhGlGraphics Editor";
    if (t != lastTitle_ && window_) {
        lastTitle_ = t;
        window_->setTitle(t);
    }
}

void EditorApp::syncFromDocument() {
    const std::uint64_t rev = doc_.revision();
    const std::string sel = doc_.editor().selectedPath();
    const bool revChanged = rev != seenRevision_;
    const bool selChanged = sel != seenSelection_;
    if (!revChanged && !selChanged) return;
    seenRevision_ = rev;
    doc_.bindPickData();
    if (doc_.projectPath() != assetsFor_) { assetsFor_ = doc_.projectPath(); browseDir_.clear(); refreshAssets(); }
    syncLog();
    refreshClips();
    syncTree();
    // keep the tree selection in step with the document selection
    syncing_ = true;
    const auto it = std::find(treePaths_.begin(), treePaths_.end(), sel);
    if (it != treePaths_.end()) tree_->select(static_cast<std::int64_t>(it - treePaths_.begin()));
    syncing_ = false;
    syncInspector(false);
    seenSelection_ = sel;
    syncMenus();
    updateTitle();
}

// ------------------------------------------------------------------------------ frame

void EditorApp::frame(float dt) {
    if (pendingClose_) {
        ui::Panel* p = pendingClose_;
        pendingClose_ = nullptr;
        if (p == dialog_) dialog_ = nullptr;
        ui_.remove(*p);
    }
    syncFromDocument();
    doc_.tickAnimation(dt);
    panels_->tick(dt, viewport_->camera.eye());
    catalog_->tick(dt);
    effects_->tick();
    if (animLabel_ && doc_.animationPlaying()) {
        char buf[96];
        std::snprintf(buf, sizeof buf, "%s  %s  t = %.2f s", doc_.animationPaused() ? "paused" : "playing", doc_.animationClip().c_str(), doc_.animationTime());
        animLabel_->text.set(buf);
    }
    profileTimer_ += dt;
    if (profile_ && profileTimer_ >= 0.5f && rightTabs_ && renderer_) {
        profileTimer_ = 0.f;
        profile_->text.set(formatProfile(*renderer_));
    }
    ui_.update(dt);
    ui_.layout();
    if (input_) input_->update();

    viewport_->frameW = width_;
    viewport_->frameH = height_;
    viewport_->pixelScale = ui_.logicalWidth() > 0.f ? static_cast<float>(width_) / ui_.logicalWidth() : 1.f;
    viewport_->applyOrbit();

    scene::Scene& sc = doc_.scene();
    sc.updateWorldTransforms();
    scene::FrameData frame;
    sc.fillFrame(frame, &viewport_->camera, width_, height_, true);
    if (gizmo_.created() && gizmo_.target()) {
        gizmo_.updateForTarget(viewport_->camera);
        gizmo_.appendToFrame(frame, viewport_->camera, width_, height_);
    }
    panels_->appendToFrame(frame, viewport_->camera, width_, height_);
    catalog_->appendToFrame(frame, viewport_->camera, width_, height_);
    frame.effects.applyTo(*renderer_);
    if (frame.weather) renderer_->skyTime += dt; // clouds drift while the scene has a weather node
    renderer_->render(frame.view, &frame.materialIds, &frame.castShadow, nullptr, nullptr, &frame.decals, frame.water,
                      &frame.skins, &frame.subsurface, frame.weather, &frame.simTint); // items added after the scene fill have no tint entry
}

void EditorApp::present() {
    fuhgl::Framebuffer::blitToDefault(renderer_->output(), width_, height_);
}

} // namespace fuhglgraphics::editor
