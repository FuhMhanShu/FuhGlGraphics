#include <fuhglgraphics/content/generated_asset.hpp>

#include <fuhglgraphics/io/glb_export.hpp>
#include <fuhglgraphics/scene/component.hpp>
#include <fuhglgraphics/scene/scene.hpp>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>

namespace fuhglgraphics::content {
namespace {

namespace pg = procedural;
using fuhgl::render::MeshData;
using io::Json;

constexpr int kImporterFormat = 1; // bump when the derived layout changes
constexpr const char* kInfoFormat = "fuhglgraphics.generated";

Json jStr(const std::string& s) {
    Json j;
    j.type = Json::Type::String;
    j.str = s;
    return j;
}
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

std::string hex16(std::uint64_t v) {
    char buf[20];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(v));
    return buf;
}

bool bad(std::string* err, const std::string& msg) {
    if (err) *err = msg;
    return false;
}

/// One mesh node of the exported scene.
struct Part {
    std::string name;
    MeshData mesh;
    float metallic = 0.f, roughness = 0.6f;
    fuhgl::math::Vec3 emissive{0.f, 0.f, 0.f};
};

void addPart(std::vector<Part>& parts, const char* name, const MeshData& mesh) {
    if (mesh.vertexCount() == 0) return;
    Part p;
    p.name = name;
    p.mesh = mesh;
    parts.push_back(std::move(p));
}

} // namespace

bool buildGeneratedAssetGlb(const pg::AssetDefinition& def, std::vector<unsigned char>& glb, GeneratedAssetInfo* info,
                            std::string* err) {
    std::string msg;
    if (!pg::validateAssetDefinition(def, &msg)) return bad(err, msg);
    const pg::AssetGeneratorInfo& gen = *pg::findAssetGenerator(def.generator);

    std::vector<Part> parts;
    std::uint64_t hash = 0;
    switch (gen.output) {
    case pg::AssetOutput::Prop: {
        pg::PropAsset prop;
        if (!pg::generateAsset(def, prop, &msg)) return bad(err, msg);
        MeshData lod0;
        pg::bakeProp(prop, 0, lod0);
        addPart(parts, def.kind.c_str(), lod0);
        hash = prop.contentHash;
        break;
    }
    case pg::AssetOutput::DungeonLevel: {
        pg::DungeonLevel lvl;
        if (!pg::generateAsset(def, lvl, &msg)) return bad(err, msg);
        addPart(parts, "floors", lvl.floors);
        addPart(parts, "walls", lvl.walls);
        addPart(parts, "trim", lvl.trim);
        if (!lvl.decor.indices.empty()) addPart(parts, "decor", lvl.decor);
        addPart(parts, "ceilings", lvl.ceilings);
        hash = lvl.contentHash;
        break;
    }
    case pg::AssetOutput::CaveLevel: {
        pg::CaveLevel cave;
        if (!pg::generateAsset(def, cave, &msg)) return bad(err, msg);
        // the ten meshes and CaveLevel::materials share one order
        const std::pair<const char*, const MeshData*> meshes[] = {
            {"rock", &cave.rock},       {"floor", &cave.floor},       {"stones", &cave.stones},
            {"formations", &cave.formations}, {"water", &cave.water}, {"flow", &cave.flow},
            {"crystals", &cave.crystals}, {"fungi", &cave.fungi},
            {"timber", &cave.timber}, {"iron", &cave.iron}};
        for (std::size_t i = 0; i < 10; ++i) {
            addPart(parts, meshes[i].first, *meshes[i].second);
            if (meshes[i].second->vertexCount() && i < cave.materials.size()) {
                parts.back().metallic = cave.materials[i].metallic;
                parts.back().roughness = cave.materials[i].roughness;
                parts.back().emissive = cave.materials[i].emissive;
            }
        }
        hash = cave.contentHash;
        break;
    }
    }
    if (parts.empty()) return bad(err, "the generator produced no geometry");

    scene::Scene sc;
    scene::Node& top = sc.root().createChild(def.generator + ":" + def.kind);
    for (const Part& p : parts) {
        scene::Node& n = top.createChild(p.name);
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(nullptr);
        e.meshData = &p.mesh; // the exporter works off the CPU mesh data
        e.metallic = p.metallic;
        e.roughness = p.roughness;
        e.emissive = p.emissive;
    }

    GeneratedAssetInfo meta;
    meta.typeId = pg::assetTypeId(def);
    meta.instanceKey = pg::assetInstanceKey(def);
    meta.generator = def.generator;
    meta.generatorVersion = gen.version;
    meta.stale = pg::assetDefinitionStale(def);
    meta.contentHash = hex16(hash);
    meta.definition = pg::assetDefinitionToJson(def);

    Json extra;
    extra.type = Json::Type::Object;
    extra.obj["format"] = jStr(kInfoFormat);
    extra.obj["formatVersion"] = jNum(kGeneratedAssetInfoVersion);
    extra.obj["typeId"] = jStr(meta.typeId);
    extra.obj["instanceKey"] = jStr(meta.instanceKey);
    extra.obj["generator"] = jStr(meta.generator);
    extra.obj["generatorVersion"] = jNum(meta.generatorVersion);
    extra.obj["stale"] = jBool(meta.stale);
    extra.obj["contentHash"] = jStr(meta.contentHash);
    extra.obj["definition"] = meta.definition;
    Json extras;
    extras.type = Json::Type::Object;
    extras.obj["fuhglgraphics"] = std::move(extra);

    std::vector<unsigned char> bytes;
    if (!io::exportSceneGlbBytes(sc, bytes, nullptr, &msg, &extras)) return bad(err, msg);
    glb = std::move(bytes);
    if (info) *info = std::move(meta);
    return true;
}

