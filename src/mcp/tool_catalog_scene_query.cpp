#include "tool_catalog_internal.hpp"

#include "fuhglgraphics/scene/scene_query.hpp"

#include <fuhgl/render/light.hpp>

#include <algorithm>
#include <cmath>
#include <map>

// B3d: scene_find / scene_select / scene_inspect / scene_query — answered directly from the
// RuntimeView records (flat pre-order array the renderer traverses), no database in between.

namespace fuhglgraphics::mcp {
namespace tc {

namespace {

io::Json vec3Json(const Vec3& v) {
    return jsonArray({jsonNumber(v.x), jsonNumber(v.y), jsonNumber(v.z)});
}

bool vec3Arg(const io::Json& a, const char* k, Vec3& out) {
    const io::Json& v = a.at(k);
    if (v.type != io::Json::Type::Array || v.arr.size() < 3) return false;
    out = argVec3(a, k, Vec3{});
    return true;
}

/// Syncs the runtime view with the graph (cheap when nothing changed) and returns it.
const scene::RuntimeView& freshView(ToolHost& host) {
    host.scene->updateWorldTransforms();
    return host.scene->runtimeView();
}

/// Query fields shared by scene_find and scene_select. false + err on a malformed filter.
bool parseQuery(const io::Json& a, scene::SceneQuery& q, std::string* err) {
    q.nameEquals = argStr(a, "name");
    q.nameContains = argStr(a, "nameContains");
    q.component = argStr(a, "component");
    q.under = argStr(a, "under");
    q.minDepth = std::max(0, argInt(a, "minDepth", 0));
    q.maxDepth = argInt(a, "maxDepth", -1);
    Vec3 lo, hi;
    const bool hasLo = vec3Arg(a, "boxMin", lo), hasHi = vec3Arg(a, "boxMax", hi);
    if (hasLo != hasHi) {
        if (err) *err = "boxMin and boxMax must be given together";
        return false;
    }
    if (hasLo) {
        q.useBox = true;
        q.boxMin = {std::min(lo.x, hi.x), std::min(lo.y, hi.y), std::min(lo.z, hi.z)};
        q.boxMax = {std::max(lo.x, hi.x), std::max(lo.y, hi.y), std::max(lo.z, hi.z)};
    }
    Vec3 c;
    const bool hasC = vec3Arg(a, "center", c);
    const bool hasR = a.at("radius").type == io::Json::Type::Number;
    if (hasC != hasR) {
        if (err) *err = "center and radius must be given together";
        return false;
    }
    if (hasC) {
        q.useSphere = true;
        q.center = c;
        q.radius = std::max(0.f, static_cast<float>(argNum(a, "radius", 0.0)));
    }
    Vec3 from;
    if (vec3Arg(a, "nearTo", from)) {
        q.sortByDistance = true;
        q.from = from;
    }
    const int limit = argInt(a, "limit", 50);
    q.limit = static_cast<std::size_t>(clampInt(limit, 0, 1000)); // 0 = still bounded by 1000 below
    if (q.limit == 0) q.limit = 1000;
    return true;
}

io::Json hitJson(const scene::RuntimeView& view, const scene::SceneHit& h, bool withDistance) {
    const auto& rec = view.records()[h.record];
    const scene::Node& n = *rec.node;
    std::vector<io::Json> kinds;
    for (const std::string& k : scene::componentKinds(n)) kinds.push_back(jsonString(k));
    std::map<std::string, io::Json> m = {
        {"path", jsonString(scene::nodePath(view, h.record))},
        {"name", jsonString(n.name())},
        {"depth", jsonNumber(rec.depth)},
        {"components", jsonArray(std::move(kinds))},
        {"position", vec3Json({rec.world.m[12], rec.world.m[13], rec.world.m[14]})}};
    if (n.hasAabb()) {
        Vec3 mn, mx;
        n.worldAabb(mn, mx);
        m["boundsMin"] = vec3Json(mn);
        m["boundsMax"] = vec3Json(mx);
    }
    if (withDistance) m["distance"] = jsonNumber(h.distance);
    return payload(std::move(m));
}

io::Json componentJson(const scene::Component& c) {
    std::map<std::string, io::Json> m;
    if (const scene::MeshComponent* mc = c.asMesh()) {
        m["kind"] = jsonString("mesh");
        m["entries"] = jsonNumber(static_cast<double>(mc->meshes.size()));
        std::vector<io::Json> es;
        for (std::size_t i = 0; i < mc->meshes.size() && i < 16; ++i) {
            const scene::MeshEntry& e = mc->meshes[i];
            std::map<std::string, io::Json> em = {
                {"hasGpuMesh", jsonBool(e.mesh != nullptr)},
                {"castShadow", jsonBool(e.castShadow)},
                {"albedo", vec3Json(e.albedo)},
                {"metallic", jsonNumber(e.metallic)},
                {"roughness", jsonNumber(e.roughness)},
                {"emissive", vec3Json(e.emissive)}};
            if (e.mesh) {
                em["vertices"] = jsonNumber(static_cast<double>(e.mesh->vertexCount()));
                em["indices"] = jsonNumber(static_cast<double>(e.mesh->indexCount()));
            }
            if (!e.assetRef.empty()) em["assetRef"] = jsonString(e.assetRef);
            if (!e.albedoTexturePath.empty()) em["albedoTexture"] = jsonString(e.albedoTexturePath);
            if (!e.normalMapPath.empty()) em["normalMap"] = jsonString(e.normalMapPath);
            es.push_back(payload(std::move(em)));
        }
        m["meshes"] = jsonArray(std::move(es));
    } else if (const auto* lc = dynamic_cast<const scene::LightComponent*>(&c)) {
        const fuhgl::render::Light& l = lc->light;
        m["kind"] = jsonString("light");
        m["type"] = jsonString(l.type == fuhgl::render::LightType::Directional ? "directional"
                               : l.type == fuhgl::render::LightType::Spot ? "spot" : "point");
        m["color"] = vec3Json({l.color.x, l.color.y, l.color.z});
        m["intensity"] = jsonNumber(l.intensity);
        m["range"] = jsonNumber(l.range);
    } else {
        m["kind"] = jsonString("component"); // other kinds: name only (details via their own tools)
    }
    return payload(std::move(m));
}

} // namespace

io::Json tSceneFind(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    scene::SceneQuery q;
    if (!parseQuery(a, q, err)) return jsonNull();
    const scene::RuntimeView& view = freshView(host);
    std::size_t total = 0;
    const std::vector<scene::SceneHit> hits = scene::findNodes(view, q, &total);
    if (!q.under.empty()) {
        std::uint32_t r = 0;
        if (!scene::resolveNode(view, q.under, r)) { if (err) *err = "under: node not found: " + q.under; return jsonNull(); }
    }
    std::vector<io::Json> nodes;
    for (const scene::SceneHit& h : hits) nodes.push_back(hitJson(view, h, q.sortByDistance));
    return payload({{"total", jsonNumber(static_cast<double>(total))},
                    {"count", jsonNumber(static_cast<double>(nodes.size()))},
                    {"nodes", jsonArray(std::move(nodes))}});
}

io::Json tSceneSelect(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    const std::string mode = argStr(a, "mode", "set");
    if (mode != "set" && mode != "add" && mode != "remove" && mode != "clear" && mode != "get") {
        if (err) *err = "unknown mode: " + mode + " (set|add|remove|clear|get)";
        return jsonNull();
    }
    const scene::RuntimeView& view = freshView(host);
    std::vector<std::string> picked; // canonical paths of the nodes named by `paths` / the query
    const io::Json& paths = a.at("paths");
    if (paths.type == io::Json::Type::Array)
        for (const io::Json& p : paths.arr) {
            std::uint32_t r = 0;
            if (!scene::resolveNode(view, p.asString(), r)) {
                if (err) *err = "node not found: " + p.asString();
                return jsonNull();
            }
            picked.push_back(scene::nodePath(view, r));
        }
    const bool hasFilter = !argStr(a, "name").empty() || !argStr(a, "nameContains").empty() ||
                           !argStr(a, "component").empty() || !argStr(a, "under").empty() ||
                           a.at("boxMin").type == io::Json::Type::Array || a.at("center").type == io::Json::Type::Array;
    if (hasFilter) {
        scene::SceneQuery q;
        if (!parseQuery(a, q, err)) return jsonNull();
        for (const scene::SceneHit& h : scene::findNodes(view, q)) picked.push_back(scene::nodePath(view, h.record));
    }
    auto& sel = host.selection;
    const auto contains = [&](const std::string& p) { return std::find(sel.begin(), sel.end(), p) != sel.end(); };
    if (mode == "clear") {
        sel.clear();
    } else if (mode == "set") {
        sel.clear();
        for (const std::string& p : picked) if (!contains(p)) sel.push_back(p);
    } else if (mode == "add") {
        for (const std::string& p : picked) if (!contains(p)) sel.push_back(p);
    } else if (mode == "remove") {
        sel.erase(std::remove_if(sel.begin(), sel.end(),
                                 [&](const std::string& s) { return std::find(picked.begin(), picked.end(), s) != picked.end(); }),
                  sel.end());
    }
    std::vector<io::Json> list;
    for (const std::string& p : sel) {
        std::uint32_t r = 0;
        list.push_back(jsonObject({{"path", jsonString(p)}, {"exists", jsonBool(scene::resolveNode(view, p, r))}}));
    }
    return payload({{"mode", jsonString(mode)},
                    {"count", jsonNumber(static_cast<double>(sel.size()))},
                    {"selection", jsonArray(std::move(list))}});
}

io::Json tSceneInspect(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    const scene::RuntimeView& view = freshView(host);
    std::string target = argStr(a, "path", argStr(a, "name"));
    if (target.empty()) {
        if (host.selection.empty()) { if (err) *err = "scene_inspect: give path/name or select a node first"; return jsonNull(); }
        target = host.selection.front();
    }
    std::uint32_t r = 0;
    if (!scene::resolveNode(view, target, r)) { if (err) *err = "node not found: " + target; return jsonNull(); }
    const auto& rec = view.records()[r];
    const scene::Node& n = *rec.node;
    std::map<std::string, io::Json> m = {
        {"path", jsonString(scene::nodePath(view, r))},
        {"name", jsonString(n.name())},
        {"depth", jsonNumber(rec.depth)},
        {"translation", vec3Json(n.translation)},
        {"rotation", jsonArray({jsonNumber(n.rotation.x), jsonNumber(n.rotation.y), jsonNumber(n.rotation.z),
                                jsonNumber(n.rotation.w)})},
        {"scale", vec3Json(n.scale)},
        {"worldPosition", vec3Json({rec.world.m[12], rec.world.m[13], rec.world.m[14]})},
        {"childCount", jsonNumber(static_cast<double>(n.childCount()))},
        {"subtreeSize", jsonNumber(static_cast<double>(scene::subtreeEnd(view, r) - r))},
        {"selected", jsonBool(std::find(host.selection.begin(), host.selection.end(), scene::nodePath(view, r)) != host.selection.end())}};
    if (r != 0) m["parent"] = jsonString(scene::nodePath(view, rec.parent));
    std::vector<io::Json> kids;
    for (std::size_t i = 0; i < n.children().size() && i < 50; ++i) kids.push_back(jsonString(n.children()[i]->name()));
    m["children"] = jsonArray(std::move(kids));
    if (n.hasAabb()) {
        Vec3 mn, mx;
        n.worldAabb(mn, mx);
        m["boundsMin"] = vec3Json(mn);
        m["boundsMax"] = vec3Json(mx);
    }
    std::vector<io::Json> comps;
    for (const auto& c : n.components()) comps.push_back(componentJson(*c));
    m["components"] = jsonArray(std::move(comps));
    return payload(std::move(m));
}

io::Json tSceneQuery(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    const scene::RuntimeView& view = freshView(host);
    std::uint32_t first = 0, last = static_cast<std::uint32_t>(view.size());
    const std::string under = argStr(a, "under");
    if (!under.empty()) {
        if (!scene::resolveNode(view, under, first)) { if (err) *err = "under: node not found: " + under; return jsonNull(); }
        last = scene::subtreeEnd(view, first);
    }
    std::map<std::string, int> kinds;
    std::uint32_t maxDepth = 0, geometry = 0;
    bool any = false;
    Vec3 bmin{}, bmax{};
    for (std::uint32_t i = first; i < last; ++i) {
        const auto& rec = view.records()[i];
        maxDepth = std::max(maxDepth, rec.depth - view.records()[first].depth);
        for (const std::string& k : scene::componentKinds(*rec.node)) ++kinds[k];
        if (rec.node->hasAabb()) {
            ++geometry;
            Vec3 mn, mx;
            rec.node->worldAabb(mn, mx);
            if (!any) { bmin = mn; bmax = mx; any = true; }
            else {
                bmin = {std::min(bmin.x, mn.x), std::min(bmin.y, mn.y), std::min(bmin.z, mn.z)};
                bmax = {std::max(bmax.x, mx.x), std::max(bmax.y, mx.y), std::max(bmax.z, mx.z)};
            }
        }
    }
    std::map<std::string, io::Json> comp;
    for (const auto& kv : kinds) comp[kv.first] = jsonNumber(kv.second);
    std::map<std::string, io::Json> m = {
        {"nodes", jsonNumber(static_cast<double>(last - first))},
        {"maxDepth", jsonNumber(maxDepth)},
        {"withBounds", jsonNumber(geometry)},
        {"components", payload(std::move(comp))},
        {"selection", jsonNumber(static_cast<double>(host.selection.size()))}};
    if (any) {
        m["boundsMin"] = vec3Json(bmin);
        m["boundsMax"] = vec3Json(bmax);
    }
    return payload(std::move(m));
}

} // namespace tc
} // namespace fuhglgraphics::mcp
