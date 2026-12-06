#include "fuhglgraphics/ui/i18n.hpp"

#include "fuhglgraphics/ui/containers.hpp"
#include "fuhglgraphics/ui/menu.hpp"
#include "fuhglgraphics/ui/widgets.hpp"

#include <cctype>
#include <map>

namespace fuhglgraphics::ui {
namespace {

Language g_language = Language::English;

struct Entry {
    const char* en;
    const char* de;
};

// German letters as UTF-8 (the font draws a/o/u umlauts and sharp s)
const Entry kTable[] = {
    // menus
    {"File", "Datei"},
    {"Edit", "Bearbeiten"},
    {"Add", "Hinzuf\xC3\xBCgen"},
    {"View", "Ansicht"},
    {"New scene", "Neue Szene"},
    {"Open...", "\xC3\x96" "ffnen..."},
    {"Save", "Speichern"},
    {"Save as...", "Speichern unter..."},
    {"Import glTF...", "glTF importieren..."},
    {"Export glTF (.glb)...", "glTF exportieren (.glb)..."},
    {"Quit", "Beenden"},
    {"Undo", "R\xC3\xBC" "ckg\xC3\xA4ngig"},
    {"Redo", "Wiederholen"},
    {"Delete selected", "Auswahl l\xC3\xB6schen"},
    {"Empty node", "Leerer Knoten"},
    {"Box", "Quader"},
    {"Sphere", "Kugel"},
    {"Quad", "Fl\xC3\xA4" "che"},
    {"Directional light", "Richtungslicht"},
    {"Point light", "Punktlicht"},
    {"Spot light", "Spotlicht"},
    {"Gizmo: translate", "Gizmo: Verschieben"},
    {"Gizmo: rotate", "Gizmo: Drehen"},
    {"Gizmo: scale", "Gizmo: Skalieren"},
    {"Focus selected", "Auswahl fokussieren"},
    {"Reset camera", "Kamera zur\xC3\xBC" "cksetzen"},
    // panels / tabs / buttons
    {"Scene", "Szene"},
    {"Inspector", "Inspektor"},
    {"Console", "Konsole"},
    {"Log", "Protokoll"},
    {"Up", "Hoch"},
    {"Refresh", "Aktualisieren"},
    {"Play", "Abspielen"},
    {"Stop", "Stopp"},
    {"ready", "bereit"},
    {"no clips (import a glTF with animations)", "keine Clips (glTF mit Animationen importieren)"},
    {"MCP console - type 'help'", "MCP-Konsole - 'help' eingeben"},
    // dialogs
    {"Import glTF / GLB", "glTF / GLB importieren"},
    {"Open project (.fasset)", "Projekt \xC3\xB6" "ffnen (.fasset)"},
    {"Save project as (.fasset)", "Projekt speichern unter (.fasset)"},
    {"Export glTF binary (.glb)", "glTF bin\xC3\xA4r exportieren (.glb)"},
};

struct Maps {
    std::map<std::string, std::string> enToDe, deToEn;
    Maps() {
        for (const Entry& e : kTable) {
            enToDe[e.en] = e.de;
            deToEn[e.de] = e.en;
        }
    }
};
const Maps& maps() {
    static const Maps m;
    return m;
}

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

void apply(std::string& s) {
    const std::string t = retranslated(s);
    if (t != s) s = t;
}

void walk(Widget& w) {
    if (auto* l = dynamic_cast<Label*>(&w)) {
        const std::string t = retranslated(l->text.get());
        if (t != l->text.get()) l->text.set(t);
    } else if (auto* b = dynamic_cast<Button*>(&w)) {
        const std::string t = retranslated(b->text.get());
        if (t != b->text.get()) b->text.set(t);
    } else if (auto* c = dynamic_cast<Checkbox*>(&w)) {
        apply(c->label);
    } else if (auto* e = dynamic_cast<LineEdit*>(&w)) {
        apply(e->placeholder);
    } else if (auto* m = dynamic_cast<MenuBar*>(&w)) {
        m->mapTexts([](std::string& s) { apply(s); });
    }
    if (auto* p = dynamic_cast<Panel*>(&w)) apply(p->title);
    if (auto* t = dynamic_cast<TabView*>(&w))
        for (std::string& s : t->titles) apply(s);
    if (auto* c = dynamic_cast<Container*>(&w))
        for (auto& ch : c->children) walk(*ch);
}

} // namespace

Language language() { return g_language; }
void setLanguage(Language l) { g_language = l; }

bool parseLanguage(std::string_view code, Language& out) {
    const std::string c = lower(code);
    if (c == "en" || c == "english" || c == "en-us" || c == "en_us") {
        out = Language::English;
        return true;
    }
    if (c == "de" || c == "deutsch" || c == "german" || c == "de-de" || c == "de_de") {
        out = Language::German;
        return true;
    }
    return false;
}

const char* languageCode(Language l) { return l == Language::German ? "de" : "en"; }

std::string tr(const std::string& english) {
    if (g_language == Language::English) return english;
    const auto it = maps().enToDe.find(english);
    return it == maps().enToDe.end() ? english : it->second;
}

std::string retranslated(const std::string& text) {
    const Maps& m = maps();
    const auto de = m.deToEn.find(text);
    const std::string& english = de != m.deToEn.end() ? de->second : text;
    return tr(english);
}

void retranslate(Widget& root) { walk(root); }

int translationCount() { return static_cast<int>(sizeof(kTable) / sizeof(kTable[0])); }

} // namespace fuhglgraphics::ui
