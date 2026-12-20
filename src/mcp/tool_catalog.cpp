#include "tool_catalog_internal.hpp"

#include "fuhglgraphics/assets/asset_database.hpp"
#include "fuhglgraphics/command/terrain_commands.hpp"
#include "fuhglgraphics/math/deterministic.hpp"
#include "fuhglgraphics/scene/looks.hpp"
#include "fuhglgraphics/scene/solid_shapes.hpp"
#include "fuhglgraphics/weather/weather.hpp"
#include "fuhglgraphics/world/simulation.hpp"
#include "fuhglgraphics/water/sea_state.hpp"

#include <fuhgl/render/light.hpp>

namespace dmath = fuhglgraphics::math::dmath; // P3 constants (kTwoPi) without libm

namespace fuhglgraphics::mcp {
namespace tc {

// --- scene tools -----------------------------------------------------------------------

io::Json tSceneList(const io::Json& /*a*/, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    return payload({{"root", nodeToJson(host.scene->root())}});
}

io::Json tSceneAddNode(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    scene::Node* parent = findNode(*host.scene, argStr(a, "parent", "root"));
    if (!parent) { if (err) *err = "parent not found: " + argStr(a, "parent"); return jsonNull(); }
    std::string name = argStr(a, "name");
    if (name.empty()) name = "node" + std::to_string(parent->childCount() + 1);
    scene::Node* n = createChildTracked(host, parent, name, err); // undoable via host.commands
    if (!n) return jsonNull();
    applyTrsTracked(host, *n, a, err);
    return payload({{"node", jsonString(n->name())}, {"parent", jsonString(parent->name())}});
}

io::Json tSceneRemoveNode(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    const std::string name = argStr(a, "name");
    if (name.empty() || name == "root") { if (err) *err = "cannot remove root"; return jsonNull(); }
    scene::Node* node = findNode(*host.scene, name);
    if (!node || node == &host.scene->root()) {
        if (err) *err = "node not found: " + name;
        return jsonNull();
    }
    if (!removeNodeTracked(host, node, err)) return jsonNull(); // undoable via host.commands
    return payload({{"removed", jsonString(name)}});
}

io::Json tSceneSetTrs(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    scene::Node* n = findNode(*host.scene, argStr(a, "name"));
    if (!n) { if (err) *err = "node not found: " + argStr(a, "name"); return jsonNull(); }
    applyTrsTracked(host, *n, a, err); // one undoable SetTransformCommand via host.commands
    const io::Json j = nodeToJson(*n);
    return payload({{"node", jsonString(n->name())},
                    {"translation", j.at("translation")},
                    {"rotation", j.at("rotation")},
                    {"scale", j.at("scale")}});
}

io::Json tSceneAddShape(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    const std::string shape = argStr(a, "shape", "box");
    const bool solid = scene::isSolidShape(shape); // cylinder | cone | torus | csg (FuhGLCore solids)
    if (shape != "box" && shape != "quad" && shape != "sphere" && !solid) {
        if (err) *err = "unknown shape: " + shape + " (box|quad|sphere|cylinder|cone|torus|csg)";
        return jsonNull();
    }
    scene::Node* parent = findNode(*host.scene, argStr(a, "parent", "root"));
    if (!parent) { if (err) *err = "parent not found: " + argStr(a, "parent"); return jsonNull(); }
    const Vec3 color = argVec3(a, "color", Vec3{0.8f, 0.8f, 0.85f});
    io::Json spec = jsonObject({{"shape", jsonString(shape)},
                                {"color", jsonArray({jsonNumber(color.x), jsonNumber(color.y), jsonNumber(color.z)})}});
    if (shape == "box") {
        const Vec3 he = argVec3(a, "halfExtents", Vec3{0.5f, 0.5f, 0.5f});
        spec.obj["halfExtents"] = jsonArray({jsonNumber(he.x), jsonNumber(he.y), jsonNumber(he.z)});
    } else if (shape == "quad") {
        spec.obj["halfSize"] = jsonNumber(argNum(a, "halfSize", 1.0));
    } else if (shape == "sphere") {
        spec.obj["radius"] = jsonNumber(argNum(a, "radius", 1.0));
    } else {
        // solid shapes: pass the provided members through (the spec parser applies defaults/limits)
        for (const char* k : {"radius", "height", "majorRadius", "minorRadius", "parts", "resolution", "uv"})
            if (a.contains(k)) spec.obj[k] = a.at(k);
    }
    // Resolve the mesh BEFORE the node is created: a failing solid (empty CSG result) must not
    // leave an empty node behind in the scene / undo history.
    std::unique_ptr<fuhgl::render::Mesh> mesh;
    io::Json solidStats;
    if (host.meshResolver && host.meshArena) {
        mesh = host.meshResolver(spec);
    }
    if (solid && (!mesh || !(host.meshResolver && host.meshArena))) {
        // no mesh (no GL host, or the spec is invalid): validate on the CPU for a precise message
        fuhgl::render::MeshData md;
        std::string serr;
        if (!scene::solidMeshDataFromSpec(spec, md, &serr)) {
            if (err) *err = "scene_add_shape: " + serr;
            return jsonNull();
        }
        solidStats = meshStats(md);
    }
    std::string name = argStr(a, "name");
    if (name.empty()) name = shape + std::to_string(parent->childCount() + 1);
    scene::Node* nodePtr = createChildTracked(host, parent, name, err); // undoable via host.commands
    if (!nodePtr) return jsonNull();
    scene::Node& node = *nodePtr;
    applyTrsTracked(host, node, a, err);
    io::Json r = payload({{"node", jsonString(name)}});
    if (mesh) {
        scene::MeshEntry& e = node.attach<scene::MeshComponent>().addMesh(mesh.get());
        e.albedo = color;
        host.meshArena->push_back(std::move(mesh));
        r.obj["attached"] = jsonBool(true);
        return r;
    }
    r.obj["attached"] = jsonBool(false);
    r.obj["meshSpec"] = spec;
    if (solidStats.isObject()) r.obj["mesh"] = solidStats;
    r.obj["reason"] = jsonString("no GL mesh resolver in host");
    return r;
}

io::Json tSceneAddLight(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    const std::string type = argStr(a, "type", "point");
    if (type != "directional" && type != "point" && type != "spot") {
        if (err) *err = "unknown light type: " + type + " (directional|point|spot)";
        return jsonNull();
    }
    const Vec3 color = argVec3(a, "color", Vec3{1.f, 0.9f, 0.7f});
    const float intensity = static_cast<float>(argNum(a, "intensity", 20.0));
    const Vec3 dir = argVec3(a, "direction", Vec3{0.f, -1.f, 0.f});
    scene::Node* parent = findNode(*host.scene, argStr(a, "parent", "root"));
    if (!parent) { if (err) *err = "parent not found: " + argStr(a, "parent"); return jsonNull(); }
    std::string name = argStr(a, "name");
    if (name.empty()) name = "light" + std::to_string(parent->childCount() + 1);
    scene::Node* nodePtr = createChildTracked(host, parent, name, err); // undoable via host.commands
    if (!nodePtr) return jsonNull();
    scene::Node& node = *nodePtr;
    applyTrsTracked(host, node, a, err);
    scene::LightComponent& lc = node.attach<scene::LightComponent>();
    if (type == "directional")
        lc.light = fuhgl::render::Light::directional(dir, color, intensity);
    else if (type == "spot") {
        const float outer = static_cast<float>(argNum(a, "coneOuterDeg", 45.0)) * fuhgl::math::kPi / 180.f;
        lc.light = fuhgl::render::Light::spot(Vec3{0.f, 0.f, 0.f}, dir, color, intensity, outer * 0.8f, outer);
    }
    else
        lc.light = fuhgl::render::Light::point(Vec3{0.f, 0.f, 0.f}, color, intensity,
                                               static_cast<float>(argNum(a, "range", 30.0)));
    return payload({{"node", jsonString(name)}, {"type", jsonString(type)}});
}

// --- deferred-renderer settings tools ----------------------------------------------------

io::Json tRenderListEffects(const io::Json& /*a*/, ToolHost& host, std::string* /*err*/) {
    std::vector<io::Json> fx;
    for (int i = 0; i < render::kEffectCount; ++i) {
        const render::Effect e = static_cast<render::Effect>(i);
        const bool on = host.effects && host.effects->enabled(e);
        fx.push_back(payload({{"name", jsonString(render::effectName(e))},
                              {"index", jsonNumber(i)},
                              {"enabled", jsonBool(on)},
                              {"supported", jsonBool(render::effectSupported(e, host.glMajor, host.glMinor))}}));
    }
    return payload({{"effects", jsonArray(std::move(fx))}});
}

io::Json tRenderGraphInfo(const io::Json& /*a*/, ToolHost& host, std::string* err) {
    if (!host.renderGraph) {
        if (err) *err = "no renderer attached to this tool host";
        return jsonNull();
    }
    const render::RenderGraphInfo info = host.renderGraph();
    auto names = [](const std::vector<std::string>& v) {
        std::vector<io::Json> a;
        for (const std::string& n : v) a.push_back(jsonString(n));
        return jsonArray(std::move(a));
    };
    std::vector<io::Json> passes;
    double cpu = 0.0, gpu = 0.0;
    for (const auto& p : info.passes) {
        if (p.ranLastFrame && p.cpuMs > 0.0) cpu += p.cpuMs;
        if (p.ranLastFrame && p.gpuMs > 0.0) gpu += p.gpuMs;
        passes.push_back(payload({{"name", jsonString(p.name)},
                                  {"inputs", names(p.inputs)},
                                  {"outputs", names(p.outputs)},
                                  {"feedback", jsonBool(p.feedback)},
                                  {"passthrough", jsonBool(p.passthrough)},
                                  {"ranLastFrame", jsonBool(p.ranLastFrame)},
                                  {"cpuMs", jsonNumber(p.cpuMs)},
                                  {"gpuMs", jsonNumber(p.gpuMs)}}));
    }
    std::vector<io::Json> order;
    for (int i : info.order)
        if (i >= 0 && static_cast<std::size_t>(i) < info.passes.size()) order.push_back(jsonString(info.passes[static_cast<std::size_t>(i)].name));
    std::vector<io::Json> res;
    for (const auto& r : info.resources)
        res.push_back(payload({{"name", jsonString(r.name)},
                               {"width", jsonNumber(r.width)},
                               {"height", jsonNumber(r.height)},
                               {"bytes", jsonNumber(static_cast<double>(r.bytes()))},
                               {"external", jsonBool(r.external)},
                               {"aliasOf", jsonString(r.aliasOf)}}));
    io::Json out = payload({{"passes", jsonArray(std::move(passes))},
                            {"executionOrder", jsonArray(std::move(order))},
                            {"resources", jsonArray(std::move(res))},
                            {"totalCpuMs", jsonNumber(cpu)},
                            {"totalGpuMs", jsonNumber(gpu)},
                            {"ownedBytes", jsonNumber(static_cast<double>(info.ownedBytes()))},
                            {"allocatedBytes", jsonNumber(static_cast<double>(info.allocatedBytes))},
                            {"allocatedTextures", jsonNumber(info.allocatedTextures)},
                            {"aliasing", jsonBool(info.aliasing)},
                            {"undeclaredReads", jsonNumber(info.undeclaredReads)}});
    if (host.renderStats) {
        const io::Json extra = host.renderStats();
        if (extra.type == io::Json::Type::Object)
            for (const auto& kv : extra.obj) out.obj[kv.first] = kv.second;
    }
    return out;
}

io::Json tRenderSetEffect(const io::Json& a, ToolHost& host, std::string* err) {
    render::Effect e;
    if (!render::effectFromName(argStr(a, "effect"), e)) {
        if (err) *err = "unknown effect: " + argStr(a, "effect") + " (see render_list_effects)";
        return jsonNull();
    }
    const bool on = argBool(a, "enabled", true);
    if (host.effects) { if (on) host.effects->enable(e); else host.effects->disable(e); }
    return payload({{"effect", jsonString(render::effectName(e))},
                    {"enabled", jsonBool(on)},
                    {"supported", jsonBool(render::effectSupported(e, host.glMajor, host.glMinor))}});
}

io::Json tRenderGetSettings(const io::Json& /*a*/, ToolHost& host, std::string* err) {
    if (!host.effects) { if (err) *err = "no effects target in host"; return jsonNull(); }
    return scene::effectsToJson(*host.effects);
}

io::Json tRenderSetParam(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.effects) { if (err) *err = "no effects target in host"; return jsonNull(); }
    const std::string name = argStr(a, "name");
    if (!a.contains("value")) { if (err) *err = "missing value"; return jsonNull(); }
    if (!scene::setEffectParam(host.effects->params, name, a.at("value"), err)) return jsonNull();
    return payload({{"name", jsonString(name)},
                    {"value", scene::effectParamToJson(host.effects->params, name)}});
}

io::Json tRenderSetParams(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.effects) { if (err) *err = "no effects target in host"; return jsonNull(); }
    const io::Json& p = a.at("params");
    if (p.type != io::Json::Type::Object) { if (err) *err = "params must be an object"; return jsonNull(); }
    int applied = 0;
    for (const auto& kv : p.obj)
        if (scene::setEffectParam(host.effects->params, kv.first, kv.second, err)) ++applied;
    return payload({{"applied", jsonNumber(applied)}, {"settings", scene::effectsToJson(*host.effects)}});
}

