#include "world_panels.hpp"

#include "editor_app.hpp"

#include <fuhglgraphics/command/scene_commands.hpp>
#include <fuhglgraphics/mcp/tool_catalog.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>
#include <fuhglgraphics/scene/component.hpp>
#include <fuhglgraphics/scene/effects.hpp>
#include <fuhglgraphics/scene/node.hpp>
#include <fuhglgraphics/scene/solid_shapes.hpp>
#include <fuhglgraphics/ui/containers.hpp>
#include <fuhglgraphics/ui/i18n.hpp>
#include <fuhglgraphics/ui/property_grid.hpp>
#include <fuhglgraphics/ui/widgets.hpp>
#include <fuhglgraphics/weather/weather.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

namespace fuhglgraphics::editor {

namespace {

constexpr float kDeg = 57.29577951308232f;
constexpr float kRad = 0.017453292519943295f;

io::Json jNum(double v) {
    io::Json j;
    j.type = io::Json::Type::Number;
    j.number = v;
    return j;
}
io::Json jStr(const std::string& s) {
    io::Json j;
    j.type = io::Json::Type::String;
    j.str = s;
    return j;
}
io::Json jBool(bool b) {
    io::Json j;
    j.type = io::Json::Type::Bool;
    j.boolean = b;
    return j;
}
io::Json jVec3(const float v[3]) {
    io::Json j;
    j.type = io::Json::Type::Array;
    for (int i = 0; i < 3; ++i) j.arr.push_back(jNum(v[i]));
    return j;
}
io::Json jObj() {
    io::Json j;
    j.type = io::Json::Type::Object;
    return j;
}

void readVec3(const io::Json& j, float out[3]) {
    if (!j.isArray() || j.arr.size() < 3) return;
    for (int i = 0; i < 3; ++i) out[i] = static_cast<float>(j.arr[static_cast<std::size_t>(i)].asNumber(out[i]));
}

int indexOf(const std::vector<std::string>& v, const std::string& s, int def = 0) {
    for (std::size_t i = 0; i < v.size(); ++i)
        if (v[i] == s) return static_cast<int>(i);
    return def;
}

/// Primitive spec name -> UI index (cube is the alias of box).
const std::vector<std::string> kPrims = {"box", "sphere", "cylinder", "cone", "torus"};
const std::vector<std::string> kOps = {"union", "subtract", "intersect"};
const std::vector<std::string> kUvs = {"planarXZ", "planarXY", "planarYZ", "spherical", "cylindrical"};
const std::vector<std::string> kModes = {"landscape", "city", "world"};
const std::vector<std::string> kEras = {"modern", "medieval", "antique"};
const std::vector<std::string> kRoads = {"auto", "asphalt", "cobble", "paving", "dirt"};
const std::vector<std::string> kWeatherTypes = {"clear", "partly_cloudy", "overcast", "rain", "thunderstorm"};
const std::vector<std::string> kPresets = {"Defaults", "Quick test", "Medieval village", "Antique region", "Wilderness"};

} // namespace

/// All panel state that is not stored in the document (world generator + population + life knobs).
struct WorldPanels::Settings {
    // world
    int mode = 0, era = 0, roadSurface = 0;
    int seed = 1;
    float worldSize = 200.f;
    int terrainGrid = 129;
    float terrainHeight = 18.f;
    int octaves = 6;
    float noiseScale = 0.045f, warpStrength = 0.f, heightExponent = 0.8f;
    int terraceSteps = 0, erosionDroplets = 4000, thermalPasses = 4, riverCount = 10;
    float waterLevel = 0.f, lakeRadius = 0.f;
    int settlementCount = 3, housesPerSettlement = 7, cityGrid = 6, cityCount = 1, villageCount = 3, housesPerVillage = 14;
    bool civicBuildings = true, wetRoads = false, lifeZones = true;
    int treeCount = 120, bushCount = 160, rockCount = 40, clutterCount = 1200, grassBlades = 4000;
    float treeMinDist = 6.f, season = 0.f;
    float windSpeed = 3.f, windGust = 1.5f, windDirDeg = 0.f;
    // population
    int humans = 12, creatures = 24, humanVariants = 3, creatureVariants = 2, spawnResolution = 48, spawnSeed = 0;
    bool spawnHair = true, populateOnGenerate = true;
    float minSpacing = 2.f;
    // csg
    float csgColor[4] = {0.78f, 0.80f, 0.86f, 1.f};
    int csgResolution = 48, csgUv = 0;
    std::string csgName = "csg";
    // house
    int houseSeed = 4, houseFloors = 2, houseStyle = 1, houseFacade = 0;
    float houseWidth = 8.f, houseDepth = 7.f, houseWealth = 0.5f;
    bool fitDoors = true, fitWindows = true, furnish = true;
    // weather
    bool clockRuns = false, autoAdvance = false;
    // ambient life
    bool lifeOn = true;
    procedural::AmbientLifeParams life;

