// Unit tests for the G12 MCP layer (label "unit", no GL, no Qt):
// - mcp/jsonrpc: message build/parse/serialize round-trips, framing, id matching
// - mcp/tool_catalog: tools/list, scene tools, render-setting tools (Effect + EffectParams),
//   G13 water tools, the procedural tools G24-G31 (data + attach path with a GL-free resolver)
// - mcp/mcp_server: initialize / tools/list / tools/call / notification / unknown method
// - io::AssetCache (G11): content-hash put/get round-trip
// - scene::effectsToJson/FromJson/setEffectParam (public JSON mapping used by MCP + config)

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/procedural/dungeon_level.hpp>
#include <fuhglgraphics/command/scene_commands.hpp>
#include <fuhglgraphics/scene/looks.hpp>
#include <fuhglgraphics/assets/asset_database.hpp>
#include <fuhglgraphics/io/asset_cache.hpp>
#include <fuhglgraphics/io/gltf.hpp>
#include <fuhglgraphics/mcp/jsonrpc.hpp>
#include <fuhglgraphics/mcp/mcp_server.hpp>
#include <fuhglgraphics/mcp/tool_catalog.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>
#include <fuhglgraphics/scene/component.hpp>
#include <fuhglgraphics/scene/scene_query.hpp>
#include <fuhglgraphics/scene/serialize.hpp>
#include <fuhglgraphics/water/water_surface.hpp>
#include <fuhglgraphics/weather/weather.hpp>
#include <fuhglgraphics/world/simulation.hpp>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace fuhglgraphics;
using fuhglgraphics::mcp::jsonArray;
using fuhglgraphics::mcp::jsonBool;
using fuhglgraphics::mcp::jsonNull;
using fuhglgraphics::mcp::jsonNumber;
using fuhglgraphics::mcp::jsonObject;
using fuhglgraphics::mcp::jsonString;

