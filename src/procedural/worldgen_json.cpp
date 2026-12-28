#include <fuhglgraphics/procedural/worldgen_json.hpp>

#include <cmath>
#include <set>
#include <utility>

// One field list per struct (visit*), used by BOTH directions: the Writer and the Reader walk the
// very same list, so a member cannot be written but not read (or the other way round). A new
// value member of WorldGenParams / RoadGenParams / BridgeParams / ClutterGenParams /
// WindFieldParams must be added to its list below (the round-trip test then covers it as soon
// as it is set to a non-default value there).

namespace fuhglgraphics::procedural {
namespace {

using io::Json;

constexpr const char* kFormat = "fuhglgraphics.worldgen";

// enum names, indexed by the enumerator value (the static_asserts keep them in step)
const char* const kModeNames[] = {"landscape", "city", "world"};
const char* const kEraNames[] = {"modern", "medieval", "antique"};
const char* const kHouseStyleNames[] = {"village", "town", "highrise"};
const char* const kRoadSurfaceNames[] = {"asphalt", "cobble", "paving", "dirt"};
const char* const kStageNames[] = {"terrain", "hydrology", "climate", "settlements",
                                   "vegetation", "life", "city", "done"};
static_assert(static_cast<int>(WorldGenParams::Mode::World) == 2, "kModeNames");
static_assert(static_cast<int>(Era::Antique) == 2, "kEraNames");
static_assert(static_cast<int>(HouseStyle::Highrise) == 2, "kHouseStyleNames");
static_assert(static_cast<int>(RoadSurface::Dirt) == 3, "kRoadSurfaceNames");
static_assert(static_cast<int>(WorldStage::Done) == 7, "kStageNames");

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

/// Walks a field list and writes it into a JSON object.
struct Writer {
    Json& o;

    void field(const char* k, const float& v) { o.obj[k] = jNum(static_cast<double>(v)); }
    void field(const char* k, const int& v) { o.obj[k] = jNum(static_cast<double>(v)); }
    void field(const char* k, const unsigned& v) { o.obj[k] = jNum(static_cast<double>(v)); }
    void field(const char* k, const bool& v) { o.obj[k] = jBool(v); }
    template <class E> void en(const char* k, E& v, const char* const* names, int n) {
        const int i = static_cast<int>(v);
        o.obj[k] = jStr(names[(i >= 0 && i < n) ? i : 0]);
    }
    template <class T> void vec3(const char* k, T& v) {
        Json a = jArr();
        a.arr.push_back(jNum(static_cast<double>(v.x)));
        a.arr.push_back(jNum(static_cast<double>(v.y)));
        a.arr.push_back(jNum(static_cast<double>(v.z)));
        o.obj[k] = std::move(a);
    }
    template <class F> void nested(const char* k, F&& f) {
        Json child = jObj();
        Writer w{child};
        f(w);
        o.obj[k] = std::move(child);
    }
};

/// Walks the same field list and reads it from a JSON object. The first error is kept (`ok` is
/// shared with the nested readers); `finish()` rejects keys that no field asked for.
struct Reader {
    const Json& o;
    std::string* err;
    std::string path; ///< "params." / "params.roads." ... for error messages
    bool& ok;
    std::set<std::string> used;

    void fail(const std::string& key, const std::string& what) {
        if (!ok) return;
        ok = false;
        if (err) *err = path + key + ": " + what;
    }
    const Json* get(const char* k) {
        used.insert(k);
        return ok ? o.find(k) : nullptr;
    }

