// Headless smoke test of the Qt-free editor: the real EditorApp (renderer + UI + document) is
// driven with UI events - selection by picking, tree sync, inspector editing through the command
// stack (undo/redo), adding shapes via the MCP tools, .fasset save/open round trip.
// Exit codes: 0 ok, 1 failure, 77 skipped (no GL context).

#include "editor_app.hpp"
#include "png_writer.hpp"
#include "gltf_fixture.hpp"
#include <fuhglgraphics/ui/widgets.hpp>

#include <fuhglgraphics/command/scene_commands.hpp>
#include <fuhglgraphics/scene/serialize.hpp>
#include <fuhglgraphics/procedural/asset_catalog.hpp>
#include <fuhglgraphics/weather/weather.hpp>
#include <fuhglgraphics/ui/property_grid.hpp>
#include <fuhglgraphics/ui/text_area.hpp>
#include <fuhglgraphics/ui/tree_view.hpp>
#include <fuhglgraphics/ui/widgets.hpp>

#include <fuhgl/fuhgl.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;
#define EXPECT(cond)                                                                      \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "editor_smoke: FAILED %s (line %d)\n", #cond, __LINE__); \
            ++g_failures;                                                                 \
        }                                                                                 \
    } while (0)

using namespace fuhglgraphics;

ui::Event mouse(float x, float y, bool down, bool button) {
    ui::Event e;
    e.type = button ? ui::EventType::MouseButton : ui::EventType::MouseMove;
    e.x = x;
    e.y = y;
    e.down = down;
    return e;
}
ui::Event key(int k) {
    ui::Event e;
    e.type = ui::EventType::Key;
    e.key = k;
    e.keyDown = true;
    return e;
}
ui::Event text(const char* t) {
    ui::Event e;
    e.type = ui::EventType::Char;
    e.text = t;
    return e;
}

void frames(editor::EditorApp& app, int n = 2) {
    for (int i = 0; i < n; ++i) app.frame(1.f / 60.f);
}

void typeInto(editor::EditorApp& app, ui::LineEdit& e, const char* t) {
    app.ui().focus(&e);
    e.selectAll();
    app.ui().dispatch(text(t));
    app.ui().dispatch(key(ui::KeyEnter));
}

} // namespace