// --- G13 water tools ---------------------------------------------------------------------

io::Json waterToJson(const water::WaterSurface& w) {
    std::vector<io::Json> waves;
    for (const water::GerstnerWave& g : w.waves) {
        waves.push_back(payload({{"direction", jsonArray({jsonNumber(g.direction.x), jsonNumber(g.direction.y)})},
                                 {"amplitude", jsonNumber(g.amplitude)},
                                 {"wavelength", jsonNumber(g.wavelength)},
                                 {"speed", jsonNumber(g.speed)},
                                 {"steepness", jsonNumber(g.steepness)}}));
    }
    auto c3 = [](const Vec3& c) { return jsonArray({jsonNumber(c.x), jsonNumber(c.y), jsonNumber(c.z)}); };
    return payload({{"waves", jsonArray(std::move(waves))},
                    {"time", jsonNumber(w.time)},
                    {"deepColor", c3(w.deepColor)}, {"shallowColor", c3(w.shallowColor)},
                    {"foamColor", c3(w.foamColor)},
                    {"fresnelF0", jsonNumber(w.fresnelF0)},
                    {"reflectionStrength", jsonNumber(w.reflectionStrength)},
                    {"distortion", jsonNumber(w.distortion)},
                    {"refractionDistortion", jsonNumber(w.refractionDistortion)},
                    {"foamCrestStart", jsonNumber(w.foamCrestStart)},
                    {"foamCrestSoftness", jsonNumber(w.foamCrestSoftness)},
                    {"shoreFoamWidth", jsonNumber(w.shoreFoamWidth)},
                    {"foamStrength", jsonNumber(w.foamStrength)},
                    {"glintPower", jsonNumber(w.glintPower)},
                    {"detailNormalScale", jsonNumber(w.detailNormalScale)},
                    {"maxWaveHeight", jsonNumber(w.maxWaveHeight())}});
}

io::Json tWaterGetParams(const io::Json& /*a*/, ToolHost& host, std::string* err) {
    if (!host.water) { if (err) *err = "no water surface in host (use water_add_to_scene first)"; return jsonNull(); }
    return waterToJson(*host.water);
}

io::Json tWaterSetParams(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.water) { if (err) *err = "no water surface in host (use water_add_to_scene first)"; return jsonNull(); }
    water::WaterSurface& w = *host.water;
    auto num = [&](const char* k, float& dst) { if (a.contains(k)) dst = static_cast<float>(a.at(k).asNumber(dst)); };
    auto col = [&](const char* k, Vec3& dst) { if (a.contains(k)) dst = argVec3(a, k, dst); };
    col("deepColor", w.deepColor); col("shallowColor", w.shallowColor); col("foamColor", w.foamColor);
    num("fresnelF0", w.fresnelF0); num("reflectionStrength", w.reflectionStrength);
    num("distortion", w.distortion); num("refractionDistortion", w.refractionDistortion);
    num("foamCrestStart", w.foamCrestStart); num("foamCrestSoftness", w.foamCrestSoftness);
    num("shoreFoamWidth", w.shoreFoamWidth); num("foamStrength", w.foamStrength);
    num("glintPower", w.glintPower); num("detailNormalScale", w.detailNormalScale);
    num("time", w.time);
    if (a.contains("waves")) {
        const io::Json& ws = a.at("waves");
        if (ws.isArray()) {
            w.waves.clear();
            for (const io::Json& wj : ws.arr) {
                if (static_cast<int>(w.waves.size()) >= water::WaterSurface::kMaxWaves) break;
                water::GerstnerWave g;
                g.direction = argVec2(wj, "direction", g.direction);
                g.amplitude = static_cast<float>(wj.at("amplitude").asNumber(g.amplitude));
                g.wavelength = static_cast<float>(wj.at("wavelength").asNumber(g.wavelength));
                g.speed = static_cast<float>(wj.at("speed").asNumber(g.speed));
                g.steepness = clampFloat(static_cast<float>(wj.at("steepness").asNumber(g.steepness)), 0.f, 1.f);
                w.waves.push_back(g);
            }
        }
    }
    return waterToJson(w);
}

// G43: physically based sea state -> Gerstner waves (JONSWAP + dispersion + whitecaps)
io::Json tWaterSetSeaState(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.water) { if (err) *err = "no water surface in host (use water_add_to_scene first)"; return jsonNull(); }
    water::SeaState ss;
    if (a.contains("beaufort")) ss.windSpeed = water::beaufortToWindSpeed(static_cast<float>(argNum(a, "beaufort", 4.0)));
    if (a.contains("windSpeed")) ss.windSpeed = clampFloat(static_cast<float>(argNum(a, "windSpeed", ss.windSpeed)), 0.f, 60.f);
    ss.windDirection = argVec2(a, "windDirection", ss.windDirection);
    ss.fetchKm = clampFloat(static_cast<float>(argNum(a, "fetchKm", ss.fetchKm)), 0.01f, 1e5f);
    ss.depth = clampFloat(static_cast<float>(argNum(a, "depth", 0.0)), 0.f, 1e4f);
    ss.swellHeight = clampFloat(static_cast<float>(argNum(a, "swellHeight", 0.0)), 0.f, 20.f);
    ss.swellPeriod = clampFloat(static_cast<float>(argNum(a, "swellPeriod", ss.swellPeriod)), 2.f, 30.f);
    ss.seed = static_cast<unsigned>(clampInt(argInt(a, "seed", 1), 0, 1 << 30));
    const int count = clampInt(argInt(a, "waves", water::WaterSurface::kMaxWaves), 1, water::WaterSurface::kMaxWaves);
    const water::SeaStateStats st = water::applySeaState(*host.water, ss, count);
    return payload({{"significantHeight", jsonNumber(st.significantHeight)},
                    {"peakPeriod", jsonNumber(st.peakPeriod)},
                    {"peakWavelength", jsonNumber(st.peakWavelength)},
                    {"whitecapCoverage", jsonNumber(st.whitecapCoverage)},
                    {"douglas", jsonNumber(st.douglas)},
                    {"douglasName", jsonString(water::douglasName(st.douglas))},
                    {"fullyDeveloped", jsonBool(st.fullyDeveloped)},
                    {"water", waterToJson(*host.water)}});
}

io::Json tWaterAddToScene(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    scene::Node* parent = findNode(*host.scene, argStr(a, "parent", "root"));
    if (!parent) { if (err) *err = "parent not found: " + argStr(a, "parent"); return jsonNull(); }
    const int res = clampInt(argInt(a, "resolution", 96), 16, 256);
    const float size = clampFloat(static_cast<float>(argNum(a, "size", 120.0)), 1.f, 4000.f);
    std::string name = argStr(a, "name");
    if (name.empty()) name = "water" + std::to_string(parent->childCount() + 1);
    scene::Node& node = parent->createChild(name);
    if (a.contains("translation")) node.translation = argVec3(a, "translation", node.translation);
    scene::WaterComponent& wc = node.attach<scene::WaterComponent>();
    bool ready = false;
    if (host.waterCreate) ready = host.waterCreate(wc.surface, res, size);
    host.water = &wc.surface; // subsequent water_* param tools target this surface
    if (host.effects) host.effects->enable(render::Effect::Water);
    return payload({{"node", jsonString(name)},
                    {"resolution", jsonNumber(res)},
                    {"size", jsonNumber(size)},
                    {"ready", jsonBool(ready)},
                    {"note", jsonString(ready ? "GL surface created" : "no waterCreate in host — surface not uploaded yet")}});
}

// --- command history tools (undo/redo over the AI -> MCP -> Command -> Engine seam) -------

io::Json tCommandUndo(const io::Json& /*a*/, ToolHost& host, std::string* err) {
    if (!host.commands) { if (err) *err = "no command stack in host"; return jsonNull(); }
    if (!host.commands->undo(err)) return jsonNull();
    return payload({{"undone", jsonBool(true)},
                    {"depth", jsonNumber(static_cast<double>(host.commands->depth()))},
                    {"canRedo", jsonBool(host.commands->canRedo())}});
}

io::Json tCommandRedo(const io::Json& /*a*/, ToolHost& host, std::string* err) {
    if (!host.commands) { if (err) *err = "no command stack in host"; return jsonNull(); }
    if (!host.commands->redo(err)) return jsonNull();
    return payload({{"redone", jsonBool(true)},
                    {"depth", jsonNumber(static_cast<double>(host.commands->depth()))},
                    {"canUndo", jsonBool(host.commands->canUndo())}});
}

io::Json tCommandLog(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.commands) { if (err) *err = "no command stack in host"; return jsonNull(); }
    const std::size_t limit = static_cast<std::size_t>(clampInt(static_cast<int>(argNum(a, "limit", 32)), 1, 1024));
    const std::vector<command::LogEntry>& log = host.commands->log();
    const std::size_t first = log.size() > limit ? log.size() - limit : 0;
    std::vector<io::Json> entries;
    for (std::size_t i = first; i < log.size(); ++i) {
        const command::LogEntry& e = log[i];
        entries.push_back(payload({{"sequence", jsonNumber(static_cast<double>(e.sequence))},
                                   {"command", jsonString(e.command)},
                                   {"action", jsonString(e.action == command::LogEntry::Action::Undo
                                                             ? "undo"
                                                             : e.action == command::LogEntry::Action::Redo
                                                                 ? "redo"
                                                                 : "execute")},
                                   {"ok", jsonBool(e.ok)},
                                   {"err", jsonString(e.err)}}));
    }
    return payload({{"entries", jsonArray(std::move(entries))},
                    {"depth", jsonNumber(static_cast<double>(host.commands->depth()))},
                    {"canUndo", jsonBool(host.commands->canUndo())},
                    {"canRedo", jsonBool(host.commands->canRedo())}});
}

// --- world simulation + weather tools (13d: MCP query/control on the command seam) ---------

/// @brief True when the host has a simulation with a grid. A host offers the simulation object from the start, but the
/// grid exists only after `sim_init` (or `sim_load`) — the tools say so instead of working on nothing.
bool simReady(ToolHost& host, std::string* err) {
    if (!host.simulation) {
        if (err) *err = "no simulation in host (this host does not offer one)";
        return false;
    }
    if (host.simulation->width() <= 0) {
        if (err) *err = "simulation not started: call sim_init first (or generate a world and pass it as \"world\")";
        return false;
    }
    return true;
}

