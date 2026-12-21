// PA-3a: the generator catalog (CPU only, no GL): stable identity, validated parameters,
// strict JSON round trip, and agreement with the generators it wraps.
#include "test_framework.hpp"

#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/procedural/asset_catalog.hpp>
#include <fuhglgraphics/procedural/cave_level.hpp>
#include <fuhglgraphics/procedural/dungeon_level.hpp>
#include <fuhglgraphics/procedural/medieval_props.hpp>
#include <fuhglgraphics/procedural/period_props.hpp>

#include <cstdint>
#include <cstdio>
#include <set>
#include <string>

using namespace fuhglgraphics::procedural;
namespace io = fuhglgraphics::io;

namespace {

io::Json num(double v) {
    io::Json j;
    j.type = io::Json::Type::Number;
    j.number = v;
    return j;
}
io::Json str(const std::string& s) {
    io::Json j;
    j.type = io::Json::Type::String;
    j.str = s;
    return j;
}
io::Json boolean(bool b) {
    io::Json j;
    j.type = io::Json::Type::Bool;
    j.boolean = b;
    return j;
}
io::Json object() {
    io::Json j;
    j.type = io::Json::Type::Object;
    return j;
}

AssetDefinition def(const std::string& generator, const std::string& kind, unsigned seed = 1) {
    AssetDefinition d;
    d.generator = generator;
    d.kind = kind;
    d.seed = seed;
    return d;
}

// the hash the wrapped generator gives with the catalog's default parameters
std::uint64_t directHash(const std::string& generator, int kindIndex, unsigned seed) {
    if (generator == "prop.medieval") {
        MedievalPropParams p;
        p.kind = static_cast<MedievalPropKind>(kindIndex);
        p.seed = seed;
        MedievalPropData d;
        return generateMedievalProp(p, d) ? d.contentHash : 0;
    }
    if (generator == "prop.antique") {
        AntiquePropParams p;
        p.kind = static_cast<AntiquePropKind>(kindIndex);
        p.seed = seed;
        AntiquePropData d;
        return generateAntiqueProp(p, d) ? d.contentHash : 0;
    }
    ModernPropParams p;
    p.kind = static_cast<ModernPropKind>(kindIndex);
    p.seed = seed;
    ModernPropData d;
    return generateModernProp(p, d) ? d.contentHash : 0;
}

void catalogShape() {
    const std::vector<AssetGeneratorInfo>& g = assetGenerators();
    CHECK(g.size() == 5);
    CHECK(findAssetGenerator("prop.medieval") != nullptr);
    CHECK(findAssetGenerator("prop.antique") != nullptr);
    CHECK(findAssetGenerator("prop.modern") != nullptr);
    CHECK(findAssetGenerator("prop.sci_fi") == nullptr);
    CHECK(findAssetGenerator("prop.medieval")->version == kMedievalPropGeneratorVersion);
    CHECK(findAssetGenerator("prop.antique")->version == kAntiquePropGeneratorVersion);
    CHECK(findAssetGenerator("prop.modern")->version == kModernPropGeneratorVersion);
    CHECK(findAssetGenerator("prop.medieval")->era == Era::Medieval);
    std::set<std::string> ids;
    for (const AssetGeneratorInfo& info : g) {
        ids.insert(info.id);
        if (info.output != AssetOutput::Prop) {
            CHECK(info.kinds.size() == 1 && info.kinds[0] == "level");
            CHECK(info.params.size() >= 16);
            for (const AssetParamSpec& s : info.params) {
                CHECK(!s.key.empty() && !s.doc.empty());
                if (s.type == AssetParamSpec::Type::Int || s.type == AssetParamSpec::Type::Float)
                    CHECK(s.min <= s.def && s.def <= s.max);
            }
            continue;
        }
        const std::size_t expectedKinds = info.id == "prop.medieval" ? static_cast<std::size_t>(kMedievalPropKindCount) : 30u;
        CHECK(info.kinds.size() == expectedKinds);
        CHECK(std::set<std::string>(info.kinds.begin(), info.kinds.end()).size() == expectedKinds); // unique kind keys
        CHECK(info.params.size() == 7);
        for (const AssetParamSpec& s : info.params) {
            CHECK(!s.key.empty() && !s.doc.empty());
            if (s.type == AssetParamSpec::Type::Enum) CHECK(!s.values.empty());
            if (s.type == AssetParamSpec::Type::Int || s.type == AssetParamSpec::Type::Float) {
                CHECK(s.min <= s.def && s.def <= s.max);
            }
        }
    }
    CHECK(ids.size() == 5);
    CHECK(findAssetGenerator("level.dungeon")->version == kDungeonLevelGeneratorVersion);
    CHECK(findAssetGenerator("level.cave")->version == kCaveLevelGeneratorVersion);
    CHECK(findAssetGenerator("level.dungeon")->output == AssetOutput::DungeonLevel);
    CHECK(findAssetGenerator("level.cave")->output == AssetOutput::CaveLevel);
    CHECK(findAssetGenerator("prop.medieval")->kinds[0] == "trestle_table");
}

// every kind of every generator: valid, JSON round trip, same asset as the generator itself
void everyKind() {
    for (const AssetGeneratorInfo& info : assetGenerators()) {
        if (info.output != AssetOutput::Prop) continue;
        for (std::size_t i = 0; i < info.kinds.size(); ++i) {
            const AssetDefinition d = def(info.id, info.kinds[i], 7u);
            std::string err;
            CHECK(validateAssetDefinition(d, &err));
            CHECK(assetTypeId(d) == info.id + ":" + info.kinds[i]);

            AssetDefinition back;
            CHECK(assetDefinitionFromString(assetDefinitionToString(d), back, &err));
            CHECK(assetDefinitionToString(back) == assetDefinitionToString(d));
            CHECK(assetInstanceKey(back) == assetInstanceKey(d));

            PropAsset viaCatalog, viaReloaded;
            CHECK(generateAsset(d, viaCatalog, &err));
            CHECK(generateAsset(back, viaReloaded, &err));
            CHECK(viaCatalog.contentHash != 0);
            CHECK(viaCatalog.contentHash == viaReloaded.contentHash);
            CHECK(viaCatalog.contentHash == directHash(info.id, static_cast<int>(i), 7u));
            CHECK(viaCatalog.generatorVersion == info.version);
            CHECK(viaCatalog.era == info.era);
        }
    }
}

void seedAndParametersChangeTheAsset() {
    AssetDefinition a = def("prop.medieval", "chest", 1u);
    AssetDefinition b = def("prop.medieval", "chest", 2u);
    AssetDefinition c = a;
    c.params = object();
    c.params.obj["wear"] = num(0.9);
    PropAsset pa, pb, pc;
    CHECK(generateAsset(a, pa) && generateAsset(b, pb) && generateAsset(c, pc));
    CHECK(pa.contentHash != pc.contentHash);                    // wear changes the asset
    CHECK(assetInstanceKey(a) != assetInstanceKey(b));          // seed is part of the key
    CHECK(assetInstanceKey(a) != assetInstanceKey(c));          // so are the parameters
    CHECK(assetInstanceKey(a) != assetInstanceKey(def("prop.medieval", "barrel", 1u)));
    CHECK(assetInstanceKey(a) != assetInstanceKey(def("prop.antique", "arca", 1u)));
    // at least one of the 30 kinds reacts to the seed (the seed is really passed on)
    bool anySeedEffect = false;
    for (const std::string& kind : findAssetGenerator("prop.antique")->kinds) {
        PropAsset x, y;
        generateAsset(def("prop.antique", kind, 1u), x);
        generateAsset(def("prop.antique", kind, 2u), y);
        anySeedEffect = anySeedEffect || x.contentHash != y.contentHash;
    }
    CHECK(anySeedEffect);

    // non-default parameters reach the generator: same asset as the direct call
    AssetDefinition d = def("prop.modern", "desk", 3u);
    d.params = object();
    d.params.obj["scale"] = num(1.75);
    d.params.obj["wood"] = str("walnut");
    d.params.obj["radialSegments"] = num(24);
    d.params.obj["lodCount"] = num(2);
    d.params.obj["lit"] = boolean(false);
    PropAsset viaCatalog;
    CHECK(generateAsset(d, viaCatalog));
    ModernPropParams mp;
    mp.kind = ModernPropKind::Desk;
    mp.seed = 3u;
    mp.scale = 1.75f;
    mp.wood = WoodTone::Walnut;
    mp.radialSegments = 24;
    mp.lodCount = 2;
    mp.lit = false;
    ModernPropData direct;
    CHECK(generateModernProp(mp, direct));
    CHECK(viaCatalog.contentHash == direct.contentHash);
    CHECK(viaCatalog.lods.size() == 2);
}

void instanceKeyIgnoresOmittedDefaults() {
    const AssetDefinition plain = def("prop.medieval", "lantern", 5u);
    AssetDefinition spelled = plain;
    spelled.params = object();
    spelled.params.obj["scale"] = num(1.0);
    spelled.params.obj["variation"] = num(0.5);
    spelled.params.obj["wood"] = str("oak");
    spelled.params.obj["lit"] = boolean(true);
    CHECK(assetInstanceKey(plain) == assetInstanceKey(spelled));
    CHECK(assetInstanceKey(plain).rfind("prop.medieval:lantern@v1#", 0) == 0);
    CHECK(assetInstanceKey(plain).size() == std::string("prop.medieval:lantern@v1#").size() + 16);
    // the version is part of the key: the same definition pinned to the current version is the same key
    AssetDefinition pinned = plain;
    pinned.generatorVersion = kMedievalPropGeneratorVersion;
    CHECK(assetInstanceKey(plain) == assetInstanceKey(pinned));
    // resolved parameters are complete
    const io::Json r = resolveAssetParams(plain);
    CHECK(r.isObject() && r.size() == 7);
    CHECK(r.at("wood").asString() == "oak" && r.at("radialSegments").asInt() == 16 && r.at("lit").asBool());
    // invalid definitions have no identity
    CHECK(assetInstanceKey(def("prop.medieval", "nope")).empty());
    CHECK(assetTypeId(def("nope", "chest")).empty());
    CHECK(resolveAssetParams(def("prop.medieval", "nope")).isNull());
}

void expectInvalid(const AssetDefinition& d, const char* expectInMessage) {
    std::string err;
    CHECK(!validateAssetDefinition(d, &err));
    CHECK(err.find(expectInMessage) != std::string::npos);
    if (err.find(expectInMessage) == std::string::npos)
        std::fprintf(stderr, "  expected \"%s\" in \"%s\"\n", expectInMessage, err.c_str());
    PropAsset out;
    out.id = "keep";
    CHECK(!generateAsset(d, out, nullptr)); // an invalid definition never generates ...
    CHECK(out.id == "keep");                // ... and leaves the output alone
}

void validationNamesTheOffender() {
    expectInvalid(def("prop.martian", "chest"), "generator: unknown 'prop.martian'");
    expectInvalid(def("prop.medieval", "spaceship"), "kind: 'spaceship' is not a prop.medieval kind");
    expectInvalid(def("prop.medieval", "amphora"), "kind: 'amphora' is not a prop.medieval kind"); // antique kind

    auto withParam = [](const char* key, io::Json v) {
        AssetDefinition d = def("prop.medieval", "chest");
        d.params = object();
        d.params.obj[key] = std::move(v);
        return d;
    };
    expectInvalid(withParam("scale", num(9)), "params.scale: 9 is above the maximum 4");
    expectInvalid(withParam("scale", num(0.1)), "params.scale: 0.1 is below the minimum 0.25");
    expectInvalid(withParam("wear", num(-1)), "params.wear: -1 is below the minimum 0");
    expectInvalid(withParam("radialSegments", num(12.5)), "params.radialSegments: expected an integer, got a fraction");
    expectInvalid(withParam("radialSegments", num(5)), "params.radialSegments: 5 is below the minimum 6");
    expectInvalid(withParam("lodCount", num(4)), "params.lodCount: 4 is above the maximum 3");
    expectInvalid(withParam("wood", str("mahogany")), "params.wood: expected one of oak|pine|walnut");
    expectInvalid(withParam("wood", num(1)), "params.wood: expected one of oak|pine|walnut");
    expectInvalid(withParam("lit", num(1)), "params.lit: expected true or false");
    expectInvalid(withParam("scale", str("big")), "params.scale: expected a number");
    expectInvalid(withParam("colour", str("red")), "params.colour: unknown parameter for prop.medieval");

    AssetDefinition notObject = def("prop.medieval", "chest");
    notObject.params = num(3);
    expectInvalid(notObject, "params: expected an object");

    AssetDefinition future = def("prop.medieval", "chest");
    future.generatorVersion = kMedievalPropGeneratorVersion + 1;
    expectInvalid(future, "is newer than this build");

    // the boundaries themselves are fine
    AssetDefinition edge = def("prop.medieval", "chest");
    edge.params = object();
    edge.params.obj["scale"] = num(0.25);
    edge.params.obj["variation"] = num(1);
    edge.params.obj["radialSegments"] = num(48);
    edge.params.obj["lodCount"] = num(1);
    CHECK(validateAssetDefinition(edge));
    PropAsset p;
    CHECK(generateAsset(edge, p));
    CHECK(p.lods.size() == 1);
}

void expectFileError(const std::string& json, const char* expectInMessage) {
    AssetDefinition out = def("prop.modern", "desk", 99u);
    std::string err;
    const bool ok = assetDefinitionFromString(json, out, &err);
    CHECK(!ok);
    CHECK(err.find(expectInMessage) != std::string::npos);
    if (err.find(expectInMessage) == std::string::npos)
        std::fprintf(stderr, "  json: %s\n  error was: %s\n", json.c_str(), err.c_str());
    CHECK(out.generator == "prop.modern" && out.seed == 99u); // untouched
}

void strictFiles() {
    // a minimal file works: seed, version and params are optional
    AssetDefinition d;
    std::string err;
    CHECK(assetDefinitionFromString(R"({"generator": "prop.antique", "kind": "amphora"})", d, &err));
    CHECK(d.seed == 1u && d.generatorVersion == 0u && d.params.isNull());
    CHECK(assetDefinitionFromString(
        R"({"format": "fuhglgraphics.asset", "formatVersion": 1, "generator": "prop.antique", "generatorVersion": 1,
            "kind": "amphora", "seed": 4000000000, "params": {"wear": 0.5}})", d, &err));
    CHECK(d.seed == 4000000000u && d.generatorVersion == 1u);

    expectFileError("[]", "expected a JSON object");
    expectFileError("{ nope", "JSON:");
    expectFileError(R"({"kind": "chest"})", "generator: expected a string");
    expectFileError(R"({"generator": "prop.medieval"})", "kind: expected a string");
    expectFileError(R"({"generator": "prop.medieval", "kind": "chest", "colour": 1})", "colour: unknown key");
    expectFileError(R"({"format": "x", "generator": "prop.medieval", "kind": "chest"})", "format:");
    expectFileError(R"({"formatVersion": 2, "generator": "prop.medieval", "kind": "chest"})", "formatVersion 2 is newer");
    expectFileError(R"({"formatVersion": 0, "generator": "prop.medieval", "kind": "chest"})", "formatVersion: expected");
    expectFileError(R"({"generator": "prop.medieval", "kind": "chest", "seed": -1})", "seed: expected an unsigned integer");
    expectFileError(R"({"generator": "prop.medieval", "kind": "chest", "seed": 1.5})", "seed: expected an unsigned integer");
    expectFileError(R"({"generator": "prop.medieval", "kind": "chest", "generatorVersion": 0})", "generatorVersion: expected");
    expectFileError(R"({"generator": "prop.medieval", "kind": "chest", "generatorVersion": 99})", "generatorVersion 99 is newer");
    expectFileError(R"({"generator": "prop.medieval", "kind": "chest", "params": {"scale": 9}})", "params.scale: 9 is above");
    expectFileError(R"({"generator": "prop.medieval", "kind": "chest", "params": {"sclae": 1}})", "params.sclae: unknown parameter");
}

void writtenFileIsComplete() {
    AssetDefinition d = def("prop.antique", "oil_lamp", 12u);
    d.params = object();
    d.params.obj["wear"] = num(0.6);
    const io::Json j = assetDefinitionToJson(d);
    CHECK(j.at("format").asString() == "fuhglgraphics.asset");
    CHECK(j.at("formatVersion").asInt() == kAssetDefinitionFormatVersion);
    CHECK(j.at("generator").asString() == "prop.antique");
    CHECK(j.at("generatorVersion").asInt() == static_cast<int>(kAntiquePropGeneratorVersion)); // filled in
    CHECK(j.at("kind").asString() == "oil_lamp");
    CHECK(j.at("seed").asInt() == 12);
    CHECK(j.at("params").size() == 7);               // all parameters, not only the given one
    CHECK(j.at("params").at("wear").asNumber() == 0.6);
    CHECK(assetDefinitionToJson(def("prop.antique", "nope")).isNull());
    CHECK(assetDefinitionToString(def("prop.antique", "nope")) == "null");
}

// the catalog's defaults are the generators' own defaults, so a plain definition builds the same level
void levelsMatchTheGenerators() {
    std::string err;
    AssetDefinition dd = def("level.dungeon", "level", 42u);
    CHECK(validateAssetDefinition(dd, &err));
    CHECK(assetTypeId(dd) == "level.dungeon:level");
    DungeonLevel viaCatalog, direct;
    CHECK(generateAsset(dd, viaCatalog, &err));
    DungeonLevelParams dp;                         // seed 42 is the generator default
    CHECK(generateDungeonLevel(dp, direct, &err));
    CHECK(viaCatalog.contentHash != 0 && viaCatalog.contentHash == direct.contentHash);
    CHECK(viaCatalog.rooms.size() == 9);

    // changed parameters reach the generator; the file round trip keeps them
    AssetDefinition d2 = def("level.dungeon", "level", 9u);
    d2.params = object();
    d2.params.obj["era"] = str("antique");
    d2.params.obj["roomCount"] = num(5);
    d2.params.obj["gridWidth"] = num(4);
    d2.params.obj["gridDepth"] = num(4);
    d2.params.obj["furnish"] = boolean(false);
    d2.params.obj["ceilings"] = boolean(true);
    AssetDefinition back;
    CHECK(assetDefinitionFromString(assetDefinitionToString(d2), back, &err));
    DungeonLevel a, b, c;
    CHECK(generateAsset(d2, a, &err) && generateAsset(back, b, &err));
    DungeonLevelParams p2;
    p2.seed = 9u; p2.era = Era::Antique; p2.roomCount = 5; p2.gridWidth = 4; p2.gridDepth = 4;
    p2.furnish = false; p2.ceilings = true;
    CHECK(generateDungeonLevel(p2, c, &err));
    CHECK(a.contentHash == b.contentHash && a.contentHash == c.contentHash);
    CHECK(a.rooms.size() == 5 && a.props.empty());
    CHECK(assetInstanceKey(dd) != assetInstanceKey(d2));
    CHECK(assetInstanceKey(dd).rfind("level.dungeon:level@v" + std::to_string(kDungeonLevelGeneratorVersion) + "#", 0) == 0);

    // cave: coarse and small, to keep the test fast
    AssetDefinition cd = def("level.cave", "level", 7u);
    cd.params = object();
    cd.params.obj["chamberCount"] = num(3);
    cd.params.obj["voxelSize"] = num(0.6);
    cd.params.obj["river"] = boolean(true);
    cd.params.obj["crystals"] = num(0.5);
    CaveLevel cave, caveBack, caveDirect;
    CHECK(generateAsset(cd, cave, &err));
    CHECK(assetDefinitionFromString(assetDefinitionToString(cd), back, &err));
    CHECK(generateAsset(back, caveBack, &err));
    CaveLevelParams cp;
    cp.seed = 7u; cp.chamberCount = 3; cp.voxelSize = 0.6f; cp.river = true; cp.crystals = 0.5f;
    CHECK(generateCaveLevel(cp, caveDirect, &err));
    CHECK(cave.contentHash != 0);
    CHECK(cave.contentHash == caveBack.contentHash && cave.contentHash == caveDirect.contentHash);
    CHECK(cave.chambers.size() == 3 && !cave.streams.empty());
    CHECK(assetInstanceKey(cd).rfind("level.cave:level@v" + std::to_string(kCaveLevelGeneratorVersion) + "#", 0) == 0);

    // the output type has to match the generator; a mismatch changes nothing
    PropAsset prop;
    prop.id = "keep";
    CHECK(!generateAsset(dd, prop, &err) && err.find("does not produce a PropAsset") != std::string::npos);
    CHECK(prop.id == "keep");
    CHECK(!generateAsset(def("prop.medieval", "chest"), a, &err) && err.find("does not produce a DungeonLevel") != std::string::npos);
    CHECK(!generateAsset(dd, cave, &err) && err.find("does not produce a CaveLevel") != std::string::npos);
    CHECK(!generateAsset(def("level.dungeon", "chest"), a, &err) && err.find("kind: 'chest' is not a level.dungeon kind") != std::string::npos);
}

void levelValidation() {
    auto dungeon = [](const char* key, io::Json v) {
        AssetDefinition d = def("level.dungeon", "level");
        d.params = object();
        d.params.obj[key] = std::move(v);
        return d;
    };
    auto cave = [](const char* key, io::Json v) {
        AssetDefinition d = def("level.cave", "level");
        d.params = object();
        d.params.obj[key] = std::move(v);
        return d;
    };
    auto expectBad = [](const AssetDefinition& d, const char* msg) {
        std::string err;
        CHECK(!validateAssetDefinition(d, &err));
        CHECK(err.find(msg) != std::string::npos);
        if (err.find(msg) == std::string::npos) std::fprintf(stderr, "  expected \"%s\" in \"%s\"\n", msg, err.c_str());
    };
    expectBad(dungeon("gridWidth", num(1)), "params.gridWidth: 1 is below the minimum 2");
    expectBad(dungeon("gridWidth", num(25)), "params.gridWidth: 25 is above the maximum 24");
    expectBad(dungeon("era", str("future")), "params.era: expected one of modern|medieval|antique");
    expectBad(dungeon("roomCount", num(40)), "params.roomCount: 40 is more than gridWidth * gridDepth (36)");
    expectBad(dungeon("portalHeight", num(3.5)), "params.portalHeight: 3.5 is above wallHeight - 0.3 (3.3)");
    expectBad(dungeon("cellSize", num(6)), "params.cellSize: a single-cell room would have only 3.2 m of interior");
    AssetDefinition narrow = dungeon("cellSize", num(7));   // interior 4.2 m: corridors up to 2.6 m
    narrow.params.obj["corridorWidth"] = num(3);
    expectBad(narrow, "params.corridorWidth: 3 is above 2.6");
    expectBad(dungeon("seedless", num(1)), "params.seedless: unknown parameter for level.dungeon");
    expectBad(cave("maxRadius", num(3)), "params.maxRadius: 3 is below minRadius (4)");
    expectBad(cave("cutawayHeight", num(1)), "params.cutawayHeight: 1 is neither 0");
    expectBad(cave("spacing", num(10)), "params.spacing: 10 is below 1.6 * maxRadius (12)");
    expectBad(cave("chamberCount", num(33)), "params.chamberCount: 33 is above the maximum 32");
    expectBad(cave("voxelSize", num(0.1)), "params.voxelSize: 0.1 is below the minimum 0.15");
    expectBad(cave("river", num(1)), "params.river: expected true or false");

    // what validation accepts the generator accepts: both defaults and the corners
    std::string err;
    CHECK(validateAssetDefinition(def("level.dungeon", "level"), &err));
    CHECK(validateAssetDefinition(def("level.cave", "level"), &err));
    CHECK(validateAssetDefinition(cave("cutawayHeight", num(0)), &err));
    CHECK(validateAssetDefinition(cave("cutawayHeight", num(2)), &err));
    CHECK(validateAssetDefinition(dungeon("roomCount", num(36)), &err));
    // a cross-rule failure also stops generation, with the same message
    DungeonLevel lvl;
    CHECK(!generateAsset(dungeon("roomCount", num(40)), lvl, &err) && err.find("gridWidth * gridDepth") != std::string::npos);
}

io::Json roleList(std::initializer_list<std::pair<int, const char*>> items) {
    io::Json a;
    a.type = io::Json::Type::Array;
    for (const auto& it : items) {
        io::Json o = object();
        o.obj["room"] = num(it.first);
        o.obj["type"] = str(it.second);
        a.arr.push_back(o);
    }
    return a;
}

// per-room role overrides: same graph, other roles, strict validation, order-independent identity
void roomRoleOverrides() {
    const AssetDefinition base = def("level.dungeon", "level", 7u);
    DungeonLevel plain;
    CHECK(generateAsset(base, plain));
    // pick two ordinary rooms of the generated level and change them to a role they do not have
    std::vector<unsigned> ordinary;
    for (const DungeonLevelRoom& r : plain.rooms)
        if (r.type != DungeonRoomType::Entrance && r.type != DungeonRoomType::Exit) ordinary.push_back(r.id);
    CHECK(ordinary.size() >= 2);
    const int a = static_cast<int>(ordinary[0]), b = static_cast<int>(ordinary[1]);

    AssetDefinition withRoles = base;
    withRoles.params = object();
    withRoles.params.obj["roomTypes"] = roleList({{b, "workshop"}, {a, "vault"}});
    DungeonLevel changed;
    CHECK(generateAsset(withRoles, changed));
    CHECK(changed.rooms[static_cast<std::size_t>(a)].type == DungeonRoomType::Vault);
    CHECK(changed.rooms[static_cast<std::size_t>(b)].type == DungeonRoomType::Workshop);
    CHECK(changed.rooms[static_cast<std::size_t>(a)].generatedType == plain.rooms[static_cast<std::size_t>(a)].type);
    CHECK(changed.topologyHash == plain.topologyHash); // the graph stays
    CHECK(changed.contentHash != plain.contentHash);   // the furnishing does not

    // the same list in another order is the same asset and the same key (stored sorted)
    AssetDefinition sorted = base;
    sorted.params = object();
    sorted.params.obj["roomTypes"] = roleList({{std::min(a, b), a < b ? "vault" : "workshop"}, {std::max(a, b), a < b ? "workshop" : "vault"}});
    CHECK(assetInstanceKey(sorted) == assetInstanceKey(withRoles));
    // an empty list is the default and keeps the keys of definitions made before the parameter existed
    AssetDefinition empty = base;
    empty.params = object();
    empty.params.obj["roomTypes"] = roleList({});
    CHECK(assetInstanceKey(empty) == assetInstanceKey(base));
    CHECK(assetInstanceKey(base) != assetInstanceKey(withRoles));
    CHECK(assetDefinitionToJson(withRoles).at("params").at("roomTypes").arr.size() == 2);
    CHECK(assetDefinitionToJson(base).at("params").at("roomTypes").arr.empty());

    // file round trip
    AssetDefinition back;
    std::string err;
    CHECK(assetDefinitionFromString(assetDefinitionToString(withRoles), back, &err));
    CHECK(assetInstanceKey(back) == assetInstanceKey(withRoles));

    // refusals name the entry
    auto refused = [&](const io::Json& list, const std::string& expect) {
        AssetDefinition d = base;
        d.params = object();
        d.params.obj["roomTypes"] = list;
        std::string e;
        CHECK(!validateAssetDefinition(d, &e));
        CHECK(e.find(expect) != std::string::npos);
        if (e.find(expect) == std::string::npos) std::printf("  got: %s\n", e.c_str());
    };
    refused(roleList({{2, "vault"}, {2, "hall"}}), "params.roomTypes[1].room: room 2 is listed twice");
    refused(roleList({{0, "vault"}}), "room 0 is the entrance");
    refused(roleList({{2, "exit"}}), "params.roomTypes[0].type: expected one of hall|chamber|storage|vault|workshop");
    refused(roleList({{2, "entrance"}}), "params.roomTypes[0].type");
    refused(roleList({{9, "vault"}}), "params.roomTypes[0].room: 9 is not below roomCount (9)");
    refused(num(3), "params.roomTypes: expected a list");
    {
        io::Json bad = roleList({{2, "vault"}});
        bad.arr[0].obj["extra"] = num(1);
        refused(bad, "params.roomTypes[0].extra: unknown key");
    }
    {
        io::Json frac = roleList({{2, "vault"}});
        frac.arr[0].obj["room"] = num(2.5);
        refused(frac, "params.roomTypes[0].room: expected a room id");
    }
    // a room beyond the rooms that were generated is refused by the generator (roomCount 9 builds 9 rooms, 8 is the last)
    AssetDefinition ok = base;
    ok.params = object();
    ok.params.obj["roomTypes"] = roleList({{8, "storage"}});
    CHECK(validateAssetDefinition(ok));
    // the catalog lists the parameter for the editor and the MCP tools
    bool listed = false;
    for (const AssetParamSpec& sp : findAssetGenerator("level.dungeon")->params)
        if (sp.key == "roomTypes") listed = sp.type == AssetParamSpec::Type::RoomRoles && sp.values.size() == static_cast<std::size_t>(kDungeonRoomTypeCount - 2) && sp.max == 64;
    CHECK(listed);
}

void staleness() {
    AssetDefinition d = def("prop.medieval", "chest");
    CHECK(!assetDefinitionStale(d));               // 0 = current
    d.generatorVersion = kMedievalPropGeneratorVersion;
    CHECK(!assetDefinitionStale(d));               // equal to the current version
    CHECK(!assetDefinitionStale(def("prop.martian", "chest")));
}

} // namespace

int main() {
    catalogShape();
    everyKind();
    seedAndParametersChangeTheAsset();
    instanceKeyIgnoresOmittedDefaults();
    validationNamesTheOffender();
    strictFiles();
    writtenFileIsComplete();
    levelsMatchTheGenerators();
    levelValidation();
    roomRoleOverrides();
    staleness();
    std::printf("asset_catalog: %d checks, %d failures\n", fuhglgraphicstest::checks(), fuhglgraphicstest::failures());
    return fuhglgraphicstest::failures() ? 1 : 0;
}
