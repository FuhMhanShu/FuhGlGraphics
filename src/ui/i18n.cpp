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
    // world tab (CSG / world generator / weather / ambient life)
    {"Ambient life", "Umgebungsleben"},
    {"Auto-advance weather", "Wetter automatisch wechseln"},
    {"Bird size", "Vogelgr\xC3\xB6" "\xC3\x9F" "e"},
    {"Birds", "V\xC3\xB6" "gel"},
    {"Body resolution", "K\xC3\xB6" "rper-Aufl\xC3\xB6" "sung"},
    {"Bushes", "B\xC3\xBC" "sche"},
    {"Butterflies", "Schmetterlinge"},
    {"Cities", "St\xC3\xA4" "dte"},
    {"City grid", "Stadtraster"},
    {"Civic buildings", "\xC3\x96" "ffentliche Geb\xC3\xA4" "ude"},
    {"Clock runs", "Uhr l\xC3\xA4" "uft"},
    {"Cloud coverage", "Wolkenbedeckung"},
    {"Cloud density", "Wolkendichte"},
    {"Clutter items", "Streuobjekte"},
    {"Color", "Farbe"},
    {"Creature variants", "Kreatur-Varianten"},
    {"Creatures", "Kreaturen"},
    {"Day length (s)", "Tagesl\xC3\xA4" "nge (s)"},
    {"Day of year", "Tag im Jahr"},
    {"Direction (deg)", "Richtung (Grad)"},
    {"Domain warp", "Domain-Warp"},
    {"Draw distance", "Sichtweite"},
    {"Enabled", "Aktiv"},
    {"Era", "Epoche"},
    {"Erosion droplets", "Erosions-Tropfen"},
    {"Fireflies", "Gl\xC3\xBC" "hw\xC3\xBC" "rmchen"},
    {"Fish", "Fische"},
    {"Fish size", "Fischgr\xC3\xB6" "\xC3\x9F" "e"},
    {"Fog density", "Nebeldichte"},
    {"Grass blades", "Grashalme"},
    {"Gusts (m/s)", "B\xC3\xB6" "en (m/s)"},
    {"Half extents", "Halbe Ausma\xC3\x9F" "e"},
    {"Hamlets", "Weiler"},
    {"Height", "H\xC3\xB6" "he"},
    {"Height exponent", "H\xC3\xB6" "hen-Exponent"},
    {"Height scale", "H\xC3\xB6" "henskalierung"},
    {"Heightmap grid", "H\xC3\xB6" "henkarten-Raster"},
    {"Houses per hamlet", "H\xC3\xA4" "user pro Weiler"},
    {"Houses per village", "H\xC3\xA4" "user pro Dorf"},
    {"Human hair", "Haare bei Menschen"},
    {"Human variants", "Menschen-Varianten"},
    {"Humans", "Menschen"},
    {"Insect size", "Insektengr\xC3\xB6" "\xC3\x9F" "e"},
    {"Lake radius", "Seeradius"},
    {"Latitude (deg)", "Breitengrad (Grad)"},
    {"Leaves, snow, pollen", "Laub, Schnee, Pollen"},
    {"Life zones", "Lebenszonen"},
    {"Major radius", "Gro\xC3\x9F" "er Radius"},
    {"Min spacing", "Mindestabstand"},
    {"Min tree distance", "Mindestabstand B\xC3\xA4" "ume"},
    {"Minor radius", "Kleiner Radius"},
    {"Mode", "Modus"},
    {"Moon phase", "Mondphase"},
    {"Noise scale", "Rauschskala"},
    {"Octaves", "Oktaven"},
    {"Offset", "Versatz"},
    {"Part", "Teil"},
    {"Particle density", "Partikeldichte"},
    {"Particle radius", "Partikelradius"},
    {"Particle size", "Partikelgr\xC3\xB6" "\xC3\x9F" "e"},
    {"Particles follow camera", "Partikel folgen Kamera"},
    {"Place on generate", "Beim Erzeugen platzieren"},
    {"Placement seed", "Platzierungs-Seed"},
    {"Population", "Bev\xC3\xB6" "lkerung"},
    {"Preset", "Vorlage"},
    {"Primitive", "Grundk\xC3\xB6" "rper"},
    {"Rain", "Regen"},
    {"Recipe", "Rezept"},
    {"Resolution", "Aufl\xC3\xB6" "sung"},
    {"Rivers", "Fl\xC3\xBC" "sse"},
    {"Road surface", "Stra\xC3\x9F" "enbelag"},
    {"Rocks", "Felsen"},
    {"Season (0..1)", "Jahreszeit (0..1)"},
    {"Settlements", "Siedlungen"},
    {"Size and density", "Gr\xC3\xB6" "\xC3\x9F" "e und Dichte"},
    {"Sky and time", "Himmel und Zeit"},
    {"Storm / lightning", "Sturm / Blitze"},
    {"Sun visibility", "Sonnensicht"},
    {"Terrace steps", "Terrassenstufen"},
    {"Terrain", "Gel\xC3\xA4" "nde"},
    {"Thermal passes", "Thermische Durchg\xC3\xA4" "nge"},
    {"Time of day (h)", "Tageszeit (h)"},
    {"Trees", "B\xC3\xA4" "ume"},
    {"Type", "Typ"},
    {"UV mapping", "UV-Abbildung"},
    {"Villages", "D\xC3\xB6" "rfer"},
    {"Water", "Wasser"},
    {"Water level", "Wasserstand"},
    {"Weather", "Wetter"},
    {"Wet roads", "Nasse Stra\xC3\x9F" "en"},
    {"Wind direction (deg)", "Windrichtung (Grad)"},
    {"Wind speed (m/s)", "Windgeschwindigkeit (m/s)"},
    {"World", "Welt"},
    {"World size", "Weltgr\xC3\xB6" "\xC3\x9F" "e"},
    {"Generate", "Erzeugen"},
    {"Life", "Leben"},
    {"Add part", "Teil hinzuf\xC3\xBC" "gen"},
    {"Remove part", "Teil entfernen"},
    {"Create", "Erstellen"},
    {"Load", "Laden"},
    {"Update", "\xC3\x9C" "bernehmen"},
    {"New seed", "Neuer Seed"},
    {"Populate", "Bev\xC3\xB6" "lkern"},
    {"Add weather", "Wetter hinzuf\xC3\xBC" "gen"},
    {"Remove weather", "Wetter entfernen"},
    {"Rebuild", "Neu aufbauen"},
    {"Cylinder", "Zylinder"},
    {"Cone", "Kegel"},
    {"CSG shape", "CSG-Form"},
    {"Generate world...", "Welt generieren..."},
    {"Weather...", "Wetter..."},
    {"Load / Update act on the selected node", "Laden / \xC3\x9C" "bernehmen wirken auf den gew\xC3\xA4" "hlten Knoten"},
    {"no weather in the scene - press 'Add weather'", "kein Wetter in der Szene - 'Wetter hinzuf\xC3\xBC" "gen' dr\xC3\xBC" "cken"},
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