io::Json tSimStats(const io::Json& /*a*/, ToolHost& host, std::string* err) {
    if (!simReady(host, err)) return jsonNull();
    const world::SimStats s = host.simulation->stats();
    return payload({{"steps", jsonNumber(static_cast<double>(s.steps))},
                    {"cells", jsonNumber(s.cells)},
                    {"waterCells", jsonNumber(s.waterCells)},
                    {"burningCells", jsonNumber(s.burningCells)},
                    {"burntCells", jsonNumber(s.burntCells)},
                    {"strikes", jsonNumber(s.strikes)},
                    {"ignitions", jsonNumber(s.ignitions)},
                    {"meanMoisture", jsonNumber(s.meanMoisture)},
                    {"meanSurfaceWet", jsonNumber(s.meanSurfaceWet)},
                    {"meanVegetation", jsonNumber(s.meanVegetation)},
                    {"paused", jsonBool(host.simulation->paused())},
                    {"hash", jsonNumber(static_cast<double>(host.simulation->hash()))}});
}

io::Json tSimGetCell(const io::Json& a, ToolHost& host, std::string* err) {
    if (!simReady(host, err)) return jsonNull();
    const float x = static_cast<float>(argNum(a, "x", 0.0));
    const float z = static_cast<float>(argNum(a, "z", 0.0));
    return payload({{"x", jsonNumber(x)}, {"z", jsonNumber(z)},
                    {"moisture", jsonNumber(host.simulation->fieldAt(host.simulation->moisture(), x, z))},
                    {"surfaceWet", jsonNumber(host.simulation->fieldAt(host.simulation->surfaceWet(), x, z))},
                    {"vegetation", jsonNumber(host.simulation->fieldAt(host.simulation->vegetation(), x, z))},
                    {"fire", jsonNumber(host.simulation->fieldAt(host.simulation->fire(), x, z))},
                    {"char", jsonNumber(host.simulation->fieldAt(host.simulation->charMap(), x, z))}});
}

/// @brief Applies the provided SimParams subset of `a` onto `p` (missing members keep
/// their value). Returns true when at least one member was present.
bool applySimParams(const io::Json& a, world::SimParams& p) {
    bool any = false;
    const auto num = [&](const char* k, float& v) {
        if (a.contains(k)) { v = static_cast<float>(argNum(a, k, v)); any = true; }
    };
    num("rainSoak", p.rainSoak); num("surfaceWetRate", p.surfaceWetRate);
    num("surfaceDryRate", p.surfaceDryRate); num("evaporation", p.evaporation);
    num("fieldCapacity", p.fieldCapacity); num("runoffRate", p.runoffRate);
    num("channelMoisture", p.channelMoisture); num("canopyShade", p.canopyShade);
    num("growthRate", p.growthRate); num("wiltMoisture", p.wiltMoisture);
    num("wiltRate", p.wiltRate); num("ignitionMoisture", p.ignitionMoisture);
    num("spreadRate", p.spreadRate); num("windSpread", p.windSpread);
    num("burnRate", p.burnRate); num("heatDrying", p.heatDrying);
    num("minFuel", p.minFuel);
    return any;
}

io::Json tSimSetParams(const io::Json& a, ToolHost& host, std::string* err) {
    if (!simReady(host, err)) return jsonNull();
    world::WorldSimulation& sim = *host.simulation;
    const world::SimParams before = sim.params(); // captured BEFORE the live mutation
    world::SimParams p = before;
    if (!applySimParams(a, p)) { if (err) *err = "no known parameter in arguments"; return jsonNull(); }
    if (host.commands) { // undoable: redo applies `p`, undo restores `before`
        host.commands->execute(std::make_unique<command::LambdaCommand>(
            "simSetParams", [&sim, p](std::string*) { sim.setParams(p); return true; },
            [&sim, before]() { sim.setParams(before); }), err);
    } else {
        sim.setParams(p); // backwards compatible: direct mutation, no undo
    }
    return payload({{"applied", jsonBool(true)}, {"undoable", jsonBool(host.commands != nullptr)}});
}

io::Json tSimStep(const io::Json& a, ToolHost& host, std::string* err) {
    if (!simReady(host, err)) return jsonNull();
    world::WorldSimulation& sim = *host.simulation;
    const int steps = clampInt(argInt(a, "steps", 1), 1, 1000);
    const float dt = static_cast<float>(argNum(a, "dt", sim.params().fixedDt));
    // advanceWeather: let the bound weather system run alongside (hosts without a renderer have nobody who
    // ticks it, so a `weather_set` transition would never arrive); the editor ticks it in real time itself.
    const bool advance = argBool(a, "advanceWeather", false) && host.weather != nullptr;
    auto inputs = [&]() {
        world::SimInputs in;
        if (host.weather) in = world::SimInputs::fromWeather(*host.weather); // the natural drivers
        if (a.contains("rain")) in.rain = static_cast<float>(argNum(a, "rain", in.rain));
        if (a.contains("windSpeed")) in.windSpeed = static_cast<float>(argNum(a, "windSpeed", in.windSpeed));
        if (a.contains("windDirection")) in.windDirection = static_cast<float>(argNum(a, "windDirection", in.windDirection));
        if (a.contains("sun")) in.sun = static_cast<float>(argNum(a, "sun", in.sun));
        if (a.contains("airTemperature")) in.airTemperature = static_cast<float>(argNum(a, "airTemperature", in.airTemperature));
        return in;
    };
    world::SimInputs in = inputs();
    for (int i = 0; i < steps; ++i) {
        if (advance) {
            host.weather->update(dt);
            in = inputs();
        }
        sim.step(in, dt);
    }
    const world::SimStats s = sim.stats();
    return payload({{"stepped", jsonNumber(steps)}, {"dt", jsonNumber(dt)},
                    {"totalSteps", jsonNumber(static_cast<double>(s.steps))},
                    {"burningCells", jsonNumber(s.burningCells)},
                    {"meanMoisture", jsonNumber(s.meanMoisture)}});
}

io::Json tSimIgnite(const io::Json& a, ToolHost& host, std::string* err) {
    if (!simReady(host, err)) return jsonNull();
    const float x = static_cast<float>(argNum(a, "x", 0.0));
    const float z = static_cast<float>(argNum(a, "z", 0.0));
    const bool ignited = host.simulation->ignite(x, z);
    return payload({{"ignited", jsonBool(ignited)},
                    {"x", jsonNumber(x)}, {"z", jsonNumber(z)},
                    {"note", jsonString(ignited ? "fire started"
                                                : "cell refused ignition (wet / no fuel / water)")}});
}

io::Json tSimPause(const io::Json& a, ToolHost& host, std::string* err) {
    if (!simReady(host, err)) return jsonNull();
    host.simulation->setPaused(argBool(a, "paused", true));
    return payload({{"paused", jsonBool(host.simulation->paused())}});
}

io::Json tSimSave(const io::Json& a, ToolHost& host, std::string* err) {
    if (!simReady(host, err)) return jsonNull();
    if (!host.weather) { if (err) *err = "sim_save needs a weather system in host (FGWS stores both)"; return jsonNull(); }
    const std::string path = argStr(a, "path");
    if (path.empty()) { if (err) *err = "missing path"; return jsonNull(); }
    if (!world::saveWorldState(path, *host.simulation, *host.weather, err)) return jsonNull();
    const world::SimStats s = host.simulation->stats();
    return payload({{"saved", jsonBool(true)}, {"path", jsonString(path)},
                    {"steps", jsonNumber(static_cast<double>(s.steps))},
                    {"hash", jsonNumber(static_cast<double>(host.simulation->hash()))}});
}

io::Json tSimLoad(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.simulation) { if (err) *err = "no simulation in host (this host does not offer one)"; return jsonNull(); }
    if (!host.weather) { if (err) *err = "sim_load needs a weather system in host (FGWS stores both)"; return jsonNull(); }
    const std::string path = argStr(a, "path");
    if (path.empty()) { if (err) *err = "missing path"; return jsonNull(); }
    world::WorldSimulation& sim = *host.simulation;
    weather::WeatherSystem& weather = *host.weather;
    if (host.commands) { // undoable: undo restores the state that was live before the load
        std::vector<unsigned char> beforeBlob;
        sim.serialize(beforeBlob);
        host.commands->execute(std::make_unique<command::LambdaCommand>(
            "simLoad",
            [&sim, &weather, path](std::string* e) {
                return world::loadWorldState(path, sim, weather, e);
            },
            [&sim, beforeBlob = std::move(beforeBlob)]() {
                std::string e;
                if (!sim.deserialize(beforeBlob, &e)) std::fprintf(stderr, "sim undo: %s\n", e.c_str());
            }),
            err);
    } else if (!world::loadWorldState(path, sim, weather, err)) {
        return jsonNull();
    }
    const world::SimStats s = sim.stats();
    return payload({{"loaded", jsonBool(true)}, {"path", jsonString(path)},
                    {"steps", jsonNumber(static_cast<double>(s.steps))},
                    {"undoable", jsonBool(host.commands != nullptr)}});
}

io::Json tWeatherGet(const io::Json& /*a*/, ToolHost& host, std::string* err) {
    if (!host.weather) { if (err) *err = "no weather system in host (editor: add a Weather node in the World tab)"; return jsonNull(); }
    const weather::WeatherSystem& w = *host.weather;
    const weather::WeatherParams& p = w.params();
    return payload({{"targetType", jsonString(weather::weatherTypeName(w.targetType()))},
                    {"transitioning", jsonBool(w.isTransitioning())},
                    {"timeOfDay", jsonNumber(w.timeOfDay())},
                    {"cloudCoverage", jsonNumber(p.cloudCoverage)},
                    {"cloudDensity", jsonNumber(p.cloudDensity)},
                    {"fogDensity", jsonNumber(p.fogDensity)},
                    {"rainIntensity", jsonNumber(p.rainIntensity)},
                    {"stormIntensity", jsonNumber(p.stormIntensity)},
                    {"windSpeed", jsonNumber(p.windSpeed)},
                    {"windDirection", jsonNumber(p.windDirection)},
                    {"sunVisibility", jsonNumber(p.sunVisibility)},
                    {"wetness", jsonNumber(p.wetness)}});
}

io::Json tWeatherAdvance(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.weather) { if (err) *err = "no weather system in host (editor: add a Weather node in the World tab)"; return jsonNull(); }
    const double seconds = argNum(a, "seconds", 0.0);
    if (!(seconds > 0.0) || seconds > 86400.0) {
        if (err) *err = "seconds: expected 0 < seconds <= 86400";
        return jsonNull();
    }
    double left = seconds;
    while (left > 1e-6) { // small steps: transitions and the day cycle are smooth, not jumped over
        const float dt = static_cast<float>(std::min(left, 0.5));
        host.weather->update(dt);
        left -= dt;
    }
    return payload({{"advanced", jsonNumber(seconds)}, {"timeOfDay", jsonNumber(host.weather->timeOfDay())},
                    {"targetType", jsonString(weather::weatherTypeName(host.weather->targetType()))},
                    {"transitioning", jsonBool(host.weather->isTransitioning())},
                    {"rainIntensity", jsonNumber(host.weather->params().rainIntensity)},
                    {"wetness", jsonNumber(host.weather->params().wetness)}});
}