namespace {

io::Json obj(std::initializer_list<std::pair<const std::string, io::Json>> items) {
    return jsonObject(std::map<std::string, io::Json>(items));
}

io::Json vec3(std::initializer_list<double> v) {
    std::vector<io::Json> a;
    for (double x : v) a.push_back(jsonNumber(x));
    return jsonArray(std::move(a));
}

void testJsonRpc() {
    namespace mcp = fuhglgraphics::mcp;
    // request round-trip
    io::Json req = mcp::makeRequest(jsonNumber(1), "tools/call",
                                    obj({{"name", jsonString("ping")}, {"arguments", jsonObject({})}}));
    const std::string line = mcp::serializeMessage(req);
    CHECK(line.find('\n') == std::string::npos); // one line
    mcp::Message m;
    CHECK(mcp::parseMessage(line, m));
    CHECK(m.kind == mcp::Message::Kind::Request);
    CHECK(mcp::idEquals(m.id, jsonNumber(1)));
    CHECK(m.method == "tools/call");
    CHECK(m.params.at("name").asString() == "ping");
    // notification has no id
    io::Json note = mcp::makeNotification("notifications/initialized", jsonObject({}));
    CHECK(mcp::parseMessage(mcp::serializeMessage(note), m));
    CHECK(m.kind == mcp::Message::Kind::Notification);
    CHECK(m.id.isNull());
    // error response
    io::Json errResp = mcp::makeErrorResponse(jsonString("abc"), mcp::kMethodNotFound, "nope");
    CHECK(mcp::parseMessage(mcp::serializeMessage(errResp), m));
    CHECK(m.kind == mcp::Message::Kind::Response);
    CHECK(m.errorCode == -32601);
    CHECK(m.errorMessage == "nope");
    CHECK(mcp::idEquals(m.id, jsonString("abc")));
    // invalid input
    CHECK(!mcp::parseMessage("{not json", m, nullptr));
    CHECK(!mcp::parseMessage("{\"jsonrpc\":\"1.0\"}", m, nullptr));
    CHECK(!mcp::parseMessage("{\"jsonrpc\":\"2.0\"}", m, nullptr));
    // framing
    std::string buf = "line1\nline2\npartial";
    std::string l;
    CHECK(mcp::extractLine(buf, l) && l == "line1");
    CHECK(mcp::extractLine(buf, l) && l == "line2");
    CHECK(!mcp::extractLine(buf, l));
    CHECK(buf == "partial");
    // id equality
    CHECK(mcp::idEquals(jsonNull(), jsonNull()));
    CHECK(!mcp::idEquals(jsonNumber(1), jsonNumber(2)));
    CHECK(mcp::idEquals(jsonString("x"), jsonString("x")));
}

mcp::ToolHost makeHost(scene::Scene& scene) {
    mcp::ToolHost host;
    host.scene = &scene;
    host.effects = &scene.root().effects;
    // GL-free resolvers: shapes/meshes are not uploaded, but the attach bookkeeping runs
    host.meshResolver = [](const io::Json&) { return std::unique_ptr<fuhgl::render::Mesh>(); };
    host.meshDataResolver = [](const fuhgl::render::MeshData&) {
        return std::make_unique<fuhgl::render::Mesh>(); // ctor is GL-free; upload happens app-side
    };
    return host;
}

void testToolCatalogBasics() {
    io::Json list = mcp::toolsListJson();
    CHECK(list.isObject());
    const io::Json* tools = list.find("tools");
    CHECK(tools && tools->isArray());
    CHECK(tools->arr.size() >= 20);
    bool hasRender = false, hasProc = false, hasWater = false;
    for (const io::Json& t : tools->arr) {
        const std::string n = t.at("name").asString();
        if (n == "render_set_effect") hasRender = true;
        if (n == "procedural_worldgen") hasProc = true;
        if (n == "water_set_params") hasWater = true;
        CHECK(t.contains("description") && t.contains("inputSchema"));
    }
    CHECK(hasRender && hasProc && hasWater);
    CHECK(mcp::toolExists("render_set_param"));
    CHECK(!mcp::toolExists("does_not_exist"));
    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    std::string err;
    CHECK(mcp::callTool("nope", jsonObject({}), host, &err).isNull());
    CHECK(err.find("unknown tool") != std::string::npos);
}

void testSceneTools() {
    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    host.meshArena = nullptr; // set below
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> arena;
    std::vector<std::unique_ptr<fuhgl::render::MeshData>> dataArena;
    host.meshArena = &arena;
    host.meshDataArena = &dataArena;
    std::string err;

    io::Json r = mcp::callTool("scene_add_node", obj({{"name", jsonString("hero")},
                                                       {"translation", jsonArray({jsonNumber(1), jsonNumber(2), jsonNumber(3)})}}),
                               host, &err);
    CHECK(r.isObject() && r.at("node").asString() == "hero");
    scene::Node* hero = nullptr;
    for (const auto& c : scene.root().children()) if (c->name() == "hero") hero = c.get();
    CHECK(hero != nullptr);
    CHECK_NEAR(hero->translation.x, 1.f, 1e-6f);

    r = mcp::callTool("scene_set_trs", obj({{"name", jsonString("hero")},
                                            {"scale", jsonArray({jsonNumber(2), jsonNumber(2), jsonNumber(2)})}}),
                      host, &err);
    CHECK(r.isObject());
    CHECK_NEAR(hero->scale.x, 2.f, 1e-6f);
    CHECK(mcp::callTool("scene_set_trs", obj({{"name", jsonString("ghost")}}), host, &err).isNull());

    // shape without GL resolver -> data-only answer with meshSpec
    host.meshResolver = scene::MeshResolver{};
    r = mcp::callTool("scene_add_shape", obj({{"shape", jsonString("box")}, {"name", jsonString("crate")}}),
                      host, &err);
    CHECK(r.at("attached").asBool() == false);
    CHECK(r.contains("meshSpec"));
    // shape with (GL-free) resolver -> attached node with a MeshEntry
    host.meshResolver = [](const io::Json&) { return std::make_unique<fuhgl::render::Mesh>(); };
    r = mcp::callTool("scene_add_shape", obj({{"shape", jsonString("quad")}, {"name", jsonString("floor")}}),
                      host, &err);
    CHECK(r.at("attached").asBool() == true);
    CHECK(arena.size() == 1);

    // light
    r = mcp::callTool("scene_add_light", obj({{"type", jsonString("directional")},
                                              {"name", jsonString("sun")},
                                              {"direction", jsonArray({jsonNumber(0), jsonNumber(-1), jsonNumber(0)})},
                                              {"intensity", jsonNumber(3.5)}}),
                      host, &err);
    CHECK(r.at("node").asString() == "sun");

    // list + remove
    r = mcp::callTool("scene_list_nodes", jsonObject({}), host, &err);
    CHECK(r.contains("root"));
    r = mcp::callTool("scene_remove_node", obj({{"name", jsonString("crate")}}), host, &err);
    CHECK(r.at("removed").asString() == "crate");
    CHECK(mcp::callTool("scene_remove_node", obj({{"name", jsonString("root")}}), host, &err).isNull());
}

// --- command-backed scene tools (the AI -> MCP -> Command -> Engine seam, phase 13a) --------

scene::Node* findByName(scene::Node& n, const std::string& name) {
    if (n.name() == name) return &n;
    for (const auto& c : n.children())
        if (scene::Node* f = findByName(*c, name)) return f;
    return nullptr;
}

void testCommandBackedSceneTools() {
    using fuhglgraphics::command::CommandStack;
    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    CommandStack stack;
    host.commands = &stack;
    std::string err;

    // command tools without ... with a stack: add node with TRS -> 2 undoable commands
    io::Json r = mcp::callTool("scene_add_node", obj({{"name", jsonString("hero")},
                                                       {"translation", jsonArray({jsonNumber(1), jsonNumber(2), jsonNumber(3)})}}),
                               host, &err);
    CHECK(r.isObject() && r.at("node").asString() == "hero");
    CHECK(stack.depth() == 2); // createNode + setTransform
    scene::Node* hero = findByName(scene.root(), "hero");
    CHECK(hero != nullptr);
    CHECK_NEAR(hero->translation.y, 2.f, 1e-6f);

    // the audit log shows both commands in order
    r = mcp::callTool("command_log", obj({{"limit", jsonNumber(10)}}), host, &err);
    CHECK(r.at("entries").arr.size() == 2);
    CHECK(r.at("entries").arr[0].at("command").asString() == "createNode");
    CHECK(r.at("entries").arr[1].at("command").asString() == "setTransform");
    CHECK(r.at("entries").arr[1].at("action").asString() == "execute");
    CHECK(r.at("canRedo").asBool() == false);

    // undo: first the TRS, then the node itself; node comes back bit-identical on redo
    CHECK(mcp::callTool("command_undo", jsonObject({}), host, &err).isObject());
    CHECK_NEAR(hero->translation.x, 0.f, 1e-6f); // identity restored
    CHECK(findByName(scene.root(), "hero") != nullptr); // still attached
    CHECK(mcp::callTool("command_undo", jsonObject({}), host, &err).isObject());
    CHECK(findByName(scene.root(), "hero") == nullptr); // detached
    CHECK(!mcp::callTool("command_undo", jsonObject({}), host, &err).isObject()); // empty stack
    CHECK(mcp::callTool("command_redo", jsonObject({}), host, &err).isObject());
    CHECK(mcp::callTool("command_redo", jsonObject({}), host, &err).isObject());
    hero = findByName(scene.root(), "hero");
    CHECK(hero != nullptr);
    CHECK_NEAR(hero->translation.z, 3.f, 1e-6f);

    // subset semantics: only scale -> translation/rotation preserved
    r = mcp::callTool("scene_set_trs", obj({{"name", jsonString("hero")},
                                             {"scale", jsonArray({jsonNumber(2), jsonNumber(2), jsonNumber(2)})}}),
                      host, &err);
    CHECK(r.isObject());
    CHECK_NEAR(hero->scale.x, 2.f, 1e-6f);
    CHECK_NEAR(hero->translation.x, 1.f, 1e-6f);

    // remove (subtree stays alive inside the command) + undo restores it unchanged
    r = mcp::callTool("scene_remove_node", obj({{"name", jsonString("hero")}}), host, &err);
    CHECK(r.at("removed").asString() == "hero");
    CHECK(findByName(scene.root(), "hero") == nullptr);
    CHECK(mcp::callTool("command_undo", jsonObject({}), host, &err).isObject());
    hero = findByName(scene.root(), "hero");
    CHECK(hero != nullptr);
    CHECK_NEAR(hero->scale.y, 2.f, 1e-6f);
    CHECK_NEAR(hero->translation.z, 3.f, 1e-6f);

    // subtree preservation through remove/undo
    CHECK(mcp::callTool("scene_add_node", obj({{"name", jsonString("town")}}), host, &err).isObject());
    CHECK(mcp::callTool("scene_add_node", obj({{"name", jsonString("leaf")}, {"parent", jsonString("town")}}), host, &err).isObject());
    CHECK(mcp::callTool("scene_remove_node", obj({{"name", jsonString("town")}}), host, &err).isObject());
    CHECK(findByName(scene.root(), "leaf") == nullptr);
    CHECK(mcp::callTool("command_undo", jsonObject({}), host, &err).isObject());
    CHECK(findByName(scene.root(), "leaf") != nullptr);

    // backwards compatible: without a stack the tools mutate directly (no undo)
    scene::Scene plainScene;
    mcp::ToolHost plain = makeHost(plainScene);
    CHECK(mcp::callTool("scene_add_node", obj({{"name", jsonString("direct")}}), plain, &err).isObject());
    CHECK(findByName(plainScene.root(), "direct") != nullptr);
    CHECK(mcp::callTool("command_undo", jsonObject({}), plain, &err).isNull()); // no stack

    // determinism: the same tool-call sequence on two fresh scenes -> identical logs + trees
    scene::Scene s1, s2;
    mcp::ToolHost h1 = makeHost(s1), h2 = makeHost(s2);
    CommandStack st1, st2;
    h1.commands = &st1;
    h2.commands = &st2;
    for (mcp::ToolHost* h : {&h1, &h2}) {
        mcp::callTool("scene_add_node", obj({{"name", jsonString("a")}, {"translation", jsonArray({jsonNumber(5), jsonNumber(0), jsonNumber(0)})}}), *h, &err);
        mcp::callTool("scene_add_node", obj({{"name", jsonString("b")}, {"parent", jsonString("a")}, {"scale", jsonArray({jsonNumber(2), jsonNumber(2), jsonNumber(2)})}}), *h, &err);
        mcp::callTool("scene_remove_node", obj({{"name", jsonString("b")}}), *h, &err);
    }
    CHECK(st1.log().size() == st2.log().size());
    bool logsEqual = true;
    for (std::size_t i = 0; i < st1.log().size(); ++i) {
        logsEqual = logsEqual && st1.log()[i].command == st2.log()[i].command
                    && st1.log()[i].action == st2.log()[i].action && st1.log()[i].ok == st2.log()[i].ok;
    }
    CHECK(logsEqual);
    scene::Node *a1 = findByName(s1.root(), "a"), *a2 = findByName(s2.root(), "a");
    CHECK(a1 && a2 && a1->childCount() == a2->childCount());
    CHECK_NEAR(a1->translation.x, a2->translation.x, 0.f);
}

// --- simulation + weather tools (13d: MCP query/control on the command seam) ----------------

void testSimWeatherTools() {
    using fuhglgraphics::command::CommandStack;
    using fuhglgraphics::world::WorldSimulation;
    using fuhglgraphics::weather::WeatherSystem;

    WorldSimulation sim;
    sim.initUniform(16, 16, 2.f, 0.3f, 0.6f); // dry-ish soil, living vegetation
    WeatherSystem weather(7u);
    CommandStack stack;
    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    host.simulation = &sim;
    host.weather = &weather;
    host.commands = &stack;
    std::string err;

    // no simulation bound -> tools refuse cleanly
    mcp::ToolHost bare = makeHost(scene);
    CHECK(mcp::callTool("sim_stats", jsonObject({}), bare, &err).isNull());
    CHECK(mcp::callTool("weather_get", jsonObject({}), bare, &err).isNull());

    // query: stats + one cell
    io::Json r = mcp::callTool("sim_stats", jsonObject({}), host, &err);
    CHECK(r.isObject() && r.at("cells").asNumber() == 256.0);
    CHECK(r.at("paused").asBool() == false);
    CHECK(r.at("hash").asNumber() >= 0.0);
    r = mcp::callTool("sim_get_cell", obj({{"x", jsonNumber(8)}, {"z", jsonNumber(8)}}), host, &err);
    CHECK(r.isObject());
    CHECK(r.at("moisture").asNumber() >= 0.0 && r.at("moisture").asNumber() <= 1.0);
    CHECK(r.at("vegetation").asNumber() > 0.0);

    // control: parameter change is UNDOABLE through the stack
    r = mcp::callTool("sim_set_params", obj({{"growthRate", jsonNumber(0.5)}}), host, &err);
    CHECK(r.at("undoable").asBool() == true);
    CHECK_NEAR(sim.params().growthRate, 0.5f, 1e-6f);
    CHECK(stack.depth() == 1);
    CHECK(stack.undo());
    CHECK_NEAR(sim.params().growthRate, 0.002f, 1e-6f); // the default restored
    CHECK(mcp::callTool("sim_set_params", obj({{"nope", jsonNumber(1)}}), host, &err).isNull());

    // control: pause/resume — steps accumulate only while unpaused
    r = mcp::callTool("sim_step", obj({{"steps", jsonNumber(5)}, {"sun", jsonNumber(1.0)}}), host, &err);
    CHECK(r.at("stepped").asNumber() == 5.0);
    const std::uint64_t afterStep = sim.stepCount();
    CHECK(afterStep >= 5);
    mcp::callTool("sim_pause", obj({{"paused", jsonBool(true)}}), host, &err);
    CHECK(sim.paused());
    mcp::callTool("sim_step", obj({{"steps", jsonNumber(3)}}), host, &err);
    CHECK(sim.stepCount() == afterStep); // ignored while paused
    mcp::callTool("sim_pause", obj({{"paused", jsonBool(false)}}), host, &err);
    mcp::callTool("sim_step", obj({{"steps", jsonNumber(2)}}), host, &err);
    CHECK(sim.stepCount() == afterStep + 2);

    // ignition reports whether the cell accepted it (dry cells may refuse — just a bool)
    r = mcp::callTool("sim_ignite", obj({{"x", jsonNumber(8)}, {"z", jsonNumber(8)}}), host, &err);
    CHECK(r.isObject() && r.contains("ignited"));

    // weather: get + undoable set
    r = mcp::callTool("weather_get", jsonObject({}), host, &err);
    CHECK(r.isObject() && r.contains("targetType") && r.contains("rainIntensity"));
    const double rainBefore = r.at("rainIntensity").asNumber();
    r = mcp::callTool("weather_set", obj({{"rainIntensity", jsonNumber(0.8)},
                                           {"windSpeed", jsonNumber(9.0)}}), host, &err);
    CHECK(r.at("undoable").asBool() == true);
    CHECK_NEAR(weather.params().rainIntensity, 0.8, 1e-6f);
    CHECK_NEAR(weather.params().windSpeed, 9.0, 1e-6f);
    CHECK(stack.undo());
    CHECK(std::fabs(weather.params().rainIntensity - rainBefore) < 1e-6); // restored
    CHECK(mcp::callTool("weather_set", obj({{"type", jsonString("nope")}}), host, &err).isNull());
}

void testRenderGraphInfoTool() {
    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    std::string err;
    // no renderer attached: a clear error, no crash
    io::Json none = mcp::callTool("render_graph_info", jsonObject({}), host, &err);
    CHECK(none.isNull() && !err.empty());
    err.clear();
    host.renderGraph = [] {
        render::RenderGraphInfo g;
        render::RenderGraphInfo::Pass a, b;
        a.name = "gbuffer"; a.outputs = {"albedo"}; a.ranLastFrame = true; a.cpuMs = 1.5; a.gpuMs = 2.0;
        b.name = "bloom"; b.inputs = {"albedo"}; b.outputs = {"hdr"}; b.passthrough = true; b.ranLastFrame = false;
        g.passes = {a, b};
        g.order = {0, 1};
        render::RenderGraphInfo::Resource r;
        r.name = "albedo"; r.width = 16; r.height = 8; r.format = 0x8058; // GL_RGBA8
        g.resources = {r};
        g.aliasing = true;
        return g;
    };
    host.renderStats = [] {
        io::Json j = jsonObject({});
        j.obj["frameMs"] = jsonNumber(3.25);
        return j;
    };
    io::Json r = mcp::callTool("render_graph_info", jsonObject({}), host, &err);
    CHECK(err.empty() && r.at("passes").isArray() && r.at("passes").arr.size() == 2);
    CHECK(r.at("passes").arr[0].at("name").asString() == "gbuffer" && r.at("passes").arr[0].at("gpuMs").asNumber() == 2.0);
    CHECK(r.at("passes").arr[1].at("passthrough").asBool() && !r.at("passes").arr[1].at("ranLastFrame").asBool());
    CHECK(r.at("executionOrder").arr.size() == 2 && r.at("executionOrder").arr[1].asString() == "bloom");
    CHECK(r.at("totalCpuMs").asNumber() == 1.5 && r.at("totalGpuMs").asNumber() == 2.0); // only passes that ran
    CHECK(r.at("resources").arr.size() == 1 && r.at("resources").arr[0].at("bytes").asNumber() == 16.0 * 8 * 4);
    CHECK(r.at("aliasing").asBool());
    CHECK(r.at("frameMs").asNumber() == 3.25); // renderStats extras merged
    CHECK(mcp::toolExists("render_graph_info"));
}

void testRenderTools() {
    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    host.glMajor = 4; host.glMinor = 3;
    std::string err;

    io::Json r = mcp::callTool("render_list_effects", jsonObject({}), host, &err);
    CHECK(r.at("effects").isArray() && r.at("effects").arr.size() == static_cast<std::size_t>(render::kEffectCount));
    // every entry: supported on GL 4.3, including GpuSkinning
    bool gpuSkinOk = false;
    for (const io::Json& e : r.at("effects").arr)
        if (e.at("name").asString() == "GPU skinning") gpuSkinOk = e.at("supported").asBool();
    CHECK(gpuSkinOk);

    r = mcp::callTool("render_set_effect", obj({{"effect", jsonString("bloom")}, {"enabled", jsonBool(true)}}),
                      host, &err);
    CHECK(r.at("enabled").asBool() == true);
    CHECK(scene.root().effects.enabled(render::Effect::Bloom));
    r = mcp::callTool("render_set_effect", obj({{"effect", jsonString("bloom")}, {"enabled", jsonBool(false)}}),
                      host, &err);
    CHECK(!scene.root().effects.enabled(render::Effect::Bloom));
    CHECK(mcp::callTool("render_set_effect", obj({{"effect", jsonString("nope")}}), host, &err).isNull());

    // single param + operator name + vec3
    r = mcp::callTool("render_set_param", obj({{"name", jsonString("bloomThreshold")}, {"value", jsonNumber(2.5)}}),
                      host, &err);
    CHECK(r.at("value").asNumber() == 2.5);
    CHECK_NEAR(scene.root().effects.params.bloomThreshold, 2.5f, 1e-6f);
    r = mcp::callTool("render_set_param", obj({{"name", jsonString("tonemapOperator")}, {"value", jsonString("reinhard")}}),
                      host, &err);
    CHECK(scene.root().effects.params.tonemapOperator == 1);
    r = mcp::callTool("render_set_param", obj({{"name", jsonString("shadowCenter")},
                                               {"value", jsonArray({jsonNumber(1), jsonNumber(2), jsonNumber(3)})}}),
                      host, &err);
    CHECK_NEAR(scene.root().effects.params.shadowCenter.y, 2.f, 1e-6f);
    CHECK(mcp::callTool("render_set_param", obj({{"name", jsonString("bogus")}, {"value", jsonNumber(1)}}),
                        host, &err).isNull());

    // multi-param + get_settings round-trip through the public JSON mapping
    r = mcp::callTool("render_set_params", obj({{"params", obj({{"exposure", jsonNumber(1.25)},
                                                               {"volumetricDensity", jsonNumber(0.05)}})}}),
                      host, &err);
    CHECK(r.at("applied").asInt() == 2);
    io::Json settings = mcp::callTool("render_get_settings", jsonObject({}), host, &err);
    CHECK_NEAR(settings.at("params").at("exposure").asNumber(), 1.25, 1e-6);
    scene::Effects round;
    CHECK(scene::effectsFromJson(settings, round, &err));
    CHECK_NEAR(round.params.exposure, 1.25f, 1e-6f);
    CHECK(round.enabled(render::Effect::Bloom) == false);
    // unknown effect name in a list fails
    io::Json bad = obj({{"list", jsonArray({jsonString("bogus-effect")})}});
    CHECK(!scene::effectsFromJson(bad, round, &err));
    // effectParamNames covers the set fields
    CHECK(scene::effectParamNames().size() >= 40);
}

void testWaterTools() {
    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    std::string err;
    // no water yet
    CHECK(mcp::callTool("water_get_params", jsonObject({}), host, &err).isNull());
    // add to scene without GL create -> ready=false, but surface becomes the active target
    io::Json r = mcp::callTool("water_add_to_scene", obj({{"name", jsonString("lake")}, {"size", jsonNumber(80)}}),
                               host, &err);
    CHECK(r.at("ready").asBool() == false);
    CHECK(host.water != nullptr);
    CHECK(scene.root().effects.enabled(render::Effect::Water));
    // G13 params: replace waves + set foam
    host.water->setDefaultWaves();
    const std::size_t defaultWaves = host.water->waves.size();
    r = mcp::callTool("water_set_params",
                      obj({{"foamStrength", jsonNumber(0.9)},
                           {"waves", jsonArray({obj({{"direction", jsonArray({jsonNumber(1), jsonNumber(0)})},
                                                     {"amplitude", jsonNumber(0.5)},
                                                     {"wavelength", jsonNumber(8)},
                                                     {"speed", jsonNumber(2)},
                                                     {"steepness", jsonNumber(0.5)}})})}}),
                      host, &err);
    CHECK(r.isObject());
    CHECK(host.water->waves.size() == 1);
    CHECK_NEAR(host.water->waves[0].amplitude, 0.5f, 1e-6f);
    CHECK_NEAR(host.water->foamStrength, 0.9f, 1e-6f);
    r = mcp::callTool("water_get_params", jsonObject({}), host, &err);
    CHECK(r.at("waves").arr.size() == 1);
    CHECK(r.at("waves").arr[0].at("wavelength").asNumber() == 8.0);
    { // G43 sea state through MCP
        io::Json ss = mcp::callTool("water_set_sea_state",
                                    jsonObject({{"beaufort", jsonNumber(7)}, {"fetchKm", jsonNumber(500)}, {"waves", jsonNumber(12)}}),
                                    host, &err);
        CHECK(ss.isObject());
        CHECK(ss.at("significantHeight").asNumber() > 2.0);
        CHECK(ss.at("douglas").asNumber() >= 5.0);
        CHECK(ss.at("water").at("waves").arr.size() == 12);
    }
    (void)defaultWaves;
}

void testProceduralTools() {
    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> arena;
    std::vector<std::unique_ptr<fuhgl::render::MeshData>> dataArena;
    host.meshArena = &arena;
    host.meshDataArena = &dataArena;
    std::string err;

    // G24 noise: deterministic per seed, fractals in range
    io::Json a = obj({{"seed", jsonNumber(42)}, {"kind", jsonString("simplex3")},
                      {"x", jsonNumber(1.5)}, {"y", jsonNumber(2.5)}, {"z", jsonNumber(3.5)}});
    io::Json r1 = mcp::callTool("procedural_noise", a, host, &err);
    io::Json r2 = mcp::callTool("procedural_noise", a, host, &err);
    CHECK(r1.at("values").arr.size() == 1);
    CHECK(r1.at("values").arr[0].asNumber() == r2.at("values").arr[0].asNumber());
    io::Json f = mcp::callTool("procedural_noise", obj({{"seed", jsonNumber(7)}, {"kind", jsonString("fbm3")},
                                                        {"x", jsonNumber(0.3)}, {"y", jsonNumber(0.1)}, {"z", jsonNumber(0.9)},
                                                        {"octaves", jsonNumber(4)}}), host, &err);
    const double fv = f.at("values").arr[0].asNumber();
    CHECK(fv >= -1.0001 && fv <= 1.0001);
    // multi-point sampling
    r1 = mcp::callTool("procedural_noise", obj({{"seed", jsonNumber(1)}, {"kind", jsonString("perlin2")},
                                                {"points", jsonArray({jsonArray({jsonNumber(0), jsonNumber(0)}),
                                                                      jsonArray({jsonNumber(1), jsonNumber(1)})})}}), host, &err);
    CHECK(r1.at("values").arr.size() == 2);
    CHECK(mcp::callTool("procedural_noise", obj({{"kind", jsonString("bogus")}}), host, &err).isNull());

    // G25 marching cubes on a sphere field, data-only
    r1 = mcp::callTool("procedural_marching_cubes", obj({{"field", jsonString("sphere")},
                                                          {"resolution", jsonNumber(24)}, {"size", jsonNumber(4)}}), host, &err);
    CHECK(r1.at("vertices").asNumber() > 0);
    CHECK(r1.at("triangles").asNumber() > 0);
    CHECK(!r1.contains("attached")); // attach not requested
    // attach path (GL-free resolver still records the node + meshData)
    const std::size_t nodesBefore = scene.root().childCount();
    r1 = mcp::callTool("procedural_marching_cubes", obj({{"field", jsonString("sphere")},
                                                          {"resolution", jsonNumber(16)}, {"size", jsonNumber(4)},
                                                          {"attach", jsonBool(true)}, {"name", jsonString("ball")}}), host, &err);
    CHECK(r1.at("attached").asBool() == true);
    CHECK(scene.root().childCount() == nodesBefore + 1);
    CHECK(arena.size() == 1 && dataArena.size() == 1);

    // G26 L-system
    r1 = mcp::callTool("procedural_lsystem", obj({{"preset", jsonString("bush")}, {"iterations", jsonNumber(3)}}), host, &err);
    CHECK(r1.at("vertices").asNumber() > 0);
    CHECK(r1.at("stringLength").asNumber() > 0);

    // G27 WFC dungeon + city roadsConnected flag
    r1 = mcp::callTool("procedural_wfc", obj({{"preset", jsonString("dungeon")}, {"width", jsonNumber(6)},
                                              {"height", jsonNumber(6)}, {"seed", jsonNumber(3)}}), host, &err);
    CHECK(r1.at("cells").arr.size() > 0);
    r1 = mcp::callTool("procedural_wfc", obj({{"preset", jsonString("city")}, {"width", jsonNumber(4)},
                                              {"height", jsonNumber(4)}, {"seed", jsonNumber(5)}}), host, &err);
    CHECK(r1.contains("roadsConnected"));

    // G28 voronoi
    r1 = mcp::callTool("procedural_voronoi", obj({{"count", jsonNumber(20)}, {"y1", jsonNumber(1.5)}}), host, &err);
    CHECK(r1.at("cellCount").asInt() == 20);
    CHECK(r1.at("vertices").asNumber() > 0);

    // G29 SDF
    r1 = mcp::callTool("procedural_sdf", obj({{"primitive", jsonString("sphere")}, {"resolution", jsonNumber(24)}}), host, &err);
    CHECK(r1.at("vertices").asNumber() > 0);
    r1 = mcp::callTool("procedural_sdf", obj({{"primitive", jsonString("mandelbulb")}, {"resolution", jsonNumber(24)},
                                              {"power", jsonNumber(8)}}), host, &err);
    CHECK(r1.at("vertices").asNumber() > 0);

    // G30 creature (small resolution to keep the test fast)
    r1 = mcp::callTool("procedural_creature", obj({{"preset", jsonString("quadruped")}, {"resolution", jsonNumber(24)}}), host, &err);
    CHECK(r1.at("vertices").asNumber() > 0);
    // G32 extensions: humans of any sex/age and the zombie mode
    r1 = mcp::callTool("procedural_creature", obj({{"preset", jsonString("human")}, {"sex", jsonString("male")},
                                                    {"age", jsonNumber(70)}, {"resolution", jsonNumber(40)},
                                                    {"zombie", jsonBool(true)}}), host, &err);
    CHECK(r1.at("vertices").asNumber() > 0);
    CHECK(r1.at("stature").asNumber() > 1.5);
    CHECK(r1.at("zombie").asBool(false));
    CHECK(r1.at("joints").asNumber() > 20);
    {
        const std::string glb = (std::filesystem::temp_directory_path() / "fgg_mcp_rig.glb").string();
        r1 = mcp::callTool("procedural_creature", obj({{"preset", jsonString("human")}, {"age", jsonNumber(8)},
                                                        {"resolution", jsonNumber(32)}, {"exportGlb", jsonString(glb)}}),
                           host, &err);
        CHECK(r1.at("clipSeconds").asNumber() > 0.1);
        io::GltfAsset ga;
        CHECK(io::loadGltf(glb, ga, &err) && ga.skins.size() == 1 && ga.animations.size() == 1);
        std::filesystem::remove(glb);
    }
    r1 = mcp::callTool("procedural_creature", obj({{"preset", jsonString("g32")}, {"massKg", jsonNumber(30)},
                                                    {"locomotion", jsonString("biped")}, {"resolution", jsonNumber(32)}}),
                       host, &err);
    CHECK(r1.at("vertices").asNumber() > 0);

    // G31 worldgen (small, no erosion to keep it fast)
    r1 = mcp::callTool("procedural_worldgen", obj({{"mode", jsonString("landscape")}, {"seed", jsonNumber(9)},
                                                    {"worldSize", jsonNumber(60)}, {"terrainGrid", jsonNumber(33)},
                                                    {"treeCount", jsonNumber(5)}, {"bushCount", jsonNumber(4)},
                                                    {"rockCount", jsonNumber(2)}}), host, &err);
    CHECK(r1.at("gridW").asInt() == 33);
    CHECK(r1.at("trees").asNumber() > 0);
    CHECK(r1.at("attachedNodes").asInt() == 0); // attach not requested
    const std::size_t nodesBefore2 = scene.root().childCount();
    r1 = mcp::callTool("procedural_worldgen", obj({{"mode", jsonString("landscape")}, {"seed", jsonNumber(9)},
                                                    {"worldSize", jsonNumber(60)}, {"terrainGrid", jsonNumber(33)},
                                                    {"treeCount", jsonNumber(3)}, {"bushCount", jsonNumber(0)},
                                                    {"rockCount", jsonNumber(0)}, {"attach", jsonBool(true)}}), host, &err);
    CHECK(r1.at("attachedNodes").asNumber() >= 4); // terrain + trees
    CHECK(scene.root().childCount() == nodesBefore2 + 1); // one world root node
    // composed world: landscape + city + villages + hamlets + one road network
    r1 = mcp::callTool("procedural_worldgen", obj({{"mode", jsonString("world")}, {"seed", jsonNumber(3)},
                                                    {"terrainGrid", jsonNumber(97)}, {"treeCount", jsonNumber(20)},
                                                    {"bushCount", jsonNumber(10)}, {"clutterCount", jsonNumber(50)},
                                                    {"attach", jsonBool(true)}}), host, &err);
    CHECK(r1.at("mode").asString() == "world");
    CHECK(r1.at("cities").asNumber() == 1);
    CHECK(r1.at("settlements").asNumber() >= 2);
    CHECK(r1.at("attachedNodes").asNumber() >= 10); // terrain + city parts + houses + trees
    CHECK(scene.root().childCount() == nodesBefore2 + 2);
    {   // a placed house is a node with its parts as children (roof, glass, ...), not just the walls
        std::function<int(const scene::Node&, const std::string&)> countNamed = [&](const scene::Node& n, const std::string& nm) {
            int c = n.name() == nm ? 1 : 0;
            for (const auto& ch : n.children()) c += countNamed(*ch, nm);
            return c;
        };
        const scene::Node& worldRoot = *scene.root().children().back();
        const int walls = countNamed(worldRoot, "walls"), roofs = countNamed(worldRoot, "roof");
        CHECK(walls > 0);
        CHECK(roofs == walls);                       // every house has its roof
        CHECK(countNamed(worldRoot, "glass") > 0);   // and windows
        CHECK(countNamed(worldRoot, "interior") > 0);
    }
    {   // single house with empty openings / rooms; parts go in later through house_fit
        std::function<int(const scene::Node&, const std::string&)> countPrefix = [&](const scene::Node& n, const std::string& pre) {
            int c = n.name().rfind(pre, 0) == 0 ? 1 : 0;
            for (const auto& ch : n.children()) c += countPrefix(*ch, pre);
            return c;
        };
        err.clear();
        const io::Json bare = mcp::callTool("procedural_house",
            obj({{"seed", jsonNumber(4)}, {"width", jsonNumber(8)}, {"depth", jsonNumber(7)}, {"name", jsonString("hh")},
                 {"fitDoors", jsonBool(false)}, {"fitWindows", jsonBool(false)}, {"furnish", jsonBool(false)},
                 {"attach", jsonBool(true)}}), host, &err);
        CHECK(err.empty() && bare.at("walkable").asBool());
        const io::Json& sl = bare.at("slots");
        CHECK(sl.at("doors").size() >= 1 && sl.at("windows").size() >= 1 && sl.at("furniture").size() >= 1);
        const scene::Node* hh = nullptr;
        for (const auto& c : scene.root().children()) if (c->name() == "hh") hh = c.get();
        CHECK(hh != nullptr && countPrefix(*hh, "door_") == 0 && countPrefix(*hh, "furniture_") == 0);
        CHECK(!mcp::callTool("house_fit", obj({{"house", jsonString("hh")}, {"part", jsonString("door")}, {"index", jsonNumber(0)}}),
                             host, &err).isNull());
        CHECK(!mcp::callTool("house_fit", obj({{"house", jsonString("hh")}, {"part", jsonString("window")}, {"index", jsonNumber(0)}}),
                             host, &err).isNull());
        const io::Json fr = mcp::callTool("house_fit", obj({{"house", jsonString("hh")}, {"part", jsonString("furniture")},
                                                            {"index", jsonNumber(0)}, {"kind", jsonString("sofa")}}), host, &err);
        CHECK(!fr.isNull() && fr.at("node").asString().find("sofa") != std::string::npos);
        CHECK(countPrefix(*hh, "door_") == 1 && countPrefix(*hh, "window_") == 1 && countPrefix(*hh, "furniture_") == 1);
        // errors: unknown house, slot out of range, unknown part / kind
        CHECK(mcp::callTool("house_fit", obj({{"house", jsonString("nope")}, {"part", jsonString("door")}, {"index", jsonNumber(0)}}),
                            host, &err).isNull());
        CHECK(mcp::callTool("house_fit", obj({{"house", jsonString("hh")}, {"part", jsonString("door")}, {"index", jsonNumber(999)}}),
                            host, &err).isNull());
        CHECK(mcp::callTool("house_fit", obj({{"house", jsonString("hh")}, {"part", jsonString("roof")}, {"index", jsonNumber(0)}}),
                            host, &err).isNull());
        CHECK(mcp::callTool("procedural_house", obj({{"style", jsonString("castle")}}), host, &err).isNull());
        // the plan does not depend on the switches: a full house has the same slots
        const io::Json full = mcp::callTool("procedural_house", obj({{"seed", jsonNumber(4)}, {"width", jsonNumber(8)}, {"depth", jsonNumber(7)}}),
                                            host, &err);
        CHECK(full.at("slots").at("doors").size() == sl.at("doors").size());
        CHECK(full.at("slots").at("windows").size() == sl.at("windows").size());
        CHECK(full.at("slots").at("furniture").size() == sl.at("furniture").size());
    }
    r1 = mcp::callTool("procedural_worldgen", obj({{"mode", jsonString("galaxy")}}), host, &err);
    CHECK(r1.isNull());
    // phase 11: pipeline preview + stage report + world hash
    io::Json small = obj({{"mode", jsonString("landscape")}, {"seed", jsonNumber(9)}, {"worldSize", jsonNumber(60)},
                          {"terrainGrid", jsonNumber(33)}, {"treeCount", jsonNumber(5)}, {"bushCount", jsonNumber(4)},
                          {"rockCount", jsonNumber(2)}});
    const io::Json fullRun = mcp::callTool("procedural_worldgen", small, host, &err);
    CHECK(fullRun.at("stages").size() == 6 && fullRun.at("worldHash").asString().size() == 16);
    CHECK(mcp::callTool("procedural_worldgen", small, host, &err).at("worldHash").asString() ==
          fullRun.at("worldHash").asString()); // same args, same world
    io::Json preview = small;
    preview.obj["stopAfter"] = jsonString("climate");
    const io::Json pr = mcp::callTool("procedural_worldgen", preview, host, &err);
    CHECK(pr.at("stages").size() == 3 && pr.at("stages")[2].at("stage").asString() == "climate");
    CHECK(pr.at("trees").asNumber() == 0);
    preview.obj["stopAfter"] = jsonString("bogus");
    CHECK(mcp::callTool("procedural_worldgen", preview, host, &err).isNull() && err.find("stopAfter") != std::string::npos);

    // saved worlds: returnParams -> params gives the very same world (worldgen_json.hpp)
    CHECK(fullRun.at("worldVersion").asInt() == procedural::kWorldVersion);
    CHECK(!fullRun.contains("params")); // only on request
    io::Json asked = small;
    asked.obj["returnParams"] = jsonBool(true);
    const io::Json withParams = mcp::callTool("procedural_worldgen", asked, host, &err);
    CHECK(withParams.at("params").at("format").asString() == "fuhglgraphics.worldgen");
    CHECK(withParams.at("params").at("params").at("seed").asInt() == 9);
    CHECK(withParams.at("params").at("params").at("terrainGrid").asInt() == 33);
    const io::Json viaFile = mcp::callTool("procedural_worldgen", obj({{"params", withParams.at("params")}}), host, &err);
    CHECK(viaFile.at("worldHash").asString() == fullRun.at("worldHash").asString());
    CHECK(viaFile.at("mode").asString() == "landscape");
    CHECK(!viaFile.contains("warning"));
    // the bare params object works too, and a partial one fills the rest with the engine defaults
    const io::Json viaBare =
        mcp::callTool("procedural_worldgen", obj({{"params", withParams.at("params").at("params")}}), host, &err);
    CHECK(viaBare.at("worldHash").asString() == fullRun.at("worldHash").asString());
    const io::Json partial = mcp::callTool(
        "procedural_worldgen",
        obj({{"params", obj({{"seed", jsonNumber(5)}, {"worldSize", jsonNumber(60)}, {"terrainGrid", jsonNumber(33)},
                             {"treeCount", jsonNumber(2)}, {"bushCount", jsonNumber(0)}, {"rockCount", jsonNumber(0)},
                             {"clutterCount", jsonNumber(0)}})}}), host, &err);
    CHECK(partial.at("gridW").asInt() == 33 && partial.at("seed").asInt() == 5);
    // mixing the two descriptions, or a bad file, is an error that names the culprit
    CHECK(mcp::callTool("procedural_worldgen", obj({{"params", withParams.at("params")}, {"seed", jsonNumber(1)}}), host, &err).isNull() &&
          err.find("'seed'") != std::string::npos);
    CHECK(mcp::callTool("procedural_worldgen", obj({{"params", obj({{"wrldSize", jsonNumber(5)}})}}), host, &err).isNull() &&
          err.find("params.wrldSize") != std::string::npos);
    CHECK(mcp::callTool("procedural_worldgen", obj({{"params", jsonString("nope")}}), host, &err).isNull() &&
          err.find("params: expected an object") != std::string::npos);
    // attach / name still work next to params (no resolver in this host: nothing attached, but no error)
    const io::Json attachedFile = mcp::callTool(
        "procedural_worldgen", obj({{"params", withParams.at("params")}, {"attach", jsonBool(false)}, {"name", jsonString("w2")}}), host, &err);
    CHECK(attachedFile.at("worldHash").asString() == fullRun.at("worldHash").asString());
}

// --- world-state + undoable world generation (13d save/load, 13e GenerateWorldCommand) ------

void testWorldCommandTools() {
    using fuhglgraphics::command::CommandStack;
    using fuhglgraphics::world::WorldSimulation;
    using fuhglgraphics::weather::WeatherSystem;

    WorldSimulation sim;
    sim.initUniform(16, 16, 2.f, 0.3f, 0.6f);
    WeatherSystem weather(7u);
    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    host.simulation = &sim;
    host.weather = &weather;
    std::string err;

    // save -> step away -> load restores the exact saved state
    mcp::callTool("sim_step", obj({{"steps", jsonNumber(4)}}), host, &err);
    const std::uint64_t savedSteps = sim.stepCount();
    const std::uint64_t savedHash = static_cast<std::uint64_t>(sim.hash());
    const std::string path = (std::filesystem::temp_directory_path() / "fuhgl_mcp_worldstate.fgws").string();
    io::Json r = mcp::callTool("sim_save", obj({{"path", jsonString(path)}}), host, &err);
    CHECK(r.isObject() && r.at("saved").asBool() == true);
    mcp::callTool("sim_step", obj({{"steps", jsonNumber(9)}}), host, &err);
    CHECK(sim.stepCount() == savedSteps + 9);
    r = mcp::callTool("sim_load", obj({{"path", jsonString(path)}}), host, &err);
    CHECK(r.isObject());
    CHECK(sim.stepCount() == savedSteps);
    CHECK(static_cast<std::uint64_t>(sim.hash()) == savedHash); // bit-identical continuation

    // load through a command stack is undoable (the pre-load state returns as a blob)
    CommandStack stack;
    host.commands = &stack;
    mcp::callTool("sim_step", obj({{"steps", jsonNumber(2)}}), host, &err);
    const std::uint64_t preLoadSteps = sim.stepCount();
    const std::uint64_t preLoadHash = static_cast<std::uint64_t>(sim.hash());
    r = mcp::callTool("sim_load", obj({{"path", jsonString(path)}}), host, &err);
    CHECK(r.at("undoable").asBool() == true);
    CHECK(sim.stepCount() == savedSteps);
    CHECK(stack.undo());
    CHECK(sim.stepCount() == preLoadSteps);
    CHECK(static_cast<std::uint64_t>(sim.hash()) == preLoadHash);
    CHECK(stack.redo());
    CHECK(sim.stepCount() == savedSteps);

    // undoable world generation: attach -> undo -> gone -> redo -> back (same world)
    scene::Scene ws;
    mcp::ToolHost whost = makeHost(ws);
    CommandStack wstack;
    whost.commands = &wstack;
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> arena;
    std::vector<std::unique_ptr<fuhgl::render::MeshData>> dataArena;
    whost.meshArena = &arena;
    whost.meshDataArena = &dataArena;
    io::Json tiny = obj({{"mode", jsonString("landscape")}, {"seed", jsonNumber(42)},
                         {"terrainGrid", jsonNumber(17)}, {"worldSize", jsonNumber(60)},
                         {"treeCount", jsonNumber(3)}, {"bushCount", jsonNumber(2)},
                         {"rockCount", jsonNumber(1)}, {"clutterCount", jsonNumber(5)},
                         {"attach", jsonBool(true)}, {"name", jsonString("world")}});
    io::Json gen = mcp::callTool("procedural_worldgen", tiny, whost, &err);
    CHECK(gen.isObject() && gen.at("attachedNodes").asNumber() > 0);
    const std::string worldHashHex = gen.at("worldHash").asString();
    CHECK(worldHashHex.size() == 16);
    scene::Node* worldNode = findByName(ws.root(), "world");
    CHECK(worldNode != nullptr && worldNode->childCount() > 0);
    CHECK(wstack.depth() == 1); // generation + attach = ONE undoable command

    CHECK(wstack.undo());
    CHECK(findByName(ws.root(), "world") == nullptr);
    CHECK(wstack.redo());
    worldNode = findByName(ws.root(), "world");
    CHECK(worldNode != nullptr);

    // determinism: the same params on a fresh host produce the same world hash
    scene::Scene ws2;
    mcp::ToolHost whost2 = makeHost(ws2);
    CommandStack wstack2;
    whost2.commands = &wstack2;
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> arena2;
    std::vector<std::unique_ptr<fuhgl::render::MeshData>> dataArena2;
    whost2.meshArena = &arena2;
    whost2.meshDataArena = &dataArena2;
    io::Json gen2 = mcp::callTool("procedural_worldgen", tiny, whost2, &err);
    CHECK(gen2.at("worldHash").asString() == worldHashHex);
}

// --- terrain tools (13f: query + undoable brush) ---------------------------------------------

// sim_init + weather_advance: the hosts that offer a simulation object (stdio server, editor document) start
// without a grid; the tools say so, sim_init builds it, the weather can be run without a renderer.
void testSimInitAndWeatherAdvance() {
    using fuhglgraphics::weather::WeatherSystem;
    using fuhglgraphics::world::WorldSimulation;
    scene::Scene scene;
    std::string err;

    mcp::ToolHost bare = makeHost(scene); // no simulation, no weather
    CHECK(mcp::callTool("sim_init", obj({{"seed", jsonNumber(1)}}), bare, &err).isNull());
    CHECK(err.find("no simulation in host") != std::string::npos);
    CHECK(mcp::callTool("weather_advance", obj({{"seconds", jsonNumber(1)}}), bare, &err).isNull());
    CHECK(err.find("no weather system") != std::string::npos);

    WorldSimulation sim;
    WeatherSystem weather(5u);
    mcp::ToolHost host = makeHost(scene);
    host.simulation = &sim;
    host.weather = &weather;
    CHECK(mcp::callTool("sim_stats", obj({}), host, &err).isNull()); // object bound, grid not started
    CHECK(err.find("sim_init") != std::string::npos);
    CHECK(mcp::callTool("sim_step", obj({{"steps", jsonNumber(1)}}), host, &err).isNull());
    CHECK(mcp::callTool("sim_ignite", obj({{"x", jsonNumber(0)}, {"z", jsonNumber(0)}}), host, &err).isNull());

    // unknown published world / bad mode are refused and start nothing
    CHECK(mcp::callTool("sim_init", obj({{"world", jsonString("nowhere")}}), host, &err).isNull());
    CHECK(err.find("nowhere") != std::string::npos);
    CHECK(mcp::callTool("sim_init", obj({{"mode", jsonString("city")}}), host, &err).isNull());
    CHECK(sim.width() == 0);

    // generate here and start
    io::Json r = mcp::callTool("sim_init", obj({{"seed", jsonNumber(3)}, {"worldSize", jsonNumber(60)}}), host, &err);
    CHECK(r.isObject() && r.at("started").asBool());
    CHECK(sim.width() > 0 && r.at("cells").asNumber() > 0);
    const std::uint64_t h0 = sim.hash();
    r = mcp::callTool("sim_stats", obj({}), host, &err);
    CHECK(r.isObject() && r.at("steps").asNumber() == 0);
    // same seed -> same grid (deterministic)
    WorldSimulation sim2;
    mcp::ToolHost host2 = makeHost(scene);
    host2.simulation = &sim2;
    CHECK(mcp::callTool("sim_init", obj({{"seed", jsonNumber(3)}, {"worldSize", jsonNumber(60)}}), host2, &err).isObject());
    CHECK(sim2.hash() == h0);

    // a published world can be used by name
    auto pub = std::make_shared<fuhglgraphics::procedural::GeneratedWorld>(
        fuhglgraphics::procedural::generateWorld([] {
            fuhglgraphics::procedural::WorldGenParams p;
            p.seed = 3;
            p.worldSize = 60.f;
            return p;
        }(), nullptr));
    host2.worldLookup = [pub](const std::string& n) -> std::shared_ptr<const fuhglgraphics::procedural::GeneratedWorld> {
        return n == "world" ? pub : nullptr;
    };
    CHECK(mcp::callTool("sim_init", obj({{"world", jsonString("world")}}), host2, &err).isObject());
    CHECK(sim2.width() > 0);

    // weather without a renderer: set -> nothing arrives until time passes
    CHECK(mcp::callTool("weather_set", obj({{"type", jsonString("rain")}}), host, &err).isObject());
    r = mcp::callTool("weather_get", obj({}), host, &err);
    CHECK(r.at("rainIntensity").asNumber() < 0.01);
    CHECK(mcp::callTool("weather_advance", obj({{"seconds", jsonNumber(0)}}), host, &err).isNull());
    CHECK(mcp::callTool("weather_advance", obj({{"seconds", jsonNumber(100000)}}), host, &err).isNull());
    r = mcp::callTool("weather_advance", obj({{"seconds", jsonNumber(60)}}), host, &err);
    CHECK(r.isObject() && r.at("rainIntensity").asNumber() > 0.3);
    CHECK(r.at("targetType").asString() == "rain");

    // sim_step advanceWeather: moisture rises under rain; without it the weather stays where it is
    WeatherSystem still(5u);
    WorldSimulation simStill;
    mcp::ToolHost host3 = makeHost(scene);
    host3.simulation = &simStill;
    host3.weather = &still;
    CHECK(mcp::callTool("sim_init", obj({{"seed", jsonNumber(3)}, {"worldSize", jsonNumber(60)}}), host3, &err).isObject());
    CHECK(mcp::callTool("weather_set", obj({{"type", jsonString("rain")}}), host3, &err).isObject());
    CHECK(mcp::callTool("sim_step", obj({{"steps", jsonNumber(40)}}), host3, &err).isObject());
    CHECK(still.params().rainIntensity < 0.01f); // nobody ticked the weather
    WeatherSystem live(5u);
    WorldSimulation simLive;
    mcp::ToolHost host4 = makeHost(scene);
    host4.simulation = &simLive;
    host4.weather = &live;
    CHECK(mcp::callTool("sim_init", obj({{"seed", jsonNumber(3)}, {"worldSize", jsonNumber(60)}}), host4, &err).isObject());
    CHECK(mcp::callTool("weather_set", obj({{"type", jsonString("rain")}}), host4, &err).isObject());
    CHECK(mcp::callTool("sim_step", obj({{"steps", jsonNumber(200)}, {"advanceWeather", jsonBool(true)}}), host4, &err).isObject());
    CHECK(live.params().rainIntensity > 0.3f);
    CHECK(simLive.stats().meanSurfaceWet > simStill.stats().meanSurfaceWet);

    // sim_load works on a host whose simulation has no grid yet
    const std::string path = (std::filesystem::temp_directory_path() / "fuhgl_mcp_siminit.fgws").string();
    CHECK(mcp::callTool("sim_save", obj({{"path", jsonString(path)}}), host4, &err).isObject());
    WorldSimulation fresh;
    WeatherSystem freshWeather(5u);
    mcp::ToolHost host5 = makeHost(scene);
    host5.simulation = &fresh;
    host5.weather = &freshWeather;
    CHECK(mcp::callTool("sim_load", obj({{"path", jsonString(path)}}), host5, &err).isObject());
    CHECK(fresh.width() == simLive.width() && fresh.hash() == simLive.hash());
    std::filesystem::remove(path);
}

void testTerrainTools() {
    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    fuhglgraphics::command::CommandStack stack;
    host.commands = &stack;
    std::string err;

    // a hand-filled terrain (no GL: TerrainComponent::create is not called)
    scene::Node& terrainNode = scene.root().createChild("ground");
    scene::TerrainComponent& tc = terrainNode.attach<scene::TerrainComponent>();
    tc.gridW = tc.gridH = 9;
    tc.sizeX = tc.sizeZ = 8.f;
    tc.heightScale = 10.f;
    tc.heights.assign(81, 0.5f);

    // query: grid info + height probe (node-local, centered)
    io::Json r = mcp::callTool("terrain_query", obj({{"name", jsonString("ground")},
                                                      {"x", jsonNumber(0)}, {"z", jsonNumber(0)}}), host, &err);
    CHECK(r.isObject() && r.at("gridW").asNumber() == 9);
    CHECK_NEAR(r.at("heightAt").asNumber(), 5.0, 1e-4);
    CHECK(mcp::callTool("terrain_query", obj({{"name", jsonString("nope")}}), host, &err).isNull());

    // brush: undoable raise through the stack + command_undo restores
    r = mcp::callTool("terrain_brush", obj({{"name", jsonString("ground")}, {"x", jsonNumber(0)},
                                             {"z", jsonNumber(0)}, {"radius", jsonNumber(2)},
                                             {"mode", jsonString("raise")}, {"amount", jsonNumber(0.1)}}),
                      host, &err);
    CHECK(r.isObject() && r.at("undoable").asBool() == true);
    CHECK(r.at("changedCells").asNumber() > 0);
    CHECK(stack.depth() == 1);
    CHECK_NEAR(tc.heightAt(0.f, 0.f), 6.f, 1e-4);
    CHECK(mcp::callTool("command_undo", jsonObject({}), host, &err).isObject());
    CHECK_NEAR(tc.heightAt(0.f, 0.f), 5.f, 1e-4);
    CHECK(mcp::callTool("command_redo", jsonObject({}), host, &err).isObject());
    CHECK_NEAR(tc.heightAt(0.f, 0.f), 6.f, 1e-4);

    // unknown mode / off-map brush are clean errors
    CHECK(mcp::callTool("terrain_brush", obj({{"name", jsonString("ground")},
                                               {"mode", jsonString("carve")}}), host, &err).isNull());
    CHECK(mcp::callTool("terrain_brush", obj({{"name", jsonString("ground")}, {"x", jsonNumber(100)},
                                               {"z", jsonNumber(100)}}), host, &err).isNull());
}

// --- textures: scene_set_texture (one undo step), file references saved with the scene ---------

void testSceneTextureTool() {
    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    fuhglgraphics::command::CommandStack stack;
    host.commands = &stack;
    std::string err;
    scene::Node& box = scene.root().createChild("box");
    box.attach<scene::MeshComponent>().addMesh(nullptr);
    scene::Node& glb = scene.root().createChild("imported");
    static const fuhgl::render::Material kImported;
    glb.attach<scene::MeshComponent>().addMesh(nullptr).material = &kImported;

    // a host without a texture resolver (no GL): the reference is stored, nothing is attached
    io::Json r = mcp::callTool("scene_set_texture", obj({{"name", jsonString("box")}, {"path", jsonString("brick.png")}}), host, &err);
    CHECK(r.isObject() && r.at("path").asString() == "brick.png" && !r.at("attached").asBool());
    scene::MeshEntry& e = box.find<scene::MeshComponent>()->meshes[0];
    CHECK(e.albedoTexturePath == "brick.png" && e.albedoTexture == nullptr);
    CHECK(stack.depth() == 1 && stack.log().back().command == "setTexture");

    // with a resolver: the GL texture lands in the entry, the normal map is a second slot
    static fuhgl::Texture texA, texN; // addresses only; never bound in this test
    int loads = 0;
    host.textureResolver = [&](const std::string& p, std::string* e2) -> const fuhgl::Texture* {
        ++loads;
        if (p.find("missing") != std::string::npos) { if (e2) *e2 = "cannot open image: " + p; return nullptr; }
        return p.find("normal") != std::string::npos ? &texN : &texA;
    };
    r = mcp::callTool("scene_set_texture", obj({{"name", jsonString("box")}, {"path", jsonString("wall.png")}}), host, &err);
    CHECK(r.isObject() && r.at("attached").asBool());
    CHECK(e.albedoTexture == &texA && e.albedoTexturePath == "wall.png");
    r = mcp::callTool("scene_set_texture", obj({{"name", jsonString("box")}, {"slot", jsonString("normal")}, {"path", jsonString("wall_normal.png")}}), host, &err);
    CHECK(r.isObject() && e.normalMap == &texN && e.normalMapPath == "wall_normal.png");
    CHECK(stack.depth() == 3);

    // undo / redo restore both the reference and the pointer
    CHECK(stack.undo());
    CHECK(e.normalMap == nullptr && e.normalMapPath.empty() && e.albedoTexture == &texA);
    CHECK(stack.undo());
    CHECK(e.albedoTexturePath == "brick.png" && e.albedoTexture == nullptr);
    CHECK(stack.redo() && e.albedoTexture == &texA);
    CHECK(stack.redo() && e.normalMap == &texN && e.normalMapPath == "wall_normal.png");

    // refused: unreadable file (nothing changes), bad slot, missing path, imported material, no mesh, bad index
    const std::size_t d = stack.depth();
    CHECK(mcp::callTool("scene_set_texture", obj({{"name", jsonString("box")}, {"path", jsonString("missing.png")}}), host, &err).isNull());
    CHECK(err.find("missing.png") != std::string::npos);
    CHECK(mcp::callTool("scene_set_texture", obj({{"name", jsonString("box")}, {"slot", jsonString("height")}, {"path", jsonString("a.png")}}), host, &err).isNull());
    CHECK(mcp::callTool("scene_set_texture", obj({{"name", jsonString("box")}}), host, &err).isNull());
    CHECK(mcp::callTool("scene_set_texture", obj({{"name", jsonString("imported")}, {"path", jsonString("a.png")}}), host, &err).isNull());
    CHECK(err.find("imported material") != std::string::npos);
    CHECK(mcp::callTool("scene_set_texture", obj({{"name", jsonString("box")}, {"mesh", jsonNumber(3)}, {"path", jsonString("a.png")}}), host, &err).isNull());
    CHECK(mcp::callTool("scene_set_texture", obj({{"name", jsonString("nope")}, {"path", jsonString("a.png")}}), host, &err).isNull());
    CHECK(stack.depth() == d);

    // scene_inspect shows the references
    io::Json insp = mcp::callTool("scene_inspect", obj({{"name", jsonString("box")}}), host, &err);
    CHECK(insp.isObject());
    CHECK(io::writeJson(insp).find("wall.png") != std::string::npos);

    // the references are part of the saved scene; loading resolves them again (a missing file keeps the path)
    const io::Json saved = scene::sceneToJson(scene);
    CHECK(io::writeJson(saved).find("albedoTexture") != std::string::npos);
    scene::Scene back;
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> arena;
    loads = 0;
    CHECK(scene::sceneFromJson(back, saved, nullptr, arena, &err,
                               [&](const std::string& p) -> const fuhgl::Texture* { ++loads; return p == "wall.png" ? &texA : nullptr; }));
    CHECK(loads == 2); // wall.png and wall_normal.png
    const scene::Node* nb = nullptr;
    for (const auto& c : back.root().children())
        if (c->name() == "box") nb = c.get();
    const scene::MeshComponent* mb = nb ? nb->find<scene::MeshComponent>() : nullptr;
    CHECK(mb && !mb->meshes.empty() && mb->meshes[0].albedoTexturePath == "wall.png" && mb->meshes[0].albedoTexture == &texA);
    CHECK(mb && mb->meshes[0].normalMapPath == "wall_normal.png" && mb->meshes[0].normalMap == nullptr);

    // "none" removes the texture; replay record round trip
    r = mcp::callTool("scene_set_texture", obj({{"name", jsonString("box")}, {"path", jsonString("none")}}), host, &err);
    CHECK(r.isObject() && e.albedoTexturePath.empty() && e.albedoTexture == nullptr);
    {
        fuhglgraphics::command::SetTextureCommand c(scene, &box, 0, fuhglgraphics::command::TextureSlot::NormalMap, "x.png", &texN);
        io::Json rec;
        CHECK(c.toJson(rec) && rec.at("slot").asString() == "normal" && rec.at("texture").asString() == "x.png");
        std::unique_ptr<fuhglgraphics::command::Command> again = fuhglgraphics::command::createSceneCommand(scene, rec, &err);
        CHECK(again != nullptr && again->execute(&err));
        CHECK(e.normalMapPath == "x.png" && e.normalMap == nullptr); // replay has no GL: reference only
        again->undo();
        CHECK(e.normalMapPath == "wall_normal.png" || e.normalMapPath.empty());
    }
}

// --- material + per-node effect tools (13g: undoable over the command seam) -----------------

void testMaterialEffectTools() {
    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    fuhglgraphics::command::CommandStack stack;
    host.commands = &stack;
    std::string err;

    scene::Node& box = scene.root().createChild("box");
    scene::MeshEntry& e = box.attach<scene::MeshComponent>().addMesh(nullptr);
    e.albedo = {0.5f, 0.5f, 0.5f};
    e.metallic = 0.f;
    e.roughness = 1.f;

    // material subset: metallic + roughness (albedo untouched) — undoable
    io::Json r = mcp::callTool("scene_set_material", obj({{"name", jsonString("box")},
                                                          {"metallic", jsonNumber(0.9)},
                                                          {"roughness", jsonNumber(0.2)}}), host, &err);
    CHECK(r.isObject() && r.at("undoable").asBool() == true);
    CHECK_NEAR(e.metallic, 0.9f, 1e-6f);
    CHECK_NEAR(e.roughness, 0.2f, 1e-6f);
    CHECK_NEAR(e.albedo.x, 0.5f, 1e-6f); // subset semantics
    CHECK(stack.depth() == 1);
    CHECK(stack.undo());
    CHECK_NEAR(e.metallic, 0.f, 1e-6f); // the old values restored
    CHECK_NEAR(e.roughness, 1.f, 1e-6f);
    CHECK(stack.redo());
    CHECK_NEAR(e.metallic, 0.9f, 1e-6f);
    CHECK(mcp::callTool("scene_set_material", obj({{"name", jsonString("box")},
                                                    {"mesh", jsonNumber(5)}, {"ao", jsonNumber(0.5)}}),
                        host, &err).isNull()); // mesh index out of range

    // per-node effect toggle + param, both undoable
    r = mcp::callTool("scene_set_effect", obj({{"name", jsonString("box")},
                                                {"effect", jsonString("bloom")},
                                                {"enabled", jsonBool(true)}}), host, &err);
    CHECK(r.isObject());
    CHECK(box.effects.enabled(fuhglgraphics::render::Effect::Bloom));
    CHECK(stack.undo());
    CHECK(!box.effects.enabled(fuhglgraphics::render::Effect::Bloom));

    const float exposureBefore = box.effects.params.exposure;
    r = mcp::callTool("scene_set_effect_param", obj({{"name", jsonString("box")},
                                                      {"param", jsonString("exposure")},
                                                      {"value", jsonNumber(2.5)}}), host, &err);
    CHECK(r.isObject());
    CHECK_NEAR(box.effects.params.exposure, 2.5, 1e-6);
    CHECK(stack.undo());
    CHECK_NEAR(box.effects.params.exposure, exposureBefore, 1e-6);
    CHECK(mcp::callTool("scene_set_effect_param", obj({{"name", jsonString("box")},
                                                        {"param", jsonString("nope")},
                                                        {"value", jsonNumber(1)}}), host, &err).isNull());
    CHECK(mcp::callTool("scene_set_effect", obj({{"effect", jsonString("nope")}}), host, &err).isNull());

    // effect looks: one undo step, no piling up, unknown look refused, replay record
    {
        using fuhglgraphics::render::Effect;
        io::Json ls = mcp::callTool("render_list_looks", obj({}), host, &err);
        CHECK(ls.isObject() && ls.at("looks").isArray() && ls.at("looks").arr.size() == scene::looks().size());
        for (const scene::Look& l : scene::looks()) { // every shipped look applies and only sets accepted parameters
            scene::Effects fx;
            std::string e2;
            CHECK(scene::applyLook(fx, l, &e2));
            for (Effect e : l.effects) CHECK(fx.enabled(e));
        }
        box.effects = scene::Effects{};
        box.effects.enable(Effect::Water); // outside the look set: must survive every look
        box.effects.params.shadowStrength = 0.4f;
        const std::size_t before = stack.depth();
        r = mcp::callTool("scene_apply_look", obj({{"name", jsonString("box")}, {"look", jsonString("comic")}}), host, &err);
        CHECK(r.isObject());
        CHECK(stack.depth() == before + 1);
        CHECK(box.effects.enabled(Effect::ComicLook) && box.effects.enabled(Effect::Water));
        CHECK_NEAR(box.effects.params.comicLevels, 5, 1e-6);
        r = mcp::callTool("scene_apply_look", obj({{"name", jsonString("box")}, {"look", jsonString("Rainy")}}), host, &err);
        CHECK(r.isObject()); // case-insensitive
        CHECK(!box.effects.enabled(Effect::ComicLook)); // the comic look is gone, not piled up
        CHECK(box.effects.enabled(Effect::Wetness) && box.effects.enabled(Effect::Water));
        CHECK_NEAR(box.effects.params.comicLevels, 6, 1e-6); // back to the default
        CHECK_NEAR(box.effects.params.shadowStrength, 0.4, 1e-6); // not part of the look set
        CHECK(stack.log().back().command == "applyLook");
        {   // replay record round trip
            command::ApplyLookCommand c(scene, &box, "horror");
            io::Json rec;
            CHECK(c.toJson(rec) && rec.at("look").asString() == "horror");
            std::unique_ptr<command::Command> again = command::createSceneCommand(scene, rec, &err);
            CHECK(again != nullptr && again->execute(&err));
            CHECK(box.effects.enabled(Effect::Vignette) && box.effects.enabled(Effect::FilmGrain));
            again->undo();
        }
        CHECK(stack.undo());
        CHECK(box.effects.enabled(Effect::ComicLook) && !box.effects.enabled(Effect::Wetness));
        CHECK(stack.undo());
        CHECK(!box.effects.enabled(Effect::ComicLook) && box.effects.enabled(Effect::Water));
        CHECK_NEAR(box.effects.params.comicLevels, 6, 1e-6);
        const std::size_t d = stack.depth();
        CHECK(mcp::callTool("scene_apply_look", obj({{"name", jsonString("box")}, {"look", jsonString("nope")}}), host, &err).isNull());
        CHECK(stack.depth() == d); // refused: nothing changed
        CHECK(mcp::callTool("scene_apply_look", obj({{"look", jsonString("")}}), host, &err).isNull());
    }
}

void testMcpServer() {
    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    // initialize
    io::Json initReq = mcp::makeRequest(jsonNumber(1), "initialize", jsonObject({}));
    std::string resp = mcp::handleLine(mcp::serializeMessage(initReq), host);
    mcp::Message m;
    CHECK(mcp::parseMessage(resp, m));
    CHECK(m.kind == mcp::Message::Kind::Response);
    CHECK(m.result.at("protocolVersion").asString() == mcp::kProtocolVersion);
    CHECK(m.result.at("serverInfo").at("name").asString() == "fuhglgraphics");
    // notification -> no response
    CHECK(mcp::handleLine(mcp::serializeMessage(
                              mcp::makeNotification("notifications/initialized", jsonObject({}))), host).empty());
    // ping
    resp = mcp::handleLine(mcp::serializeMessage(mcp::makeRequest(jsonNumber(2), "ping", jsonObject({}))), host);
    CHECK(mcp::parseMessage(resp, m) && m.result.isObject());
    // tools/list over the wire
    resp = mcp::handleLine(mcp::serializeMessage(mcp::makeRequest(jsonNumber(3), "tools/list", jsonObject({}))), host);
    CHECK(mcp::parseMessage(resp, m) && m.result.at("tools").isArray());
    // tools/call render_set_effect over the wire
    io::Json callReq = mcp::makeRequest(jsonNumber(4), "tools/call",
                                        obj({{"name", jsonString("render_set_effect")},
                                             {"arguments", obj({{"effect", jsonString("SSAO")}, {"enabled", jsonBool(true)}})}}));
    resp = mcp::handleLine(mcp::serializeMessage(callReq), host);
    CHECK(mcp::parseMessage(resp, m));
    CHECK(m.result.at("content").arr[0].at("text").asString().find("SSAO") != std::string::npos);
    CHECK(m.result.at("isError").asBool() == false);
    CHECK(scene.root().effects.enabled(render::Effect::Ssao));
    // tools/call with a bad tool -> isError result
    callReq = mcp::makeRequest(jsonNumber(5), "tools/call", obj({{"name", jsonString("bogus")}}));
    resp = mcp::handleLine(mcp::serializeMessage(callReq), host);
    CHECK(mcp::parseMessage(resp, m) && m.result.at("isError").asBool() == true);
    // unknown method -> -32601
    resp = mcp::handleLine(mcp::serializeMessage(mcp::makeRequest(jsonNumber(6), "bogus/method", jsonObject({}))), host);
    CHECK(mcp::parseMessage(resp, m) && m.errorCode == mcp::kMethodNotFound);
    // malformed line -> -32700
    resp = mcp::handleLine("{oops", host);
    CHECK(mcp::parseMessage(resp, m) && m.errorCode == mcp::kParseError);
    // runServer end-to-end over stringstreams
    std::istringstream in;
    std::ostringstream out;
    in.str(mcp::serializeMessage(mcp::makeRequest(jsonNumber(10), "initialize", jsonObject({}))) + "\n" +
           mcp::serializeMessage(mcp::makeNotification("notifications/initialized", jsonObject({}))) + "\n" +
           mcp::serializeMessage(mcp::makeRequest(jsonNumber(11), "tools/call",
                                                  obj({{"name", jsonString("procedural_noise")},
                                                       {"arguments", obj({{"seed", jsonNumber(3)}, {"kind", jsonString("value2")},
                                                                           {"x", jsonNumber(0.5)}, {"y", jsonNumber(0.5)}})}}))) + "\n");
    CHECK(mcp::runServer(host, in, out));
    std::istringstream outIn(out.str());
    std::string l1, l2, extra;
    CHECK(std::getline(outIn, l1) && std::getline(outIn, l2));
    CHECK(!std::getline(outIn, extra)); // exactly two responses (the notification got none)
    CHECK(mcp::parseMessage(l1, m) && mcp::idEquals(m.id, jsonNumber(10)));
    CHECK(mcp::parseMessage(l2, m) && mcp::idEquals(m.id, jsonNumber(11)) && m.result.at("content").isArray());
}

void testAssetCache() {
    const std::string dir = "/tmp/fuhglgraphics_test_asset_cache";
    std::filesystem::remove_all(dir);
    io::AssetCache cache;
    std::string err;
    CHECK(cache.open(dir, &err));
    CHECK(cache.isOpen());
    // write a source file
    const std::string src = dir + "_src.bin";
    {
        std::ofstream f(src, std::ios::binary);
        const char data[] = "hello asset cache";
        f.write(data, sizeof(data));
    }
    std::string cached;
    CHECK(cache.put(src, cached, &err));
    CHECK(!cached.empty());
    const std::string hash = cache.hashOfFile(src, &err);
    CHECK(hash.size() == 16);
    // identical content -> same hash -> same cache path, no duplicate
    const std::string src2 = dir + "_src2.bin";
    {
        std::ofstream f(src2, std::ios::binary);
        const char data[] = "hello asset cache";
        f.write(data, sizeof(data));
    }
    std::string cached2;
    CHECK(cache.put(src2, cached2, &err));
    CHECK(cached2 == cached);
    CHECK(cache.hashOfFile(src2, &err) == hash);
    // get
    std::string got;
    CHECK(cache.get(hash, "bin", got, &err));
    CHECK(got == cached);
    CHECK(!cache.get("0000000000000000", "bin", got, &err));
    // hashBytes known vector: FNV-1a64("") = cbf29ce484222325
    CHECK(io::AssetCache::hashBytes(nullptr, 0) == "cbf29ce484222325");
    std::filesystem::remove_all(dir);
}

} // namespace

