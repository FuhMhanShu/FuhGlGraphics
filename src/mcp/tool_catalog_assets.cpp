#include "tool_catalog_internal.hpp"

#include "fuhglgraphics/procedural/asset_catalog.hpp"

#include <cstdio>

namespace fuhglgraphics::mcp {
namespace tc {

namespace {

namespace pg = procedural;

io::Json fail(std::string* err, const std::string& msg) {
    if (err) *err = msg;
    return jsonNull();
}

std::string hex16(std::uint64_t v) {
    char buf[20];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(v));
    return buf;
}

const char* typeName(pg::AssetParamSpec::Type t) {
    switch (t) {
    case pg::AssetParamSpec::Type::Int: return "integer";
    case pg::AssetParamSpec::Type::Float: return "number";
    case pg::AssetParamSpec::Type::Bool: return "boolean";
    case pg::AssetParamSpec::Type::Enum: return "enum";
    case pg::AssetParamSpec::Type::RoomRoles: return "room_roles";
    }
    return "";
}

const char* outputName(pg::AssetOutput o) {
    switch (o) {
    case pg::AssetOutput::Prop: return "prop";
    case pg::AssetOutput::DungeonLevel: return "dungeon_level";
    case pg::AssetOutput::CaveLevel: return "cave_level";
    }
    return "";
}

io::Json paramJson(const pg::AssetParamSpec& s) {
    io::Json p = payload({{"key", jsonString(s.key)}, {"type", jsonString(typeName(s.type))}, {"doc", jsonString(s.doc)}});
    switch (s.type) {
    case pg::AssetParamSpec::Type::Bool: p.obj["default"] = jsonBool(s.def != 0.0); break;
    case pg::AssetParamSpec::Type::RoomRoles: {
        p.obj["default"] = jsonArray({});
        std::vector<io::Json> v;
        for (const std::string& n : s.values) v.push_back(jsonString(n));
        p.obj["values"] = jsonArray(std::move(v));
        p.obj["max"] = jsonNumber(s.max);
        break;
    }
    case pg::AssetParamSpec::Type::Enum: {
        p.obj["default"] = jsonString(s.values[static_cast<std::size_t>(s.def)]);
        std::vector<io::Json> v;
        for (const std::string& n : s.values) v.push_back(jsonString(n));
        p.obj["values"] = jsonArray(std::move(v));
        break;
    }
    default:
        p.obj["default"] = jsonNumber(s.def);
        p.obj["min"] = jsonNumber(s.min);
        p.obj["max"] = jsonNumber(s.max);
        break;
    }
    return p;
}

io::Json generatorJson(const pg::AssetGeneratorInfo& g) {
    std::vector<io::Json> kinds, params;
    for (const std::string& k : g.kinds) kinds.push_back(jsonString(k));
    for (const pg::AssetParamSpec& s : g.params) params.push_back(paramJson(s));
    return payload({{"id", jsonString(g.id)},
                    {"title", jsonString(g.title)},
                    {"output", jsonString(outputName(g.output))},
                    {"era", jsonString(pg::eraName(g.era))},
                    {"version", jsonNumber(g.version)},
                    {"kinds", jsonArray(std::move(kinds))},
                    {"params", jsonArray(std::move(params))}});
}

/// Adds one group node `base` holding one child per non-empty mesh. With a bound command stack the whole
/// group is ONE undoable step (AttachSubtreeCommand); without one it is added directly.
int attachGroup(ToolHost& host, const io::Json& a, const std::string& base,
                const std::vector<std::pair<const char*, const MeshData*>>& parts, io::Json& r) {
    r.obj["attached"] = jsonBool(false);
    r.obj["attachedMeshes"] = jsonNumber(0);
    scene::Node* parent = host.scene ? findNode(*host.scene, argStr(a, "parent", "root")) : nullptr;
    if (!parent) {
        r.obj["reason"] = jsonString(host.scene ? "parent node not found" : "no scene in host");
        return 0;
    }
    auto group = std::make_unique<scene::Node>(base);
    group->translation = argVec3(a, "translation", Vec3{0.f, 0.f, 0.f});
    int n = 0;
    for (const auto& p : parts) {
        if (!p.second->vertexCount()) continue;
        if (auto child = makeMeshNode(host, p.first, *p.second, Vec3{0.f, 0.f, 0.f})) {
            group->addChild(std::move(child));
            ++n;
        }
    }
    if (n == 0) {
        r.obj["reason"] = jsonString("no GL mesh resolver in host");
        return 0;
    }
    if (host.commands) {
        std::string msg;
        if (!host.commands->execute(std::make_unique<command::AttachSubtreeCommand>(*host.scene, parent, std::move(group)), &msg)) {
            r.obj["reason"] = jsonString(msg);
            return 0;
        }
    } else {
        parent->addChild(std::move(group));
    }
    r.obj["attached"] = jsonBool(true);
    r.obj["attachedMeshes"] = jsonNumber(n);
    r.obj["node"] = jsonString(base);
    r.obj["undoable"] = jsonBool(host.commands != nullptr);
    return n;
}

} // namespace

io::Json tAssetCatalog(const io::Json& a, ToolHost&, std::string* err) {
    const std::string only = argStr(a, "generator");
    std::vector<io::Json> list;
    if (!only.empty()) {
        const pg::AssetGeneratorInfo* g = pg::findAssetGenerator(only);
        if (!g) {
            std::string all;
            for (const pg::AssetGeneratorInfo& x : pg::assetGenerators()) all += (all.empty() ? "" : "|") + x.id;
            return fail(err, "generator: unknown '" + only + "' (" + all + ")");
        }
        list.push_back(generatorJson(*g));
    } else {
        for (const pg::AssetGeneratorInfo& g : pg::assetGenerators()) list.push_back(generatorJson(g));
    }
    return payload({{"formatVersion", jsonNumber(pg::kAssetDefinitionFormatVersion)},
                    {"generators", jsonArray(std::move(list))}});
}

io::Json tAssetGenerate(const io::Json& a, ToolHost& host, std::string* err) {
    if (!a.at("definition").isObject()) return fail(err, "definition: expected an object (the asset definition, see asset_catalog)");
    pg::AssetDefinition def;
    std::string msg;
    if (!pg::assetDefinitionFromJson(a.at("definition"), def, &msg)) return fail(err, msg);
    const pg::AssetGeneratorInfo& info = *pg::findAssetGenerator(def.generator);
    const std::string base = argStr(a, "name", def.generator + "_" + def.kind);

    io::Json r = payload({{"typeId", jsonString(pg::assetTypeId(def))},
                          {"instanceKey", jsonString(pg::assetInstanceKey(def))},
                          {"generator", jsonString(def.generator)},
                          {"generatorVersion", jsonNumber(def.generatorVersion ? def.generatorVersion : info.version)},
                          {"stale", jsonBool(pg::assetDefinitionStale(def))},
                          {"output", jsonString(outputName(info.output))},
                          {"definition", pg::assetDefinitionToJson(def)}});
    const bool attach = argBool(a, "attach", false);

    switch (info.output) {
    case pg::AssetOutput::Prop: {
        pg::PropAsset prop;
        if (!pg::generateAsset(def, prop, &msg)) return fail(err, msg);
        MeshData lod0;
        pg::bakeProp(prop, 0, lod0);
        r.obj["contentHash"] = jsonString(hex16(prop.contentHash));
        r.obj["lods"] = jsonNumber(static_cast<double>(prop.lods.size()));
        r.obj["parts"] = jsonNumber(static_cast<double>(prop.parts.size()));
        r.obj["sockets"] = jsonNumber(static_cast<double>(prop.sockets.size()));
        r.obj["colliders"] = jsonNumber(static_cast<double>(prop.colliders.size()));
        r.obj["lights"] = jsonNumber(static_cast<double>(prop.lights.size()));
        r.obj["mesh"] = meshStats(lod0);
        if (attach) attachGroup(host, a, base, {{"mesh", &lod0}}, r);
        break;
    }
    case pg::AssetOutput::DungeonLevel: {
        pg::DungeonLevel lvl;
        if (!pg::generateAsset(def, lvl, &msg)) return fail(err, msg);
        r.obj["contentHash"] = jsonString(hex16(lvl.contentHash));
        r.obj["rooms"] = jsonNumber(static_cast<double>(lvl.rooms.size()));
        r.obj["portals"] = jsonNumber(static_cast<double>(lvl.portals.size()));
        r.obj["props"] = jsonNumber(static_cast<double>(lvl.props.size()));
        r.obj["lights"] = jsonNumber(static_cast<double>(lvl.lights.size()));
        r.obj["floors"] = meshStats(lvl.floors);
        r.obj["walls"] = meshStats(lvl.walls);
        if (attach)
            attachGroup(host, a, base,
                        {{"floors", &lvl.floors}, {"walls", &lvl.walls}, {"trim", &lvl.trim}, {"decor", &lvl.decor}, {"ceilings", &lvl.ceilings}}, r);
        break;
    }
    case pg::AssetOutput::CaveLevel: {
        pg::CaveLevel cave;
        if (!pg::generateAsset(def, cave, &msg)) return fail(err, msg);
        r.obj["contentHash"] = jsonString(hex16(cave.contentHash));
        r.obj["chambers"] = jsonNumber(static_cast<double>(cave.chambers.size()));
        r.obj["tunnels"] = jsonNumber(static_cast<double>(cave.tunnels.size()));
        r.obj["props"] = jsonNumber(static_cast<double>(cave.props.size()));
        r.obj["lights"] = jsonNumber(static_cast<double>(cave.lights.size()));
        r.obj["streams"] = jsonNumber(static_cast<double>(cave.streams.size()));
        r.obj["rock"] = meshStats(cave.rock);
        r.obj["floor"] = meshStats(cave.floor);
        if (attach)
            attachGroup(host, a, base,
                        {{"rock", &cave.rock}, {"floor", &cave.floor}, {"stones", &cave.stones},
                         {"formations", &cave.formations}, {"water", &cave.water}, {"flow", &cave.flow},
                         {"crystals", &cave.crystals}, {"fungi", &cave.fungi}, {"timber", &cave.timber}, {"iron", &cave.iron}},
                        r);
        break;
    }
    }
    return r;
}

} // namespace tc
} // namespace fuhglgraphics::mcp