io::Json tWeatherSet(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.weather) { if (err) *err = "no weather system in host (editor: add a Weather node in the World tab)"; return jsonNull(); }
    weather::WeatherSystem& w = *host.weather;
    const weather::WeatherParams before = w.params(); // captured BEFORE the live mutation
    weather::WeatherParams p = before;
    bool any = false;
    const auto num = [&](const char* k, float& v, float lo, float hi) {
        if (a.contains(k)) { v = clampFloat(static_cast<float>(argNum(a, k, v)), lo, hi); any = true; }
    };
    num("cloudCoverage", p.cloudCoverage, 0.f, 1.f);
    num("cloudDensity", p.cloudDensity, 0.f, 1.f);
    num("fogDensity", p.fogDensity, 0.f, 0.1f);
    num("rainIntensity", p.rainIntensity, 0.f, 1.f);
    num("stormIntensity", p.stormIntensity, 0.f, 1.f);
    num("windSpeed", p.windSpeed, 0.f, 120.f);
    num("windDirection", p.windDirection, 0.f, dmath::kTwoPi);
    num("sunVisibility", p.sunVisibility, 0.f, 1.f);
    // weather type change (a transition, not an instant swap)
    std::string typeChanged;
    const std::string typeName = argStr(a, "type");
    weather::WeatherType t;
    if (!typeName.empty()) {
        if (!weather::weatherTypeFromName(typeName.c_str(), t)) {
            if (err) *err = "unknown weather type: " + typeName;
            return jsonNull();
        }
        typeChanged = typeName;
    }
    if (!any && typeChanged.empty()) { if (err) *err = "no known parameter in arguments"; return jsonNull(); }
    if (host.commands) { // undoable: redo applies the change, undo restores `before`
        const std::string changed = typeChanged;
        const weather::WeatherType targetType = t;
        host.commands->execute(std::make_unique<command::LambdaCommand>(
            "weatherSet",
            [&w, p, changed, targetType](std::string*) {
                w.setParams(p);
                if (!changed.empty()) w.setTarget(targetType, 5.f);
                return true;
            },
            [&w, before]() { w.setParams(before); }), err);
    } else {
        w.setParams(p);
        if (!typeChanged.empty()) w.setTarget(t, 5.f);
    }
    io::Json r = payload({{"applied", jsonBool(true)}, {"undoable", jsonBool(host.commands != nullptr)}});
    if (!typeChanged.empty()) r.obj["type"] = jsonString(typeChanged);
    return r;
}

// --- material + per-node effect tools (13g: undoable over the command seam) ----------------

io::Json tSceneSetMaterial(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    scene::Node* n = findNode(*host.scene, argStr(a, "name"));
    if (!n) { if (err) *err = "node not found: " + argStr(a, "name"); return jsonNull(); }
    scene::MeshComponent* mc = n->find<scene::MeshComponent>();
    if (mc == nullptr || mc->meshes.empty()) {
        if (err) *err = "node has no MeshComponent: " + argStr(a, "name");
        return jsonNull();
    }
    const int meshIndex = argInt(a, "mesh", 0); // out of range is an error, not a clamp
    if (meshIndex < 0 || meshIndex >= static_cast<int>(mc->meshes.size())) {
        if (err) *err = "scene_set_material: mesh index out of range (0.." +
                        std::to_string(mc->meshes.size() - 1) + ")";
        return jsonNull();
    }
    const bool hasAlbedo = a.contains("albedo"), hasMetallic = a.contains("metallic"),
               hasRoughness = a.contains("roughness"), hasAo = a.contains("ao"),
               hasEmissive = a.contains("emissive");
    if (!hasAlbedo && !hasMetallic && !hasRoughness && !hasAo && !hasEmissive) {
        if (err) *err = "scene_set_material: no material field in arguments";
        return jsonNull();
    }
    auto cmd = std::make_unique<command::SetMaterialCommand>(
        *host.scene, n, static_cast<std::size_t>(meshIndex),
        argVec3(a, "albedo", mc->meshes[static_cast<std::size_t>(meshIndex)].albedo),
        static_cast<float>(argNum(a, "metallic", 0.0)),
        static_cast<float>(argNum(a, "roughness", 0.5)),
        static_cast<float>(argNum(a, "ao", 1.0)),
        argVec3(a, "emissive", mc->meshes[static_cast<std::size_t>(meshIndex)].emissive),
        hasAlbedo, hasMetallic, hasRoughness, hasAo, hasEmissive);
    if (!host.commands) {
        if (!cmd->execute(err)) return jsonNull(); // backwards compatible: no undo
    } else if (!host.commands->execute(std::move(cmd), err)) {
        return jsonNull();
    }
    return payload({{"node", jsonString(n->name())}, {"mesh", jsonNumber(meshIndex)},
                    {"undoable", jsonBool(host.commands != nullptr)}});
}

io::Json tSceneSetTexture(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    scene::Node* n = findNode(*host.scene, argStr(a, "name"));
    if (!n) { if (err) *err = "node not found: " + argStr(a, "name"); return jsonNull(); }
    scene::MeshComponent* mc = n->find<scene::MeshComponent>();
    if (mc == nullptr || mc->meshes.empty()) {
        if (err) *err = "node has no MeshComponent: " + argStr(a, "name");
        return jsonNull();
    }
    const int meshIndex = argInt(a, "mesh", 0);
    if (meshIndex < 0 || meshIndex >= static_cast<int>(mc->meshes.size())) {
        if (err) *err = "scene_set_texture: mesh index out of range (0.." + std::to_string(mc->meshes.size() - 1) + ")";
        return jsonNull();
    }
    const std::string slotName = argStr(a, "slot", "albedo");
    if (slotName != "albedo" && slotName != "normal") {
        if (err) *err = "scene_set_texture: slot must be albedo or normal";
        return jsonNull();
    }
    if (!a.contains("path")) {
        if (err) *err = "scene_set_texture: path is required (an image file, or \"none\" to remove the texture)";
        return jsonNull();
    }
    std::string path = argStr(a, "path");
    if (path == "none") path.clear();
    const fuhgl::Texture* tex = nullptr;
    if (!path.empty() && host.textureResolver) {
        tex = host.textureResolver(path, err);
        if (tex == nullptr) {
            if (err && err->empty()) *err = "scene_set_texture: cannot load " + path;
            return jsonNull();
        }
    }
    auto cmd = std::make_unique<command::SetTextureCommand>(
        *host.scene, n, static_cast<std::size_t>(meshIndex),
        slotName == "normal" ? command::TextureSlot::NormalMap : command::TextureSlot::Albedo, path, tex);
    if (!host.commands) {
        if (!cmd->execute(err)) return jsonNull();
    } else if (!host.commands->execute(std::move(cmd), err)) {
        return jsonNull();
    }
    return payload({{"node", jsonString(n->name())}, {"mesh", jsonNumber(meshIndex)}, {"slot", jsonString(slotName)},
                    {"path", jsonString(path)}, {"attached", jsonBool(path.empty() || tex != nullptr)},
                    {"undoable", jsonBool(host.commands != nullptr)}});
}

io::Json tSceneSetEffect(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    scene::Node* n = findNode(*host.scene, argStr(a, "name", "root"));
    if (!n) { if (err) *err = "node not found: " + argStr(a, "name"); return jsonNull(); }
    fuhglgraphics::render::Effect e;
    if (!fuhglgraphics::render::effectFromName(argStr(a, "effect"), e)) {
        if (err) *err = "unknown effect: " + argStr(a, "effect");
        return jsonNull();
    }
    auto cmd = std::make_unique<command::SetEffectEnabledCommand>(*host.scene, n, e,
                                                                  argBool(a, "enabled", true));
    if (!host.commands) {
        if (!cmd->execute(err)) return jsonNull();
    } else if (!host.commands->execute(std::move(cmd), err)) {
        return jsonNull();
    }
    return payload({{"node", jsonString(n->name())}, {"effect", jsonString(argStr(a, "effect"))},
                    {"enabled", jsonBool(argBool(a, "enabled", true))},
                    {"undoable", jsonBool(host.commands != nullptr)}});
}

io::Json tRenderListLooks(const io::Json& /*a*/, ToolHost& /*host*/, std::string* /*err*/) {
    std::vector<io::Json> out;
    for (const scene::Look& l : scene::looks()) {
        std::vector<io::Json> fx;
        for (render::Effect e : l.effects) fx.push_back(jsonString(render::effectName(e)));
        std::vector<io::Json> ps;
        for (const auto& p : l.params) ps.push_back(payload({{"param", jsonString(p.first)}, {"value", jsonNumber(p.second)}}));
        out.push_back(payload({{"name", jsonString(l.name)}, {"title", jsonString(l.title)},
                               {"description", jsonString(l.description)}, {"effects", jsonArray(std::move(fx))},
                               {"params", jsonArray(std::move(ps))}}));
    }
    return payload({{"looks", jsonArray(std::move(out))}});
}

io::Json tSceneApplyLook(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    scene::Node* n = findNode(*host.scene, argStr(a, "name", "root"));
    if (!n) { if (err) *err = "node not found: " + argStr(a, "name"); return jsonNull(); }
    auto cmd = std::make_unique<command::ApplyLookCommand>(*host.scene, n, argStr(a, "look"));
    if (!host.commands) {
        if (!cmd->execute(err)) return jsonNull();
    } else if (!host.commands->execute(std::move(cmd), err)) {
        return jsonNull();
    }
    return payload({{"node", jsonString(n->name())}, {"look", jsonString(argStr(a, "look"))},
                    {"undoable", jsonBool(host.commands != nullptr)}});
}

io::Json tSceneSetEffectParam(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    scene::Node* n = findNode(*host.scene, argStr(a, "name", "root"));
    if (!n) { if (err) *err = "node not found: " + argStr(a, "name"); return jsonNull(); }
    if (!a.contains("value")) { if (err) *err = "missing value"; return jsonNull(); }
    auto cmd = std::make_unique<command::SetEffectParamCommand>(*host.scene, n, argStr(a, "param"),
                                                                a.at("value"));
    if (!host.commands) {
        if (!cmd->execute(err)) return jsonNull();
    } else if (!host.commands->execute(std::move(cmd), err)) {
        return jsonNull();
    }
    return payload({{"node", jsonString(n->name())}, {"param", jsonString(argStr(a, "param"))},
                    {"undoable", jsonBool(host.commands != nullptr)}});
}

// --- terrain tools (13f: query + undoable brush edits on a TerrainComponent heightmap) -----

/// @brief Depth-first search for the first TerrainComponent in `n`'s subtree
/// (terrain nodes often wrap the component one or two levels deeper).
scene::TerrainComponent* findTerrainIn(scene::Node& n) {
    if (scene::TerrainComponent* t = n.find<scene::TerrainComponent>()) return t;
    for (const auto& c : n.children())
        if (scene::TerrainComponent* t = findTerrainIn(*c)) return t;
    return nullptr;
}

io::Json tTerrainQuery(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    scene::Node* n = findNode(*host.scene, argStr(a, "name"));
    if (!n) { if (err) *err = "node not found: " + argStr(a, "name"); return jsonNull(); }
    const scene::TerrainComponent* t = findTerrainIn(*n);
    if (!t) { if (err) *err = "node has no TerrainComponent: " + argStr(a, "name"); return jsonNull(); }
    io::Json r = payload({{"node", jsonString(n->name())},
                          {"gridW", jsonNumber(t->gridW)}, {"gridH", jsonNumber(t->gridH)},
                          {"sizeX", jsonNumber(t->sizeX)}, {"sizeZ", jsonNumber(t->sizeZ)},
                          {"heightScale", jsonNumber(t->heightScale)},
                          {"cellSize", jsonNumber(t->sizeX / std::max(1, t->gridW - 1))}});
    if (a.contains("x") || a.contains("z")) { // optional height probe (node-local coords)
        const float x = static_cast<float>(argNum(a, "x", 0.0));
        const float z = static_cast<float>(argNum(a, "z", 0.0));
        r.obj["heightAt"] = jsonNumber(t->heightAt(x, z));
    }
    return r;
}