bool readGeneratedAssetInfo(const unsigned char* glb, std::size_t size, GeneratedAssetInfo& out, std::string* err) {
    auto le32 = [&](std::size_t at) {
        std::uint32_t v = 0;
        std::memcpy(&v, glb + at, 4);
        return v;
    };
    if (!glb || size < 20 || le32(0) != 0x46546C67u) return bad(err, "not a binary glTF (.glb)");
    const std::uint32_t jsonLen = le32(12);
    if (le32(16) != 0x4E4F534Au || jsonLen > size - 20) return bad(err, "glb: no JSON chunk");
    Json doc;
    std::string perr;
    if (!io::parseJson(std::string(reinterpret_cast<const char*>(glb + 20), jsonLen), doc, &perr))
        return bad(err, "glb JSON: " + perr);
    const Json& x = doc.at("asset").at("extras").at("fuhglgraphics");
    if (!x.isObject() || x.at("format").asString() != kInfoFormat) return bad(err, "glb: not a generated asset (no asset.extras.fuhglgraphics)");
    if (x.at("formatVersion").asInt(0) > kGeneratedAssetInfoVersion)
        return bad(err, "glb: generated-asset info version " + std::to_string(x.at("formatVersion").asInt(0)) +
                            " is newer than this engine");
    GeneratedAssetInfo i;
    i.typeId = x.at("typeId").asString();
    i.instanceKey = x.at("instanceKey").asString();
    i.generator = x.at("generator").asString();
    i.generatorVersion = static_cast<unsigned>(x.at("generatorVersion").asInt(0));
    i.stale = x.at("stale").asBool(false);
    i.contentHash = x.at("contentHash").asString();
    i.definition = x.at("definition");
    if (i.typeId.empty() || i.instanceKey.empty() || !i.definition.isObject())
        return bad(err, "glb: incomplete generated-asset info");
    out = std::move(i);
    return true;
}

int generatedAssetImporterVersion() {
    std::string s = "fgasset-importer-" + std::to_string(kImporterFormat) + "-info-" + std::to_string(kGeneratedAssetInfoVersion) +
                    "-definition-" + std::to_string(pg::kAssetDefinitionFormatVersion);
    for (const pg::AssetGeneratorInfo& g : pg::assetGenerators()) s += ";" + g.id + "@" + std::to_string(g.version);
    std::uint64_t h = 1469598103934665603ull;
    for (const unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return static_cast<int>((h ^ (h >> 31)) & 0x7fffffffu);
}

void registerGeneratedAssetImporter(assets::AssetDatabase& db) {
    assets::Importer imp;
    imp.name = "generated_asset";
    imp.version = generatedAssetImporterVersion();
    imp.import = [](assets::ImportContext& ctx) {
        pg::AssetDefinition def;
        std::string err;
        if (!pg::assetDefinitionFromString(std::string(ctx.source.begin(), ctx.source.end()), def, &err)) {
            ctx.error = ctx.path + ": " + err;
            return false;
        }
        if (!buildGeneratedAssetGlb(def, ctx.derived, nullptr, &err)) {
            ctx.error = ctx.path + ": " + err;
            return false;
        }
        return true;
    };
    db.registerImporter(kGeneratedAssetExtension, std::move(imp));
}

} // namespace fuhglgraphics::content
