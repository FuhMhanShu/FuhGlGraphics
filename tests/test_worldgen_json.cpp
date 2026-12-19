// WorldGenParams <-> JSON (label "unit", pure CPU, no GL): the file must be complete, the round
// trip bit-exact (the loaded params reproduce the same world hash), the loader strict (typos and
// wrong types are errors, not silent defaults) and the world version recorded and checked.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/procedural/worldgen_json.hpp>

#include <cstdio>
#include <string>

namespace {

using namespace fuhglgraphics::procedural;
namespace io = fuhglgraphics::io;

// the same landscape as tests/test_worldgen_determinism.cpp (so the golden hash applies)
WorldGenParams landscapeParams() {
    WorldGenParams p;
    p.mode = WorldGenParams::Mode::Landscape;
    p.seed = 42u;
    p.worldSize = 120.f;
    p.terrainGrid = 65;
    p.terrainHeight = 12.f;
    p.waterLevel = 0.35f;
    p.treeCount = 40;
    p.bushCount = 25;
    return p;
}

// every enum and nested struct moved away from its default, plus floats that are not exactly
// representable in decimal
WorldGenParams unusualParams() {
    WorldGenParams p = worldPresetParams(7u);
    p.era = Era::Medieval;
    p.civicBuildings = false;
    p.worldSize = 123.456789f;
    p.noiseScale = 0.1f;
    p.seed = 4000000000u; // above INT_MAX: must survive as unsigned
    p.stopAfter = WorldStage::Climate;
    p.houseStyle = HouseStyle::Highrise;
    p.roadSurface = RoadSurface::Dirt;
    p.wetRoads = true;
    p.allowPathCuts = true;
    p.terraceSteps = 5;
    p.importedSnowlineMeters = 1234.5f;
    p.geoBuildingInteriors = true;
    p.roads.era = Era::Antique;
    p.roads.maxExpand = 12345;
    p.roads.bridges.techLevel = 0.123f;
    p.roads.bridges.abutmentBlend = 7.77f;
    p.clutterParams.pebbleCount = 3;
    p.clutterParams.cliffSlope = 1.234f;
    p.wind.baseDir = {0.3f, -0.1f, 0.9f};
    p.wind.gustAmp = 3.25f;
    return p;
}

// two params are "the same" when their complete JSON texts are
std::string text(const WorldGenParams& p) { return worldGenParamsToString(p); }

void testFileLayout() {
    const io::Json j = worldGenParamsToJson(WorldGenParams{});
    CHECK(j.isObject());
    CHECK(j.at("format").asString() == "fuhglgraphics.worldgen");
    CHECK(j.at("worldVersion").asInt() == kWorldVersion);
    CHECK(j.at("params").isObject());
    CHECK(j.at("params").at("mode").asString() == "landscape");
    CHECK(j.at("params").at("roads").isObject());
    CHECK(j.at("params").at("roads").at("bridges").isObject());
    CHECK(j.at("params").at("wind").at("baseDir").size() == 3);
    // the file is complete: far more than a handful of knobs
    CHECK(j.at("params").size() > 80);
    // runtime-only members are not saved
    CHECK(!j.at("params").contains("progress"));
    CHECK(!j.at("params").contains("cancel"));
    CHECK(!j.at("params").contains("stageHooks"));
    CHECK(!j.at("params").contains("importedTerrain"));
    CHECK(!j.at("params").contains("geoFeatures"));
}

void testDefaultsRoundTrip() {
    const WorldGenParams a;
    WorldGenParams b = unusualParams(); // loading must overwrite everything
    std::string err;
    int version = 0;
    CHECK(worldGenParamsFromString(text(a), b, &err, &version));
    CHECK(err.empty());
    CHECK(version == kWorldVersion);
    CHECK(text(a) == text(b));
}

void testUnusualRoundTripIsBitExact() {
    const WorldGenParams a = unusualParams();
    WorldGenParams b;
    std::string err;
    CHECK(worldGenParamsFromString(text(a), b, &err));
    CHECK(text(a) == text(b));
    // spot checks on the actual members (not only on the text)
    CHECK(b.mode == WorldGenParams::Mode::World);
    CHECK(b.seed == 4000000000u);
    CHECK(b.era == Era::Medieval);
    CHECK(b.stopAfter == WorldStage::Climate);
    CHECK(b.houseStyle == HouseStyle::Highrise);
    CHECK(b.roadSurface == RoadSurface::Dirt);
    CHECK(b.worldSize == 123.456789f); // exact, not near
    CHECK(b.noiseScale == 0.1f);
    CHECK(b.roads.era == Era::Antique);
    CHECK(b.roads.maxExpand == 12345);
    CHECK(b.roads.bridges.techLevel == 0.123f);
    CHECK(b.clutterParams.pebbleCount == 3);
    CHECK(b.wind.baseDir.x == 0.3f && b.wind.baseDir.y == -0.1f && b.wind.baseDir.z == 0.9f);
    CHECK(b.wetRoads && b.allowPathCuts && !b.civicBuildings && b.geoBuildingInteriors);
}

// the point of the feature: saved params reproduce the very same world
void testRoundTripKeepsTheWorldHash() {
    const WorldGenParams a = landscapeParams();
    WorldGenParams b;
    std::string err;
    CHECK(worldGenParamsFromString(text(a), b, &err));
    const WorldHash ha = worldHash(generateWorld(a));
    const WorldHash hb = worldHash(generateWorld(b));
    CHECK(ha.exact == hb.exact);
    CHECK(ha.quantized == hb.quantized);
    CHECK(hb.hex() == "ba2a615f535c61b2"); // the golden hash of test_worldgen_determinism
}

void testPartialFileOverridesAPreset() {
    WorldGenParams p = worldPresetParams(11u);
    const WorldGenParams preset = p;
    std::string err;
    CHECK(worldGenParamsFromString(
        R"({"params": {"seed": 99, "roads": {"highwayWidth": 9.5}, "era": "antique"}})", p, &err));
    CHECK(p.seed == 99u);
    CHECK(p.era == Era::Antique);
    CHECK(p.roads.highwayWidth == 9.5f);
    // everything not named keeps the preset value
    CHECK(p.mode == preset.mode);
    CHECK(p.worldSize == preset.worldSize);
    CHECK(p.cityCount == preset.cityCount);
    CHECK(p.roads.countryWidth == preset.roads.countryWidth);
}

void testRuntimeOnlyMembersAreKept() {
    WorldGenParams p = landscapeParams();
    bool called = false;
    p.stageHooks.push_back([&](WorldStage, GeneratedWorld&) { called = true; });
    std::string err;
    CHECK(worldGenParamsFromString(R"({"params": {"seed": 5}})", p, &err));
    CHECK(p.stageHooks.size() == 1); // loading a file does not drop hooks
    CHECK(p.seed == 5u);
    (void)called;
}

// a failed load names the key and leaves `out` untouched
void expectError(const char* json, const char* expectInMessage) {
    WorldGenParams p = landscapeParams();
    const std::string before = text(p);
    std::string err;
    const bool ok = worldGenParamsFromString(json, p, &err);
    CHECK(!ok);
    CHECK(err.find(expectInMessage) != std::string::npos);
    if (err.find(expectInMessage) == std::string::npos)
        std::fprintf(stderr, "  json: %s\n  error was: %s\n", json, err.c_str());
    CHECK(text(p) == before);
}

void testStrictLoading() {
    expectError(R"({"params": {"wrldSize": 100}})", "params.wrldSize: unknown parameter");
    expectError(R"({"params": {"worldSize": "big"}})", "params.worldSize: expected a number");
    expectError(R"({"params": {"terrainGrid": 64.5}})", "params.terrainGrid: expected an integer");
    expectError(R"({"params": {"seed": -1}})", "params.seed: unsigned integer out of range");
    expectError(R"({"params": {"seed": 5000000000}})", "params.seed: unsigned integer out of range");
    expectError(R"({"params": {"treeCount": 1e12}})", "params.treeCount: integer out of range");
    expectError(R"({"params": {"wetRoads": 1}})", "params.wetRoads: expected true or false");
    expectError(R"({"params": {"mode": "ocean"}})", "params.mode: expected one of landscape|city|world");
    expectError(R"({"params": {"era": 1}})", "params.era: expected one of modern|medieval|antique");
    expectError(R"({"params": {"roads": {"bridges": {"techLevl": 1}}}})",
                "params.roads.bridges.techLevl: unknown parameter");
    expectError(R"({"params": {"roads": 5}})", "params.roads: expected an object");
    expectError(R"({"params": {"wind": {"baseDir": [1, 2]}}})",
                "params.wind.baseDir: expected an array of three numbers");
    expectError(R"({"params": {"worldSize": 1e60}})", "params.worldSize: number out of range");
    // a bad key AFTER a good one must still leave `out` untouched (checked inside expectError)
    expectError(R"({"params": {"seed": 77, "bogus": true}})", "params.bogus: unknown parameter");
}

void testFileLevelErrors() {
    expectError("[1, 2]", "expected a JSON object");
    expectError(R"({"worldVersion": 1})", "params: expected an object");
    expectError(R"({"params": []})", "params: expected an object");
    expectError(R"({"format": "something.else", "params": {}})", "format:");
    expectError(R"({"params": {}, "extra": 1})", "extra: unknown key");
    expectError(R"({"worldVersion": 0, "params": {}})", "worldVersion: expected a positive integer");
    expectError(R"({"worldVersion": 1.5, "params": {}})", "worldVersion: expected a positive integer");
    expectError("{ not json", "JSON:");
}

void testWorldVersion() {
    WorldGenParams p;
    std::string err;
    int version = -1;

    // a file without a version is read as the current one
    CHECK(worldGenParamsFromString(R"({"params": {}})", p, &err, &version));
    CHECK(version == kWorldVersion);

    // a file from a newer engine is rejected, with both numbers in the message
    const std::string newer = R"({"worldVersion": )" + std::to_string(kWorldVersion + 1) + R"(, "params": {}})";
    CHECK(!worldGenParamsFromString(newer, p, &err, &version));
    CHECK(err.find("newer than this engine") != std::string::npos);
    CHECK(err.find(std::to_string(kWorldVersion + 1)) != std::string::npos);

    // the version written is the one compiled in
    const io::Json j = worldGenParamsToJson(p);
    CHECK(j.at("worldVersion").asInt() == kWorldVersion);
    CHECK(kWorldVersion >= 1);
}

} // namespace

void runWorldgenJsonTests() {
    testFileLayout();
    testDefaultsRoundTrip();
    testUnusualRoundTripIsBitExact();
    testRoundTripKeepsTheWorldHash();
    testPartialFileOverridesAPreset();
    testRuntimeOnlyMembersAreKept();
    testStrictLoading();
    testFileLevelErrors();
    testWorldVersion();
}
