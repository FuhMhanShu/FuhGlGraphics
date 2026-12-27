#include <fuhglgraphics/procedural/asset_catalog.hpp>

#include <fuhglgraphics/procedural/medieval_props.hpp>
#include <fuhglgraphics/procedural/period_props.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <set>

namespace fuhglgraphics::procedural {
namespace {

using io::Json;
using Type = AssetParamSpec::Type;

constexpr const char* kFormat = "fuhglgraphics.asset";

// ---- small JSON builders --------------------------------------------------------------

Json jNum(double v) {
    Json j;
    j.type = Json::Type::Number;
    j.number = v;
    return j;
}
Json jBool(bool b) {
    Json j;
    j.type = Json::Type::Bool;
    j.boolean = b;
    return j;
}
Json jStr(const std::string& s) {
    Json j;
    j.type = Json::Type::String;
    j.str = s;
    return j;
}
Json jObj() {
    Json j;
    j.type = Json::Type::Object;
    return j;
}
Json jArr() {
    Json j;
    j.type = Json::Type::Array;
    return j;
}

std::string fmtNum(double v) {
    char buf[40];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// ---- the catalog ------------------------------------------------------------------------

// The three prop generators take the same parameters (their `...PropParams` structs are
// identical). The ranges below are the ones prop_builder.cpp enforces (validBuildParams).
std::vector<AssetParamSpec> propParams() {
    std::vector<AssetParamSpec> p;
    auto add = [&](AssetParamSpec s) { p.push_back(std::move(s)); };
    AssetParamSpec s;

    s = {};
    s.key = "scale"; s.type = Type::Float; s.min = 0.25; s.max = 4.0; s.def = 1.0;
    s.doc = "uniform scale around the base pivot";
    add(s);

    s = {};
    s.key = "variation"; s.type = Type::Float; s.min = 0.0; s.max = 1.0; s.def = 0.5;
    s.doc = "how far the seed moves dimensions and proportions";
    add(s);

    s = {};
    s.key = "wear"; s.type = Type::Float; s.min = 0.0; s.max = 1.0; s.def = 0.25;
    s.doc = "darkening, patina, chipped paint, rust";
    add(s);

    s = {};
    s.key = "wood"; s.type = Type::Enum; s.values = {"oak", "pine", "walnut"}; s.def = 0.0;
    s.doc = "wood tone of wooden parts";
    add(s);

    s = {};
    s.key = "radialSegments"; s.type = Type::Int; s.min = 6; s.max = 48; s.def = 16;
    s.doc = "detail of round parts at LOD 0";
    add(s);

    s = {};
    s.key = "lodCount"; s.type = Type::Int; s.min = 1; s.max = 3; s.def = 3;
    s.doc = "LOD levels (1 = LOD 0 only; LOD 1 half detail; LOD 2 proxy)";
    add(s);

    s = {};
    s.key = "lit"; s.type = Type::Bool; s.def = 1.0;
    s.doc = "lighting props: flame / lamp switched on (emissive geometry + light hint)";
    add(s);
    return p;
}

AssetParamSpec fParam(const char* key, double min, double max, double def, const char* doc) {
    AssetParamSpec s;
    s.key = key; s.type = Type::Float; s.min = min; s.max = max; s.def = def; s.doc = doc;
    return s;
}
AssetParamSpec iParam(const char* key, double min, double max, double def, const char* doc) {
    AssetParamSpec s;
    s.key = key; s.type = Type::Int; s.min = min; s.max = max; s.def = def; s.doc = doc;
    return s;
}
AssetParamSpec bParam(const char* key, bool def, const char* doc) {
    AssetParamSpec s;
    s.key = key; s.type = Type::Bool; s.def = def ? 1.0 : 0.0; s.doc = doc;
    return s;
}
// Era names in enumerator order (Era::Modern = 0, Medieval = 1, Antique = 2).
AssetParamSpec eraParam(const char* doc) {
    AssetParamSpec s;
    s.key = "era"; s.type = Type::Enum; s.values = {"modern", "medieval", "antique"}; s.def = 1.0; s.doc = doc;
    return s;
}

// Roles a room can be switched to: everything but the structural entrance and exit
// (DungeonRoomTypeOverride in dungeon_level.hpp).
AssetParamSpec roomRolesParam() {
    AssetParamSpec s;
    s.key = "roomTypes";
    s.type = Type::RoomRoles;
    s.max = 64;
    for (int i = 0; i < kDungeonRoomTypeCount; ++i) {
        const DungeonRoomType t = static_cast<DungeonRoomType>(i);
        if (t != DungeonRoomType::Entrance && t != DungeonRoomType::Exit) s.values.push_back(dungeonRoomTypeName(t));
    }
    s.doc = "room role overrides [{\"room\": id, \"type\": role}], one per room; furnishing, lights and doors follow "
            "the role; the entrance (room 0) and the exit cannot be changed";
    return s;
}

// Ranges as enforced by validParams() in dungeon_level.cpp; the cross-parameter rules are in
// checkCross() below.
std::vector<AssetParamSpec> dungeonParams() {
    return {
        eraParam("period of the architecture and of the placed props"),
        iParam("gridWidth", 2, 24, 6, "grid cells along x"),
        iParam("gridDepth", 2, 24, 6, "grid cells along z"),
        iParam("roomCount", 2, 64, 9, "rooms (at most gridWidth * gridDepth)"),
        iParam("loops", 0, 64, 2, "optional extra connections between rooms"),
        fParam("largeRoomChance", 0, 1, 0.45, "chance that a new room spans 2x1 or 2x2 cells"),
        fParam("cellSize", 6, 20, 9, "grid pitch in meters"),
        fParam("corridorLength", 1, 4, 2, "gap between neighboring rooms' outer wall faces"),
        fParam("corridorWidth", 1.2, 3, 2, "clear corridor width"),
        fParam("wallHeight", 3, 8, 3.6, "wall height in meters"),
        fParam("wallThickness", 0.2, 1, 0.4, "wall thickness in meters"),
        fParam("portalHeight", 2, 7.7, 2.4, "height of plain openings (at most wallHeight - 0.3)"),
        fParam("doorChance", 0, 1, 0.5, "share of portals that get a period door prop"),
        bParam("ornate", true, "tiles, masonry courses, pilasters, cornices, door frames"),
        bParam("furnish", true, "place furniture, containers, tools and lights"),
        bParam("ceilings", false, "close the rooms with ceilings (off for isometric previews)"),
        fParam("mixChapel", 0, 1, 0, "share of the ordinary rooms that become chapels (altar, pews, candles); 0 = none"),
        fParam("mixPrison", 0, 1, 0, "share of the ordinary rooms that become prisons (cells with bars, bunks, shackles); 0 = none"),
        fParam("mixKitchen", 0, 1, 0, "share of the ordinary rooms that become kitchens (hearth, work table, shelves); 0 = none"),
        fParam("mixArmory", 0, 1, 0, "share of the ordinary rooms that become armories (weapon racks, armour, shields, straw men); 0 = none"),
        fParam("mixLibrary", 0, 1, 0, "share of the ordinary rooms that become libraries (bookcases, reading desks); 0 = none"),
        fParam("mixCrypt", 0, 1, 0, "share of the ordinary rooms that become burial chambers (sarcophagi, statues); 0 = none"),
        iParam("maxPerType", 1, 16, 2, "most rooms per mixed-in role (the mix shares are capped by this)"),
        iParam("grandRooms", 0, 8, 0, "great halls of 6 to 9 cells, by turns a sanctuary and a refectory"),
        fParam("decay", 0, 1, 0, "cobwebs, rubble, bones, moss and timber props"),
        fParam("crooked", 0, 1, 0, "bends walls and floors so that nothing is quite straight"),
        roomRolesParam(),
    };
}

// Ranges as enforced by validParams() in cave_level.cpp.
std::vector<AssetParamSpec> caveParams() {
    return {
        eraParam("period of the light props and containers"),
        iParam("chamberCount", 2, 32, 8, "chambers"),
        iParam("loops", 0, 16, 2, "extra tunnels between near chambers"),
        fParam("spacing", 10, 40, 17, "typical distance between chamber centers (at least 1.6 * maxRadius)"),
        fParam("minRadius", 2.5, 12, 4, "smallest chamber half size"),
        fParam("maxRadius", 2.5, 14, 7.5, "largest chamber half size (at least minRadius)"),
        fParam("heightVariation", 0, 6, 2.5, "largest floor step between connected chambers"),
        fParam("terraceChance", 0, 1, 0.6, "share of chambers with a raised ledge"),
        fParam("wetness", 0, 1, 0.6, "puddle density and dampness"),
        fParam("stoneDensity", 0, 2, 1, "boulders and pebbles"),
        bParam("formations", true, "stalagmites, rock pillars (stalactites with a closed ceiling)"),
        bParam("furnish", true, "period light props and containers"),
        fParam("cutawayHeight", 0, 10, 2.8, "0 = closed ceiling, otherwise 2..10 m above the floor (open view)"),
        fParam("voxelSize", 0.15, 1, 0.3, "marching cubes resolution in meters"),
        fParam("shellThickness", 0.8, 4, 1.8, "rock thickness around the voids"),
        bParam("river", false, "underground stream: spring waterfall, channel, cascades, end pool"),
        fParam("crystals", 0, 1, 0, "share of chambers that become crystal grottos"),
        fParam("mushrooms", 0, 1, 0, "share of chambers with glowing fungi"),
        fParam("drips", 0, 1, 0.5, "drip spots (data for particle effects)"),
        fParam("fog", 0, 1, 0.4, "low fog banks over water (data for volumetric fog)"),
        fParam("atmosphere", 0, 1, 0, "master dial: raises lightShafts, dust, caustics, drips, fog and detail together"),
        fParam("lightShafts", 0, 1, 0, "share of chambers with a skylight hole in the ceiling (closed ceiling only)"),
        fParam("dust", 0, 1, 0, "dust in the light shafts and spores around fungi (data for particle effects)"),
        fParam("caustics", 0, 1, 0, "moving light patches on walls near water (data)"),
        fParam("detail", 0, 1, 0, "extra dripstone columns and scree heaps"),
        fParam("mineShare", 0, 1, 0, "share of the tunnels that become mine galleries (box cross section, timber frames)"),
        fParam("timberSpacing", 1.5, 4, 2.4, "distance between the wooden support frames in a gallery"),
        bParam("rails", true, "rails and sleepers in the galleries (only with mineShare)"),
        fParam("carts", 0, 1, 0.3, "mine carts on the rails (only with mineShare)"),
        fParam("mineStorage", 0, 1, 0.3, "storage niches in the gallery walls (only with mineShare)"),
        fParam("collapse", 0, 1, 0.15, "cave-ins with rubble and fallen beams (only with mineShare)"),
        iParam("streamCount", 0, 4, 0, "underground streams (river = true means at least one; as many as the layout has free chamber runs)"),
        fParam("lakes", 0, 1, 0, "share of the bigger chambers that get a lake with a shallow shore"),
        fParam("lakeSize", 0.5, 2, 1, "lake radius factor"),
        fParam("flooded", 0, 1, 0, "share of the mine galleries with a flooded stretch (only with mineShare)"),
        fParam("bridges", 0, 1, 0, "footbridges over streams, jetties into lakes, boardwalks over flooded galleries"),
        iParam("greatHalls", 0, 4, 0, "vast halls among the chambers, less than chamberCount; with lakes every other one holds a big lake"),
        fParam("greatRadius", 14, 24, 17, "radius of the vast halls in metres"),
        fParam("rugged", 0, 1, 0, "walls broken into blocks, ledges and clefts"),
    };
}

std::vector<AssetGeneratorInfo> buildCatalog() {
    std::vector<AssetGeneratorInfo> g;

    AssetGeneratorInfo m;
    m.id = "prop.medieval";
    m.title = "Medieval props (furniture, doors, tools, containers, lighting)";
    m.era = Era::Medieval;
    m.version = kMedievalPropGeneratorVersion;
    for (int i = 0; i < kMedievalPropKindCount; ++i)
        m.kinds.push_back(medievalPropKindName(static_cast<MedievalPropKind>(i)));
    m.params = propParams();
    g.push_back(std::move(m));

    AssetGeneratorInfo a;
    a.id = "prop.antique";
    a.title = "Antique props (furniture, doors, tools, containers, lighting)";
    a.era = Era::Antique;
    a.version = kAntiquePropGeneratorVersion;
    for (int i = 0; i < kAntiquePropKindCount; ++i)
        a.kinds.push_back(antiquePropKindName(static_cast<AntiquePropKind>(i)));
    a.params = propParams();
    g.push_back(std::move(a));

    AssetGeneratorInfo d;
    d.id = "prop.modern";
    d.title = "Modern props (furniture, doors, tools, containers, lighting)";
    d.era = Era::Modern;
    d.version = kModernPropGeneratorVersion;
    for (int i = 0; i < kModernPropKindCount; ++i)
        d.kinds.push_back(modernPropKindName(static_cast<ModernPropKind>(i)));
    d.params = propParams();
    g.push_back(std::move(d));

    AssetGeneratorInfo dl;
    dl.id = "level.dungeon";
    dl.output = AssetOutput::DungeonLevel;
    dl.title = "Furnished dungeon levels (room graph, corridors, period architecture and props)";
    dl.era = Era::Medieval;
    dl.version = kDungeonLevelGeneratorVersion;
    dl.kinds = {"level"};
    dl.params = dungeonParams();
    g.push_back(std::move(dl));

    AssetGeneratorInfo cl;
    cl.id = "level.cave";
    cl.output = AssetOutput::CaveLevel;
    cl.title = "Natural cave levels (chambers, tunnels, water, formations, crystals, fungi)";
    cl.era = Era::Medieval;
    cl.version = kCaveLevelGeneratorVersion;
    cl.kinds = {"level"};
    cl.params = caveParams();
    g.push_back(std::move(cl));
    return g;
}

const AssetParamSpec* findSpec(const AssetGeneratorInfo& info, const std::string& key) {
    for (const AssetParamSpec& s : info.params)
        if (s.key == key) return &s;
    return nullptr;
}

int enumIndex(const AssetParamSpec& s, const std::string& name) {
    for (std::size_t i = 0; i < s.values.size(); ++i)
        if (s.values[i] == name) return static_cast<int>(i);
    return -1;
}

std::string enumList(const AssetParamSpec& s) {
    std::string all;
    for (std::size_t i = 0; i < s.values.size(); ++i) all += (i ? "|" : "") + s.values[i];
    return all;
}

bool bad(std::string* err, const std::string& msg) {
    if (err) *err = msg;
    return false;
}

/// One parameter value against its spec.
bool checkParam(const AssetParamSpec& s, const Json& v, std::string* err) {
    const std::string where = "params." + s.key + ": ";
    switch (s.type) {
    case Type::Bool:
        if (!v.isBool()) return bad(err, where + "expected true or false");
        return true;
    case Type::Enum: {
        if (!v.isString() || enumIndex(s, v.str) < 0) return bad(err, where + "expected one of " + enumList(s));
        return true;
    }
    case Type::RoomRoles: {
        if (v.type != Json::Type::Array) return bad(err, where + "expected a list of {\"room\": n, \"type\": role}");
        if (static_cast<double>(v.arr.size()) > s.max)
            return bad(err, where + "at most " + fmtNum(s.max) + " entries");
        std::set<int> rooms;
        for (std::size_t i = 0; i < v.arr.size(); ++i) {
            const Json& e = v.arr[i];
            const std::string at = "params." + s.key + "[" + std::to_string(i) + "]";
            if (!e.isObject()) return bad(err, at + ": expected {\"room\": n, \"type\": role}");
            for (const auto& kv : e.obj)
                if (kv.first != "room" && kv.first != "type") return bad(err, at + "." + kv.first + ": unknown key");
            const Json* room = e.find("room");
            const Json* type = e.find("type");
            if (!room || !room->isNumber() || room->number != std::floor(room->number) || room->number < 0 || room->number >= s.max)
                return bad(err, at + ".room: expected a room id (integer 0.." + fmtNum(s.max - 1) + ")");
            if (!type || !type->isString() || enumIndex(s, type->str) < 0)
                return bad(err, at + ".type: expected one of " + enumList(s));
            if (!rooms.insert(static_cast<int>(room->number)).second)
                return bad(err, at + ".room: room " + fmtNum(room->number) + " is listed twice");
            if (room->number == 0) return bad(err, at + ".room: room 0 is the entrance and keeps its role");
        }
        return true;
    }
    case Type::Int:
    case Type::Float: {
        if (!v.isNumber()) return bad(err, where + (s.type == Type::Int ? "expected an integer" : "expected a number"));
        const double d = v.number;
        if (s.type == Type::Int && d != std::floor(d)) return bad(err, where + "expected an integer, got a fraction");
        if (d < s.min) return bad(err, where + fmtNum(d) + " is below the minimum " + fmtNum(s.min));
        if (d > s.max) return bad(err, where + fmtNum(d) + " is above the maximum " + fmtNum(s.max));
        return true;
    }
    }
    return false;
}

Json defaultOf(const AssetParamSpec& s) {
    switch (s.type) {
    case Type::Bool: return jBool(s.def != 0.0);
    case Type::Enum: return jStr(s.values[static_cast<std::size_t>(s.def)]);
    case Type::Int:
    case Type::Float: return jNum(s.def);
    case Type::RoomRoles: return jArr();
    }
    return Json{};
}

std::uint64_t fnv1a(const std::string& s) {
    std::uint64_t h = 1469598103934665603ull;
    for (const unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

std::string hex16(std::uint64_t v) {
    char buf[20];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(v));
    return buf;
}

float fv(const Json& r, const char* key) { return static_cast<float>(r.at(key).asNumber()); }

/// Rules that tie several parameters together (the generators enforce them in validParams()). They
/// run in single precision like the generators, so the catalog accepts exactly what they accept.
bool checkCross(const AssetGeneratorInfo& info, const Json& r, std::string* err) {
    if (info.output == AssetOutput::DungeonLevel) {
        const int cells = r.at("gridWidth").asInt() * r.at("gridDepth").asInt();
        const Json& roles = r.at("roomTypes");
        for (std::size_t i = 0; i < roles.arr.size(); ++i) {
            const int room = roles.arr[i].at("room").asInt();
            if (room >= r.at("roomCount").asInt())
                return bad(err, "params.roomTypes[" + std::to_string(i) + "].room: " + std::to_string(room) +
                                    " is not below roomCount (" + std::to_string(r.at("roomCount").asInt()) + ")");
        }
        if (r.at("roomCount").asInt() > cells)
            return bad(err, "params.roomCount: " + std::to_string(r.at("roomCount").asInt()) +
                                " is more than gridWidth * gridDepth (" + std::to_string(cells) + ")");
        const float wallH = fv(r, "wallHeight");
        if (fv(r, "portalHeight") > wallH - .3f)
            return bad(err, "params.portalHeight: " + fmtNum(fv(r, "portalHeight")) +
                                " is above wallHeight - 0.3 (" + fmtNum(wallH - .3f) + ")");
        const float interior = fv(r, "cellSize") - fv(r, "corridorLength") - 2 * fv(r, "wallThickness");
        if (interior < 4.f)
            return bad(err, "params.cellSize: a single-cell room would have only " + fmtNum(interior) +
                                " m of interior; it needs at least 4 (cellSize - corridorLength - 2 * wallThickness)");
        if (fv(r, "corridorWidth") > interior - 1.6f)
            return bad(err, "params.corridorWidth: " + fmtNum(fv(r, "corridorWidth")) + " is above " +
                                fmtNum(interior - 1.6f) + " (single-cell interior - 1.6)");
        return true;
    }
    if (info.output == AssetOutput::CaveLevel) {
        if (fv(r, "maxRadius") < fv(r, "minRadius"))
            return bad(err, "params.maxRadius: " + fmtNum(fv(r, "maxRadius")) + " is below minRadius (" +
                                fmtNum(fv(r, "minRadius")) + ")");
        const float cut = fv(r, "cutawayHeight");
        if (cut != 0.f && cut < 2.f)
            return bad(err, "params.cutawayHeight: " + fmtNum(cut) + " is neither 0 (closed ceiling) nor 2..10");
        if (fv(r, "spacing") < 2.f * fv(r, "maxRadius") * .8f)
            return bad(err, "params.spacing: " + fmtNum(fv(r, "spacing")) + " is below 1.6 * maxRadius (" +
                                fmtNum(2.f * fv(r, "maxRadius") * .8f) + ")");
        return true;
    }
    return true;
}

/// All parameters, the defaults filled in. The definition must already be valid per parameter.
Json resolveUnchecked(const AssetGeneratorInfo& info, const AssetDefinition& def) {
    Json r = jObj();
    for (const AssetParamSpec& s : info.params) {
        const Json* given = def.params.find(s.key);
        r.obj[s.key] = given ? *given : defaultOf(s);
        if (s.type == Type::RoomRoles) // stored sorted: the order of the list never changes the asset or its key
            std::stable_sort(r.obj[s.key].arr.begin(), r.obj[s.key].arr.end(),
                             [](const Json& a, const Json& b) { return a.at("room").number < b.at("room").number; });
    }
    return r;
}

// ---- generation -------------------------------------------------------------------------

template <class Params, class Data, class Kind, bool (*KindFromName)(const char*, Kind&),
          bool (*Generate)(const Params&, Data&, std::string*)>
bool runPropGenerator(const AssetGeneratorInfo& info, const AssetDefinition& def, const Json& r, PropAsset& out,
                      std::string* err) {
    Params p;
    if (!KindFromName(def.kind.c_str(), p.kind)) return bad(err, "kind: unknown '" + def.kind + "'");
    p.seed = def.seed;
    p.scale = static_cast<float>(r.at("scale").asNumber());
    p.variation = static_cast<float>(r.at("variation").asNumber());
    p.wear = static_cast<float>(r.at("wear").asNumber());
    const AssetParamSpec* wood = findSpec(info, "wood");
    p.wood = static_cast<WoodTone>(enumIndex(*wood, r.at("wood").asString()));
    p.radialSegments = r.at("radialSegments").asInt();
    p.lodCount = r.at("lodCount").asInt();
    p.lit = r.at("lit").asBool();
    Data data;
    if (!Generate(p, data, err)) return false;
    out = static_cast<const PropAsset&>(data);
    return true;
}

} // namespace

const std::vector<AssetGeneratorInfo>& assetGenerators() {
    static const std::vector<AssetGeneratorInfo> catalog = buildCatalog();
    return catalog;
}

const AssetGeneratorInfo* findAssetGenerator(const std::string& id) {
    for (const AssetGeneratorInfo& g : assetGenerators())
        if (g.id == id) return &g;
    return nullptr;
}

bool validateAssetDefinition(const AssetDefinition& def, std::string* err) {
    const AssetGeneratorInfo* info = findAssetGenerator(def.generator);
    if (!info) {
        std::string all;
        for (const AssetGeneratorInfo& g : assetGenerators()) all += (all.empty() ? "" : "|") + g.id;
        return bad(err, "generator: unknown '" + def.generator + "' (" + all + ")");
    }
    bool known = false;
    for (const std::string& k : info->kinds) known = known || k == def.kind;
    if (!known) return bad(err, "kind: '" + def.kind + "' is not a " + info->id + " kind");
    if (def.generatorVersion > info->version)
        return bad(err, "generatorVersion " + std::to_string(def.generatorVersion) + " is newer than this build (" +
                            std::to_string(info->version) + ")");
    if (!def.params.isNull() && !def.params.isObject()) return bad(err, "params: expected an object");
    for (const auto& kv : def.params.obj) { // (empty for a null `params`)
        const AssetParamSpec* s = findSpec(*info, kv.first);
        if (!s) return bad(err, "params." + kv.first + ": unknown parameter for " + info->id);
        if (!checkParam(*s, kv.second, err)) return false;
    }
    return checkCross(*info, resolveUnchecked(*info, def), err);
}

Json resolveAssetParams(const AssetDefinition& def) {
    if (!validateAssetDefinition(def)) return Json{};
    return resolveUnchecked(*findAssetGenerator(def.generator), def);
}

bool assetDefinitionStale(const AssetDefinition& def) {
    const AssetGeneratorInfo* info = findAssetGenerator(def.generator);
    return info && def.generatorVersion != 0 && def.generatorVersion < info->version;
}

std::string assetTypeId(const AssetDefinition& def) {
    if (!validateAssetDefinition(def)) return {};
    return def.generator + ":" + def.kind;
}

std::string assetInstanceKey(const AssetDefinition& def) {
    if (!validateAssetDefinition(def)) return {};
    const AssetGeneratorInfo* info = findAssetGenerator(def.generator);
    const unsigned version = def.generatorVersion ? def.generatorVersion : info->version;
    const std::string type = def.generator + ":" + def.kind;
    Json resolved = resolveAssetParams(def);
    // an empty override list is not part of the key: the keys of definitions made before it existed stay valid
    if (const Json* rt = resolved.find("roomTypes"); rt && rt->arr.empty()) resolved.obj.erase("roomTypes");
    const std::string canon = type + "|v" + std::to_string(version) + "|seed" + std::to_string(def.seed) + "|" +
                              io::writeJson(resolved, 0);
    return type + "@v" + std::to_string(version) + "#" + hex16(fnv1a(canon));
}

Json assetDefinitionToJson(const AssetDefinition& def) {
    if (!validateAssetDefinition(def)) return Json{};
    const AssetGeneratorInfo* info = findAssetGenerator(def.generator);
    Json root = jObj();
    root.obj["format"] = jStr(kFormat);
    root.obj["formatVersion"] = jNum(kAssetDefinitionFormatVersion);
    root.obj["generator"] = jStr(def.generator);
    root.obj["generatorVersion"] = jNum(def.generatorVersion ? def.generatorVersion : info->version);
    root.obj["kind"] = jStr(def.kind);
    root.obj["seed"] = jNum(static_cast<double>(def.seed));
    root.obj["params"] = resolveAssetParams(def);
    return root;
}

bool assetDefinitionFromJson(const Json& j, AssetDefinition& out, std::string* err) {
    if (!j.isObject()) return bad(err, "asset definition: expected a JSON object");
    for (const auto& kv : j.obj) {
        const std::string& k = kv.first;
        if (k != "format" && k != "formatVersion" && k != "generator" && k != "generatorVersion" && k != "kind" &&
            k != "seed" && k != "params")
            return bad(err, k + ": unknown key");
    }
    if (const Json* f = j.find("format")) {
        if (!f->isString() || f->str != kFormat) return bad(err, std::string("format: expected \"") + kFormat + "\"");
    }
    if (const Json* v = j.find("formatVersion")) {
        if (!v->isNumber() || v->number != std::floor(v->number) || v->number < 1.0)
            return bad(err, "formatVersion: expected a positive integer");
        if (v->number > kAssetDefinitionFormatVersion)
            return bad(err, "formatVersion " + fmtNum(v->number) + " is newer than this engine (" +
                                std::to_string(kAssetDefinitionFormatVersion) + ")");
    }
    AssetDefinition tmp;
    const Json* g = j.find("generator");
    const Json* k = j.find("kind");
    if (!g || !g->isString()) return bad(err, "generator: expected a string");
    if (!k || !k->isString()) return bad(err, "kind: expected a string");
    tmp.generator = g->str;
    tmp.kind = k->str;
    if (const Json* s = j.find("seed")) {
        if (!s->isNumber() || s->number != std::floor(s->number) || s->number < 0.0 || s->number > 4294967295.0)
            return bad(err, "seed: expected an unsigned integer");
        tmp.seed = static_cast<unsigned>(s->number);
    }
    if (const Json* v = j.find("generatorVersion")) {
        if (!v->isNumber() || v->number != std::floor(v->number) || v->number < 1.0 || v->number > 4294967295.0)
            return bad(err, "generatorVersion: expected a positive integer");
        tmp.generatorVersion = static_cast<unsigned>(v->number);
    }
    if (const Json* p = j.find("params")) tmp.params = *p;
    if (!validateAssetDefinition(tmp, err)) return false;
    out = std::move(tmp);
    return true;
}

std::string assetDefinitionToString(const AssetDefinition& def, int indent) {
    return io::writeJson(assetDefinitionToJson(def), indent);
}

bool assetDefinitionFromString(const std::string& text, AssetDefinition& out, std::string* err) {
    Json j;
    std::string perr;
    if (!io::parseJson(text, j, &perr)) return bad(err, "JSON: " + perr);
    return assetDefinitionFromJson(j, out, err);
}

namespace {
bool checkOutput(const AssetGeneratorInfo& info, AssetOutput want, const char* typeName, std::string* err) {
    if (info.output == want) return true;
    return bad(err, "generator: '" + info.id + "' does not produce a " + typeName);
}
Era eraOf(const Json& r) { return static_cast<Era>(enumIndex(eraParam(""), r.at("era").asString())); }
} // namespace

bool generateAsset(const AssetDefinition& def, DungeonLevel& out, std::string* err) {
    if (!validateAssetDefinition(def, err)) return false;
    const AssetGeneratorInfo& info = *findAssetGenerator(def.generator);
    if (!checkOutput(info, AssetOutput::DungeonLevel, "DungeonLevel", err)) return false;
    const Json r = resolveAssetParams(def);
    DungeonLevelParams p;
    p.seed = def.seed;
    p.era = eraOf(r);
    p.gridWidth = r.at("gridWidth").asInt();
    p.gridDepth = r.at("gridDepth").asInt();
    p.roomCount = r.at("roomCount").asInt();
    p.loops = r.at("loops").asInt();
    p.largeRoomChance = fv(r, "largeRoomChance");
    p.cellSize = fv(r, "cellSize");
    p.corridorLength = fv(r, "corridorLength");
    p.corridorWidth = fv(r, "corridorWidth");
    p.wallHeight = fv(r, "wallHeight");
    p.wallThickness = fv(r, "wallThickness");
    p.portalHeight = fv(r, "portalHeight");
    p.doorChance = fv(r, "doorChance");
    p.ornate = r.at("ornate").asBool();
    p.furnish = r.at("furnish").asBool();
    p.ceilings = r.at("ceilings").asBool();
    p.roomMix.chapel = fv(r, "mixChapel");
    p.roomMix.prison = fv(r, "mixPrison");
    p.roomMix.kitchen = fv(r, "mixKitchen");
    p.roomMix.armory = fv(r, "mixArmory");
    p.roomMix.library = fv(r, "mixLibrary");
    p.roomMix.crypt = fv(r, "mixCrypt");
    p.maxPerType = r.at("maxPerType").asInt();
    p.grandRooms = r.at("grandRooms").asInt();
    p.decay = fv(r, "decay");
    p.crooked = fv(r, "crooked");
    for (const Json& o : r.at("roomTypes").arr) {
        DungeonRoomTypeOverride ov;
        ov.room = static_cast<unsigned>(o.at("room").asInt());
        for (int i = 0; i < kDungeonRoomTypeCount; ++i)
            if (o.at("type").asString() == dungeonRoomTypeName(static_cast<DungeonRoomType>(i)))
                ov.type = static_cast<DungeonRoomType>(i);
        p.roomTypes.push_back(ov);
    }
    return generateDungeonLevel(p, out, err);
}

bool generateAsset(const AssetDefinition& def, CaveLevel& out, std::string* err) {
    if (!validateAssetDefinition(def, err)) return false;
    const AssetGeneratorInfo& info = *findAssetGenerator(def.generator);
    if (!checkOutput(info, AssetOutput::CaveLevel, "CaveLevel", err)) return false;
    const Json r = resolveAssetParams(def);
    CaveLevelParams p;
    p.seed = def.seed;
    p.era = eraOf(r);
    p.chamberCount = r.at("chamberCount").asInt();
    p.loops = r.at("loops").asInt();
    p.spacing = fv(r, "spacing");
    p.minRadius = fv(r, "minRadius");
    p.maxRadius = fv(r, "maxRadius");
    p.heightVariation = fv(r, "heightVariation");
    p.terraceChance = fv(r, "terraceChance");
    p.wetness = fv(r, "wetness");
    p.stoneDensity = fv(r, "stoneDensity");
    p.formations = r.at("formations").asBool();
    p.furnish = r.at("furnish").asBool();
    p.cutawayHeight = fv(r, "cutawayHeight");
    p.voxelSize = fv(r, "voxelSize");
    p.shellThickness = fv(r, "shellThickness");
    p.river = r.at("river").asBool();
    p.crystals = fv(r, "crystals");
    p.mushrooms = fv(r, "mushrooms");
    p.drips = fv(r, "drips");
    p.fog = fv(r, "fog");
    p.atmosphere = fv(r, "atmosphere");
    p.lightShafts = fv(r, "lightShafts");
    p.dust = fv(r, "dust");
    p.caustics = fv(r, "caustics");
    p.detail = fv(r, "detail");
    p.mineShare = fv(r, "mineShare");
    p.timberSpacing = fv(r, "timberSpacing");
    p.rails = r.at("rails").asBool();
    p.carts = fv(r, "carts");
    p.mineStorage = fv(r, "mineStorage");
    p.collapse = fv(r, "collapse");
    p.streamCount = r.at("streamCount").asInt();
    p.lakes = fv(r, "lakes");
    p.lakeSize = fv(r, "lakeSize");
    p.flooded = fv(r, "flooded");
    p.bridges = fv(r, "bridges");
    p.greatHalls = r.at("greatHalls").asInt();
    p.greatRadius = fv(r, "greatRadius");
    p.rugged = fv(r, "rugged");
    return generateCaveLevel(p, out, err);
}

bool generateAsset(const AssetDefinition& def, PropAsset& out, std::string* err) {
    if (!validateAssetDefinition(def, err)) return false;
    const AssetGeneratorInfo& info = *findAssetGenerator(def.generator);
    if (!checkOutput(info, AssetOutput::Prop, "PropAsset", err)) return false;
    const Json r = resolveAssetParams(def);
    if (info.id == "prop.medieval")
        return runPropGenerator<MedievalPropParams, MedievalPropData, MedievalPropKind, medievalPropKindFromName,
                                generateMedievalProp>(info, def, r, out, err);
    if (info.id == "prop.antique")
        return runPropGenerator<AntiquePropParams, AntiquePropData, AntiquePropKind, antiquePropKindFromName,
                                generateAntiqueProp>(info, def, r, out, err);
    if (info.id == "prop.modern")
        return runPropGenerator<ModernPropParams, ModernPropData, ModernPropKind, modernPropKindFromName,
                                generateModernProp>(info, def, r, out, err);
    return bad(err, "generator: no implementation for '" + info.id + "'");
}

} // namespace fuhglgraphics::procedural
