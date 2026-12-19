// PA-3a: the generator catalog (CPU only, no GL): stable identity, validated parameters,
// strict JSON round trip, and agreement with the generators it wraps.
#include "test_framework.hpp"

#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/procedural/asset_catalog.hpp>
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
    CHECK(g.size() == 3);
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
        CHECK(info.kinds.size() == 30);
        CHECK(std::set<std::string>(info.kinds.begin(), info.kinds.end()).size() == 30); // unique kind keys
        CHECK(info.params.size() == 7);
        for (const AssetParamSpec& s : info.params) {
            CHECK(!s.key.empty() && !s.doc.empty());
            if (s.type == AssetParamSpec::Type::Enum) CHECK(!s.values.empty());
            if (s.type == AssetParamSpec::Type::Int || s.type == AssetParamSpec::Type::Float) {
                CHECK(s.min <= s.def && s.def <= s.max);
            }
        }
    }
    CHECK(ids.size() == 3);
    CHECK(findAssetGenerator("prop.medieval")->kinds[0] == "trestle_table");
}

// every kind of every generator: valid, JSON round trip, same asset as the generator itself
void everyKind() {
    for (const AssetGeneratorInfo& info : assetGenerators()) {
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
    staleness();
    std::printf("asset_catalog: %d checks, %d failures\n", fuhglgraphicstest::checks(), fuhglgraphicstest::failures());
    return fuhglgraphicstest::failures() ? 1 : 0;
}