io::Json tTerrainBrush(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    scene::Node* n = findNode(*host.scene, argStr(a, "name"));
    if (!n) { if (err) *err = "node not found: " + argStr(a, "name"); return jsonNull(); }
    scene::TerrainComponent* t = findTerrainIn(*n); // the command mutates + undo restores
    if (!t) { if (err) *err = "node has no TerrainComponent: " + argStr(a, "name"); return jsonNull(); }
    const std::string mode = argStr(a, "mode", "raise");
    command::TerrainBrushMode m;
    if (mode == "raise") m = command::TerrainBrushMode::Raise;
    else if (mode == "lower") m = command::TerrainBrushMode::Lower;
    else if (mode == "flatten") m = command::TerrainBrushMode::Flatten;
    else if (mode == "set") m = command::TerrainBrushMode::Set;
    else { if (err) *err = "unknown brush mode: " + mode + " (raise|lower|flatten|set)"; return jsonNull(); }
    auto cmd = std::make_unique<command::TerrainBrushCommand>(
        *t, // the command mutates the heightmap (undo restores it bit-identically)
        static_cast<float>(argNum(a, "x", 0.0)), static_cast<float>(argNum(a, "z", 0.0)),
        static_cast<float>(argNum(a, "radius", 5.0)), m,
        static_cast<float>(argNum(a, "amount", 0.05)),
        static_cast<float>(argNum(a, "targetHeight", 0.0)),
        static_cast<float>(argNum(a, "falloff", 2.0)));
    const std::size_t cells = cmd->changedCells();
    if (!host.commands) { // backwards compatible: apply directly, no undo
        if (!cmd->execute(err)) return jsonNull();
    } else if (!host.commands->execute(std::move(cmd), err)) {
        return jsonNull();
    }
    return payload({{"brushed", jsonBool(true)}, {"mode", jsonString(mode)},
                    {"changedCells", jsonNumber(static_cast<double>(cells))},
                    {"undoable", jsonBool(host.commands != nullptr)}});
}

// --- asset browser (B4d): Qt-free view on the AssetDatabase for editors and LLMs -----------

io::Json assetRecordJson(const assets::AssetRecord& r, bool detail, const assets::AssetDatabase& db) {
    std::map<std::string, io::Json> m{{"path", jsonString(r.path)},
                                      {"id", jsonString(r.id.str())},
                                      {"type", jsonString(assets::assetTypeName(r.type))},
                                      {"size", jsonNumber(static_cast<double>(r.size))},
                                      {"imported", jsonBool(r.derivedKey != 0 && r.error.empty())},
                                      {"error", jsonString(r.error)}};
    if (detail) {
        std::vector<io::Json> deps, users;
        for (const std::string& d : r.dependencies) deps.push_back(jsonString(d));
        for (const std::string& d : db.dependents(r.path)) users.push_back(jsonString(d));
        std::map<std::string, io::Json> st;
        for (const auto& kv : r.settings) st[kv.first] = jsonString(kv.second);
        m["dependencies"] = jsonArray(std::move(deps));
        m["dependents"] = jsonArray(std::move(users));
        m["settings"] = jsonObject(std::move(st));
        m["derivedKey"] = jsonString(r.derivedKey ? [&] { char b[17]; std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(r.derivedKey)); return std::string(b); }() : std::string());
    }
    return payload(std::move(m));
}

io::Json tAssetList(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.assets || !host.assets->isOpen()) { if (err) *err = "no open asset database in host"; return jsonNull(); }
    const std::string type = argStr(a, "type"), query = argStr(a, "query");
    const int limit = clampInt(argInt(a, "limit", 200), 1, 5000);
    std::vector<io::Json> items;
    int total = 0;
    for (const assets::AssetRecord& r : host.assets->records()) {
        if (!type.empty() && type != assets::assetTypeName(r.type)) continue;
        if (!query.empty() && r.path.find(query) == std::string::npos) continue;
        ++total;
        if (static_cast<int>(items.size()) < limit) items.push_back(assetRecordJson(r, false, *host.assets));
    }
    return payload({{"total", jsonNumber(total)}, {"assets", jsonArray(std::move(items))}});
}

io::Json tAssetInfo(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.assets || !host.assets->isOpen()) { if (err) *err = "no open asset database in host"; return jsonNull(); }
    const std::string path = argStr(a, "path"), idStr = argStr(a, "id");
    assets::AssetRecord r;
    const bool found = !path.empty() ? host.assets->findByPath(path, r)
                                     : (!idStr.empty() && host.assets->find(assets::AssetId::parse(idStr), r));
    if (!found) { if (err) *err = "asset not found (give path or id)"; return jsonNull(); }
    return assetRecordJson(r, true, *host.assets);
}

io::Json tAssetImport(const io::Json& /*a*/, ToolHost& host, std::string* err) {
    if (!host.assets || !host.assets->isOpen()) { if (err) *err = "no open asset database in host"; return jsonNull(); }
    const assets::ScanResult s = host.assets->scan();
    const assets::ImportResult i = host.assets->importChanged();
    auto strs = [](const std::vector<std::string>& v) {
        std::vector<io::Json> out;
        for (const std::string& x : v) out.push_back(jsonString(x));
        return jsonArray(std::move(out));
    };
    return payload({{"added", jsonNumber(static_cast<double>(s.added.size()))},
                    {"modified", jsonNumber(static_cast<double>(s.modified.size()))},
                    {"removed", jsonNumber(static_cast<double>(s.removed.size()))},
                    {"imported", strs(i.imported)},
                    {"upToDate", jsonNumber(static_cast<double>(i.upToDate.size()))},
                    {"failed", strs(i.failed)}});
}

// --- catalog / dispatch --------------------------------------------------------------------

struct ToolDef {
    const char* name;
    const char* description;
    io::Json (*run)(const io::Json&, ToolHost&, std::string*);
    io::Json inputSchema;
};