/// B4d: asset browser tools over the AssetDatabase (list/filter, info with dependencies, import).
void testSceneQueryTools() {
    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    std::string err;
    auto call = [&](const char* tool, io::Json args) { err.clear(); return mcp::callTool(tool, args, host, &err); };
    // tree:  root / world / {house_a (box), house_b (box), lamp (light)} , root / far (box)
    call("scene_add_node", obj({{"name", jsonString("world")}}));
    // GL-free mesh nodes: a MeshComponent entry with an explicit local AABB (what a real mesh would
    // provide through its bounding sphere) — the data-only shape tool attaches nothing without a GL mesh
    scene::Node* world = nullptr;
    for (const auto& c : scene.root().children()) if (c->name() == "world") world = c.get();
    CHECK(world != nullptr);
    auto addBox = [&](scene::Node& parent, const char* name, float x) {
        scene::Node& n = parent.createChild(name);
        n.translation = {x, 0.f, 0.f};
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(nullptr);
        e.hasAabb = true;
        e.aabbMin = {-1.f, -1.f, -1.f};
        e.aabbMax = {1.f, 1.f, 1.f};
    };
    addBox(*world, "house_a", 0.f);
    addBox(*world, "house_b", 10.f);
    call("scene_add_light", obj({{"type", jsonString("point")}, {"name", jsonString("lamp")}, {"parent", jsonString("world")},
                                 {"translation", vec3({5, 3, 0})}}));
    addBox(scene.root(), "far", 100.f);

    // --- scene_query: statistics straight from the runtime view ---
    io::Json r = call("scene_query", jsonObject({}));
    CHECK(!r.isNull() && r.at("nodes").asInt(0) == 6 && r.at("maxDepth").asInt(0) == 2);
    CHECK(r.at("components").at("light").asInt(0) == 1);
    r = call("scene_query", obj({{"under", jsonString("world")}}));
    CHECK(r.at("nodes").asInt(0) == 4);

    // --- scene_find: name / component / depth / subtree ---
    r = call("scene_find", obj({{"nameContains", jsonString("HOUSE")}}));
    CHECK(r.at("total").asInt(0) == 2 && r.at("nodes").arr[0].at("path").asString() == "root/world/house_a");
    r = call("scene_find", obj({{"component", jsonString("light")}}));
    CHECK(r.at("total").asInt(0) == 1 && r.at("nodes").arr[0].at("name").asString() == "lamp");
    r = call("scene_find", obj({{"under", jsonString("world")}, {"maxDepth", jsonNumber(1)}}));
    CHECK(r.at("total").asInt(0) == 1 && r.at("nodes").arr[0].at("name").asString() == "world");
    r = call("scene_find", obj({{"under", jsonString("nope")}}));
    CHECK(r.isNull() && !err.empty());
    // spatial: box around the origin hits house_a only (lamp has no bounds, house_b is at x=10)
    r = call("scene_find", obj({{"boxMin", vec3({-2, -2, -2})}, {"boxMax", vec3({2, 2, 2})}, {"component", jsonString("mesh")}}));
    CHECK(r.at("total").asInt(0) == 1 && r.at("nodes").arr[0].at("name").asString() == "house_a");
    // sphere + distance sort around x=9: house_b first, then house_a (radius reaches both), world group node
    r = call("scene_find", obj({{"center", vec3({9, 0, 0})}, {"radius", jsonNumber(10)}, {"component", jsonString("mesh")},
                                {"nearTo", vec3({9, 0, 0})}}));
    CHECK(r.at("count").asInt(0) == 2 && r.at("nodes").arr[0].at("name").asString() == "house_b");
    CHECK(r.at("nodes").arr[0].at("distance").asNumber(99) < r.at("nodes").arr[1].at("distance").asNumber(0));
    r = call("scene_find", obj({{"component", jsonString("mesh")}, {"limit", jsonNumber(1)}}));
    CHECK(r.at("total").asInt(0) == 3 && r.at("count").asInt(0) == 1); // total counts past the limit
    r = call("scene_find", obj({{"boxMin", vec3({0, 0, 0})}}));
    CHECK(r.isNull() && !err.empty()); // boxMin without boxMax

    // --- scene_select: set/add/remove/get/clear, by path and by filter ---
    r = call("scene_select", obj({{"paths", jsonArray({jsonString("house_b")})}}));
    CHECK(r.at("count").asInt(0) == 1 && r.at("selection").arr[0].at("path").asString() == "root/world/house_b");
    r = call("scene_select", obj({{"mode", jsonString("add")}, {"component", jsonString("light")}}));
    CHECK(r.at("count").asInt(0) == 2);
    r = call("scene_select", obj({{"mode", jsonString("add")}, {"paths", jsonArray({jsonString("root/world/house_b")})}}));
    CHECK(r.at("count").asInt(0) == 2); // no duplicates
    r = call("scene_select", obj({{"mode", jsonString("remove")}, {"paths", jsonArray({jsonString("house_b")})}}));
    CHECK(r.at("count").asInt(0) == 1 && r.at("selection").arr[0].at("path").asString() == "root/world/lamp");
    r = call("scene_select", obj({{"paths", jsonArray({jsonString("ghost")})}}));
    CHECK(r.isNull() && !err.empty());
    CHECK(host.selection.size() == 1); // a failed call leaves the selection alone

    // --- scene_inspect: default target = first selected node; details of the components ---
    r = call("scene_inspect", jsonObject({}));
    CHECK(r.at("name").asString() == "lamp" && r.at("selected").asBool(false) && r.at("parent").asString() == "root/world");
    CHECK(r.at("components").arr.size() == 1 && r.at("components").arr[0].at("kind").asString() == "light" &&
          r.at("components").arr[0].at("type").asString() == "point");
    CHECK(r.at("worldPosition").arr[0].asNumber(0) > 4.9 && r.at("worldPosition").arr[0].asNumber(0) < 5.1);
    r = call("scene_inspect", obj({{"path", jsonString("root/far")}}));
    CHECK(r.at("depth").asInt(-1) == 1 && r.at("components").arr[0].at("kind").asString() == "mesh" &&
          r.at("boundsMax").arr[0].asNumber(0) > 100.9);
    CHECK(call("scene_inspect", obj({{"path", jsonString("root/zzz")}})).isNull());

    // --- the structure follows edits: removing a node updates the next query ---
    call("scene_remove_node", obj({{"name", jsonString("far")}}));
    r = call("scene_query", jsonObject({}));
    CHECK(r.at("nodes").asInt(0) == 5);
    r = call("scene_select", obj({{"mode", jsonString("get")}}));
    CHECK(r.at("count").asInt(0) == 1);
    host.selection.push_back("root/far"); // stale path stays listed, flagged as missing
    r = call("scene_select", obj({{"mode", jsonString("get")}}));
    CHECK(r.at("selection").arr[1].at("exists").asBool(true) == false);

    // --- pure helpers: pre-order subtree ranges + path resolution agree with the tool view ---
    const scene::RuntimeView& view = scene.runtimeView();
    std::uint32_t rec = 0;
    CHECK(scene::resolveNode(view, "root/world/house_a", rec) && scene::nodePath(view, rec) == "root/world/house_a");
    CHECK(scene::subtreeEnd(view, 0) == view.size());
    CHECK(scene::resolveNode(view, "world", rec) && scene::subtreeEnd(view, rec) - rec == 4);
    CHECK(!scene::resolveNode(view, "root/house_a", rec)); // not a direct child of root
}