    Settings() {
        procedural::WorldGenParams d;
        cityGrid = d.cityGrid;
        windSpeed = d.wind.baseSpeed;
        windGust = d.wind.gustAmp;
        lifeZones = d.lifeZones;
        wetRoads = d.wetRoads;
        civicBuildings = d.civicBuildings;
        settlementCount = d.settlementCount;
        housesPerSettlement = d.housesPerSettlement;
        cityCount = d.cityCount;
        villageCount = d.villageCount;
        housesPerVillage = d.housesPerVillage;
        clutterCount = d.clutterCount;
    }
};

const std::vector<std::string>& WorldPanels::primitiveNames() { return kPrims; }
const std::vector<std::string>& WorldPanels::opNames() { return kOps; }
const std::vector<std::string>& WorldPanels::presetNames() { return kPresets; }

WorldPanels::WorldPanels(EditorApp& app) : app_(app), s_(std::make_unique<Settings>()) {
    // a small default recipe: a block with a spherical bite and a drilled hole
    CsgPart base;
    base.primitive = 0;
    CsgPart bite;
    bite.primitive = 1;
    bite.op = 1;
    bite.radius = 0.85f;
    bite.offset[0] = 0.45f;
    bite.offset[1] = 0.45f;
    bite.offset[2] = 0.45f;
    csgParts_ = {base, bite};
}

WorldPanels::~WorldPanels() = default;

void WorldPanels::say(const std::string& s) { app_.logMessage(s); }

// ------------------------------------------------------------------------------ UI building

namespace {

ui::Container& makePage(ui::TabView& tabs, const std::string& title) {
    auto& page = tabs.addPage<ui::Container>(title);
    page.padding = 2.f;
    page.setLayout(std::make_unique<ui::VBoxLayout>());
    return page;
}

ui::Container& makeBar(ui::Container& page) {
    auto& bar = page.add<ui::Container>();
    bar.sizeHint.prefH = 22.f;
    bar.setLayout(std::make_unique<ui::HBoxLayout>());
    return bar;
}

ui::Button& addButton(ui::Container& bar, const std::string& text, std::function<void()> fn) {
    auto& b = bar.add<ui::Button>();
    b.text.set(text);
    b.clicked.connect(std::move(fn));
    return b;
}

} // namespace

int WorldPanels::build(ui::TabView& outer) {
    outer_ = &outer;
    auto& page = outer.addPage<ui::Container>("World");
    outerIndex_ = outer.pageCount() - 1;
    page.padding = 0.f;
    page.setLayout(std::make_unique<ui::VBoxLayout>());
    inner_ = &page.add<ui::TabView>();
    inner_->sizeHint.stretch = 1.f;
    inner_->background = outer.background;
    inner_->tabPadding = 8.f;
    buildCsgPage(makePage(*inner_, "CSG"));
    buildWorldPage(makePage(*inner_, "Generate"));
    buildWeatherPage(makePage(*inner_, "Weather"));
    buildLifePage(makePage(*inner_, "Life"));
    buildSimPage(makePage(*inner_, "Simulation"));
    buildHousePage(makePage(*inner_, "House"));
    return outerIndex_;
}

void WorldPanels::showTab(int inner) {
    if (!outer_ || !inner_) return;
    outer_->current.set(outerIndex_);
    inner_->current.set(std::clamp(inner, 0, inner_->pageCount() - 1));
}

// --- CSG page ---

void WorldPanels::buildCsgPage(ui::Container& page) {
    csgGrid_ = &page.add<ui::PropertyGrid>();
    csgGrid_->labelWidth = 178.f;
    csgGrid_->sizeHint.stretch = 1.f;
    csgInfo_ = &page.add<ui::Label>();
    csgInfo_->sizeHint.prefH = 18.f;
    csgInfo_->text.set("Load / Update act on the selected node");
    auto& bar1 = makeBar(page);
    addButton(bar1, "Add part", [this] { csgAddPart(); });
    addButton(bar1, "Remove part", [this] { csgRemovePart(); });
    auto& bar2 = makeBar(page);
    addButton(bar2, "Create", [this] { csgCreate(); });
    addButton(bar2, "Load", [this] { csgLoadSelected(); });
    addButton(bar2, "Update", [this] { csgUpdateSelected(); });
    rebuildCsgGrid();
}

void WorldPanels::rebuildCsgGrid() {
    ui::PropertyGrid& g = *csgGrid_;
    g.clear();
    csgCur_ = std::clamp(csgCur_, 0, static_cast<int>(csgParts_.size()) - 1);
    g.beginCategory("Recipe");
    g.addString("csg.name", "Name", s_->csgName, [this](const std::string& v) { s_->csgName = v.empty() ? "csg" : v; });
    g.addColor("csg.color", "Color", s_->csgColor, [this](const float c[4]) { std::copy(c, c + 4, s_->csgColor); });
    g.addInt("csg.res", "Resolution", s_->csgResolution, [this](int v) { s_->csgResolution = std::clamp(v, 8, 96); }, 8, 96);
    g.addEnum("csg.uv", "UV mapping", kUvs, s_->csgUv, [this](int v) { s_->csgUv = v; });
    std::vector<std::string> names;
    for (std::size_t i = 0; i < csgParts_.size(); ++i)
        names.push_back(std::to_string(i + 1) + ": " + kPrims[static_cast<std::size_t>(csgParts_[i].primitive)] +
                        (i == 0 ? "" : " (" + kOps[static_cast<std::size_t>(csgParts_[i].op)] + ")"));
    g.beginCategory("Part");
    g.addEnum("csg.cur", "Part", names, csgCur_, [this](int v) {
        csgCur_ = v;
        csgDirty_ = true;
    });
    CsgPart& p = csgParts_[static_cast<std::size_t>(csgCur_)];
    g.addEnum("csg.prim", "Primitive", kPrims, p.primitive, [this](int v) {
        csgParts_[static_cast<std::size_t>(csgCur_)].primitive = v;
        csgDirty_ = true;
    });
    if (csgCur_ > 0)
        g.addEnum("csg.op", "Operation", kOps, p.op, [this](int v) {
            csgParts_[static_cast<std::size_t>(csgCur_)].op = v;
            csgDirty_ = true;
        });
    const auto cur = [this]() -> CsgPart& { return csgParts_[static_cast<std::size_t>(csgCur_)]; };
    switch (p.primitive) {
        case 0: g.addVec3("csg.half", "Half extents", p.half, [cur](const float v[3]) { std::copy(v, v + 3, cur().half); }); break;
        case 1: g.addFloat("csg.radius", "Radius", p.radius, [cur](float v) { cur().radius = v; }, 0.01f, 100.f); break;
        case 2:
        case 3:
            g.addFloat("csg.radius", "Radius", p.radius, [cur](float v) { cur().radius = v; }, 0.01f, 100.f);
            g.addFloat("csg.height", "Height", p.height, [cur](float v) { cur().height = v; }, 0.01f, 100.f);
            break;
        default:
            g.addFloat("csg.major", "Major radius", p.major, [cur](float v) { cur().major = v; }, 0.01f, 100.f);
            g.addFloat("csg.minor", "Minor radius", p.minor, [cur](float v) { cur().minor = v; }, 0.005f, 50.f);
            break;
    }
    g.addVec3("csg.offset", "Offset", p.offset, [cur](const float v[3]) { std::copy(v, v + 3, cur().offset); });
}

void WorldPanels::csgAddPart() {
    if (static_cast<int>(csgParts_.size()) >= scene::kMaxCsgParts) {
        say("csg: at most " + std::to_string(scene::kMaxCsgParts) + " parts");
        return;
    }
    CsgPart p;
    p.op = 1; // subtract is the common second step
    csgParts_.push_back(p);
    csgCur_ = static_cast<int>(csgParts_.size()) - 1;
    csgDirty_ = true;
}

void WorldPanels::csgRemovePart() {
    if (csgParts_.size() <= 1) {
        say("csg: the recipe needs at least one part");
        return;
    }
    csgParts_.erase(csgParts_.begin() + csgCur_);
    csgCur_ = std::max(0, csgCur_ - 1);
    csgDirty_ = true;
}

io::Json WorldPanels::csgSpec() const {
    io::Json spec = jObj();
    spec.obj["shape"] = jStr("csg");
    const float rgb[3] = {s_->csgColor[0], s_->csgColor[1], s_->csgColor[2]};
    spec.obj["color"] = jVec3(rgb);
    spec.obj["resolution"] = jNum(s_->csgResolution);
    spec.obj["uv"] = jStr(kUvs[static_cast<std::size_t>(s_->csgUv)]);
    io::Json parts;
    parts.type = io::Json::Type::Array;
    for (std::size_t i = 0; i < csgParts_.size(); ++i) {
        const CsgPart& p = csgParts_[i];
        io::Json o = jObj();
        o.obj["primitive"] = jStr(kPrims[static_cast<std::size_t>(p.primitive)]);
        switch (p.primitive) {
            case 0: o.obj["halfExtents"] = jVec3(p.half); break;
            case 1: o.obj["radius"] = jNum(p.radius); break;
            case 2:
            case 3:
                o.obj["radius"] = jNum(p.radius);
                o.obj["height"] = jNum(p.height);
                break;
            default:
                o.obj["majorRadius"] = jNum(p.major);
                o.obj["minorRadius"] = jNum(p.minor);
                break;
        }
        o.obj["offset"] = jVec3(p.offset);
        if (i > 0) o.obj["op"] = jStr(kOps[static_cast<std::size_t>(p.op)]);
        parts.arr.push_back(std::move(o));
    }
    spec.obj["parts"] = std::move(parts);
    return spec;
}

bool WorldPanels::csgCreate() {
    io::Json args = csgSpec();
    args.obj["name"] = jStr(uniqueNodeName(s_->csgName));
    const float t[3] = {0.f, 1.2f, 0.f};
    args.obj["translation"] = jVec3(t);
    mcp::ToolHost host = app_.document().makeToolHost();
    std::string err;
    const io::Json r = mcp::callTool("scene_add_shape", args, host, &err);
    if (!err.empty() || r.isNull()) {
        say("csg: " + (err.empty() ? std::string("failed") : err));
        if (csgInfo_) csgInfo_->text.set(err);
        return false;
    }
    const std::string name = args.at("name").asString();
    if (csgInfo_) csgInfo_->text.set("created " + name);
    say("csg: created " + name);
    app_.selectNode(name);
    return true;
}

bool WorldPanels::csgLoadSelected() {
    EditorDocument& doc = app_.document();
    scene::Node* n = command::findNodeByPath(doc.scene(), doc.editor().selectedPath());
    scene::MeshComponent* mc = n ? n->find<scene::MeshComponent>() : nullptr;
    const io::Json* spec = (mc && !mc->meshes.empty()) ? doc.meshSpec(mc->meshes[0].mesh) : nullptr;
    const std::string shape = spec ? spec->at("shape").asString() : std::string();
    if (!spec || !scene::isSolidShape(shape)) {
        say("csg: select a node made from a csg / cylinder / cone / torus shape");
        if (csgInfo_) csgInfo_->text.set("no solid shape selected");
        return false;
    }
    std::vector<CsgPart> parts;
    const auto readPart = [](const io::Json& o, const std::string& prim) {
        CsgPart p;
        p.primitive = indexOf(kPrims, prim == "cube" ? "box" : prim);
        readVec3(o.at("halfExtents"), p.half);
        p.radius = static_cast<float>(o.at("radius").asNumber(p.radius));
        p.height = static_cast<float>(o.at("height").asNumber(p.height));
        p.major = static_cast<float>(o.at("majorRadius").asNumber(p.major));
        p.minor = static_cast<float>(o.at("minorRadius").asNumber(p.minor));
        readVec3(o.at("offset"), p.offset);
        p.op = indexOf(kOps, o.at("op").asString("union"));
        return p;
    };
    if (shape == "csg") {
        for (const io::Json& o : spec->at("parts").arr) parts.push_back(readPart(o, o.at("primitive").asString("box")));
    } else {
        parts.push_back(readPart(*spec, shape));
    }
    if (parts.empty()) return false;
    csgParts_ = std::move(parts);
    csgParts_[0].op = 0;
    csgCur_ = 0;
    s_->csgResolution = spec->at("resolution").asInt(shape == "csg" ? 48 : 32);
    s_->csgUv = indexOf(kUvs, spec->at("uv").asString("planarXZ"));
    if (spec->at("color").isArray()) {
        float c[3] = {s_->csgColor[0], s_->csgColor[1], s_->csgColor[2]};
        readVec3(spec->at("color"), c);
        std::copy(c, c + 3, s_->csgColor);
    }
    csgDirty_ = true;
    if (csgInfo_) csgInfo_->text.set("loaded " + n->name());
    say("csg: loaded recipe of " + n->name());
    return true;
}

bool WorldPanels::csgUpdateSelected() {
    EditorDocument& doc = app_.document();
    const std::string path = doc.editor().selectedPath();
    std::string err;
    if (path.empty() || !doc.replaceShape(path, csgSpec(), &err)) {
        const std::string msg = err.empty() ? std::string("select a node with a mesh first") : err;
        say("csg: " + msg);
        if (csgInfo_) csgInfo_->text.set(msg);
        return false;
    }
    if (csgInfo_) csgInfo_->text.set("updated " + path);
    say("csg: updated " + path);
    return true;
}

// --- generate page ---

void WorldPanels::buildWorldPage(ui::Container& page) {
    worldGrid_ = &page.add<ui::PropertyGrid>();
    worldGrid_->labelWidth = 178.f;
    worldGrid_->sizeHint.stretch = 1.f;
    worldInfo_ = &page.add<ui::Label>();
    worldInfo_->sizeHint.prefH = 18.f;
    auto& bar = makeBar(page);
    addButton(bar, "Generate", [this] { generateWorld(); });
    addButton(bar, "New seed", [this] { randomSeed(); });
    addButton(bar, "Populate", [this] { populateWorld(); });
    rebuildWorldGrid();
}

void WorldPanels::rebuildWorldGrid() {
    ui::PropertyGrid& g = *worldGrid_;
    Settings& s = *s_;
    g.clear();
    g.beginCategory("World");
    g.addEnum("w.preset", "Preset", kPresets, 0, [this](int v) {
        applyPreset(v);
        worldDirty_ = true;
    });
    g.addEnum("w.mode", "Mode", kModes, s.mode, [&s](int v) { s.mode = v; });
    g.addInt("w.seed", "Seed", s.seed, [&s](int v) { s.seed = v; }, 0, 2147483647);
    g.addEnum("w.era", "Era", kEras, s.era, [&s](int v) { s.era = v; });
    g.addFloat("w.size", "World size", s.worldSize, [&s](float v) { s.worldSize = v; }, 40.f, 2000.f);
    g.beginCategory("Terrain", false);
    g.addInt("w.grid", "Heightmap grid", s.terrainGrid, [&s](int v) { s.terrainGrid = v; }, 17, 513);
    g.addFloat("w.height", "Height scale", s.terrainHeight, [&s](float v) { s.terrainHeight = v; }, 1.f, 200.f);
    g.addInt("w.octaves", "Octaves", s.octaves, [&s](int v) { s.octaves = v; }, 1, 10);
    g.addFloat("w.noise", "Noise scale", s.noiseScale, [&s](float v) { s.noiseScale = v; }, 0.005f, 0.3f);
    g.addFloat("w.warp", "Domain warp", s.warpStrength, [&s](float v) { s.warpStrength = v; }, 0.f, 20.f);
    g.addFloat("w.exp", "Height exponent", s.heightExponent, [&s](float v) { s.heightExponent = v; }, 0.3f, 2.5f);
    g.addInt("w.terrace", "Terrace steps", s.terraceSteps, [&s](int v) { s.terraceSteps = v; }, 0, 16);
    g.addInt("w.erosion", "Erosion droplets", s.erosionDroplets, [&s](int v) { s.erosionDroplets = v; }, 0, 200000);
    g.addInt("w.thermal", "Thermal passes", s.thermalPasses, [&s](int v) { s.thermalPasses = v; }, 0, 40);
    g.beginCategory("Water", false);
    g.addFloat("w.water", "Water level", s.waterLevel, [&s](float v) { s.waterLevel = v; }, 0.f, 0.9f);
    g.addFloat("w.lake", "Lake radius", s.lakeRadius, [&s](float v) { s.lakeRadius = v; }, 0.f, 1000.f);
    g.addInt("w.rivers", "Rivers", s.riverCount, [&s](int v) { s.riverCount = v; }, 0, 40);
    g.beginCategory("Settlements", false);
    g.addInt("w.hamlets", "Hamlets", s.settlementCount, [&s](int v) { s.settlementCount = v; }, 0, 20);
    g.addInt("w.hamletHouses", "Houses per hamlet", s.housesPerSettlement, [&s](int v) { s.housesPerSettlement = v; }, 1, 60);
    g.addInt("w.cities", "Cities", s.cityCount, [&s](int v) { s.cityCount = v; }, 0, 6);
    g.addInt("w.cityGrid", "City grid", s.cityGrid, [&s](int v) { s.cityGrid = v; }, 3, 16);
    g.addInt("w.villages", "Villages", s.villageCount, [&s](int v) { s.villageCount = v; }, 0, 12);
    g.addInt("w.villageHouses", "Houses per village", s.housesPerVillage, [&s](int v) { s.housesPerVillage = v; }, 1, 80);
    g.addBool("w.civic", "Civic buildings", s.civicBuildings, [&s](bool v) { s.civicBuildings = v; });
    g.addEnum("w.road", "Road surface", kRoads, s.roadSurface, [&s](int v) { s.roadSurface = v; });
    g.addBool("w.wet", "Wet roads", s.wetRoads, [&s](bool v) { s.wetRoads = v; });
    g.beginCategory("Vegetation", false);
    g.addInt("w.trees", "Trees", s.treeCount, [&s](int v) { s.treeCount = v; }, 0, 2000);
    g.addInt("w.bushes", "Bushes", s.bushCount, [&s](int v) { s.bushCount = v; }, 0, 2000);
    g.addInt("w.rocks", "Rocks", s.rockCount, [&s](int v) { s.rockCount = v; }, 0, 1000);
    g.addFloat("w.treeDist", "Min tree distance", s.treeMinDist, [&s](float v) { s.treeMinDist = v; }, 2.f, 40.f);
    g.addFloat("w.season", "Season (0..1)", s.season, [&s](float v) { s.season = v; }, 0.f, 1.f);
    g.addInt("w.clutter", "Clutter items", s.clutterCount, [&s](int v) { s.clutterCount = v; }, 0, 5000);
    g.addInt("w.grass", "Grass blades", s.grassBlades, [&s](int v) { s.grassBlades = v; }, 0, 20000);
    g.addBool("w.lifeZones", "Life zones", s.lifeZones, [&s](bool v) { s.lifeZones = v; });
    g.beginCategory("Wind", false);
    g.addFloat("w.wind", "Wind speed (m/s)", s.windSpeed, [&s](float v) { s.windSpeed = v; }, 0.f, 40.f);
    g.addFloat("w.gust", "Gusts (m/s)", s.windGust, [&s](float v) { s.windGust = v; }, 0.f, 30.f);
    g.addFloat("w.windDir", "Direction (deg)", s.windDirDeg, [&s](float v) { s.windDirDeg = v; }, 0.f, 360.f);
    g.beginCategory("Population");
    g.addBool("p.onGen", "Place on generate", s.populateOnGenerate, [&s](bool v) { s.populateOnGenerate = v; });
    g.addInt("p.humans", "Humans", s.humans, [&s](int v) { s.humans = v; }, 0, 400);
    g.addInt("p.creatures", "Creatures", s.creatures, [&s](int v) { s.creatures = v; }, 0, 800);
    g.addInt("p.hv", "Human variants", s.humanVariants, [&s](int v) { s.humanVariants = v; }, 1, 12);
    g.addInt("p.cv", "Creature variants", s.creatureVariants, [&s](int v) { s.creatureVariants = v; }, 1, 6);
    g.addInt("p.res", "Body resolution", s.spawnResolution, [&s](int v) { s.spawnResolution = v; }, 16, 96);
    g.addBool("p.hair", "Human hair", s.spawnHair, [&s](bool v) { s.spawnHair = v; });
    g.addFloat("p.spacing", "Min spacing", s.minSpacing, [&s](float v) { s.minSpacing = v; }, 0.5f, 20.f);
    g.addInt("p.seed", "Placement seed", s.spawnSeed, [&s](int v) { s.spawnSeed = v; }, 0, 2147483647);
}

void WorldPanels::applyPreset(int index) {
    const int seed = s_->seed;
    const int humans = s_->humans, creatures = s_->creatures;
    *s_ = Settings();
    s_->seed = seed;
    s_->humans = humans;
    s_->creatures = creatures;
    Settings& s = *s_;
    switch (index) {
        case 1: // quick test: small and fast
            s.worldSize = 120.f;
            s.terrainGrid = 65;
            s.erosionDroplets = 800;
            s.treeCount = 40;
            s.bushCount = 40;
            s.rockCount = 10;
            s.clutterCount = 200;
            s.settlementCount = 1;
            s.housesPerSettlement = 5;
            s.humans = 6;
            s.creatures = 10;
            s.spawnResolution = 32;
            break;
        case 2: // medieval village
            s.mode = 0;
            s.era = 1;
            s.roadSurface = 2;
            s.settlementCount = 3;
            s.housesPerSettlement = 9;
            s.waterLevel = 0.2f;
            s.season = 0.4f;
            s.windSpeed = 4.f;
            break;
        case 3: // antique region
            s.mode = 2;
            s.era = 2;
            s.worldSize = 260.f;
            s.cityCount = 1;
            s.villageCount = 2;
            s.housesPerVillage = 10;
            s.waterLevel = 0.18f;
            break;
        case 4: // wilderness
            s.settlementCount = 0;
            s.treeCount = 300;
            s.bushCount = 300;
            s.rockCount = 120;
            s.riverCount = 14;
            s.humans = 0;
            s.creatures = 40;
            s.windSpeed = 6.f;
            break;
        default: break;
    }
}

void WorldPanels::randomSeed() {
    std::random_device rd;
    s_->seed = static_cast<int>(rd() % 1000000u) + 1;
    worldDirty_ = true;
    say("world: seed " + std::to_string(s_->seed));
}

std::string WorldPanels::uniqueNodeName(const std::string& base) const {
    scene::Scene& sc = app_.document().scene();
    if (!command::findNodeByPath(sc, base)) return base;
    for (int i = 2; i < 10000; ++i) {
        const std::string n = base + "_" + std::to_string(i);
        if (!command::findNodeByPath(sc, n)) return n;
    }
    return base;
}

io::Json WorldPanels::worldArgs() const {
    const Settings& s = *s_;
    io::Json a = jObj();
    a.obj["mode"] = jStr(kModes[static_cast<std::size_t>(s.mode)]);
    a.obj["seed"] = jNum(s.seed);
    a.obj["era"] = jStr(kEras[static_cast<std::size_t>(s.era)]);
    a.obj["worldSize"] = jNum(s.worldSize);
    a.obj["terrainGrid"] = jNum(s.terrainGrid);
    a.obj["terrainHeight"] = jNum(s.terrainHeight);
    a.obj["octaves"] = jNum(s.octaves);
    a.obj["noiseScale"] = jNum(s.noiseScale);
    a.obj["warpStrength"] = jNum(s.warpStrength);
    a.obj["heightExponent"] = jNum(s.heightExponent);
    a.obj["terraceSteps"] = jNum(s.terraceSteps);
    a.obj["erosionDroplets"] = jNum(s.erosionDroplets);
    a.obj["thermalPasses"] = jNum(s.thermalPasses);
    a.obj["riverCount"] = jNum(s.riverCount);
    a.obj["waterLevel"] = jNum(s.waterLevel);
    a.obj["lakeRadius"] = jNum(s.lakeRadius);
    a.obj["settlementCount"] = jNum(s.settlementCount);
    a.obj["housesPerSettlement"] = jNum(s.housesPerSettlement);
    a.obj["cityCount"] = jNum(s.cityCount);
    a.obj["cityGrid"] = jNum(s.cityGrid);
    a.obj["villageCount"] = jNum(s.villageCount);
    a.obj["housesPerVillage"] = jNum(s.housesPerVillage);
    a.obj["civicBuildings"] = jBool(s.civicBuildings);
    if (s.roadSurface > 0) a.obj["roadSurface"] = jStr(kRoads[static_cast<std::size_t>(s.roadSurface)]);
    a.obj["wetRoads"] = jBool(s.wetRoads);
    a.obj["treeCount"] = jNum(s.treeCount);
    a.obj["bushCount"] = jNum(s.bushCount);
    a.obj["rockCount"] = jNum(s.rockCount);
    a.obj["treeMinDist"] = jNum(s.treeMinDist);
    a.obj["season"] = jNum(s.season);
    a.obj["clutterCount"] = jNum(s.clutterCount);
    a.obj["grassBlades"] = jNum(s.grassBlades);
    a.obj["lifeZones"] = jBool(s.lifeZones);
    a.obj["windSpeed"] = jNum(s.windSpeed);
    a.obj["windGust"] = jNum(s.windGust);
    a.obj["windDirection"] = jNum(s.windDirDeg * kRad);
    if (s.populateOnGenerate) {
        a.obj["humans"] = jNum(s.humans);
        a.obj["creatures"] = jNum(s.creatures);
        a.obj["humanVariants"] = jNum(s.humanVariants);
        a.obj["creatureVariants"] = jNum(s.creatureVariants);
        a.obj["spawnResolution"] = jNum(s.spawnResolution);
        a.obj["spawnHair"] = jBool(s.spawnHair);
        if (s.spawnSeed > 0) a.obj["spawnSeed"] = jNum(s.spawnSeed);
    }
    a.obj["attach"] = jBool(true);
    return a;
}

bool WorldPanels::generateWorld() {
    io::Json args = worldArgs();
    const std::string name = uniqueNodeName("world");
    args.obj["name"] = jStr(name);
    if (worldInfo_) worldInfo_->text.set("generating " + name + " ...");
    mcp::ToolHost host = app_.document().makeToolHost();
    std::string err;
    const io::Json r = mcp::callTool("procedural_worldgen", args, host, &err);
    if (!err.empty() || r.isNull()) {
        say("world: " + (err.empty() ? std::string("generation failed") : err));
        if (worldInfo_) worldInfo_->text.set(err.empty() ? std::string("generation failed") : err);
        return false;
    }
    char buf[160];
    std::snprintf(buf, sizeof buf, "%d nodes, %d humans, %d creatures", r.at("attachedNodes").asInt(),
                  r.at("humans").asInt(), r.at("creatures").asInt());
    if (worldInfo_) worldInfo_->text.set(buf);
    say(std::string("world: ") + buf);
    app_.selectNode(name);
    app_.viewport().frame({0.f, s_->terrainHeight * 0.3f, 0.f}, std::max(6.f, s_->worldSize * 0.3f)); // overview
    return true;
}

bool WorldPanels::populateWorld() {
    EditorDocument& doc = app_.document();
    std::string world = doc.editor().selectedPath();
    if (world.empty() || !doc.world(world)) world = doc.lastWorldNode();
    if (world.empty() || !doc.world(world)) {
        say("world: generate a world first (worlds from an opened project cannot be populated)");
        if (worldInfo_) worldInfo_->text.set("no generated world");
        return false;
    }
    const Settings& s = *s_;
    io::Json a = jObj();
    a.obj["world"] = jStr(world);
    a.obj["humans"] = jNum(s.humans);
    a.obj["creatures"] = jNum(s.creatures);
    a.obj["humanVariants"] = jNum(s.humanVariants);
    a.obj["creatureVariants"] = jNum(s.creatureVariants);
    a.obj["spawnResolution"] = jNum(s.spawnResolution);
    a.obj["spawnHair"] = jBool(s.spawnHair);
    a.obj["minSpacing"] = jNum(s.minSpacing);
    if (s.spawnSeed > 0) a.obj["spawnSeed"] = jNum(s.spawnSeed);
    mcp::ToolHost host = doc.makeToolHost();
    std::string err;
    const io::Json r = mcp::callTool("world_spawn_life", a, host, &err);
    if (!err.empty() || r.isNull()) {
        say("world: " + (err.empty() ? std::string("populate failed") : err));
        if (worldInfo_) worldInfo_->text.set(err);
        return false;
    }
    char buf[160];
    std::snprintf(buf, sizeof buf, "+ %d humans, %d creatures", r.at("humans").asInt(),
                  r.at("creatures").asInt());
    if (worldInfo_) worldInfo_->text.set(buf);
    say(std::string("world: ") + buf);
    return true;
}

// --- weather page ---

void WorldPanels::buildWeatherPage(ui::Container& page) {
    weatherGrid_ = &page.add<ui::PropertyGrid>();
    weatherGrid_->labelWidth = 178.f;
    weatherGrid_->sizeHint.stretch = 1.f;
    weatherInfo_ = &page.add<ui::Label>();
    weatherInfo_->sizeHint.prefH = 18.f;
    auto& bar = makeBar(page);
    addButton(bar, "Add weather", [this] { weatherAdd(); });
    addButton(bar, "Remove weather", [this] { weatherRemove(); });
    rebuildWeatherGrid();
}

void WorldPanels::rebuildWeatherGrid() {
    ui::PropertyGrid& g = *weatherGrid_;
    g.clear();
    weather::WeatherSystem* ws = app_.document().weatherSystem();
    weatherHad_ = ws != nullptr;
    if (!ws) {
        if (weatherInfo_) weatherInfo_->text.set("no weather in the scene - press 'Add weather'");
        return;
    }
    if (weatherInfo_) weatherInfo_->text.set("");
    g.beginCategory("Weather");
    g.addEnum("wx.type", "Type", kWeatherTypes, static_cast<int>(ws->targetType()),
              [this](int v) { weatherType(kWeatherTypes[static_cast<std::size_t>(v)]); });
    const weather::WeatherParams& p = ws->params();
    const auto param = [&](const char* key, const char* label, float v, float lo, float hi) {
        const std::string k = key;
        g.addFloat("wx." + k, label, v, [this, k](float x) { weatherSet(k, x); }, lo, hi);
    };
    param("cloudCoverage", "Cloud coverage", p.cloudCoverage, 0.f, 1.f);
    param("cloudDensity", "Cloud density", p.cloudDensity, 0.f, 1.f);
    param("fogDensity", "Fog density", p.fogDensity, 0.f, 0.1f);
    param("rainIntensity", "Rain", p.rainIntensity, 0.f, 1.f);
    param("stormIntensity", "Storm / lightning", p.stormIntensity, 0.f, 1.f);
    param("windSpeed", "Wind speed (m/s)", p.windSpeed, 0.f, 120.f);
    g.addFloat("wx.windDirection", "Wind direction (deg)", p.windDirection * kDeg,
               [this](float x) { weatherSet("windDirection", x * kRad); }, 0.f, 360.f);
    param("sunVisibility", "Sun visibility", p.sunVisibility, 0.f, 1.f);
    g.beginCategory("Sky and time");
    g.addFloat("wx.time", "Time of day (h)", ws->timeOfDay(), [this](float v) {
        if (auto* w = app_.document().weatherSystem()) w->setTimeOfDay(v);
    }, 0.f, 24.f);
    g.addBool("wx.clock", "Clock runs", s_->clockRuns, [this](bool v) { s_->clockRuns = v; });
    g.addFloat("wx.dayLen", "Day length (s)", ws->dayLengthSeconds(), [this](float v) {
        if (auto* w = app_.document().weatherSystem()) w->setDayLengthSeconds(std::max(10.f, v));
    }, 10.f, 7200.f);
    g.addBool("wx.auto", "Auto-advance weather", s_->autoAdvance, [this](bool v) {
        s_->autoAdvance = v;
        if (auto* w = app_.document().weatherSystem()) w->setAutoAdvance(v);
    });
    g.addFloat("wx.lat", "Latitude (deg)", ws->latitudeDeg(), [this](float v) {
        if (auto* w = app_.document().weatherSystem()) w->setLatitudeDeg(v);
    }, -90.f, 90.f);
    g.addInt("wx.doy", "Day of year", ws->dayOfYear(), [this](int v) {
        if (auto* w = app_.document().weatherSystem()) w->setDayOfYear(v);
    }, 1, 365);
    g.addFloat("wx.moon", "Moon phase", ws->moonPhase(), [this](float v) {
        if (auto* w = app_.document().weatherSystem()) w->setMoonPhase(v);
    }, 0.f, 1.f);
}

void WorldPanels::refreshWeatherValues() {
    weather::WeatherSystem* ws = app_.document().weatherSystem();
    if (!ws || !weatherGrid_ || !weatherGrid_->has("wx.type")) return;
    ui::PropertyGrid& g = *weatherGrid_;
    const weather::WeatherParams& p = ws->params();
    g.setEnum("wx.type", static_cast<int>(ws->targetType()));
    g.setFloat("wx.cloudCoverage", p.cloudCoverage);
    g.setFloat("wx.cloudDensity", p.cloudDensity);
    g.setFloat("wx.fogDensity", p.fogDensity);
    g.setFloat("wx.rainIntensity", p.rainIntensity);
    g.setFloat("wx.stormIntensity", p.stormIntensity);
    g.setFloat("wx.windSpeed", p.windSpeed);
    g.setFloat("wx.windDirection", p.windDirection * kDeg);
    g.setFloat("wx.sunVisibility", p.sunVisibility);
    g.setFloat("wx.time", ws->timeOfDay());
}

bool WorldPanels::weatherAdd() {
    EditorDocument& doc = app_.document();
    if (doc.weatherSystem()) {
        say("weather: the scene already has a weather node");
        return true;
    }
    std::string err;
    scene::Node* n = doc.editor().createNode("", uniqueNodeName("Weather"), &err);
    if (!n) {
        say("weather: " + err);
        return false;
    }
    scene::WeatherComponent& wc = n->attach<scene::WeatherComponent>();
    wc.system = weather::WeatherSystem(1u);
    wc.system.setTimeOfDay(10.f);
    wc.system.setTarget(weather::WeatherType::PartlyCloudy, 0.f);
    scene::Effects& fx = doc.scene().root().effects;
    for (render::Effect e : {render::Effect::Sky, render::Effect::VolumetricFog, render::Effect::Wetness, render::Effect::Lightning})
        fx.enable(e);
    weatherDirty_ = true;
    app_.selectNode(command::nodePath(doc.scene(), n));
    say("weather: added " + n->name());
    return true;
}

bool WorldPanels::weatherRemove() {
    EditorDocument& doc = app_.document();
    std::string path;
    std::vector<scene::Node*> stack{&doc.scene().root()};
    while (!stack.empty() && path.empty()) {
        scene::Node* n = stack.back();
        stack.pop_back();
        if (n->find<scene::WeatherComponent>()) path = command::nodePath(doc.scene(), n);
        for (const auto& c : n->children()) stack.push_back(c.get());
    }
    if (path.empty()) {
        say("weather: nothing to remove");
        return false;
    }
    std::string err;
    if (!doc.editor().deleteNode(path, &err)) {
        say("weather: " + err);
        return false;
    }
    weatherDirty_ = true;
    say("weather: removed " + path);
    return true;
}

bool WorldPanels::weatherSet(const std::string& key, double value) {
    io::Json a = jObj();
    a.obj[key] = jNum(value);
    mcp::ToolHost host = app_.document().makeToolHost();
    std::string err;
    mcp::callTool("weather_set", a, host, &err);
    if (!err.empty()) {
        say("weather: " + err);
        return false;
    }
    return true;
}

bool WorldPanels::weatherType(const std::string& name) {
    io::Json a = jObj();
    a.obj["type"] = jStr(name);
    mcp::ToolHost host = app_.document().makeToolHost();
    std::string err;
    mcp::callTool("weather_set", a, host, &err);
    if (!err.empty()) {
        say("weather: " + err);
        return false;
    }
    return true;
}

// --- life page ---

void WorldPanels::buildLifePage(ui::Container& page) {
    lifeGrid_ = &page.add<ui::PropertyGrid>();
    lifeGrid_->labelWidth = 178.f;
    lifeGrid_->sizeHint.stretch = 1.f;
    lifeInfo_ = &page.add<ui::Label>();
    lifeInfo_->sizeHint.prefH = 18.f;
    auto& bar = makeBar(page);
    addButton(bar, "Rebuild", [this] { lifeRebuild(); });
    ui::PropertyGrid& g = *lifeGrid_;
    Settings& s = *s_;
    procedural::AmbientLifeParams& lp = s.life;
    g.beginCategory("Ambient life");
    g.addBool("l.on", "Enabled", s.lifeOn, [this](bool v) {
        s_->lifeOn = v;
        lifeRebuild();
    });
    g.addBool("l.birds", "Birds", lp.birds, [this](bool v) { s_->life.birds = v; });
    g.addBool("l.fish", "Fish", lp.fish, [this](bool v) { s_->life.fish = v; });
    g.addBool("l.insects", "Butterflies", lp.insects, [this](bool v) { s_->life.insects = v; });
    g.addBool("l.fireflies", "Fireflies", lp.fireflies, [this](bool v) { s_->life.fireflies = v; });
    g.addBool("l.particles", "Leaves, snow, pollen", lp.particles, [this](bool v) { s_->life.particles = v; });
    g.beginCategory("Size and density", false);
    g.addFloat("l.birdScale", "Bird size", lp.birdScale, [this](float v) { s_->life.birdScale = v; }, 0.2f, 6.f);
    g.addFloat("l.fishScale", "Fish size", lp.fishScale, [this](float v) { s_->life.fishScale = v; }, 0.2f, 6.f);
    g.addFloat("l.insectScale", "Insect size", lp.insectScale, [this](float v) { s_->life.insectScale = v; }, 0.2f, 6.f);
    g.addFloat("l.particleScale", "Particle size", lp.particleScale, [this](float v) { s_->life.particleScale = v; }, 0.2f, 6.f);
    g.addFloat("l.density", "Particle density", lp.particleDensity, [this](float v) { s_->life.particleDensity = v; }, 0.f, 12.f);
    g.addFloat("l.radius", "Particle radius", lp.particleRadius, [this](float v) { s_->life.particleRadius = v; }, 4.f, 120.f);
    g.addBool("l.follow", "Particles follow camera", lp.particlesFollowViewer, [this](bool v) { s_->life.particlesFollowViewer = v; });
    g.addFloat("l.draw", "Draw distance", lp.maxDrawDistance, [this](float v) { s_->life.maxDrawDistance = v; }, 20.f, 1000.f);
    lifeInfo_->text.set("generate a world to see ambient life");
}

void WorldPanels::lifeRebuild() {
    life_.reset();
    lifeWorld_.reset();
    lifeNode_.clear();
    if (lifeInfo_) lifeInfo_->text.set(s_->lifeOn ? "rebuilding ..." : "off");
}

void WorldPanels::syncLife(float dt, const fuhgl::math::Vec3& viewer) {
    EditorDocument& doc = app_.document();
    const std::string& node = doc.lastWorldNode();
    std::shared_ptr<const procedural::GeneratedWorld> w;
    if (s_->lifeOn && !node.empty() && command::findNodeByPath(doc.scene(), node)) w = doc.world(node);
    if (!w) {
        if (life_) {
            life_.reset();
            lifeWorld_.reset();
            lifeNode_.clear();
            if (lifeInfo_) lifeInfo_->text.set(s_->lifeOn ? "no generated world in the scene" : "off");
        }
        return;
    }
    if (!life_ || lifeWorld_ != w || lifeNode_ != node) {
        if (w->lifeZones.empty()) {
            if (life_ || lifeNode_ != node) {
                life_.reset();
                lifeNode_ = node;
                lifeWorld_ = w;
                if (lifeInfo_) lifeInfo_->text.set("this world has no life zones (enable 'Life zones' and regenerate)");
            }
            return;
        }
        procedural::AmbientLifeParams lp = s_->life;
        lp.seed = w->seed ^ 0xA11Fu;
        lifeWorld_ = w; // the system's ground callback references the world: keep it alive
        lifeNode_ = node;
        life_ = std::make_unique<procedural::AmbientLifeSystem>(procedural::AmbientLifeSystem::fromWorld(*w, lp));
        if (!lifeMeshes_) {
            body_.create();
            glow_.create();
            scene::Node& n = lifeScene_.root().createChild("ambient_life");
            scene::MeshComponent& mc = n.attach<scene::MeshComponent>();
            scene::MeshEntry& be = mc.addMesh(&body_);
            be.albedo = {1.f, 1.f, 1.f};
            be.roughness = 0.75f;
            be.subsurface = 0.35f;
            be.castShadow = false;
            be.materialId = 32;
            scene::MeshEntry& ge = mc.addMesh(&glow_);
            ge.albedo = {1.f, 0.9f, 0.45f};
            ge.emissive = {4.f, 3.4f, 1.2f};
            ge.castShadow = false;
            ge.materialId = 32;
            lifeMeshes_ = true;
        }
        if (lifeInfo_) {
            char buf[160];
            std::snprintf(buf, sizeof buf, "%d entities in %zu zones", life_->entityCount(), w->lifeZones.size());
            lifeInfo_->text.set(buf);
        }
    }
    life_->update(dt);
    life_->setViewer(viewer);
    life_->buildMesh(bodyData_, glowData_, viewer);
    for (fuhgl::render::MeshData* md : {&bodyData_, &glowData_})
        if (md->vertexCount() == 0) { // one degenerate triangle far below keeps the mesh valid
            const float v[11] = {viewer.x, viewer.y - 1000.f, viewer.z, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
            for (int k = 0; k < 3; ++k) md->vertices.insert(md->vertices.end(), v, v + 11);
            md->indices = {0u, 1u, 2u};
        }
    body_.setMeshData(bodyData_);
    glow_.setMeshData(glowData_);
}

// ------------------------------------------------------------------------------ frame hooks

void WorldPanels::tick(float dt, const fuhgl::math::Vec3& viewer) {
    if (csgDirty_ && csgGrid_) {
        csgDirty_ = false;
        rebuildCsgGrid();
    }
    if (worldDirty_ && worldGrid_) {
        worldDirty_ = false;
        rebuildWorldGrid();
    }
    weather::WeatherSystem* ws = app_.document().weatherSystem();
    if ((ws != nullptr) != weatherHad_ || weatherDirty_) {
        weatherDirty_ = false;
        if (weatherGrid_) rebuildWeatherGrid();
    }
    if (ws) {
        const float t = ws->timeOfDay();
        ws->update(dt);
        if (!s_->clockRuns) ws->setTimeOfDay(t);
        weatherTimer_ += dt;
        if (weatherTimer_ > 0.3f) {
            weatherTimer_ = 0.f;
            refreshWeatherValues();
        }
    }
    syncLife(dt, viewer);
    tickSimulation(dt);
}

void WorldPanels::appendToFrame(scene::FrameData& frame, const fuhgl::Camera& cam, int w, int h) {
    if (!life_ || !lifeMeshes_) return;
    lifeScene_.updateWorldTransforms();
    scene::FrameData g;
    lifeScene_.fillFrame(g, &cam, w, h, false);
    frame.view.items.insert(frame.view.items.end(), g.view.items.begin(), g.view.items.end());
    frame.materialIds.insert(frame.materialIds.end(), g.materialIds.begin(), g.materialIds.end());
    frame.castShadow.insert(frame.castShadow.end(), g.castShadow.begin(), g.castShadow.end());
    frame.skins.insert(frame.skins.end(), g.skins.begin(), g.skins.end());
    frame.subsurface.insert(frame.subsurface.end(), g.subsurface.begin(), g.subsurface.end());
}

void WorldPanels::release() {
    simStop();
    life_.reset();
    lifeWorld_.reset();
    lifeScene_.root().clearChildren();
    lifeMeshes_ = false;
}

// --- live simulation page ---

void WorldPanels::buildSimPage(ui::Container& page) {
    simGrid_ = &page.add<ui::PropertyGrid>();
    simGrid_->labelWidth = 250.f;
    simGrid_->sizeHint.prefH = 84.f;
    simGrid_->beginCategory("Simulation");
    simGrid_->addFloat("sim.speed", "Speed (x real time)", simSpeed_, [this](float v) { setSimSpeed(v); }, 0.1f, 200.f);
    simGrid_->addBool("sim.weather", "Weather drives it", simUseWeather_, [this](bool v) { simUseWeather_ = v; });
    simInfo_ = &page.add<ui::Label>();
    simInfo_->sizeHint.prefH = 74.f;
    simInfo_->text.set("generate a world (Generate tab), then press 'Start'");
    auto& bar1 = makeBar(page);
    addButton(bar1, "Start", [this] { simStart(); });
    addButton(bar1, "Play", [this] { simPlay(true); });
    addButton(bar1, "Pause", [this] { simPlay(false); });
    addButton(bar1, "Step", [this] { simStep(1); });
    auto& bar2 = makeBar(page);
    addButton(bar2, "Lightning", [this] { simIgnite(); });
    addButton(bar2, "Stop", [this] { simStop(); });
}


// --- House page: one house built with switches, parts fitted into its slots afterwards ---

namespace {
const std::vector<std::string> kHouseStyles = {"village", "town", "highrise"};
const std::vector<std::string> kHouseFacades = {"brick", "plaster", "stone", "wood", "adobe", "concrete"};
const std::vector<std::string> kHouseParts = {"door", "window", "furniture"};
const std::vector<std::string> kFurnKinds = {"slot's own piece", "table", "chair", "bed", "wardrobe", "tub",
                                              "basin", "shelf", "sofa", "nightstand", "toilet"};
} // namespace

void WorldPanels::buildHousePage(ui::Container& page) {
    houseGrid_ = &page.add<ui::PropertyGrid>();
    houseGrid_->labelWidth = 178.f;
    houseGrid_->sizeHint.stretch = 1.f;
    houseGrid_->beginCategory("House");
    houseGrid_->addInt("h.seed", "Seed", s_->houseSeed, [this](int v) { s_->houseSeed = v; }, 0, 100000);
    houseGrid_->addFloat("h.w", "Width (m)", s_->houseWidth, [this](float v) { s_->houseWidth = v; }, 2.f, 40.f);
    houseGrid_->addFloat("h.d", "Depth (m)", s_->houseDepth, [this](float v) { s_->houseDepth = v; }, 2.f, 40.f);
    houseGrid_->addInt("h.floors", "Storeys", s_->houseFloors, [this](int v) { s_->houseFloors = std::clamp(v, 1, 8); }, 1, 8);
    houseGrid_->addEnum("h.style", "Style", kHouseStyles, s_->houseStyle, [this](int v) { s_->houseStyle = v; });
    houseGrid_->addEnum("h.facade", "Facade", kHouseFacades, s_->houseFacade, [this](int v) { s_->houseFacade = v; });
    houseGrid_->addFloat("h.wealth", "Wealth", s_->houseWealth, [this](float v) { s_->houseWealth = v; }, 0.f, 1.f);
    houseGrid_->beginCategory("Put in while building");
    houseGrid_->addBool("h.doors", "Doors", s_->fitDoors, [this](bool v) { s_->fitDoors = v; });
    houseGrid_->addBool("h.windows", "Windows", s_->fitWindows, [this](bool v) { s_->fitWindows = v; });
    houseGrid_->addBool("h.furn", "Furniture", s_->furnish, [this](bool v) { s_->furnish = v; });
    houseGrid_->beginCategory("Fit later");
    houseGrid_->addEnum("h.part", "Part", kHouseParts, houseFitPart_, [this](int v) { houseFitPart_ = v; });
    houseGrid_->addInt("h.index", "Slot", houseFitIndex_, [this](int v) { houseFitIndex_ = std::max(0, v); }, 0, 999);
    houseGrid_->addEnum("h.kind", "Furniture piece", kFurnKinds, houseFitKind_, [this](int v) { houseFitKind_ = v; });
    houseInfo_ = &page.add<ui::Label>();
    houseInfo_->sizeHint.prefH = 36.f;
    houseInfo_->text.set("Build a house (with the switches off for an empty shell), then fit parts into its slots");
    auto& bar1 = makeBar(page);
    addButton(bar1, "Build house", [this] { houseBuild(); });
    addButton(bar1, "Fit slot", [this] { houseFit(houseFitPart_, houseFitIndex_, houseFitKind_ - 1); });
    auto& bar2 = makeBar(page);
    addButton(bar2, "Fit all of part", [this] { houseFitAll(houseFitPart_); });
    addButton(bar2, "Fit everything", [this] { houseFitAll(-1); });
}

void WorldPanels::refreshHouseInfo() {
    if (!houseInfo_) return;
    if (houseNode_.empty()) return;
    char buf[200];
    std::snprintf(buf, sizeof buf, "%s: doors %d/%d, windows %d/%d, furniture %d/%d fitted later", houseNode_.c_str(),
                  houseFitted_[0], houseSlotCount_[0], houseFitted_[1], houseSlotCount_[1], houseFitted_[2], houseSlotCount_[2]);
    houseInfo_->text.set(buf);
}

bool WorldPanels::houseBuild() {
    io::Json args = jObj();
    args.obj["seed"] = jNum(s_->houseSeed);
    args.obj["width"] = jNum(s_->houseWidth);
    args.obj["depth"] = jNum(s_->houseDepth);
    args.obj["floors"] = jNum(s_->houseFloors);
    args.obj["style"] = jStr(kHouseStyles[static_cast<std::size_t>(s_->houseStyle)]);
    args.obj["facade"] = jStr(kHouseFacades[static_cast<std::size_t>(s_->houseFacade)]);
    args.obj["wealth"] = jNum(s_->houseWealth);
    args.obj["fitDoors"] = jBool(s_->fitDoors);
    args.obj["fitWindows"] = jBool(s_->fitWindows);
    args.obj["furnish"] = jBool(s_->furnish);
    args.obj["attach"] = jBool(true);
    const std::string name = uniqueNodeName("house");
    args.obj["name"] = jStr(name);
    mcp::ToolHost host = app_.document().makeToolHost();
    std::string err;
    const io::Json r = mcp::callTool("procedural_house", args, host, &err);
    if (!err.empty() || r.isNull()) {
        say("house: " + (err.empty() ? std::string("build failed") : err));
        if (houseInfo_) houseInfo_->text.set(err.empty() ? std::string("build failed") : err);
        return false;
    }
    houseNode_ = name;
    houseSlotCount_[0] = static_cast<int>(r.at("slots").at("doors").size());
    houseSlotCount_[1] = static_cast<int>(r.at("slots").at("windows").size());
    houseSlotCount_[2] = static_cast<int>(r.at("slots").at("furniture").size());
    houseFitted_[0] = houseFitted_[1] = houseFitted_[2] = 0;
    refreshHouseInfo();
    say("house: " + name + " built");
    app_.selectNode(name);
    app_.viewport().frame({0.f, 3.f, 0.f}, std::max(10.f, std::max(s_->houseWidth, s_->houseDepth) * 2.f));
    return true;
}

bool WorldPanels::houseFit(int part, int index, int kind) {
    if (houseNode_.empty()) {
        say("house: build a house first");
        if (houseInfo_) houseInfo_->text.set("build a house first");
        return false;
    }
    if (part < 0 || part > 2) return false;
    io::Json args = jObj();
    args.obj["house"] = jStr(houseNode_);
    args.obj["part"] = jStr(kHouseParts[static_cast<std::size_t>(part)]);
    args.obj["index"] = jNum(index);
    if (part == 2 && kind >= 0 && kind < 10) args.obj["kind"] = jStr(kFurnKinds[static_cast<std::size_t>(kind) + 1]);
    mcp::ToolHost host = app_.document().makeToolHost();
    std::string err;
    const io::Json r = mcp::callTool("house_fit", args, host, &err);
    if (!err.empty() || r.isNull()) {
        say("house: " + (err.empty() ? std::string("fit failed") : err));
        if (houseInfo_) houseInfo_->text.set(err.empty() ? std::string("fit failed") : err);
        return false;
    }
    ++houseFitted_[part];
    refreshHouseInfo();
    return true;
}

int WorldPanels::houseFitAll(int part) {
    int done = 0;
    for (int p = 0; p < 3; ++p) {
        if (part >= 0 && p != part) continue;
        for (int i = 0; i < houseSlotCount_[p]; ++i)
            if (houseFit(p, i, -1)) ++done;
    }
    return done;
}

void WorldPanels::setSimSpeed(float s) {
    simSpeed_ = std::clamp(s, 0.1f, 200.f);
    if (simGrid_ && simGrid_->has("sim.speed")) simGrid_->setFloat("sim.speed", simSpeed_);
}

void WorldPanels::tintTerrain(bool on) {
    // the terrain of every generated world samples the field atlas (per-item opt-in of the G-buffer pass)
    std::vector<scene::Node*> stack{&app_.document().scene().root()};
    while (!stack.empty()) {
        scene::Node* n = stack.back();
        stack.pop_back();
        const std::string& nm = n->name();
        if (nm.size() > 8 && nm.compare(nm.size() - 8, 8, "_terrain") == 0)
            if (scene::MeshComponent* mc = n->find<scene::MeshComponent>())
                for (scene::MeshEntry& e : mc->meshes) e.simTint = on;
        for (const auto& c : n->children()) stack.push_back(c.get());
    }
}

bool WorldPanels::simStart() {
    EditorDocument& doc = app_.document();
    const std::string world = doc.lastWorldNode();
    if (world.empty() || !doc.world(world)) {
        say("simulation: generate a world first (Generate tab, mode landscape or world)");
        if (simInfo_) simInfo_->text.set("no generated world - use the Generate tab first");
        return false;
    }
    simStop();
    mcp::ToolHost host = doc.makeToolHost();
    std::string err;
    io::Json args;
    args.type = io::Json::Type::Object;
    args.obj["world"] = jStr(world);
    const io::Json r = mcp::callTool("sim_init", args, host, &err);
    if (!err.empty() || r.isNull()) {
        say("simulation: " + (err.empty() ? std::string("start failed") : err));
        if (simInfo_) simInfo_->text.set(err.empty() ? std::string("start failed") : err);
        return false;
    }
    world::WorldSimulation& sim = doc.simulation();
    sim.setPaused(true);
    simAtlas_ = std::make_unique<gpu::SimFieldTexture>();
    std::string aerr;
    if (!simAtlas_->create(sim, &aerr)) { // no GL (headless tests): the numbers still run
        simAtlas_.reset();
        if (!aerr.empty()) say("simulation: no live ground view (" + aerr + ")");
    } else {
        app_.renderer().setSimFields(simAtlas_.get());
    }
    simRt_.bind(&sim, nullptr, doc.weatherSystem(), simAtlas_.get());
    simBound_ = true;
    simPlaying_ = false;
    tintTerrain(true);
    say("simulation: started on " + world + " (" + std::to_string(sim.width()) + " x " + std::to_string(sim.height()) +
        " cells), paused - press Play");
    simInfoTimer_ = 1e9f;
    return true;
}

bool WorldPanels::simPlay(bool play) {
    if (!simBound_) {
        say("simulation: press Start first");
        return false;
    }
    simPlaying_ = play;
    app_.document().simulation().setPaused(!play);
    simInfoTimer_ = 1e9f;
    return true;
}

bool WorldPanels::simStep(int n) {
    if (!simBound_ || n < 1) {
        if (!simBound_) say("simulation: press Start first");
        return false;
    }
    EditorDocument& doc = app_.document();
    world::WorldSimulation& sim = doc.simulation();
    world::SimInputs in;
    if (simUseWeather_ && doc.weatherSystem()) in = world::SimInputs::fromWeather(*doc.weatherSystem());
    const bool was = sim.paused();
    sim.setPaused(false);
    sim.step(in, sim.params().fixedDt * static_cast<float>(n));
    sim.setPaused(was);
    simRt_.update(0.f); // uploads the atlas
    simInfoTimer_ = 1e9f;
    return true;
}

bool WorldPanels::simIgnite() {
    if (!simBound_) {
        say("simulation: press Start first");
        return false;
    }
    world::WorldSimulation& sim = app_.document().simulation();
    std::mt19937 rng(static_cast<std::uint32_t>(sim.stepCount() * 2654435761u + 7u));
    std::uniform_real_distribution<float> u(0.f, 1.f);
    for (int i = 0; i < 400; ++i) {
        const float x = sim.originX() + u(rng) * static_cast<float>(sim.width()) * sim.cellSize();
        const float z = sim.originZ() + u(rng) * static_cast<float>(sim.height()) * sim.cellSize();
        if (sim.ignite(x, z)) {
            say("simulation: lightning set a fire");
            simRt_.update(0.f);
            simInfoTimer_ = 1e9f;
            return true;
        }
    }
    say("simulation: nothing dry enough to burn (wait for sun or run longer)");
    return false;
}

void WorldPanels::simStop() {
    if (simBound_) {
        tintTerrain(false);
        app_.renderer().setSimFields(nullptr);
        simRt_.bind(nullptr);
        app_.document().simulation().setPaused(false);
    }
    simAtlas_.reset();
    simBound_ = false;
    simPlaying_ = false;
    if (simInfo_) simInfo_->text.set("stopped - press 'Start' to begin again");
}

void WorldPanels::refreshSimInfo() {
    if (!simInfo_) return;
    if (!simBound_) return;
    const world::WorldSimulation& sim = app_.document().simulation();
    const world::SimStats st = sim.stats();
    char buf[320];
    std::snprintf(buf, sizeof buf, "%s  t = %.0f s  (%llu steps)\nburning %d   burnt %d of %d cells\nlightning strikes %d\nvegetation %.2f   soil moisture %.2f",
                  simPlaying_ ? "RUNNING" : "paused", static_cast<double>(st.steps) * static_cast<double>(sim.params().fixedDt),
                  static_cast<unsigned long long>(st.steps), st.burningCells, st.burntCells, st.cells, st.strikes,
                  static_cast<double>(st.meanVegetation), static_cast<double>(st.meanMoisture));
    simInfo_->text.set(buf);
}

void WorldPanels::tickSimulation(float dt) {
    if (!simBound_) return;
    world::WorldSimulation& sim = app_.document().simulation();
    if (sim.width() <= 0) { // New / Open reset the document: the grid is gone
        simStop();
        return;
    }
    world::SimRuntimeParams rp = simRt_.params();
    const float scaled = dt * simSpeed_;
    rp.maxFrameDt = std::max(0.25f, scaled);
    rp.maxStepsPerUpdate = 64;
    simRt_.setParams(rp);
    if (!simUseWeather_) simRt_.setManualInputs(world::SimInputs{});
    else simRt_.clearManualInputs();
    simRt_.update(scaled);
    simTintTimer_ += dt;
    if (simTintTimer_ > 1.f) { // a world generated while the view is on gets the tint too
        simTintTimer_ = 0.f;
        tintTerrain(true);
    }
    simInfoTimer_ += dt;
    if (simInfoTimer_ > 0.3f) {
        simInfoTimer_ = 0.f;
        refreshSimInfo();
    }
}

} // namespace fuhglgraphics::editor