const std::vector<ToolDef>& catalog() {
    static const std::vector<ToolDef> tools = {
        {"scene_list_nodes", "List the scene-graph node tree (names, TRS, children).",
         tSceneList, schema({})},
        {"scene_find", "B3d: find nodes on the runtime view (flat pre-order records): name/nameContains/component(mesh|light|camera|...)/under(path)/minDepth/maxDepth, world-AABB filters boxMin+boxMax or center+radius, nearTo sorts by distance. Returns paths + positions + bounds.",
         tSceneFind, schema({{"name", prop("string", "exact node name")},
                             {"nameContains", prop("string", "case-insensitive name substring")},
                             {"component", prop("string", "mesh|light|camera|particles|animation|probe|decal|water|fire|glass|weather|terrain")},
                             {"under", prop("string", "restrict to the subtree of this path/name")},
                             {"minDepth", prop("integer", "min hierarchy depth (root = 0)")},
                             {"maxDepth", prop("integer", "max hierarchy depth (-1 = unbounded)")},
                             {"boxMin", arrProp("number", "world box min [x,y,z] (with boxMax)")},
                             {"boxMax", arrProp("number", "world box max [x,y,z]")},
                             {"center", arrProp("number", "sphere center [x,y,z] (with radius)")},
                             {"radius", prop("number", "sphere radius")},
                             {"nearTo", arrProp("number", "sort hits by distance to this point")},
                             {"limit", prop("integer", "max hits (default 50, max 1000)")}})},
        {"scene_select", "B3d: keep a selection of nodes (paths). mode set|add|remove|clear|get; pick by `paths` and/or the scene_find filters.",
         tSceneSelect, schema({{"mode", prop("string", "set|add|remove|clear|get (default set)", {"set", "add", "remove", "clear", "get"})},
                               {"paths", arrProp("string", "node paths/names")},
                               {"name", prop("string", "exact node name")},
                               {"nameContains", prop("string", "case-insensitive name substring")},
                               {"component", prop("string", "component kind filter")},
                               {"under", prop("string", "subtree filter")},
                               {"boxMin", arrProp("number", "world box min")},
                               {"boxMax", arrProp("number", "world box max")},
                               {"center", arrProp("number", "sphere center")},
                               {"radius", prop("number", "sphere radius")},
                               {"limit", prop("integer", "max nodes picked by a filter (default 50)")}})},
        {"scene_inspect", "B3d: one node in detail (TRS, world position, bounds, parent/children, components with key fields). Default target: the first selected node.",
         tSceneInspect, schema({{"path", prop("string", "node path (root/a/b) or name")},
                                {"name", prop("string", "node name (alias of path)")}})},
        {"scene_query", "B3d: scene statistics from the runtime view: node count, max depth, component counts, world bounds (optionally for the subtree `under`).",
         tSceneQuery, schema({{"under", prop("string", "restrict to a subtree (path/name)")}})},
        {"scene_add_node", "Add a node (optional parent/translation/rotation[quat xyzw]/scale).",
         tSceneAddNode, schema({{"name", prop("string", "node name (auto when empty)")},
                                {"parent", prop("string", "parent node name (default root)")},
                                {"translation", arrProp("number", "[x,y,z]")},
                                {"rotation", arrProp("number", "quaternion [x,y,z,w]")},
                                {"scale", arrProp("number", "[x,y,z]")}})},
        {"scene_remove_node", "Remove a node (and its subtree) by name.",
         tSceneRemoveNode, schema({{"name", prop("string", "node name")}} , {"name"})},
        {"scene_set_trs", "Set a node's translation/rotation(quat xyzw)/scale (any subset).",
         tSceneSetTrs, schema({{"name", prop("string", "node name")},
                               {"translation", arrProp("number", "[x,y,z]")},
                               {"rotation", arrProp("number", "quaternion [x,y,z,w]")},
                               {"scale", arrProp("number", "[x,y,z]")}}, {"name"})},
        {"scene_add_shape", "Add a primitive shape node (box|quad|sphere|cylinder|cone|torus|csg) with color; attaches a GL mesh when the host has a resolver. csg = FuhGLCore solid CSG: `parts` = [{primitive: cube|sphere|cylinder|cone|torus, halfExtents/radius/height/majorRadius/minorRadius, offset:[x,y,z], op: union|subtract|intersect}] folded left to right (first part = start body); saved with the project, undoable.",
         tSceneAddShape, schema({{"shape", prop("string", "box|quad|sphere|cylinder|cone|torus|csg", {"box", "quad", "sphere", "cylinder", "cone", "torus", "csg"})},
                                 {"name", prop("string", "node name")},
                                 {"parent", prop("string", "parent node")},
                                 {"translation", arrProp("number", "[x,y,z]")},
                                 {"halfExtents", arrProp("number", "box half extents [x,y,z]")},
                                 {"halfSize", prop("number", "quad half size")},
                                 {"radius", prop("number", "sphere / cylinder / cone radius")},
                                 {"height", prop("number", "cylinder / cone height (axis Y)")},
                                 {"majorRadius", prop("number", "torus major radius")},
                                 {"minorRadius", prop("number", "torus minor radius")},
                                 {"parts", arrProp("object", "csg: [{primitive, halfExtents|radius|height|majorRadius|minorRadius, offset:[x,y,z], op}] (max 16)")},
                                 {"resolution", prop("integer", "cylinder/cone/torus/csg: voxels per longest edge 8..96 (csg default 48)")},
                                 {"uv", prop("string", "uv mapping of solids", {"planarXZ", "planarXY", "planarYZ", "spherical", "cylindrical"})},
                                 {"color", arrProp("number", "[r,g,b] 0..1")}}, {"shape"})},
        {"scene_add_light", "Add a light node (directional|point|spot).",
         tSceneAddLight, schema({{"type", prop("string", "directional|point|spot", {"directional", "point", "spot"})},
                                 {"name", prop("string", "node name")},
                                 {"parent", prop("string", "parent node")},
                                 {"translation", arrProp("number", "light position [x,y,z]")},
                                 {"direction", arrProp("number", "direction [x,y,z]")},
                                 {"color", arrProp("number", "[r,g,b]")},
                                 {"intensity", prop("number", "light intensity")},
                                 {"range", prop("number", "point light range")},
                                 {"coneOuterDeg", prop("number", "spot outer cone, degrees")}})},
        {"command_undo", "Undo the last command executed via this host (needs a command stack in the host).",
         tCommandUndo, schema({})},
        {"command_redo", "Redo the most recently undone command (needs a command stack in the host).",
         tCommandRedo, schema({})},
        {"command_log", "The recent command history (sequence, command, action execute/undo/redo, ok, err) — the audit trail of every AI-made edit.",
         tCommandLog, schema({{"limit", prop("integer", "max entries to return (default 32)")}})},
        {"asset_list", "List project assets (path, id, type, size, imported, error); optional type (shader|gltf|texture|scene|material|data) and path substring filter; needs an asset database in the host.",
         tAssetList, schema({{"type", prop("string", "asset type filter")}, {"query", prop("string", "path substring")},
                             {"limit", prop("integer", "max entries (default 200)")}})},
        {"asset_info", "One asset in detail: derived key, import settings, dependencies and dependents (by path or id).",
         tAssetInfo, schema({{"path", prop("string", "project-relative path")}, {"id", prop("string", "32-hex asset id")}})},
        {"asset_import", "Scan the project root and (re-)import everything out of date (incremental; content-hash keyed). Not undoable (writes the derived cache).",
         tAssetImport, schema({})},
        {"sim_stats", "Coupled world simulation aggregates (steps, cells, burning/burnt, moisture/vegetation means, state hash); needs a simulation in the host.",
         tSimStats, schema({})},
        {"sim_get_cell", "Simulation field values at a world position (moisture, surfaceWet, vegetation, fire, char); needs a simulation in the host.",
         tSimGetCell, schema({{"x", prop("number", "world x")}, {"z", prop("number", "world z")}}, {"x", "z"})},
        {"sim_set_params", "Set simulation tuning (any subset: rainSoak, growthRate, ignitionMoisture, spreadRate, windSpread, burnRate, ...). Undoable when the host has a command stack.",
         tSimSetParams, schema({{"rainSoak", prop("number", "soil moisture gain per s at rain 1")},
                                 {"surfaceWetRate", prop("number", "surface wetting rate per s")},
                                 {"surfaceDryRate", prop("number", "surface drying rate per s")},
                                 {"evaporation", prop("number", "soil moisture loss per s")},
                                 {"fieldCapacity", prop("number", "soil moisture above which water runs off")},
                                 {"runoffRate", prop("number", "fraction of excess moved per s")},
                                 {"growthRate", prop("number", "vegetation growth per s")},
                                 {"wiltMoisture", prop("number", "soil moisture below which biomass dies back")},
                                 {"ignitionMoisture", prop("number", "fuel moisture above which a cell cannot burn")},
                                 {"spreadRate", prop("number", "fire ignition probability per s from a burning neighbour")},
                                 {"windSpread", prop("number", "downwind spread boost per m/s")},
                                 {"burnRate", prop("number", "biomass consumed per s")}})},
        {"sim_step", "Advance the simulation N fixed steps (drivers default to the bound weather; rain/windSpeed/windDirection/sun/airTemperature override). Not undoable (dynamic state).",
         tSimStep, schema({{"steps", prop("integer", "fixed steps (1..1000)")},
                           {"dt", prop("number", "seconds per step (default: the sim's fixedDt)")},
                           {"rain", prop("number", "rain intensity 0..1")},
                           {"windSpeed", prop("number", "wind speed m/s")},
                           {"windDirection", prop("number", "wind direction radians (0 = +Z)")},
                           {"sun", prop("number", "drying power 0..1")},
                           {"airTemperature", prop("number", "air temperature (the sim's temperature scale)")},
                           {"advanceWeather", prop("boolean", "also run the bound weather system by the same time (default false; needed in hosts without a renderer so that weather_set transitions arrive)")}})},
        {"sim_ignite", "Try to ignite a cell at a world position (refused when wet/water/no fuel).",
         tSimIgnite, schema({{"x", prop("number", "world x")}, {"z", prop("number", "world z")}}, {"x", "z"})},
        {"sim_pause", "Pause/resume the simulation (state is untouched; step() calls are ignored while paused).",
         tSimPause, schema({{"paused", prop("boolean", "true = pause (default), false = resume")}})},
        {"sim_save", "Save the simulation + weather state as one reproducible FGWS file (the world itself is regenerated from seed + params and hash-verified).",
         tSimSave, schema({{"path", prop("string", "file path for the .fgws world state")}}, {"path"})},
        {"sim_init", "Start the coupled world simulation (moisture, vegetation, fire) on a generated world: either the world published by procedural_worldgen attach:true (`world`, default \"world\") or a new one made right here from the same generator arguments (seed, mode landscape|world, worldSize ...). Replaces the current simulation state; not undoable.",
         tSimInit, schema({{"world", prop("string", "name of a world made by procedural_worldgen with attach:true; leave out to generate one from the arguments below")},
                           {"mode", prop("string", "landscape (default) or world; used when `world` is left out", {"landscape", "world"})},
                           {"seed", prop("integer", "world seed (default 1); used when `world` is left out")},
                           {"worldSize", prop("number", "world size in metres (default 200); used when `world` is left out")}})},
        {"sim_load", "Restore a sim_save() FGWS file into the bound simulation + weather. Undoable when the host has a command stack (the pre-load state is kept as a blob).",
         tSimLoad, schema({{"path", prop("string", "file path of the .fgws world state")}}, {"path"})},
        {"terrain_query", "Terrain info of a node (grid, size, cell size) + optional height probe at node-local (x, z).",
         tTerrainQuery, schema({{"name", prop("string", "node name (searches the subtree for a TerrainComponent)")},
                                {"x", prop("number", "probe x, node-local")},
                                {"z", prop("number", "probe z, node-local")}})},
        {"scene_set_material", "Set material fields (albedo[r,g,b], metallic, roughness, ao, emissive[r,g,b] — any subset) of one mesh entry of a node. Undoable when the host has a command stack.",
         tSceneSetMaterial, schema({{"name", prop("string", "node name")},
                                    {"mesh", prop("integer", "mesh entry index (default 0)")},
                                    {"albedo", arrProp("number", "[r,g,b] 0..1")},
                                    {"metallic", prop("number", "0..1")},
                                    {"roughness", prop("number", "0..1")},
                                    {"ao", prop("number", "0..1")},
                                    {"emissive", arrProp("number", "[r,g,b]")}}, {"name"})},
        {"scene_set_texture", "Set the albedo texture or normal map of one mesh entry from an image file (PNG/JPEG), or remove it with path \"none\". The file reference is saved with the scene. Undoable when the host has a command stack; hosts without GL only store the reference (attached:false). Entries with an imported (glTF) material are refused.",
         tSceneSetTexture, schema({{"name", prop("string", "node name")},
                                   {"mesh", prop("integer", "mesh entry index (default 0)")},
                                   {"slot", prop("string", "albedo (default) or normal", {"albedo", "normal"})},
                                   {"path", prop("string", "image file (PNG/JPEG) or \"none\"")}}, {"name", "path"})},
        {"scene_set_effect", "Enable/disable a render effect on a node's effect stack (default: root). Undoable when the host has a command stack.",
         tSceneSetEffect, schema({{"name", prop("string", "node name (default root)")},
                                  {"effect", prop("string", "effect name (see render_list_effects)")},
                                  {"enabled", prop("boolean", "true = enable (default)")}}, {"effect"})},
        {"scene_set_effect_param", "Set one effect parameter by name on a node's effect stack (value: number, [x,y,z] array or operator name). Undoable when the host has a command stack.",
         tSceneSetEffectParam, schema({{"name", prop("string", "node name (default root)")},
                                       {"param", prop("string", "parameter name (e.g. bloomThreshold, see render_get_settings)")},
                                       {"value", prop("number", "parameter value")}}, {"param"})},
        {"scene_apply_look", "Apply an effect look (preset such as comic, cinematic, rainy, horror; see render_list_looks) to a node's effect stack (default: root) as one undoable step. Resets the effects a look can touch first, so looks do not pile up.",
         tSceneApplyLook, schema({{"name", prop("string", "node name (default root)")},
                                  {"look", prop("string", "look name (see render_list_looks)")}}, {"look"})},
        {"render_list_looks", "List the effect looks (presets) with title, description, switched-on effects and parameter values.",
         tRenderListLooks, schema({})},
        {"terrain_brush", "Brush edit on a terrain heightmap (disc at node-local x/z; modes raise|lower|flatten|set). Undoable when the host has a command stack.",
         tTerrainBrush, schema({{"name", prop("string", "terrain node name")},
                                {"x", prop("number", "brush center x, node-local")},
                                {"z", prop("number", "brush center z, node-local")},
                                {"radius", prop("number", "brush radius in world units")},
                                {"mode", prop("string", "raise|lower|flatten|set", {"raise", "lower", "flatten", "set"})},
                                {"amount", prop("number", "delta (raise/lower) or target (set) in heightmap units 0..1")},
                                {"targetHeight", prop("number", "absolute target for flatten (heightmap units 0..1)")},
                                {"falloff", prop("number", "smooth edge exponent (default 2)")}}, {"name"})},
        {"weather_get", "Current weather: target type, transitioning, time of day and the live parameters.",
         tWeatherGet, schema({})},
        {"weather_set", "Set weather parameters (any subset) and/or transition to a type. Undoable when the host has a command stack.",
         tWeatherSet, schema({{"type", prop("string", "weather type to transition to (see weather_get)")},
                              {"cloudCoverage", prop("number", "0..1")},
                              {"cloudDensity", prop("number", "0..1")},
                              {"fogDensity", prop("number", "0..0.1")},
                              {"rainIntensity", prop("number", "0..1")},
                              {"stormIntensity", prop("number", "lightning activity 0..1")},
                              {"windSpeed", prop("number", "m/s")},
                              {"windDirection", prop("number", "radians (0 = +Z)")},
                              {"sunVisibility", prop("number", "0..1")}})},
        {"weather_advance", "Let the bound weather system run for N seconds (transitions arrive, the day cycle moves on). The editor ticks the weather in real time itself; use this in hosts without a renderer (the stdio MCP server) or to skip ahead. Not undoable (dynamic state).",
         tWeatherAdvance, schema({{"seconds", prop("number", "seconds to advance (0..86400)")}}, {"seconds"})},
        {"render_list_effects", "List all deferred-renderer effects (render::Effect) with enabled/supported state.",
         tRenderListEffects, schema({})},
        {"render_set_effect", "Enable/disable one deferred-renderer effect by name (e.g. \"bloom\", \"water\", \"SSAO\").",
         tRenderSetEffect, schema({{"effect", prop("string", "effect name (see render_list_effects)")},
                                   {"enabled", prop("boolean", "on/off, default true")}}, {"effect"})},
        {"render_get_settings", "Get the current renderer settings (effect list + all EffectParams).",
         tRenderGetSettings, schema({})},
        {"render_graph_info", "Profiler: render-graph passes (inputs/outputs, CPU/GPU ms, ran last frame), execution order, resources + VRAM, temporal / clustered-lighting stats.",
         tRenderGraphInfo, schema({})},
        {"render_set_param", "Set one deferred-render parameter by name (e.g. bloomThreshold, exposure, tonemapOperator, volumetricDensity).",
         tRenderSetParam, schema({{"name", prop("string", "parameter name (see render_get_settings params)")},
                                  {"value", prop("number", "number, bool, [x,y,z] array or operator name")}}, {"name", "value"})},
        {"render_set_params", "Set several renderer parameters at once ({params:{name:value,...}}).",
         tRenderSetParams, schema({{"params", prop("object", "name -> value map")}}, {"params"})},
        {"water_get_params", "G13: get all water-surface parameters (Gerstner waves, colors, foam, reflection).",
         tWaterGetParams, schema({})},
        {"water_set_params", "G13: set water-surface parameters; `waves` replaces the Gerstner wave list (max 32).",
         tWaterSetParams, schema({{"waves", arrProp("object", "[{direction:[x,z],amplitude,wavelength,speed,steepness}]")},
                                  {"deepColor", arrProp("number", "[r,g,b]")},
                                  {"shallowColor", arrProp("number", "[r,g,b]")},
                                  {"foamColor", arrProp("number", "[r,g,b]")},
                                  {"fresnelF0", prop("number", "fresnel F0")},
                                  {"reflectionStrength", prop("number", "planar reflection intensity")},
                                  {"distortion", prop("number", "reflection normal distortion")},
                                  {"refractionDistortion", prop("number", "refraction distortion")},
                                  {"foamCrestStart", prop("number", "crest foam start (fraction of max height)")},
                                  {"foamCrestSoftness", prop("number", "crest foam ramp width")},
                                  {"shoreFoamWidth", prop("number", "shore foam width in world units")},
                                  {"foamStrength", prop("number", "overall foam intensity")},
                                  {"glintPower", prop("number", "sun glint exponent")},
                                  {"detailNormalScale", prop("number", "ripple detail normal strength")},
                                  {"time", prop("number", "wave animation time, seconds")}})},
        {"water_set_sea_state", "G43: compute the waves from a sea state (Beaufort or wind speed + fetch + depth + swell): JONSWAP spectrum, dispersion, whitecaps; returns Hs, Tp, Douglas code.",
         tWaterSetSeaState, schema({{"beaufort", prop("number", "wind force 0..12 (or use windSpeed)")},
                                    {"windSpeed", prop("number", "U10 wind speed in m/s")},
                                    {"windDirection", arrProp("number", "[x,z] direction the wind blows to")},
                                    {"fetchKm", prop("number", "open-water distance the wind blows over, km")},
                                    {"depth", prop("number", "water depth in m (0 = deep)")},
                                    {"swellHeight", prop("number", "extra swell height in m")},
                                    {"swellPeriod", prop("number", "swell period in s")},
                                    {"waves", prop("integer", "number of Gerstner components (1..32)")},
                                    {"seed", prop("integer", "phase/direction seed")}})},
        {"water_add_to_scene", "G13: add a water surface node (WaterComponent) to the scene and make it the active water target; needs a GL waterCreate in the host.",
         tWaterAddToScene, schema({{"name", prop("string", "node name")},
                                   {"parent", prop("string", "parent node")},
                                   {"translation", arrProp("number", "water plane position [x,y,z]")},
                                   {"resolution", prop("integer", "grid resolution (16..256)")},
                                   {"size", prop("number", "world size of the water plane")}})},
        {"procedural_noise", "G24: sample seeded noise (value/perlin/simplex/fbm/ridged/turbulence, 2D/3D) at one point or a list of `points`.",
         tProceduralNoise, schema({{"seed", prop("integer", "noise seed")},
                                   {"kind", prop("string", "value2|value3|perlin2|perlin3|simplex2|simplex3|fbm2|fbm3|ridged2|ridged3|turbulence2|turbulence3",
                                                 {"value2", "value3", "perlin2", "perlin3", "simplex2", "simplex3", "fbm2", "fbm3", "ridged2", "ridged3", "turbulence2", "turbulence3"})},
                                   {"base", prop("string", "base for fractals: value|perlin|simplex", {"value", "perlin", "simplex"})},
                                   {"x", prop("number", "x coordinate")}, {"y", prop("number", "y coordinate")}, {"z", prop("number", "z coordinate")},
                                   {"scale", prop("number", "coordinate scale")},
                                   {"octaves", prop("integer", "fractal octaves")},
                                   {"lacunarity", prop("number", "fractal lacunarity")},
                                   {"gain", prop("number", "fractal gain")},
                                   {"points", arrProp("array", "[[x,y,z],...] sample list")}})},
        {"procedural_marching_cubes", "G25: mesh a scalar field (mandelbulb|sphere|box|blob) via marching cubes; attach:true adds it as a scene node.",
         tProceduralMarchingCubes, schema({{"field", prop("string", "mandelbulb|sphere|box|blob", {"mandelbulb", "sphere", "box", "blob"})},
                                            {"resolution", prop("integer", "grid resolution (8..96)")},
                                            {"size", prop("number", "world size of the sampled box")},
                                            {"isolevel", prop("number", "iso level")},
                                            {"power", prop("number", "mandelbulb power")},
                                            {"attach", prop("boolean", "attach the mesh as a scene node")},
                                            {"name", prop("string", "node name")},
                                            {"parent", prop("string", "parent node")},
                                            {"translation", arrProp("number", "[x,y,z]")}}, {"field"})},
        {"procedural_lsystem", "G26: generate an L-system mesh (tree|fern|bush presets); attach:true adds it as a scene node.",
         tProceduralLsystem, schema({{"preset", prop("string", "tree|fern|bush", {"tree", "fern", "bush"})},
                                     {"variant", prop("integer", "tree variant 0..2")},
                                     {"seedJitter", prop("integer", "preset seed jitter")},
                                     {"iterations", prop("integer", "override rule iterations (1..8)")},
                                     {"step", prop("number", "segment length")},
                                     {"angleDeg", prop("number", "turn angle")},
                                     {"attach", prop("boolean", "attach as scene node")},
                                     {"name", prop("string", "node name")},
                                     {"parent", prop("string", "parent node")},
                                     {"translation", arrProp("number", "[x,y,z]")}}, {"preset"})},
        {"procedural_wfc", "G27: solve a tiled WFC grid (dungeon|city presets); attach:true adds one box node per collapsed cell.",
         tProceduralWfc, schema({{"preset", prop("string", "dungeon|city", {"dungeon", "city"})},
                                 {"width", prop("integer", "grid width")}, {"height", prop("integer", "grid height")},
                                 {"seed", prop("integer", "solver seed")},
                                 {"cellSize", prop("number", "world size of one cell")},
                                 {"attach", prop("boolean", "attach cells as box nodes")},
                                 {"parent", prop("string", "parent node")}}, {"preset"})},
        {"procedural_voronoi", "G28: seeded 2D voronoi cells, extruded to prisms; attach:true adds the mesh as a scene node.",
         tProceduralVoronoi, schema({{"count", prop("integer", "seed point count")},
                                     {"min", arrProp("number", "[x,z] min")}, {"max", arrProp("number", "[x,z] max")},
                                     {"seed", prop("integer", "seed")},
                                     {"y0", prop("number", "prism bottom")}, {"y1", prop("number", "prism top")},
                                     {"gap", prop("number", "crack gap between cells")},
                                     {"heightJitter", prop("number", "per-cell top height jitter 0..1")},
                                     {"attach", prop("boolean", "attach as scene node")},
                                     {"name", prop("string", "node name")}, {"parent", prop("string", "parent node")},
                                     {"translation", arrProp("number", "[x,y,z]")}})},
        {"procedural_sdf", "G29: mesh an SDF primitive (mandelbulb|roundedBox|sphere|box|cylinder) via marching cubes; attach:true adds a node.",
         tProceduralSdf, schema({{"primitive", prop("string", "mandelbulb|roundedBox|sphere|box|cylinder",
                                                    {"mandelbulb", "roundedBox", "sphere", "box", "cylinder"})},
                                 {"resolution", prop("integer", "grid resolution (8..96)")},
                                 {"size", prop("number", "world size")},
                                 {"power", prop("number", "mandelbulb power")},
                                 {"attach", prop("boolean", "attach as scene node")},
                                 {"name", prop("string", "node name")}, {"parent", prop("string", "parent node")},
                                 {"translation", arrProp("number", "[x,y,z]")}}, {"primitive"})},
        {"procedural_creature", "G30/G32: generate a procedural creature (quadruped|reptile preset, g32 ecology-driven animal, or a human of any sex and age; zombie:true applies the zombie mode, mode:robot|warrior|vampire one of the human fantasy modes (skeleton, musculature and skin are replaced per mode); g32/human are rigged — exportGlb writes a skinned, animated .glb) via SDF skeleton -> marching cubes; attach:true adds a node.",
         tProceduralCreature, schema({{"preset", prop("string", "quadruped|reptile|g32|human", {"quadruped", "reptile", "g32", "human"})},
                                      {"resolution", prop("integer", "grid resolution (16..160)")},
                                      {"seed", prop("integer", "random seed")},
                                      {"massKg", prop("number", "g32: body mass in kg")},
                                      {"locomotion", prop("string", "g32: quadruped|biped|serpentine", {"quadruped", "biped", "serpentine"})},
                                      {"diet", prop("string", "g32: herbivore|carnivore|omnivore", {"herbivore", "carnivore", "omnivore"})},
                                      {"sex", prop("string", "human: female|male", {"female", "male"})},
                                      {"age", prop("number", "human: age in years (0..100)")},
                                      {"skinTone", prop("number", "human: 0 light .. 1 dark")},
                                      {"hairTone", prop("number", "human: 0 blond .. 1 black")},
                                      {"hairStyle", prop("string", "human: auto|bald|short|long", {"auto", "bald", "short", "long"})},
                                      {"hairLength", prop("number", "human: hair length in m (short 0.01..0.14, long 0.08..0.7; default automatic)")},
                                      {"hairCurl", prop("number", "human: 0 straight .. 0.35 waves .. 1 tight ringlets (default seeded)")},
                                      {"bodyFat", prop("number", "human: 0 lean .. 1 obese")},
                                      {"muscle", prop("number", "human: 0 .. 1 muscle mass (default 0.5)")},
                                      {"heightScale", prop("number", "human: stature multiplier 0.8 .. 1.25 (default 1)")},
                                      {"faceWidth", prop("number", "human face: -1 narrow .. 1 wide (all face sliders: -1..1, 0 unchanged, added to the seeded variation)")},
                                      {"faceLength", prop("number", "human face: -1 short .. 1 long lower face")},
                                      {"faceJaw", prop("number", "human face: -1 soft jaw .. 1 strong, wide jaw")},
                                      {"faceChin", prop("number", "human face: -1 receding .. 1 prominent chin")},
                                      {"faceChinWidth", prop("number", "human face: -1 pointed .. 1 square chin")},
                                      {"faceCheekbones", prop("number", "human face: -1 flat .. 1 high, wide cheekbones")},
                                      {"eyeSize", prop("number", "human face: -1 small .. 1 large eyes")},
                                      {"eyeSpacing", prop("number", "human face: -1 close-set .. 1 wide-set eyes")},
                                      {"eyeOpening", prop("number", "human face: -1 narrow .. 1 wide open eyes")},
                                      {"browHeight", prop("number", "human face: -1 low .. 1 high brows")},
                                      {"noseLength", prop("number", "human face: -1 small .. 1 large, projecting nose")},
                                      {"noseWidth", prop("number", "human face: -1 narrow .. 1 wide nostrils")},
                                      {"noseBridge", prop("number", "human face: -1 flat .. 1 high nose bridge")},
                                      {"lipFullness", prop("number", "human face: -1 thin .. 1 full lips")},
                                      {"mouthWidth", prop("number", "human face: -1 small .. 1 wide mouth")},
                                      {"earSize", prop("number", "human face: -1 small .. 1 large ears")},
                                      {"faceVariation", prop("number", "human face: strength of the seeded individual variation, 0 average face .. 1.5 (default) .. 3")},
                                      {"dimorphism", prop("number", "human: strength of the sex-specific features, 0 androgynous .. 1 measurement sheets .. 1.25 (default) .. 1.5 pronounced")},
                                      {"frame", prop("number", "human: skeletal frame 0 slight .. 0.5 average (default) .. 1 broad")},
                                      {"fatDistribution", prop("number", "human: body fat -1 central/apple (belly) .. 0 sex-typical (default) .. 1 peripheral/pear (hips, thighs)")},
                                      {"breastSize", prop("number", "human: breast volume 0 .. 1 for any sex; omit or negative = automatic")},
                                      {"zombie", prop("boolean", "apply the zombie mode")},
                                      {"decay", prop("number", "zombie decay 0..1")},
                                      {"mode", prop("string", "human: fantasy mode none|robot|warrior|vampire|demon",
                                                   {"none", "robot", "warrior", "vampire", "demon"})},
                                      {"wings", prop("boolean", "human demon mode: membrane wings on the back")},
                                      {"modeStrength", prop("number", "human: mode strength 0..1 (default 0.7)")},
                                      {"hair", prop("boolean", "human: strand hair + beard geometry (default true)")},
                                      {"exportGlb", prop("string", "g32/human: write a rigged, skinned .glb with a baked walk clip to this path")},
                                      {"detailAmp", prop("number", "geometry noise detail amplitude")},
                                      {"attach", prop("boolean", "attach as scene node")},
                                      {"name", prop("string", "node name")}, {"parent", prop("string", "parent node")},
                                      {"translation", arrProp("number", "[x,y,z]")}}, {"preset"})},
        {"procedural_worldgen", "G31: generate a whole world (landscape|city|world — world = landscape + city + villages + hamlets + one road network in one go) from individual arguments or from saved params (`params`, see worldgen_json.hpp); attach:true adds terrain + placements as nodes. The result carries worldHash and worldVersion; returnParams:true adds the params to store the world.",
         tProceduralWorldgen, schema({{"params", prop("object", "the whole world as saved JSON (procedural/worldgen_json.hpp: the file {format, worldVersion, params} or just its params object; members left out keep the engine defaults). Replaces the individual generator arguments below (mixing them is an error); attach, name, parent and the human/creature arguments still apply")},
                                      {"returnParams", prop("boolean", "also return the effective params in the saved-world format (to store the world and send it back as params)")},
                                      {"mode", prop("string", "landscape|city|world", {"landscape", "city", "world"})},
                                      {"seed", prop("integer", "world seed")},
                                      {"stopAfter", prop("string", "phase 11: stop after this pipeline stage (preview)",
                                                         {"terrain", "hydrology", "climate", "settlements", "vegetation", "life", "city", "done"})},
                                      {"vegetationVariants", prop("integer", "C3b: shared vegetation prototypes per bucket (0 = unique meshes)")},
                                      {"cityHouseVariants", prop("integer", "C5: shared city-house prototypes per quantized type/size/climate bucket (0 = unique houses)")},
                                      {"worldSize", prop("number", "world extent X/Z")},
                                      {"terrainGrid", prop("integer", "heightmap resolution")},
                                      {"terrainHeight", prop("number", "height scale")},
                                      {"treeCount", prop("integer", "scattered trees")},
                                      {"bushCount", prop("integer", "scattered bushes")},
                                      {"rockCount", prop("integer", "scattered rocks")},
                                      {"erosionDroplets", prop("integer", "hydraulic erosion droplets")},
                                      {"thermalPasses", prop("integer", "thermal erosion passes")},
                                      {"riverCount", prop("integer", "rivers")},
                                      {"settlementCount", prop("integer", "landscape: G38 hamlets + road network (0 = off)")},
                                      {"housesPerSettlement", prop("integer", "landscape: houses per settlement")},
                                      {"clutterCount", prop("integer", "landscape: G39 causal clutter items + life zones (0 = off)")},
                                      {"cityGrid", prop("integer", "city WFC cells per side")},
                                      {"cityCount", prop("integer", "world: WFC cities on leveled pads")},
                                      {"villageCount", prop("integer", "world: villages (highway hubs)")},
                                      {"housesPerVillage", prop("integer", "world: houses per village")},
                                      {"era", prop("string", "historical scenario: modern (default rules) | medieval | antique", {"modern", "medieval", "antique"})},
                                      {"civicBuildings", prop("boolean", "era civic buildings (church, market hall, temple, castle ...)")},
                                      {"season", prop("number", "0 = summer .. 1 = late autumn (leaf colors)")},
                                      {"waterLevel", prop("number", "normalized water level 0..0.9 (>0 carves a lake basin)")},
                                      {"lakeRadius", prop("number", "round lake of this radius around the center (world units)")},
                                      {"octaves", prop("integer", "terrain fBm octaves 1..10")},
                                      {"noiseScale", prop("number", "terrain noise scale per world unit")},
                                      {"warpStrength", prop("number", "terrain domain warp 0..20 (0 = off)")},
                                      {"heightExponent", prop("number", "terrain contrast pow(h, e); <1 raises peaks")},
                                      {"terraceSteps", prop("integer", "terrace high ground into N steps (0 = off)")},
                                      {"treeMinDist", prop("number", "min distance between trees/bushes")},
                                      {"grassBlades", prop("integer", "grass blades hint for the app (instanced grass)")},
                                      {"lifeZones", prop("boolean", "derive ambient-life zones (birds, fish, insects, fireflies, particles)")},
                                      {"wetRoads", prop("boolean", "wet, reflective streets")},
                                      {"roadSurface", prop("string", "street surface", {"asphalt", "cobble", "paving", "dirt"})},
                                      {"windSpeed", prop("number", "base wind m/s (grass, trees, ambient particles)")},
                                      {"windGust", prop("number", "gust amplitude m/s")},
                                      {"windDirection", prop("number", "wind heading, radians (0 = +Z)")},
                                      {"humans", prop("integer", "attach:true: also place this many humans (settlements, roads) — see world_spawn_life")},
                                      {"creatures", prop("integer", "attach:true: also place this many wild creatures by biome")},
                                      {"humanVariants", prop("integer", "distinct human meshes (1..12)")},
                                      {"creatureVariants", prop("integer", "distinct creature meshes per biome (1..6)")},
                                      {"spawnSeed", prop("integer", "placement seed (default: world seed)")},
                                      {"spawnResolution", prop("integer", "voxels per longest edge of the human/creature meshes 16..96 (default 48)")},
                                      {"spawnHair", prop("boolean", "strand hair on humans (default true)")},
                                      {"attach", prop("boolean", "attach terrain + placements as nodes")},
                                      {"name", prop("string", "root node name")}, {"parent", prop("string", "parent node")}}, {})},
        {"procedural_house", "Generate ONE walkable house (rooms, doors, windows, furniture) and list its slots. The switches fitDoors / fitWindows / furnish = false leave the openings and rooms empty; the result's `slots` (doors, windows, furniture with index, position, kind) say where parts go, house_fit puts them in afterwards. attach:true adds the house as a node (walls, roof, details, glass, interior, doors).",
         tProceduralHouse, schema({{"seed", prop("integer", "variant seed (default 1)")},
                                   {"width", prop("number", "footprint X in metres (default 7)")},
                                   {"depth", prop("number", "footprint Z in metres (default 6)")},
                                   {"floors", prop("integer", "storeys 1..8 (default 2)")},
                                   {"floorHeight", prop("number", "storey height (default 2.8)")},
                                   {"style", prop("string", "building style", {"village", "town", "highrise"})},
                                   {"facade", prop("string", "facade material", {"brick", "plaster", "stone", "wood", "adobe", "concrete"})},
                                   {"wealth", prop("number", "0..1 (poor .. rich)")}, {"density", prop("number", "0..1")},
                                   {"temperature", prop("number", "0..1")}, {"precipitation", prop("number", "0..1")},
                                   {"humidity", prop("number", "0..1")}, {"era", prop("string", "historical era (see procedural_worldgen)")},
                                   {"interior", prop("boolean", "real floorplan (default true)")},
                                   {"fitDoors", prop("boolean", "door frames and leaves in the openings (default true)")},
                                   {"fitWindows", prop("boolean", "window frames and glass in the openings (default true)")},
                                   {"furnish", prop("boolean", "furniture in the rooms (default true)")},
                                   {"attach", prop("boolean", "add the house as a scene node")},
                                   {"name", prop("string", "house node name (default \"house\")")},
                                   {"parent", prop("string", "parent node")}, {"translation", arrProp("number", "[x,y,z]")},
                                   {"rotY", prop("number", "yaw in radians")}})},
        {"house_fit", "Puts one door, window or piece of furniture into a house made by procedural_house (attach:true), at the slot with the given index. The part becomes a child node of the house (door_N, window_N, furniture_N_kind). For furniture `kind` may swap the piece for another one at the same spot.",
         tHouseFit, schema({{"house", prop("string", "house node name")},
                            {"part", prop("string", "what to put in", {"door", "window", "furniture"})},
                            {"index", prop("integer", "slot index from the procedural_house result")},
                            {"kind", prop("string", "furniture: piece to put there", {"table", "chair", "bed", "wardrobe", "tub", "basin", "shelf", "sofa", "nightstand", "toilet"})},
                            {"openAngle", prop("number", "door: how far the leaf is open, radians (default 0.3)")},
                            {"shutters", prop("boolean", "window: with shutters")}}, {"house", "part", "index"})},
        {"world_spawn_life", "Projects humans and wild creatures into a world made by procedural_worldgen (attach:true): humans stand in settlements / on roads, creatures live in the wild by biome (savanna, forest, jungle, taiga, tundra, desert, mountain), never in water, on steep ground or inside buildings. Each distinct body is meshed once and shared; the placements are one undoable subtree.",
         tWorldSpawnLife, schema({{"world", prop("string", "world root node name (default \"world\")")},
                                  {"humans", prop("integer", "humans to place (default 12, max 400)")},
                                  {"creatures", prop("integer", "creatures to place (default 24, max 800)")},
                                  {"humanVariants", prop("integer", "distinct human meshes 1..12 (default 3)")},
                                  {"creatureVariants", prop("integer", "distinct creature meshes per biome 1..6 (default 2)")},
                                  {"spawnSeed", prop("integer", "placement seed (default: world seed)")},
                                  {"spawnResolution", prop("integer", "voxels per longest edge of the bodies 16..96 (default 48)")},
                                  {"spawnHair", prop("boolean", "strand hair on humans (default true)")},
                                  {"minSpacing", prop("number", "min distance between two placements (default 2)")},
                                  {"name", prop("string", "name of the life node (default <world>_life)")}})},
        {"asset_catalog", "PA-3a: lists the generator catalog — every generator (props of three eras, dungeon and cave levels) with its id, version, kinds and typed parameters (type, range, default, enum values, one line of documentation). `generator` returns just one. Build the `definition` of asset_generate from it.",
         tAssetCatalog, schema({{"generator", prop("string", "only this generator id, e.g. prop.medieval, level.dungeon (default: all)")}}, {})},
        {"asset_generate", "PA-3a: generates one asset from a definition {generator, kind, seed, params} (the catalog's file layout; params hold only what differs from the defaults). Strict: an unknown key, wrong type or out-of-range value is an error that names the key. The result carries typeId, instanceKey (cache key), contentHash, the complete definition (to store), `stale` (older generator version) and statistics; attach:true adds one group node with the geometry as children (props: `mesh` at LOD 0; dungeon: floors/walls/trim/ceilings; cave: rock/floor/stones/formations/water/flow/crystals/fungi) — one undo step when the host has a command stack.",
         tAssetGenerate, schema({{"definition", prop("object", "asset definition: {generator, kind, seed?, generatorVersion?, params?}; see asset_catalog for generators, kinds and parameters")},
                                 {"attach", prop("boolean", "attach the geometry as scene nodes")},
                                 {"name", prop("string", "name of the group node (default <generator>_<kind>)")}, {"parent", prop("string", "parent node")},
                                 {"translation", arrProp("number", "[x,y,z]")}}, {"definition"})},
    };
    return tools;
}

} // namespace tc

