#include <fuhglgraphics/procedural/asset_catalog.hpp>

#include <fuhglgraphics/procedural/medieval_props.hpp>
#include <fuhglgraphics/procedural/period_props.hpp>

#include <cmath>
#include <cstdint>
#include <cstdio>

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
    if (def.params.isNull()) return true;
    if (!def.params.isObject()) return bad(err, "params: expected an object");
    for (const auto& kv : def.params.obj) {
        const AssetParamSpec* s = findSpec(*info, kv.first);
        if (!s) return bad(err, "params." + kv.first + ": unknown parameter for " + info->id);
        if (!checkParam(*s, kv.second, err)) return false;
    }
    return true;
}

Json resolveAssetParams(const AssetDefinition& def) {
    if (!validateAssetDefinition(def)) return Json{};
    const AssetGeneratorInfo* info = findAssetGenerator(def.generator);
    Json r = jObj();
    for (const AssetParamSpec& s : info->params) {
        const Json* given = def.params.find(s.key);
        r.obj[s.key] = given ? *given : defaultOf(s);
    }
    return r;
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
    const std::string canon = type + "|v" + std::to_string(version) + "|seed" + std::to_string(def.seed) + "|" +
                              io::writeJson(resolveAssetParams(def), 0);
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

bool generateAsset(const AssetDefinition& def, PropAsset& out, std::string* err) {
    if (!validateAssetDefinition(def, err)) return false;
    const AssetGeneratorInfo& info = *findAssetGenerator(def.generator);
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