void testAssetTools() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "fgg_mcp_assets";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "shaders");
    fs::create_directories(root / "data");
    int timestampOffset = 0;
    auto put = [&](const char* rel, const char* text) {
        const fs::path path = root / rel;
        std::ofstream(path) << text;
        // Match test_asset_database: a same-size edit must have a distinct mtime,
        // even on filesystems where consecutive writes share a clock tick.
        fs::last_write_time(path, fs::file_time_type::clock::now() + std::chrono::seconds(++timestampOffset));
    };
    put("shaders/common.glsl", "#pragma once\nfloat c() { return 1.0; }\n");
    put("shaders/a.frag", "#version 330 core\n#include \"common.glsl\"\nvoid main() {}\n");
    put("data/x.json", "{}");

    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    std::string err;
    CHECK(mcp::callTool("asset_list", jsonObject({}), host, &err).isNull()); // no database bound
    CHECK(!err.empty());

    assets::AssetDatabase db;
    CHECK(db.open(root.string(), (root / ".cache").string(), &err));
    host.assets = &db;

    err.clear();
    io::Json r = mcp::callTool("asset_import", jsonObject({}), host, &err);
    CHECK(!r.isNull() && r.at("added").asInt(0) == 3 && r.at("imported").arr.size() == 3 && r.at("failed").arr.empty());
    r = mcp::callTool("asset_import", jsonObject({}), host, &err); // incremental: nothing to do
    CHECK(r.at("imported").arr.empty() && r.at("upToDate").asInt(0) == 3);

    r = mcp::callTool("asset_list", jsonObject({}), host, &err);
    CHECK(r.at("total").asInt(0) == 3 && r.at("assets").arr.size() == 3);
    CHECK(r.at("assets").arr[0].at("path").asString() == "data/x.json"); // sorted by path
    r = mcp::callTool("asset_list", obj({{"type", jsonString("shader")}, {"query", jsonString("a.")}}), host, &err);
    CHECK(r.at("total").asInt(0) == 1 && r.at("assets").arr[0].at("path").asString() == "shaders/a.frag");
    CHECK(r.at("assets").arr[0].at("imported").asBool(false));
    r = mcp::callTool("asset_list", obj({{"limit", jsonNumber(1)}}), host, &err);
    CHECK(r.at("total").asInt(0) == 3 && r.at("assets").arr.size() == 1);

    r = mcp::callTool("asset_info", obj({{"path", jsonString("shaders/a.frag")}}), host, &err);
    CHECK(r.at("type").asString() == "shader" && r.at("dependencies").arr.size() == 1 &&
          r.at("dependencies").arr[0].asString() == "shaders/common.glsl" && r.at("derivedKey").asString().size() == 16);
    const std::string id = r.at("id").asString();
    r = mcp::callTool("asset_info", obj({{"path", jsonString("shaders/common.glsl")}}), host, &err);
    CHECK(r.at("dependents").arr.size() == 1 && r.at("dependents").arr[0].asString() == "shaders/a.frag");
    r = mcp::callTool("asset_info", obj({{"id", jsonString(id)}}), host, &err);
    CHECK(r.at("path").asString() == "shaders/a.frag");
    CHECK(mcp::callTool("asset_info", obj({{"path", jsonString("nope")}}), host, &err).isNull());

    put("shaders/common.glsl", "#pragma once\nfloat c() { return 2.0; }\n"); // dependency edit re-imports the dependent
    r = mcp::callTool("asset_import", jsonObject({}), host, &err);
    CHECK(r.at("modified").asInt(0) == 1 && r.at("imported").arr.size() == 2);
    fs::remove_all(root, ec);
}

