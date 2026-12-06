// Unit tests for ui/i18n.hpp: language switch, tr() + retranslate() over menus, panels, labels,
// buttons and tabs, round trip back to English, German glyph mapping. Pure CPU (no GL).

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/ui/containers.hpp>
#include <fuhglgraphics/ui/font.hpp>
#include <fuhglgraphics/ui/i18n.hpp>
#include <fuhglgraphics/ui/menu.hpp>
#include <fuhglgraphics/ui/ui_root.hpp>
#include <fuhglgraphics/ui/widgets.hpp>

using namespace fuhglgraphics::ui;

void runUiI18nTests() {
    setLanguage(Language::English);
    CHECK(tr("File") == "File");
    CHECK(tr("not in the table") == "not in the table");

    Language l = Language::English;
    CHECK(parseLanguage("DE", l) && l == Language::German);
    CHECK(parseLanguage("english", l) && l == Language::English);
    CHECK(!parseLanguage("fr", l));
    CHECK(std::string(languageCode(Language::German)) == "de");
    CHECK(translationCount() >= 40);

    UiRoot ui; // CPU-only: widgets need no GL until render
    auto& bar = ui.root.add<MenuBar>();
    MenuList& file = bar.addMenu("File");
    file.add("Open...");
    file.add("Quit");
    auto& panel = ui.root.add<Panel>();
    panel.title = "Inspector";
    auto& label = panel.add<Label>();
    label.text.set("Scene");
    auto& btn = panel.add<Button>();
    btn.text.set("Refresh");
    auto& user = panel.add<Label>();
    user.text.set("my_node_42");

    setLanguage(Language::German);
    retranslate(ui.root);
    CHECK(panel.title == "Inspektor");
    CHECK(label.text.get() == "Szene");
    CHECK(btn.text.get() == "Aktualisieren");
    CHECK(user.text.get() == "my_node_42"); // untranslated text stays
    CHECK(file.items[0].text == "\xC3\x96" "ffnen...");
    CHECK(file.items[1].text == "Beenden");
    // the umlaut is a single glyph cell
    CHECK(Font::toGlyphs(file.items[0].text).size() == 9);

    retranslate(ui.root); // idempotent
    CHECK(panel.title == "Inspektor");

    setLanguage(Language::English); // back: German text maps to the English original
    retranslate(ui.root);
    CHECK(panel.title == "Inspector");
    CHECK(label.text.get() == "Scene");
    CHECK(file.items[0].text == "Open...");
    CHECK(retranslated("Beenden") == "Quit");

    // every German string is drawable: no '?' glyph (all letters are ASCII or the seven umlauts)
    setLanguage(Language::German);
    int bad = 0;
    for (const char* en : {"File", "Edit", "Add", "View", "New scene", "Open...", "Save", "Save as...", "Import glTF...",
                           "Export glTF (.glb)...", "Quit", "Undo", "Redo", "Delete selected", "Empty node", "Box",
                           "Sphere", "Quad", "Directional light", "Point light", "Spot light", "Gizmo: translate",
                           "Gizmo: rotate", "Gizmo: scale", "Focus selected", "Reset camera", "Scene", "Inspector",
                           "Console", "Log", "Up", "Refresh", "Play", "Stop", "ready",
                           "no clips (import a glTF with animations)", "MCP console - type 'help'",
                           "Import glTF / GLB", "Open project (.fasset)", "Save project as (.fasset)",
                           "Export glTF binary (.glb)"})
        if (Font::toGlyphs(tr(en)).find('?') != std::string::npos) ++bad;
    CHECK(bad == 0);
    setLanguage(Language::English);
}