    void field(const char* k, float& v) {
        const Json* j = get(k);
        if (!j) return;
        if (!j->isNumber()) return fail(k, "expected a number");
        const float f = static_cast<float>(j->number);
        if (!std::isfinite(f)) return fail(k, "number out of range");
        v = f;
    }
    void field(const char* k, int& v) {
        const Json* j = get(k);
        if (!j) return;
        if (!j->isNumber()) return fail(k, "expected an integer");
        const double d = j->number;
        if (d != std::floor(d)) return fail(k, "expected an integer, got a fraction");
        if (d < -2147483648.0 || d > 2147483647.0) return fail(k, "integer out of range");
        v = static_cast<int>(d);
    }
    void field(const char* k, unsigned& v) {
        const Json* j = get(k);
        if (!j) return;
        if (!j->isNumber()) return fail(k, "expected an unsigned integer");
        const double d = j->number;
        if (d != std::floor(d)) return fail(k, "expected an integer, got a fraction");
        if (d < 0.0 || d > 4294967295.0) return fail(k, "unsigned integer out of range");
        v = static_cast<unsigned>(d);
    }
    void field(const char* k, bool& v) {
        const Json* j = get(k);
        if (!j) return;
        if (!j->isBool()) return fail(k, "expected true or false");
        v = j->boolean;
    }
    template <class E> void en(const char* k, E& v, const char* const* names, int n) {
        const Json* j = get(k);
        if (!j) return;
        std::string all;
        if (j->isString()) {
            for (int i = 0; i < n; ++i)
                if (j->str == names[i]) {
                    v = static_cast<E>(i);
                    return;
                }
        }
        for (int i = 0; i < n; ++i) all += std::string(i ? "|" : "") + names[i];
        fail(k, "expected one of " + all);
    }
    template <class T> void vec3(const char* k, T& v) {
        const Json* j = get(k);
        if (!j) return;
        if (!j->isArray() || j->arr.size() != 3 || !j->arr[0].isNumber() || !j->arr[1].isNumber() ||
            !j->arr[2].isNumber())
            return fail(k, "expected an array of three numbers");
        const float x = static_cast<float>(j->arr[0].number);
        const float y = static_cast<float>(j->arr[1].number);
        const float z = static_cast<float>(j->arr[2].number);
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
            return fail(k, "number out of range");
        v.x = x;
        v.y = y;
        v.z = z;
    }
    template <class F> void nested(const char* k, F&& f) {
        const Json* j = get(k);
        if (!j) return;
        if (!j->isObject()) return fail(k, "expected an object");
        Reader r{*j, err, path + k + ".", ok, {}};
        f(r);
        r.finish();
    }
    void finish() {
        if (!ok) return;
        for (const auto& kv : o.obj)
            if (!used.count(kv.first)) return fail(kv.first, "unknown parameter");
    }
};

// ---- field lists (P is const for the Writer, non-const for the Reader) ----

template <class P, class V> void visitBridge(P& b, V& v) {
    v.field("floodMargin", b.floodMargin);
    v.field("deckClearance", b.deckClearance);
    v.field("maxAnchorSearch", b.maxAnchorSearch);
    v.field("ravineDepth", b.ravineDepth);
    v.field("navigableFlow", b.navigableFlow);
    v.field("clearanceRise", b.clearanceRise);
    v.field("woodSpanMax", b.woodSpanMax);
    v.field("archSpanMax", b.archSpanMax);
    v.field("rustic", b.rustic);
    v.field("techLevel", b.techLevel);
    v.field("slabThickness", b.slabThickness);
    v.field("parapetHeight", b.parapetHeight);
    v.field("curbHeight", b.curbHeight);
    v.field("archHeight", b.archHeight);
    v.field("pierEvery", b.pierEvery);
    v.field("pileEvery", b.pileEvery);
    v.field("pylonHeight", b.pylonHeight);
    v.field("cableSag", b.cableSag);
    v.field("hangerEvery", b.hangerEvery);
    v.field("trussHeight", b.trussHeight);
    v.field("maxDeckGrade", b.maxDeckGrade);
    v.field("abutmentDepth", b.abutmentDepth);
    v.field("abutmentSize", b.abutmentSize);
    v.field("abutmentBlend", b.abutmentBlend);
}

template <class P, class V> void visitRoads(P& r, V& v) {
    v.field("seed", r.seed);
    v.en("era", r.era, kEraNames, 3);
    v.nested("bridges", [&](auto& s) { visitBridge(r.bridges, s); });
    v.field("highwayMinImportance", r.highwayMinImportance);
    v.field("desirePathsPerSite", r.desirePathsPerSite);
    v.field("desirePathMinLen", r.desirePathMinLen);
    v.field("desirePathMaxLen", r.desirePathMaxLen);
    v.field("slopeWeight", r.slopeWeight);
    v.field("critSlopeHighway", r.critSlopeHighway);
    v.field("critSlopeCountry", r.critSlopeCountry);
    v.field("critSlopeTrail", r.critSlopeTrail);
    v.field("criticalPenalty", r.criticalPenalty);
    v.field("waterCost", r.waterCost);
    v.field("fordMaxDepth", r.fordMaxDepth);
    v.field("fordMaxFlow", r.fordMaxFlow);
    v.field("fordCost", r.fordCost);
    v.field("swampCost", r.swampCost);
    v.field("forestCost", r.forestCost);
    v.field("rockCost", r.rockCost);
    v.field("existingRoadDiscount", r.existingRoadDiscount);
    v.field("maxExpand", r.maxExpand);
    v.field("minRadiusHighway", r.minRadiusHighway);
    v.field("minRadiusCountry", r.minRadiusCountry);
    v.field("minRadiusTrail", r.minRadiusTrail);
    v.field("highwayWidth", r.highwayWidth);
    v.field("shoulderWidth", r.shoulderWidth);
    v.field("countryWidth", r.countryWidth);
    v.field("trailWidth", r.trailWidth);
    v.field("crownHeight", r.crownHeight);
    v.field("rutDepth", r.rutDepth);
    v.field("rutOffset", r.rutOffset);
    v.field("wornEdge", r.wornEdge);
    v.field("potholes", r.potholes);
    v.field("benchCut", r.benchCut);
    v.field("embankment", r.embankment);
    v.field("blendMargin", r.blendMargin);
    v.field("milestoneEvery", r.milestoneEvery);
    v.field("lanternEvery", r.lanternEvery);
    v.field("lanternRadius", r.lanternRadius);
    v.field("wallMinDrop", r.wallMinDrop);
    v.field("propJitter", r.propJitter);
}

template <class P, class V> void visitClutter(P& c, V& v) {
    v.field("seed", c.seed);
    v.field("maxItems", c.maxItems);
    v.field("minDist", c.minDist);
    v.field("clusterNoiseScale", c.clusterNoiseScale);
    v.field("clusterThreshold", c.clusterThreshold);
    v.field("rockfallCount", c.rockfallCount);
    v.field("pebbleCount", c.pebbleCount);
    v.field("driftwoodCount", c.driftwoodCount);
    v.field("reedCount", c.reedCount);
    v.field("litterPerTree", c.litterPerTree);
    v.field("mushroomPerTree", c.mushroomPerTree);
    v.field("buildingClutterCount", c.buildingClutterCount);
    v.field("roadEdgeClutterCount", c.roadEdgeClutterCount);
    v.field("cliffSlope", c.cliffSlope);
    v.field("maxSlope", c.maxSlope);
}

template <class P, class V> void visitWind(P& w, V& v) {
    v.vec3("baseDir", w.baseDir);
    v.field("baseSpeed", w.baseSpeed);
    v.field("gustAmp", w.gustAmp);
    v.field("gustWavelength", w.gustWavelength);
    v.field("gustSpeed", w.gustSpeed);
    v.field("turbulenceScale", w.turbulenceScale);
    v.field("turbulenceAmp", w.turbulenceAmp);
}

template <class P, class V> void visitParams(P& p, V& v) {
    v.en("mode", p.mode, kModeNames, 3);
    v.field("seed", p.seed);
    v.en("era", p.era, kEraNames, 3);
    v.field("civicBuildings", p.civicBuildings);
    v.field("worldSize", p.worldSize);

    // landscape
    v.field("terrainGrid", p.terrainGrid);
    v.field("terrainHeight", p.terrainHeight);
    v.field("octaves", p.octaves);
    v.field("noiseScale", p.noiseScale);
    v.field("warpStrength", p.warpStrength);
    v.field("heightExponent", p.heightExponent);
    v.field("waterLevel", p.waterLevel);
    v.field("lakeCarve", p.lakeCarve);
    v.field("lakeRadius", p.lakeRadius);
    v.field("erosionDroplets", p.erosionDroplets);
    v.field("thermalPasses", p.thermalPasses);
    v.field("talus", p.talus);
    v.field("treeCount", p.treeCount);
    v.field("bushCount", p.bushCount);
    v.field("vegetationVariants", p.vegetationVariants);
    v.field("coniferShare", p.coniferShare);
    v.field("smoothLimbs", p.smoothLimbs);
    v.field("cityHouseVariants", p.cityHouseVariants);
    v.field("workerThreads", p.workerThreads);
    v.en("stopAfter", p.stopAfter, kStageNames, 8);

    // geo import knobs (the imported data itself is runtime-only and not saved)
    v.field("importedVerticalExaggeration", p.importedVerticalExaggeration);
    v.field("importedWaterMeters", p.importedWaterMeters);
    v.field("importedSnowlineMeters", p.importedSnowlineMeters);
    v.field("geoRivers", p.geoRivers);
    v.field("geoLakes", p.geoLakes);
    v.field("geoRoads", p.geoRoads);
    v.field("geoBuildings", p.geoBuildings);
    v.field("geoFootprintBuildingsOnly", p.geoFootprintBuildingsOnly);
    v.field("geoLanduse", p.geoLanduse);
    v.field("geoBuildingInteriors", p.geoBuildingInteriors);

    v.field("rockCount", p.rockCount);
    v.field("grassBlades", p.grassBlades);
    v.field("treeMinDist", p.treeMinDist);
    v.field("season", p.season);

    // landscape shaping
    v.field("contOcean", p.contOcean);
    v.field("contCoast", p.contCoast);
    v.field("contPlains", p.contPlains);
    v.field("erosionScale", p.erosionScale);
    v.field("pvScale", p.pvScale);
    v.field("pvWeight", p.pvWeight);
    v.field("terraceSteps", p.terraceSteps);
    v.field("terraceStrength", p.terraceStrength);

    // hydrology
    v.field("riverCount", p.riverCount);
    v.field("riverSourceMinH", p.riverSourceMinH);
    v.field("riverDepth", p.riverDepth);
    v.field("riverWidth", p.riverWidth);

    // climate
    v.field("climateMaps", p.climateMaps);
    v.field("tempNoiseScale", p.tempNoiseScale);
    v.field("humidityNoiseScale", p.humidityNoiseScale);
    v.field("lapseRate", p.lapseRate);
    v.field("humidityRiverBoost", p.humidityRiverBoost);

    // settlements and roads
    v.field("settlementCount", p.settlementCount);
    v.field("housesPerSettlement", p.housesPerSettlement);
    v.field("settlementMinDist", p.settlementMinDist);
    v.nested("roads", [&](auto& s) { visitRoads(p.roads, s); });

    // world composition
    v.field("cityCount", p.cityCount);
    v.field("villageCount", p.villageCount);
    v.field("housesPerVillage", p.housesPerVillage);
    v.field("cityPadBlend", p.cityPadBlend);
    v.field("citySiteMargin", p.citySiteMargin);

    // ambient life
    v.field("clutterCount", p.clutterCount);
    v.nested("clutterParams", [&](auto& s) { visitClutter(p.clutterParams, s); });
    v.field("lifeZones", p.lifeZones);
    v.nested("wind", [&](auto& s) { visitWind(p.wind, s); });

    // city
    v.field("cityGrid", p.cityGrid);
    v.field("cellSize", p.cellSize);
    v.field("buildingHeight", p.buildingHeight);
    v.field("houseFootprint", p.houseFootprint);
    v.en("houseStyle", p.houseStyle, kHouseStyleNames, 3);
    v.field("blocksPerDistrict", p.blocksPerDistrict);
    v.field("parkFraction", p.parkFraction);
    v.field("parkBushesPerPlaza", p.parkBushesPerPlaza);
    v.field("maxBacktracks", p.maxBacktracks);
    v.en("roadSurface", p.roadSurface, kRoadSurfaceNames, 4);
    v.field("roadIrregularity", p.roadIrregularity);
    v.field("roadDamage", p.roadDamage);
    v.field("wetRoads", p.wetRoads);
    v.field("allowPathCuts", p.allowPathCuts);
}

} // namespace

Json worldGenParamsToJson(const WorldGenParams& p) {
    Json params = jObj();
    Writer w{params};
    visitParams(p, w);
    Json root = jObj();
    root.obj["format"] = jStr(kFormat);
    root.obj["worldVersion"] = jNum(static_cast<double>(kWorldVersion));
    root.obj["params"] = std::move(params);
    return root;
}

bool worldGenParamsFromJson(const Json& j, WorldGenParams& out, std::string* err,
                            int* worldVersion) {
    auto bad = [&](const std::string& msg) {
        if (err) *err = msg;
        return false;
    };
    if (!j.isObject()) return bad("worldgen file: expected a JSON object");
    for (const auto& kv : j.obj)
        if (kv.first != "format" && kv.first != "worldVersion" && kv.first != "params")
            return bad(kv.first + ": unknown key");
    if (const Json* f = j.find("format")) {
        if (!f->isString() || f->str != kFormat)
            return bad(std::string("format: expected \"") + kFormat + "\"");
    }
    int version = kWorldVersion;
    if (const Json* v = j.find("worldVersion")) {
        if (!v->isNumber() || v->number != std::floor(v->number) || v->number < 1.0 ||
            v->number > 2147483647.0)
            return bad("worldVersion: expected a positive integer");
        version = v->asInt();
        if (version > kWorldVersion)
            return bad("worldVersion " + std::to_string(version) +
                       " is newer than this engine (" + std::to_string(kWorldVersion) + ")");
    }
    const Json* pj = j.find("params");
    if (!pj || !pj->isObject()) return bad("params: expected an object");

    WorldGenParams tmp = out; // absent members keep their value in `out`
    bool ok = true;
    Reader r{*pj, err, "params.", ok, {}};
    visitParams(tmp, r);
    r.finish();
    if (!ok) return false;
    out = std::move(tmp);
    if (worldVersion) *worldVersion = version;
    return true;
}

std::string worldGenParamsToString(const WorldGenParams& p, int indent) {
    return io::writeJson(worldGenParamsToJson(p), indent);
}

bool worldGenParamsFromString(const std::string& text, WorldGenParams& out, std::string* err,
                              int* worldVersion) {
    Json j;
    std::string perr;
    if (!io::parseJson(text, j, &perr)) {
        if (err) *err = "JSON: " + perr;
        return false;
    }
    return worldGenParamsFromJson(j, out, err, worldVersion);
}

} // namespace fuhglgraphics::procedural