io::Json toolsListJson() {
    std::vector<io::Json> tools;
    for (const tc::ToolDef& t : tc::catalog()) {
        tools.push_back(jsonObject({{"name", jsonString(t.name)},
                                    {"description", jsonString(t.description)},
                                    {"inputSchema", t.inputSchema}}));
    }
    return jsonObject({{"tools", jsonArray(std::move(tools))}});
}

bool toolExists(const std::string& name) {
    for (const tc::ToolDef& t : tc::catalog())
        if (name == t.name) return true;
    return false;
}

io::Json callTool(const std::string& name, const io::Json& arguments, ToolHost& host,
                  std::string* err) {
    for (const tc::ToolDef& t : tc::catalog()) {
        if (name == t.name) {
            io::Json args = arguments;
            if (args.isNull()) args = jsonObject({});
            if (!args.isObject()) {
                if (err) *err = "arguments must be an object";
                return jsonNull();
            }
            return t.run(args, host, err);
        }
    }
    if (err) *err = "unknown tool: " + name;
    return jsonNull();
}

io::Json makeToolResult(const io::Json& payloadJson, bool isError) {
    return jsonObject({{"content", jsonArray({jsonObject({{"type", jsonString("text")},
                                                          {"text", jsonString(io::writeJson(payloadJson, 2))}})})},
                       {"isError", jsonBool(isError)}});
}

} // namespace fuhglgraphics::mcp