bool hasNode(const scene::Node& n, const std::string& name) {
    if (n.name() == name) return true;
    for (const auto& c : n.children())
        if (hasNode(*c, name)) return true;
    return false;
}

void testCatalogTools() {
    scene::Scene scene;
    mcp::ToolHost host = makeHost(scene);
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> arena;
    std::vector<std::unique_ptr<fuhgl::render::MeshData>> dataArena;
    host.meshArena = &arena;
    host.meshDataArena = &dataArena;
    std::string err;

    // asset_catalog: everything, or one generator
    io::Json all = mcp::callTool("asset_catalog", jsonObject({}), host, &err);
    CHECK(all.at("generators").arr.size() == 5 && all.at("formatVersion").asInt() == 1);
    io::Json one = mcp::callTool("asset_catalog", obj({{"generator", jsonString("prop.modern")}}), host, &err);
    CHECK(one.at("generators").arr.size() == 1);
    const io::Json& g = one.at("generators").arr[0];
    CHECK(g.at("id").asString() == "prop.modern" && g.at("output").asString() == "prop" && g.at("kinds").arr.size() == 30);
    bool sawWood = false, sawScale = false;
    for (const io::Json& p : g.at("params").arr) {
        if (p.at("key").asString() == "wood") sawWood = p.at("type").asString() == "enum" && p.at("values").arr.size() == 3 && p.at("default").asString() == "oak";
        if (p.at("key").asString() == "scale") sawScale = p.at("min").asNumber() == 0.25 && p.at("max").asNumber() == 4 && p.at("default").asNumber() == 1;
    }
    CHECK(sawWood && sawScale);
    CHECK(mcp::callTool("asset_catalog", obj({{"generator", jsonString("prop.martian")}}), host, &err).isNull() &&
          err.find("generator: unknown 'prop.martian'") != std::string::npos);

    // asset_generate: a prop; the stored definition generates the same asset again
    const io::Json propDef = obj({{"generator", jsonString("prop.medieval")}, {"kind", jsonString("chest")},
                                  {"seed", jsonNumber(7)}, {"params", obj({{"wear", jsonNumber(0.6)}})}});
    io::Json r = mcp::callTool("asset_generate", obj({{"definition", propDef}}), host, &err);
    CHECK(r.at("typeId").asString() == "prop.medieval:chest" && r.at("output").asString() == "prop");
    CHECK(r.at("instanceKey").asString().rfind("prop.medieval:chest@v1#", 0) == 0);
    CHECK(r.at("contentHash").asString().size() == 16 && !r.at("stale").asBool(true));
    CHECK(r.at("lods").asInt() == 3 && r.at("mesh").at("triangles").asInt() > 0);
    CHECK(r.at("definition").at("params").at("wear").asNumber() == 0.6 && r.at("definition").at("params").size() == 7);
    CHECK(!r.contains("attached"));
    const io::Json again = mcp::callTool("asset_generate", obj({{"definition", r.at("definition")}}), host, &err);
    CHECK(again.at("contentHash").asString() == r.at("contentHash").asString() &&
          again.at("instanceKey").asString() == r.at("instanceKey").asString());

    // attach
    r = mcp::callTool("asset_generate", obj({{"definition", propDef}, {"attach", jsonBool(true)}, {"name", jsonString("crate")}}), host, &err);
    CHECK(r.at("attached").asBool() && r.at("attachedMeshes").asInt() == 1 && r.at("node").asString() == "crate");
    CHECK(!r.at("undoable").asBool(true));               // no command stack bound: added directly
    CHECK(hasNode(scene.root(), "crate") && hasNode(scene.root(), "mesh"));

    // levels
    r = mcp::callTool("asset_generate",
                      obj({{"definition", obj({{"generator", jsonString("level.dungeon")}, {"kind", jsonString("level")},
                                               {"seed", jsonNumber(5)},
                                               {"params", obj({{"roomCount", jsonNumber(4)}, {"era", jsonString("modern")}})}})},
                           {"attach", jsonBool(true)}, {"name", jsonString("dg")}}),
                      host, &err);
    CHECK(r.at("output").asString() == "dungeon_level" && r.at("rooms").asInt() == 4 && r.at("props").asInt() > 0);
    CHECK(r.at("attachedMeshes").asInt() >= 2 && hasNode(scene.root(), "dg") && hasNode(scene.root(), "floors"));
    r = mcp::callTool("asset_generate",
                      obj({{"definition", obj({{"generator", jsonString("level.cave")}, {"kind", jsonString("level")},
                                               {"params", obj({{"chamberCount", jsonNumber(3)}, {"voxelSize", jsonNumber(0.6)}})}})}}),
                      host, &err);
    CHECK(r.at("output").asString() == "cave_level" && r.at("chambers").asInt() == 3 && r.at("contentHash").asString().size() == 16);

    // per-room roles: listed by asset_catalog, applied by asset_generate, echoed in the complete definition
    {
        const io::Json cat = mcp::callTool("asset_catalog", obj({{"generator", jsonString("level.dungeon")}}), host, &err);
        bool listed = false;
        for (const io::Json& g : cat.at("generators").arr)
            for (const io::Json& p : g.at("params").arr)
                if (p.at("key").asString() == "roomTypes")
                    listed = p.at("type").asString() == "room_roles" && p.at("default").arr.empty() && p.at("values").arr.size() == static_cast<std::size_t>(procedural::kDungeonRoomTypeCount) - 2; // every role but entrance and exit
        CHECK(listed);
        io::Json role = obj({{"room", jsonNumber(2)}, {"type", jsonString("vault")}});
        r = mcp::callTool("asset_generate",
                          obj({{"definition", obj({{"generator", jsonString("level.dungeon")}, {"kind", jsonString("level")},
                                                   {"seed", jsonNumber(5)},
                                                   {"params", obj({{"roomCount", jsonNumber(4)},
                                                                   {"roomTypes", jsonArray({role})}})}})}}),
                          host, &err);
        CHECK(r.at("rooms").asInt() == 4);
        CHECK(r.at("definition").at("params").at("roomTypes").arr.size() == 1);
        err.clear();
        CHECK(mcp::callTool("asset_generate",
                            obj({{"definition", obj({{"generator", jsonString("level.dungeon")}, {"kind", jsonString("level")},
                                                     {"params", obj({{"roomCount", jsonNumber(4)},
                                                                     {"roomTypes", jsonArray({obj({{"room", jsonNumber(4)}, {"type", jsonString("hall")}})})}})}})}}),
                            host, &err).isNull());
        CHECK(err.find("params.roomTypes[0].room: 4 is not below roomCount (4)") != std::string::npos);
    }

    // errors name the offender and change nothing
    auto expectErr = [&](const io::Json& def, const char* msg) {
        err.clear();
        CHECK(mcp::callTool("asset_generate", obj({{"definition", def}, {"attach", jsonBool(true)}}), host, &err).isNull());
        CHECK(err.find(msg) != std::string::npos);
        if (err.find(msg) == std::string::npos) std::fprintf(stderr, "  expected \"%s\" in \"%s\"\n", msg, err.c_str());
    };
    const std::size_t childrenBefore = scene.root().childCount();
    expectErr(obj({{"generator", jsonString("prop.medieval")}, {"kind", jsonString("chest")},
                   {"params", obj({{"scale", jsonNumber(9)}})}}), "params.scale: 9 is above the maximum 4");
    expectErr(obj({{"generator", jsonString("prop.medieval")}, {"kind", jsonString("spaceship")}}), "kind: 'spaceship'");
    expectErr(obj({{"generator", jsonString("level.dungeon")}, {"kind", jsonString("level")},
                   {"params", obj({{"roomCount", jsonNumber(40)}})}}), "gridWidth * gridDepth");
    expectErr(obj({{"generator", jsonString("prop.medieval")}, {"kind", jsonString("chest")},
                   {"generatorVersion", jsonNumber(99)}}), "is newer than this build");
    expectErr(obj({{"generator", jsonString("prop.medieval")}, {"kind", jsonString("chest")}, {"colour", jsonString("red")}}), "colour: unknown key");
    CHECK(mcp::callTool("asset_generate", jsonObject({}), host, &err).isNull() && err.find("definition: expected an object") != std::string::npos);
    CHECK(mcp::callTool("asset_generate", obj({{"definition", jsonString("chest")}}), host, &err).isNull());
    CHECK(scene.root().childCount() == childrenBefore);

    // with a command stack the group is ONE undo step; redo brings back the same nodes
    scene::Scene scene2;
    mcp::ToolHost host2 = makeHost(scene2);
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> arena2;
    std::vector<std::unique_ptr<fuhgl::render::MeshData>> dataArena2;
    host2.meshArena = &arena2;
    host2.meshDataArena = &dataArena2;
    command::CommandStack stack;
    host2.commands = &stack;
    r = mcp::callTool("asset_generate", obj({{"definition", obj({{"generator", jsonString("level.dungeon")}, {"kind", jsonString("level")},
                                                                 {"params", obj({{"roomCount", jsonNumber(3)}})}})},
                                             {"attach", jsonBool(true)}, {"name", jsonString("dungeon1")}}), host2, &err);
    CHECK(r.at("attached").asBool() && r.at("undoable").asBool());
    CHECK(stack.depth() == 1 && hasNode(scene2.root(), "dungeon1") && hasNode(scene2.root(), "walls"));
    CHECK(stack.undo(&err) && !hasNode(scene2.root(), "dungeon1") && !hasNode(scene2.root(), "walls"));
    CHECK(stack.redo(&err) && hasNode(scene2.root(), "dungeon1") && hasNode(scene2.root(), "walls"));
    CHECK(stack.log().back().command == "attachSubtree");
}

void runMcpTests() {
    testJsonRpc();
    testToolCatalogBasics();
    testSceneTools();
    testCommandBackedSceneTools();
    testSimWeatherTools();
    testWorldCommandTools();
    testSimInitAndWeatherAdvance();
    testSceneTextureTool();
    testTerrainTools();
    testMaterialEffectTools();
    testRenderTools();
    testRenderGraphInfoTool();
    testWaterTools();
    testProceduralTools();
    testMcpServer();
    testAssetCache();
    testSceneQueryTools();
    testAssetTools();
    testCatalogTools();
}