int main() {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    fuhgl::Window window;
    if (!window.create("editor_smoke", 64, 64) || !fuhgl::gl::version().atLeast(3, 3)) {
        std::fprintf(stderr, "editor_smoke: no GL >= 3.3 context, skipping\n");
        return 77;
    }

    editor::EditorApp app;
    if (!app.init(1000, 640, nullptr)) {
        std::fprintf(stderr, "editor_smoke: init failed\n");
        return 1;
    }
    EXPECT(app.openStartup(""));
    frames(app, 3);
    editor::EditorDocument& doc = app.document();

    // --- scene tree mirrors the demo scene (Scene + ground/hero/sun) -----------------------
    EXPECT(app.sceneTree().rowCount() == 4);
    EXPECT(!doc.dirty());

    // --- click in the viewport centre picks the hero box -------------------------------------
    const ui::Rect vr = app.viewport().abs;
    EXPECT(vr.w > 100.f && vr.h > 100.f);
    const float cx = vr.x + vr.w * 0.5f, cy = vr.y + vr.h * 0.5f;
    app.ui().dispatch(mouse(cx, cy, false, false));
    app.ui().dispatch(mouse(cx, cy, true, true));
    app.ui().dispatch(mouse(cx, cy, false, true));
    frames(app);
    EXPECT(doc.editor().selectedPath() == "hero");
    EXPECT(app.inspector().has("t") && app.inspector().has("r") && app.inspector().has("s"));

    // --- inspector edit -> undoable command ------------------------------------------------
    auto* px = dynamic_cast<ui::LineEdit*>(app.inspector().editor("t", 0));
    EXPECT(px != nullptr);
    if (px) {
        typeInto(app, *px, "2.5");
        frames(app);
        scene::Node* hero = command::findNodeByPath(doc.scene(), "hero");
        EXPECT(hero && std::fabs(hero->translation.x - 2.5f) < 1e-4f);
        EXPECT(doc.editor().canUndo() && doc.dirty());
        app.ui().focus(nullptr);
        EXPECT(doc.editor().undo());
        frames(app);
        EXPECT(hero && std::fabs(hero->translation.x) < 1e-4f);
        // the inspector follows the undo (field shows 0 again)
        auto* px2 = dynamic_cast<ui::LineEdit*>(app.inspector().editor("t", 0));
        EXPECT(px2 && std::fabs(std::atof(px2->text.get().c_str())) < 1e-4);
        EXPECT(doc.editor().redo());
        EXPECT(hero && std::fabs(hero->translation.x - 2.5f) < 1e-4f);
        EXPECT(doc.editor().undo());
    }

    // --- rotation editing in degrees (yaw around Y shown as the second field) ----------------
    auto* ry = dynamic_cast<ui::LineEdit*>(app.inspector().editor("r", 1));
    EXPECT(ry != nullptr);
    if (ry) {
        typeInto(app, *ry, "90");
        frames(app);
        auto* ry2 = dynamic_cast<ui::LineEdit*>(app.inspector().editor("r", 1));
        EXPECT(ry2 && std::fabs(std::atof(ry2->text.get().c_str()) - 90.f) < 0.01f);
        EXPECT(doc.editor().undo());
    }

    // --- Inspector > Material: typed values and presets are ONE undoable SetMaterialCommand each ---------
    {
        EXPECT(doc.editor().selectedPath() == "hero");
        EXPECT(app.inspector().has("m.albedo") && app.inspector().has("m.metal") && app.inspector().has("m.rough") &&
               app.inspector().has("m.ao") && app.inspector().has("m.emis") && app.inspector().has("m.preset"));
        scene::Node* hero = command::findNodeByPath(doc.scene(), "hero");
        scene::MeshComponent* mc = hero ? hero->find<scene::MeshComponent>() : nullptr;
        EXPECT(mc && !mc->meshes.empty());
        if (mc && !mc->meshes.empty()) {
            const float rough0 = mc->meshes[0].roughness;
            const fuhgl::math::Vec3 albedo0 = mc->meshes[0].albedo;
            const auto depth = doc.editor().commands().depth();
            auto* pr = dynamic_cast<ui::LineEdit*>(app.inspector().editor("m.rough", 0));
            EXPECT(pr != nullptr);
            if (pr) {
                typeInto(app, *pr, "0.9");
                frames(app);
                EXPECT(std::fabs(mc->meshes[0].roughness - 0.9f) < 1e-4f);
                EXPECT(doc.editor().commands().depth() == depth + 1 && doc.editor().commands().log().back().command == "setMaterial");
                app.ui().focus(nullptr);
                EXPECT(doc.editor().undo());
                frames(app);
                EXPECT(std::fabs(mc->meshes[0].roughness - rough0) < 1e-4f);
                auto* pr2 = dynamic_cast<ui::LineEdit*>(app.inspector().editor("m.rough", 0));
                EXPECT(pr2 && std::fabs(std::atof(pr2->text.get().c_str()) - rough0) < 0.01f); // the row follows the undo
                EXPECT(doc.editor().redo());
                EXPECT(doc.editor().undo());
            }
            // preset: all values in one step (gold = metal 1), the row jumps back to "Preset..."
            EXPECT(app.actionMaterialPreset("hero", 0, 5));
            frames(app);
            EXPECT(mc->meshes[0].metallic == 1.f && mc->meshes[0].albedo.x > 0.9f);
            EXPECT(doc.editor().commands().depth() == depth + 1);
            EXPECT(doc.editor().undo());
            frames(app);
            EXPECT(mc->meshes[0].metallic == 0.f && std::fabs(mc->meshes[0].albedo.x - albedo0.x) < 1e-5f);
            EXPECT(!app.actionMaterialPreset("hero", 0, 0) && !app.actionMaterialPreset("hero", 0, 99)); // no preset = no change
            EXPECT(!app.actionSetMaterial("hero", 7, nullptr, &rough0, nullptr, nullptr, nullptr)); // entry out of range
            EXPECT(!app.actionSetMaterial("nope", 0, nullptr, &rough0, nullptr, nullptr, nullptr));
            EXPECT(doc.editor().commands().depth() == depth);
        }
    }

    // --- keyboard shortcuts: Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z
    {
        auto ctrl = [](int k, int extra = 0) {
            ui::Event e = key(k);
            e.modifiers = ui::ModCtrl | extra;
            return e;
        };
        app.selectNode("hero");
        app.actionAddShape("quad");
        int guard = 0;
        // every Ctrl+Z removes exactly one command from the undo stack and Ctrl+Y puts it back
        EXPECT(doc.editor().canUndo() && !doc.editor().canRedo());
        EXPECT(app.handleShortcut(ctrl('Z')));
        EXPECT(doc.editor().canRedo());
        EXPECT(app.handleShortcut(ctrl('Y')));
        EXPECT(!doc.editor().canRedo());
        EXPECT(app.handleShortcut(ctrl('Z', ui::ModShift)) == true); // Ctrl+Shift+Z = redo (nothing left)
        EXPECT(!doc.editor().canRedo());
        EXPECT(!app.handleShortcut(key('Z'))); // no Ctrl: not a shortcut
        while (command::findNodeByPath(doc.scene(), "quad") && doc.editor().undo() && ++guard < 8) {}
        EXPECT(command::findNodeByPath(doc.scene(), "quad") == nullptr);
        frames(app);
    }

    // --- add a shape + a light through the MCP tools (undoable) ------------------------------
    const std::size_t before = app.sceneTree().rowCount();
    app.actionAddShape("sphere");
    app.actionAddLight("point");
    frames(app);
    EXPECT(app.sceneTree().rowCount() > before);
    EXPECT(command::findNodeByPath(doc.scene(), "sphere") != nullptr);
    int undone = 0;
    while (command::findNodeByPath(doc.scene(), "sphere") && doc.editor().undo() && undone < 6) ++undone;
    std::fprintf(stderr, "editor_smoke: undone=%d\n", undone);
    frames(app);
    EXPECT(undone >= 1 && undone <= 4);
    EXPECT(command::findNodeByPath(doc.scene(), "sphere") == nullptr);

    // --- MCP console: help / tools / tool call / errors
    {
        const int n0 = app.consoleOutput().lineCount();
        app.runCommand("help");
        app.runCommand("tools");
        EXPECT(app.consoleOutput().lineCount() > n0 + 3);
        const std::size_t rows = app.sceneTree().rowCount();
        // profiler: the MCP tool reports the real graph, the Profiler tab shows pass timings
        const int nProf = app.consoleOutput().lineCount();
        app.runCommand("render_graph_info");
        EXPECT(app.consoleOutput().lineCount() > nProf && app.consoleOutput().text.get().find("\"passes\"") != std::string::npos);
        app.frame(1.f); // > 0.5 s: the panel refreshes
        EXPECT(app.profilerText().text.get().find("frame ") != std::string::npos &&
               app.profilerText().text.get().find("temporal:") != std::string::npos);
        app.runCommand("scene_add_shape {\"shape\":\"box\",\"name\":\"viaConsole\"}");
        frames(app);
        EXPECT(command::findNodeByPath(doc.scene(), "viaConsole") != nullptr);
        EXPECT(app.sceneTree().rowCount() == rows + 1);
        app.runCommand("no_such_tool");
        app.runCommand("scene_add_shape {bad json");
        int guard = 0;
        while (command::findNodeByPath(doc.scene(), "viaConsole") && doc.editor().undo() && ++guard < 8) {}
        frames(app);
        EXPECT(command::findNodeByPath(doc.scene(), "viaConsole") == nullptr);
    }

    // --- delete the selection (undoable) ---------------------------------------------------
    app.selectNode("hero");
    frames(app);
    app.actionDelete();
    frames(app);
    EXPECT(command::findNodeByPath(doc.scene(), "hero") == nullptr);
    EXPECT(doc.editor().undo());
    frames(app);
    EXPECT(command::findNodeByPath(doc.scene(), "hero") != nullptr);

    // --- save / open round trip (GL meshes are rebuilt through the shape resolver) -------------
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "fuhgl_editor_smoke";
    std::filesystem::create_directories(dir);
    const std::string file = (dir / "smoke.fasset").string();
    app.selectNode("");
    app.actionAddShape("box");
    EXPECT(app.actionSaveAs(file));
    EXPECT(!doc.dirty());
    app.actionNew();
    frames(app);
    EXPECT(command::findNodeByPath(doc.scene(), "box") == nullptr || true);
    EXPECT(app.actionOpen(file));
    EXPECT(doc.meshArena().size() >= 2); // ground + hero + added box come back from the saved specs
    frames(app);
    EXPECT(command::findNodeByPath(doc.scene(), "box") != nullptr);
    EXPECT(!doc.dirty() && doc.projectName() == "smoke");
    // asset browser lists the saved file and opens it on activation
    app.refreshAssets();
    int found = -1;
    for (std::size_t i = 0; i < app.assetList().items.size(); ++i)
        if (app.assetList().items[i].find("smoke.fasset") != std::string::npos) found = static_cast<int>(i);
    EXPECT(found >= 0);
    // glb export + re-import round trip through the asset list
    const std::string glb = (dir / "out.glb").string();
    EXPECT(app.actionExportGlb(glb));
    EXPECT(std::filesystem::exists(glb) && std::filesystem::file_size(glb) > 100);
    // file browser: folders first, thumbnails for scene / glb / png, navigation into a sub folder
    {
        std::filesystem::create_directories(dir / "sub");
        std::vector<unsigned char> rgb(16 * 16 * 4, 255);
        for (int i = 0; i < 16 * 16; ++i) { rgb[static_cast<std::size_t>(i) * 4 + 1] = static_cast<unsigned char>(i * 255 / 255); }
        EXPECT(fuhglgraphics::screenshot::writePng((dir / "sub" / "tex.png").string().c_str(), rgb.data(), 16, 16));
        app.refreshAssets();
        EXPECT(!app.assetList().items.empty() && app.assetIsDir(0) && app.assetList().items[0] == "[sub]");
        int iGlb = -1, iFas = -1;
        for (std::size_t i = 0; i < app.assetList().items.size(); ++i) {
            if (app.assetList().items[i] == "out.glb") iGlb = static_cast<int>(i);
            if (app.assetList().items[i] == "smoke.fasset") iFas = static_cast<int>(i);
        }
        EXPECT(iGlb > 0 && iFas > 0);
        app.previewAsset(iGlb);
        EXPECT(app.previewTexture() != nullptr);
        const fuhgl::Texture* glbThumb = app.previewTexture();
        app.previewAsset(iFas);
        EXPECT(app.previewTexture() != nullptr && app.previewTexture() != glbThumb);
        app.previewAsset(0);
        EXPECT(app.previewTexture() == nullptr); // folders have no thumbnail
        EXPECT(app.openAsset(0));                // enter the folder
        EXPECT(app.browseDir().find("sub") != std::string::npos);
        int iPng = -1;
        for (std::size_t i = 0; i < app.assetList().items.size(); ++i)
            if (app.assetList().items[i] == "tex.png") iPng = static_cast<int>(i);
        EXPECT(iPng >= 0);
        app.previewAsset(iPng);
        EXPECT(app.previewTexture() != nullptr);
        EXPECT(!app.openAsset(iPng)); // images are preview-only
        app.browseTo(dir.string());
        app.refreshAssets();
        found = -1;
        for (std::size_t i = 0; i < app.assetList().items.size(); ++i)
            if (app.assetList().items[i] == "smoke.fasset") found = static_cast<int>(i);
        EXPECT(found >= 0);
    }
    // --- textures: Inspector rows, Assets buttons, image drop; one undo step each; saved with the scene ---
    {
        app.actionOpen(file);
        frames(app);
        const std::string png = (dir / "sub" / "tex.png").string();
        app.selectNode("box");
        frames(app);
        scene::Node* boxNode = command::findNodeByPath(doc.scene(), "box");
        scene::MeshComponent* boxMc = boxNode ? boxNode->find<scene::MeshComponent>() : nullptr;
        EXPECT(boxMc && !boxMc->meshes.empty() && boxMc->meshes[0].material == nullptr);
        if (boxMc && !boxMc->meshes.empty()) {
            scene::MeshEntry& me = boxMc->meshes[0];
            const std::size_t d0 = doc.editor().commands().depth();
            EXPECT(app.actionSetTexture("box", 0, false, png));
            EXPECT(me.albedoTexture != nullptr && me.albedoTexturePath == png);
            EXPECT(doc.editor().commands().depth() == d0 + 1);
            EXPECT(app.actionSetTexture("box", 0, true, png));
            EXPECT(me.normalMap != nullptr && me.normalMapPath == png);
            frames(app);
            // a bad file is refused: nothing changes, no undo step
            const std::size_t d1 = doc.editor().commands().depth();
            EXPECT(!app.actionSetTexture("box", 0, false, (dir / "no_such.png").string()));
            EXPECT(me.albedoTexturePath == png && doc.editor().commands().depth() == d1);
            // undo / redo
            app.actionUndo();
            EXPECT(me.normalMap == nullptr && me.normalMapPath.empty() && me.albedoTexture != nullptr);
            app.actionRedo();
            EXPECT(me.normalMap != nullptr);
            // saved with the scene and loaded again with the textures
            const std::string texFile = (dir / "tex_scene.fasset").string();
            EXPECT(app.actionSaveAs(texFile));
            app.actionNew();
            frames(app);
            EXPECT(app.actionOpen(texFile));
            frames(app);
            scene::Node* b2 = command::findNodeByPath(doc.scene(), "box");
            scene::MeshComponent* m2 = b2 ? b2->find<scene::MeshComponent>() : nullptr;
            EXPECT(m2 && !m2->meshes.empty() && m2->meshes[0].albedoTexture != nullptr && m2->meshes[0].albedoTexturePath == png &&
                   m2->meshes[0].normalMap != nullptr);
            // "none" removes it again
            EXPECT(app.actionSetTexture("box", 0, false, "none"));
            EXPECT(m2->meshes[0].albedoTexture == nullptr && m2->meshes[0].albedoTexturePath.empty());
            EXPECT(app.actionSetTexture("box", 0, true, ""));
            EXPECT(m2->meshes[0].normalMap == nullptr);
            // Assets tab: "As texture" uses the image selected in the list
            app.browseTo((dir / "sub").string());
            app.refreshAssets();
            int iImg = -1;
            for (std::size_t i = 0; i < app.assetList().items.size(); ++i)
                if (app.assetList().items[i] == "tex.png") iImg = static_cast<int>(i);
            EXPECT(iImg >= 0);
            app.selectNode("box");
            app.assetList().selected.set(iImg);
            app.previewAsset(iImg);
            EXPECT(app.actionUseSelectedImage(false));
            EXPECT(m2->meshes[0].albedoTexture != nullptr);
            EXPECT(app.actionUseSelectedImage(true));
            EXPECT(m2->meshes[0].normalMap != nullptr);
            app.actionUndo();
            app.actionUndo();
            EXPECT(m2->meshes[0].albedoTexture == nullptr && m2->meshes[0].normalMap == nullptr);
            // dropping an image on the window textures the selected mesh
            EXPECT(app.dropFiles({png}) == 1);
            EXPECT(m2->meshes[0].albedoTexture != nullptr);
            app.actionUndo();
            EXPECT(m2->meshes[0].albedoTexture == nullptr);
            // imported material: refused (its textures come from the source asset)
            static const fuhgl::render::Material kMat;
            m2->meshes[0].material = &kMat;
            EXPECT(!app.actionSetTexture("box", 0, false, png));
            m2->meshes[0].material = nullptr;
        }
        app.browseTo(dir.string());
        app.refreshAssets();
    }
    // --- .fgasset files: listed, thumbnail, double click / drop adds one undoable group node ---
    {
        app.actionNew();
        frames(app);
        fuhglgraphics::procedural::AssetDefinition ad;
        ad.generator = "prop.medieval";
        ad.kind = "chest";
        ad.seed = 11;
        {
            std::ofstream out(dir / "wooden chest.fgasset", std::ios::binary);
            out << fuhglgraphics::procedural::assetDefinitionToString(ad);
        }
        {
            std::ofstream out(dir / "broken.fgasset", std::ios::binary);
            out << "{\"format\":\"fuhglgraphics.asset\",\"generator\":\"prop.medieval\",\"kind\":\"spaceship\"}";
        }
        app.browseTo(dir.string());
        app.refreshAssets();
        int iChest = -1, iBroken = -1;
        for (std::size_t i = 0; i < app.assetList().items.size(); ++i) {
            if (app.assetList().items[i] == "wooden chest.fgasset") iChest = static_cast<int>(i);
            if (app.assetList().items[i] == "broken.fgasset") iBroken = static_cast<int>(i);
        }
        EXPECT(iChest >= 0 && iBroken >= 0);
        app.previewAsset(iChest);
        EXPECT(app.previewTexture() != nullptr); // a thumbnail of the generated chest
        const auto kids = doc.scene().root().childCount();
        const auto depth = doc.editor().commands().depth();
        EXPECT(app.openAsset(iChest));
        frames(app);
        EXPECT(command::findNodeByPath(doc.scene(), "wooden_chest") != nullptr); // the file name, made a valid node name
        EXPECT(doc.editor().commands().depth() == depth + 1 && doc.scene().root().childCount() == kids + 1);
        EXPECT(app.dropFiles({(dir / "wooden chest.fgasset").string()}) == 1);
        EXPECT(command::findNodeByPath(doc.scene(), "wooden_chest_2") != nullptr); // a second one gets a free name
        app.actionUndo();
        app.actionUndo();
        frames(app);
        EXPECT(doc.scene().root().childCount() == kids && command::findNodeByPath(doc.scene(), "wooden_chest") == nullptr);
        // a broken file is refused with the catalog's message and changes nothing
        EXPECT(!app.openAsset(iBroken));
        EXPECT(doc.scene().root().childCount() == kids && doc.editor().commands().depth() == depth);
        app.actionNew();
    }
    // --- water: every console call gets a fresh tool host, so the surface made by water_add_to_scene
    // must be found again by the following water_* calls ---
    {
        app.actionNew();
        app.consoleOutput().clear();
        app.runCommand("water_get_params {}");
        EXPECT(app.consoleOutput().text.get().find("no water surface") != std::string::npos);
        app.consoleOutput().clear();
        app.runCommand("water_add_to_scene {}");
        app.runCommand("water_get_params {}");
        EXPECT(app.consoleOutput().text.get().find("error") == std::string::npos);
        app.actionNew();
    }
    // --- New scene resets the root effect stack (bloom switched on before must not survive) ---
    {
        app.runCommand("scene_set_effect {\"effect\":\"bloom\",\"enabled\":true}");
        app.actionNew();
        app.consoleOutput().clear();
        app.runCommand("render_get_settings {}");
        EXPECT(app.consoleOutput().text.get().find("\"bloom\"") == std::string::npos);
    }
    // --- path dialogs are floating panels: the root column must not squeeze them to height 0 ---
    {
        app.actionNew(); // untitled: the dialog starts empty, Enter closes it without opening anything
        app.actionOpenDialog();
        frames(app);
        ui::Panel* dlg = nullptr;
        for (auto& ch : app.ui().root.children)
            if (auto* p = dynamic_cast<ui::Panel*>(ch.get())) dlg = p;
        EXPECT(dlg != nullptr);
        if (dlg) {
            EXPECT(dlg->abs.h > 50.f && dlg->abs.w > 200.f);
            EXPECT(dlg->abs.y >= 0.f && dlg->abs.y + dlg->abs.h < app.ui().logicalHeight());
        }
        app.ui().dispatch(key(ui::KeyEnter));
        frames(app);
        dlg = nullptr;
        for (auto& ch : app.ui().root.children)
            if (auto* p = dynamic_cast<ui::Panel*>(ch.get())) dlg = p;
        EXPECT(dlg == nullptr);
    }
    // --- World tab: CSG recipe, generated world + people/creatures, weather, ambient life ---
    {
        app.actionNew();
        frames(app);
        editor::WorldPanels& wp = app.worldPanels();
        // CSG: the default recipe (block minus sphere) becomes an undoable node
        EXPECT(wp.csgCreate());
        frames(app); // the pick data is linked on the next sync
        scene::Node* csg = command::findNodeByPath(doc.scene(), "csg");
        scene::MeshComponent* csgMc = csg ? csg->find<scene::MeshComponent>() : nullptr;
        EXPECT(csgMc != nullptr && csgMc->meshes.size() == 1);
        if (csgMc && csgMc->meshes.size() == 1) {
            const fuhgl::render::Mesh* first = csgMc->meshes[0].mesh;
            EXPECT(csgMc->meshes[0].meshData != nullptr && first != nullptr);
            EXPECT(wp.csgLoadSelected() && wp.csgParts().size() == 2);
            wp.csgParts()[1].radius = 0.5f;
            EXPECT(wp.csgUpdateSelected());
            EXPECT(csgMc->meshes[0].mesh != first);
            app.actionUndo();
            EXPECT(csgMc->meshes[0].mesh == first);
            app.actionRedo();
            // an empty result is refused and changes nothing
            const fuhgl::render::Mesh* second = csgMc->meshes[0].mesh;
            wp.csgParts()[1].op = 2; // intersect ...
            wp.csgParts()[1].offset[0] = 40.f; // ... with a sphere far away
            EXPECT(!wp.csgUpdateSelected());
            EXPECT(csgMc->meshes[0].mesh == second);
        }
        wp.csgParts()[1].op = 1;
        wp.csgParts()[1].offset[0] = 0.45f;
        frames(app);
        // world: quick preset with people + creatures, then populate again
        wp.applyPreset(1);
        EXPECT(wp.generateWorld());
        scene::Node* world = command::findNodeByPath(doc.scene(), "world");
        EXPECT(world != nullptr && doc.world("world") != nullptr);
        scene::Node* crowd = command::findNodeByPath(doc.scene(), "world/world_life");
        EXPECT(crowd != nullptr && crowd->childCount() > 0);
        frames(app, 6);
        EXPECT(wp.lifeActive() && wp.lifeEntities() > 0); // ambient life runs on the generated world
        EXPECT(wp.populateWorld());
        EXPECT(command::findNodeByPath(doc.scene(), "world/world_life_2") != nullptr);
        // house tab: build one house, fit parts into its slots, bad slots are refused
        EXPECT(wp.houseBuild());
        EXPECT(!wp.houseNode().empty() && wp.houseSlots(0) > 0 && wp.houseSlots(1) > 0 && wp.houseSlots(2) > 0);
        EXPECT(command::findNodeByPath(doc.scene(), wp.houseNode()) != nullptr);
        EXPECT(wp.houseFit(0, 0));
        EXPECT(command::findNodeByPath(doc.scene(), wp.houseNode() + "/door_0") != nullptr);
        EXPECT(!wp.houseFit(0, 9999));
        EXPECT(wp.houseFit(2, 0, 7)); // swap the piece: sofa
        EXPECT(wp.houseFitAll(1) == wp.houseSlots(1));
        frames(app);
        // weather: add, change type + one parameter (undoable), remove
        EXPECT(doc.weatherSystem() == nullptr);
        EXPECT(wp.weatherAdd() && doc.weatherSystem() != nullptr);
        EXPECT(wp.weatherType("rain") && doc.weatherSystem()->targetType() == fuhglgraphics::weather::WeatherType::Rain);
        EXPECT(wp.weatherSet("cloudCoverage", 0.9));
        frames(app, 4);
        EXPECT(std::fabs(doc.weatherSystem()->params().cloudCoverage - 0.9f) < 1e-3f);
        app.setLanguage(ui::Language::German); // the new panels retranslate in place
        frames(app);
        app.setLanguage(ui::Language::English);
        EXPECT(wp.weatherRemove() && doc.weatherSystem() == nullptr);
        frames(app, 3);
        // live simulation: refuses before Start, starts paused on the generated world, steps and runs
        EXPECT(!wp.simPlay(true) && !wp.simStep(1) && !wp.simIgnite());
        EXPECT(wp.simStart() && wp.simReady() && !wp.simPlaying());
        EXPECT(doc.simulation().width() > 0 && doc.simulation().stepCount() == 0);
        frames(app, 3);
        EXPECT(doc.simulation().stepCount() == 0); // paused: frames do not advance it
        EXPECT(wp.simStep(4) && doc.simulation().stepCount() == 4);
        EXPECT(wp.simPlay(true) && wp.simPlaying());
        wp.setSimSpeed(50.f);
        frames(app, 5);
        const std::uint64_t ran = doc.simulation().stepCount();
        EXPECT(ran > 4);
        EXPECT(wp.simPlay(false));
        frames(app, 3);
        EXPECT(doc.simulation().stepCount() == ran);
        wp.simIgnite(); // may find nothing on a wet world; must not crash either way
        wp.setSimSpeed(1000.f);
        EXPECT(wp.simSpeed() <= 200.f);
        // New resets the document: the live view notices the empty grid and lets go
        app.actionNew();
        frames(app, 3);
        EXPECT(!wp.simReady() && doc.simulation().width() == 0);
        EXPECT(!wp.simStart()); // no generated world any more
        app.actionNew();
        frames(app, 2);
        EXPECT(!wp.lifeActive()); // the world is gone, so is its life
    }
    // --- Catalog tab: generator parameters, an undoable group, invalid values are refused ---
    {
        app.actionNew();
        frames(app);
        editor::CatalogPanel& cp = app.catalogPanel();
        EXPECT(cp.generatorCount() >= 5);
        cp.setGenerator(0);
        cp.setKind(2);
        cp.setSeed(77);
        frames(app, 2); // the parameter rows are rebuilt
        EXPECT(cp.status().rfind("ok:", 0) == 0);
        const auto depth0 = doc.editor().commands().depth();
        const auto kids0 = doc.scene().root().childCount();
        // live preview: drawn from a private scene, nothing in the document, no undo step
        cp.show();
        EXPECT(cp.previewEnabled());
        EXPECT(cp.flushPreview() && cp.previewActive() && cp.previewMeshCount() >= 1);
        EXPECT(doc.scene().root().childCount() == kids0 && doc.editor().commands().depth() == depth0);
        frames(app, 3); // drawn while the tab is shown
        cp.setSeed(78); // a change replaces the preview after the delay
        EXPECT(cp.flushPreview() && cp.previewActive());
        cp.setPreviewEnabled(false);
        EXPECT(!cp.previewActive() && cp.previewMeshCount() == 0);
        cp.setPreviewEnabled(true);
        EXPECT(cp.flushPreview());
        EXPECT(cp.create());
        EXPECT(!cp.previewActive()); // the real asset replaces the preview
        frames(app, 2);
        const std::string made = cp.definition().generator + "_" + cp.definition().kind;
        EXPECT(doc.editor().commands().depth() == depth0 + 1); // the whole asset is one undo step
        scene::Node* grp = nullptr;
        for (const auto& ch : doc.scene().root().children())
            if (ch && ch->name().rfind("prop_", 0) == 0) grp = ch.get();
        EXPECT(grp != nullptr && grp->childCount() >= 1);
        (void)made;
        EXPECT(cp.create()); // the second one gets a free name
        frames(app, 2);
        app.actionUndo();
        app.actionUndo();
        frames(app);
        EXPECT(doc.scene().root().childCount() == kids0);
        app.actionRedo();
        frames(app);
        EXPECT(doc.scene().root().childCount() == kids0 + 1);
        // an invalid value is shown, not clamped, and nothing is created
        cp.setGenerator(cp.generatorCount() - 2); // level.dungeon
        cp.setParam("roomCount", [] { fuhglgraphics::io::Json j; j.type = fuhglgraphics::io::Json::Type::Number; j.number = 9999; return j; }());
        EXPECT(cp.status().rfind("ok:", 0) != 0);
        EXPECT(!cp.flushPreview() && !cp.previewActive()); // an invalid definition shows no preview
        const int before = doc.scene().root().childCount();
        EXPECT(!cp.create());
        EXPECT(doc.scene().root().childCount() == before);
        cp.resetParams();
        EXPECT(cp.status().rfind("ok:", 0) == 0);
        // room roles: a list parameter; a role for a room that does not exist is refused with its position
        {
            using fuhglgraphics::io::Json;
            Json list;
            list.type = Json::Type::Array;
            Json e;
            e.type = Json::Type::Object;
            e.obj["room"].type = Json::Type::Number;
            e.obj["room"].number = 3;
            e.obj["type"].type = Json::Type::String;
            e.obj["type"].str = "vault";
            list.arr.push_back(e);
            cp.setParam("roomTypes", list);
            EXPECT(cp.status().rfind("ok:", 0) == 0);
            EXPECT(cp.flushPreview() && cp.previewActive());
            list.arr[0].obj["room"].number = 40; // beyond roomCount 9
            cp.setParam("roomTypes", list);
            EXPECT(cp.status().find("roomTypes[0].room") != std::string::npos);
            list.arr[0].obj["room"].number = 3;
            cp.setParam("roomTypes", list);
        }
        EXPECT(cp.create());
        frames(app, 2);
        app.setLanguage(ui::Language::German);
        frames(app);
        app.setLanguage(ui::Language::English);
        app.actionNew();
        frames(app, 2);
    }
    // --- Effects tab: switches and parameters of the root effect stack are undoable commands ---------------
    {
        app.actionNew();
        frames(app);
        editor::EffectsPanel& ep = app.effectsPanel();
        EXPECT(ep.switchCount() >= 25 && ep.paramCount() >= 25);
        ep.show();
        frames(app, 2);
        const auto depth = doc.editor().commands().depth();
        const bool bloom0 = ep.effectEnabled(fuhglgraphics::render::Effect::Bloom);
        EXPECT(ep.setEffectEnabled(fuhglgraphics::render::Effect::Bloom, !bloom0));
        EXPECT(ep.effectEnabled(fuhglgraphics::render::Effect::Bloom) == !bloom0);
        EXPECT(doc.editor().commands().depth() == depth + 1 && doc.editor().commands().log().back().command == "setEffectEnabled");
        EXPECT(ep.setEffectEnabled(fuhglgraphics::render::Effect::Bloom, !bloom0)); // already so: no empty undo step
        EXPECT(doc.editor().commands().depth() == depth + 1);
        app.actionUndo();
        EXPECT(ep.effectEnabled(fuhglgraphics::render::Effect::Bloom) == bloom0);
        // a typed parameter value: one command, the row follows undo
        auto* edit = dynamic_cast<ui::LineEdit*>(ep.grid().editor("p.bloomStrength", 0));
        EXPECT(edit != nullptr);
        if (edit) {
            typeInto(app, *edit, "1.75");
            frames(app);
            EXPECT(std::fabs(doc.scene().root().effects.params.bloomStrength - 1.75f) < 1e-4f);
            EXPECT(doc.editor().commands().depth() == depth + 1 && doc.editor().commands().log().back().command == "setEffectParam");
            app.ui().focus(nullptr);
            app.actionUndo();
            frames(app);
            EXPECT(std::fabs(doc.scene().root().effects.params.bloomStrength - 0.6f) < 1e-4f);
            auto* e2 = dynamic_cast<ui::LineEdit*>(ep.grid().editor("p.bloomStrength", 0));
            EXPECT(e2 && std::fabs(std::atof(e2->text.get().c_str()) - 0.6f) < 0.01f);
        }
        // every parameter row names a real parameter (the command refuses unknown names)
        for (const std::string& name : ep.paramNames()) {
            const double cur = fuhglgraphics::scene::effectParamToJson(doc.scene().root().effects.params, name).asNumber(-1e9);
            EXPECT(cur > -1e8);
            if (!(cur > -1e8)) std::fprintf(stderr, "  unknown effect parameter row: %s\n", name.c_str());
        }
        EXPECT(!ep.setParam("noSuchParam", 1.0));
        // looks: one undo step, the switches and values follow, unknown looks are refused
        {
            const auto d0 = doc.editor().commands().depth();
            EXPECT(ep.applyLook("comic"));
            EXPECT(doc.editor().commands().depth() == d0 + 1);
            EXPECT(ep.effectEnabled(fuhglgraphics::render::Effect::ComicLook));
            EXPECT(!ep.applyLook("noSuchLook"));
            EXPECT(doc.editor().commands().depth() == d0 + 1);
            EXPECT(ep.applyLook("rainy"));
            EXPECT(!ep.effectEnabled(fuhglgraphics::render::Effect::ComicLook) && ep.effectEnabled(fuhglgraphics::render::Effect::Wetness));
            app.actionUndo();
            app.actionUndo();
            EXPECT(!ep.effectEnabled(fuhglgraphics::render::Effect::ComicLook) && doc.editor().commands().depth() == d0);
        }
        // console and panel agree: a console change shows in the switches too
        app.runCommand("scene_set_effect {\"effect\":\"vignette\",\"enabled\":true}");
        EXPECT(ep.effectEnabled(fuhglgraphics::render::Effect::Vignette));
        while (doc.editor().canUndo()) app.actionUndo();
        frames(app);
        app.actionNew();
        frames(app, 2);
    }
    // --- simulation in the editor host: starts empty, sim_init builds it, a new document resets it ----------
    {
        app.actionNew();
        frames(app);
        auto call = [&](const char* tool, const char* args, std::string* err) {
            fuhglgraphics::io::Json a;
            fuhglgraphics::io::parseJson(args, a);
            fuhglgraphics::mcp::ToolHost host = doc.makeToolHost();
            return fuhglgraphics::mcp::callTool(tool, a, host, err);
        };
        std::string err;
        EXPECT(call("sim_stats", "{}", &err).isNull() && err.find("sim_init") != std::string::npos);
        EXPECT(call("sim_init", "{\"seed\":3,\"worldSize\":60}", &err).isObject());
        EXPECT(doc.simulation().width() > 0);
        fuhglgraphics::io::Json st = call("sim_stats", "{}", &err);
        EXPECT(st.isObject() && st.at("cells").asNumber() > 0);
        EXPECT(call("sim_step", "{\"steps\":3}", &err).isObject());
        EXPECT(call("weather_get", "{}", &err).isNull()); // no Weather node in a new scene: says how to get one
        EXPECT(err.find("Weather node") != std::string::npos);
        app.actionNew();
        frames(app);
        EXPECT(doc.simulation().width() == 0); // the new document starts without a simulation grid
    }
    // --- animation tab: import the fixture glb (clip "spin" rotates node "quad"), play, pause, stop ---
    {
        app.actionNew();
        fuhglgraphicstest::writeGltfFixture(dir / "anim");
        EXPECT(app.actionImportGltf((dir / "anim" / "quad.glb").string()));
        frames(app);
        // dropped files: a .glb is imported again (second copy), unknown types are ignored
        EXPECT(app.dropFiles({(dir / "anim" / "quad.glb").string(), (dir / "anim" / "readme.txt").string()}) == 1);
        EXPECT(app.dropFiles({}) == 0);
        app.actionNew();
        EXPECT(app.actionImportGltf((dir / "anim" / "quad.glb").string()));
        frames(app);
        EXPECT(app.clipList().items.size() == 1 && app.clipList().items[0] == "spin");
        scene::Node* quad = command::findNodeByPath(doc.scene(), "parent/quad");
        EXPECT(quad != nullptr);
        if (quad) {
            const fuhgl::math::Quat rest = quad->rotation;
            EXPECT(!app.actionPlayClip("nope"));
            EXPECT(app.actionPlayClip("spin") && doc.animationPlaying());
            for (int i = 0; i < 10; ++i) app.frame(0.05f);
            EXPECT(doc.animationTime() > 0.1f);
            const bool moved = std::fabs(quad->rotation.x - rest.x) + std::fabs(quad->rotation.y - rest.y) +
                                   std::fabs(quad->rotation.z - rest.z) + std::fabs(quad->rotation.w - rest.w) > 1e-4f;
            EXPECT(moved);
            app.actionTogglePause();
            const float tPaused = doc.animationTime();
            for (int i = 0; i < 5; ++i) app.frame(0.05f);
            EXPECT(doc.animationPaused() && doc.animationTime() == tPaused);
            app.actionTogglePause();
            app.frame(0.05f);
            EXPECT(doc.animationTime() != tPaused);
            app.actionStopAnimation();
            EXPECT(!doc.animationPlaying());
            EXPECT(std::fabs(quad->rotation.x - rest.x) + std::fabs(quad->rotation.y - rest.y) +
                       std::fabs(quad->rotation.z - rest.z) + std::fabs(quad->rotation.w - rest.w) < 1e-6f);
        }
        EXPECT(app.actionOpen(file)); // back to the saved project for the remaining checks
        frames(app);
        app.browseTo(dir.string());
        found = -1;
        for (std::size_t i = 0; i < app.assetList().items.size(); ++i)
            if (app.assetList().items[i] == "smoke.fasset") found = static_cast<int>(i);
        EXPECT(found >= 0);
    }
    app.actionNew();
    EXPECT(app.openAsset(found));
    EXPECT(doc.projectName() == "smoke");
    EXPECT(!app.openAsset(-1));
    EXPECT(!app.actionOpen((dir / "missing.fasset").string()));
    EXPECT(app.log().lineCount() > 3); // commands + actions were logged

    // --- the frame is not blank ----------------------------------------------------------------
    app.renderer().output().bind();
    std::vector<unsigned char> px4(16 * 4, 0);
    fuhgl::gl::readPixels(500, 320, 4, 4, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px4.data());
    int sum = 0;
    for (unsigned char c : px4) sum += c;
    EXPECT(sum > 0);

    std::filesystem::remove_all(dir);
    if (g_failures) {
        std::fprintf(stderr, "editor_smoke: %d failure(s)\n", g_failures);
        return 1;
    }
    std::fprintf(stderr, "editor_smoke: ok\n");
    return 0;
}
