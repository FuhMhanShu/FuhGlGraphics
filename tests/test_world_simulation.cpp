// Unit tests for Phase 12 world::WorldSimulation (label "unit"): the couplings between
// weather, soil moisture, surface wetness, vegetation and fire are measured one by one
// (each test changes one driver and checks the effect on the others). No GL.

#include "test_framework.hpp"

#include <fuhglgraphics/procedural/worldgen.hpp>
#include <fuhglgraphics/render/fire.hpp>
#include <fuhglgraphics/scene/effects.hpp>
#include <fuhglgraphics/weather/weather.hpp>
#include <fuhglgraphics/scene/component.hpp>
#include <fuhglgraphics/scene/scene.hpp>
#include <fuhglgraphics/world/sim_runtime.hpp>
#include <fuhglgraphics/world/simulation.hpp>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using fuhglgraphics::world::SimInputs;
using fuhglgraphics::world::SimParams;
using fuhglgraphics::world::WorldSimulation;

SimInputs calm() {
    SimInputs in;
    in.sun = 0.f;
    in.windSpeed = 0.f;
    return in;
}

void run(WorldSimulation& s, const SimInputs& in, float seconds) {
    for (float t = 0.f; t < seconds; t += 1.f) s.step(in, 1.f);
}

/// burnt (char > 0.5) cells with x on either side of the centre column
void burntSides(const WorldSimulation& s, int& left, int& right) {
    left = right = 0;
    const int cx = s.width() / 2;
    for (int z = 0; z < s.height(); ++z)
        for (int x = 0; x < s.width(); ++x) {
            if (s.charMap()[static_cast<std::size_t>(x + s.width() * z)] <= 0.5f) continue;
            if (x < cx) ++left;
            else if (x > cx) ++right;
        }
}

void testRainAndDrying() {
    WorldSimulation s;
    s.initUniform(16, 16, 2.f, 0.2f, 0.f);
    SimInputs rain = calm();
    rain.rain = 1.f;
    run(s, rain, 60.f);
    const auto wet = s.stats();
    CHECK(wet.meanSurfaceWet > 0.95f); // surface wets within seconds
    CHECK(wet.meanMoisture > 0.5f);    // soil soaks slowly
    // sunny, warm, windy: surface dries much faster than the soil
    SimInputs sun = calm();
    sun.sun = 1.f;
    sun.airTemperature = 0.8f;
    sun.windSpeed = 5.f;
    run(s, sun, 60.f);
    const auto dry = s.stats();
    CHECK(dry.meanSurfaceWet < 0.5f * wet.meanSurfaceWet);
    CHECK(dry.meanMoisture < wet.meanMoisture);
    CHECK(dry.meanMoisture > 0.8f * wet.meanMoisture);
    // night without sun: hardly any drying
    WorldSimulation n;
    n.initUniform(16, 16, 2.f, 0.6f, 0.f);
    run(n, calm(), 120.f);
    CHECK_NEAR(n.stats().meanMoisture, 0.6f, 0.02f);
}

void testCanopyShade() {
    // the same soil dries slower under a dense canopy
    SimInputs sun = calm();
    sun.sun = 1.f;
    sun.airTemperature = 0.8f;
    WorldSimulation bare, forest;
    bare.initUniform(8, 8, 2.f, 0.5f, 0.f);
    forest.initUniform(8, 8, 2.f, 0.5f, 1.f);
    run(bare, sun, 100.f);
    run(forest, sun, 100.f);
    CHECK(forest.stats().meanMoisture > bare.stats().meanMoisture + 0.03f);
}

void testVegetationFollowsWater() {
    SimInputs day = calm();
    day.sun = 0.f; // no evaporation: moisture stays fixed
    WorldSimulation wet, dry;
    wet.initUniform(8, 8, 2.f, 0.5f, 0.2f);
    dry.initUniform(8, 8, 2.f, 0.05f, 0.2f);
    run(wet, day, 600.f);
    run(dry, day, 600.f);
    CHECK(wet.stats().meanVegetation > 0.35f); // grows towards capacity
    CHECK(dry.stats().meanVegetation < 0.2f);  // wilts in drought
}

void testFireNeedsDryFuel() {
    WorldSimulation dry, wet;
    dry.initUniform(41, 41, 2.f, 0.1f, 0.8f);
    wet.initUniform(41, 41, 2.f, 0.6f, 0.8f);
    CHECK(dry.ignite(0.f, 0.f));
    CHECK(!wet.ignite(0.f, 0.f)); // soaked fuel does not catch
    run(dry, calm(), 120.f);
    run(wet, calm(), 120.f);
    const auto d = dry.stats();
    CHECK(d.ignitions > 20);
    CHECK(d.burntCells > 20);
    CHECK(d.meanVegetation < 0.8f);          // fire consumed fuel
    CHECK(wet.stats().burntCells == 0);
    // burning dries the neighbourhood (radiant heat)
    CHECK(dry.stats().meanMoisture < 0.1f);
    // no fuel at all: nothing to burn
    WorldSimulation bare;
    bare.initUniform(9, 9, 2.f, 0.1f, 0.f);
    CHECK(!bare.ignite(0.f, 0.f));
}

void testWindDrivesSpread() {
    WorldSimulation s;
    s.initUniform(61, 21, 2.f, 0.1f, 0.8f);
    SimInputs wind = calm();
    wind.windSpeed = 10.f;
    wind.windDirection = 1.5707963f; // toward +X
    CHECK(s.ignite(0.f, 0.f));
    run(s, wind, 60.f);
    int left = 0, right = 0;
    burntSides(s, left, right);
    CHECK(right > 3 * std::max(1, left));
    // calm: roughly symmetric
    WorldSimulation c;
    c.initUniform(61, 21, 2.f, 0.1f, 0.8f);
    c.ignite(0.f, 0.f);
    run(c, calm(), 60.f);
    int cl = 0, cr = 0;
    burntSides(c, cl, cr);
    CHECK(cl > 0 && cr > 0);
    CHECK(std::abs(cl - cr) <= std::max(cl, cr) / 2 + 2);
}

void testRainExtinguishes() {
    WorldSimulation s;
    s.initUniform(41, 41, 2.f, 0.1f, 0.9f);
    s.ignite(0.f, 0.f);
    run(s, calm(), 40.f);
    CHECK(s.stats().burningCells > 5);
    SimInputs rain = calm();
    rain.rain = 1.f;
    run(s, rain, 30.f);
    CHECK(s.stats().burningCells == 0);
    const int burnt = s.stats().burntCells;
    run(s, calm(), 60.f); // stays out, nothing new burns
    CHECK(s.stats().burntCells == burnt);
    CHECK(s.fireSources().empty());
}

void testWaterIsFirebreak() {
    WorldSimulation s;
    s.initUniform(41, 21, 2.f, 0.1f, 0.8f);
    // a 3-cell wide channel at x = +10 m
    for (int z = 0; z < 21; ++z)
        for (float x = 8.f; x <= 12.f; x += 2.f) s.setWater(x, -21.f + 2.f * static_cast<float>(z) + 1.f, true);
    CHECK(s.isWater(10.f, 0.f));
    s.ignite(0.f, 0.f);
    run(s, calm(), 400.f);
    int beyond = 0, before = 0;
    for (int z = 0; z < 21; ++z)
        for (int x = 0; x < 41; ++x) {
            if (s.charMap()[static_cast<std::size_t>(x + 41 * z)] <= 0.5f) continue;
            if (x > 26) ++beyond; // cells east of the channel (x > 13 m)
            else ++before;
        }
    CHECK(before > 30);
    CHECK(beyond == 0);
    CHECK(s.moistureAt(10.f, 0.f) == 1.f);
}

void testLightning() {
    SimParams p;
    p.seed = 9u;
    WorldSimulation dry, wet;
    dry.initUniform(32, 32, 2.f, 0.05f, 0.9f, 0.5f, p);
    wet.initUniform(32, 32, 2.f, 0.7f, 0.9f, 0.5f, p);
    SimInputs storm = calm();
    for (int i = 0; i < 6; ++i) {
        storm.lightningFlash = 1.f;
        dry.step(storm, 0.5f);
        wet.step(storm, 0.5f);
        storm.lightningFlash = 0.f;
        dry.step(storm, 0.5f);
        wet.step(storm, 0.5f);
    }
    CHECK(dry.stats().strikes == 6);
    CHECK(wet.stats().strikes == 6);
    CHECK(dry.stats().ignitions >= 6);   // dry thunderstorm starts fires
    CHECK(wet.stats().ignitions == 0);   // wet ground does not
    // a held flash is one strike, not one per step
    storm.lightningFlash = 1.f;
    for (int i = 0; i < 5; ++i) wet.step(storm, 0.5f);
    CHECK(wet.stats().strikes == 7);
}

void testWeatherCoupling() {
    using fuhglgraphics::weather::WeatherSystem;
    using fuhglgraphics::weather::WeatherType;
    using fuhglgraphics::weather::presetFor;
    WeatherSystem w(3u);
    w.setTimeOfDay(12.f);
    w.setParams(presetFor(WeatherType::Rain));
    SimInputs in = SimInputs::fromWeather(w);
    CHECK(in.rain > 0.5f);
    CHECK(in.sun < 0.5f);
    w.setParams(presetFor(WeatherType::Clear));
    in = SimInputs::fromWeather(w);
    CHECK(in.rain == 0.f);
    CHECK(in.sun > 0.8f);
    w.setTimeOfDay(0.f);
    CHECK(SimInputs::fromWeather(w).sun == 0.f);
    CHECK(SimInputs::fromWeather(w).airTemperature < in.airTemperature);

    // the renderer's G22 wetness follows the local ground, not the global weather
    WorldSimulation s;
    s.initUniform(20, 20, 2.f, 0.3f, 0.5f);
    SimInputs rain = calm();
    rain.rain = 1.f;
    run(s, rain, 20.f);
    fuhglgraphics::scene::EffectParams fx;
    fx.wetnessAmount = 0.f;
    s.applyTo(fx, {0.f, 5.f, 0.f});
    CHECK(fx.wetnessAmount > 0.9f);
}

void testFireSources() {
    WorldSimulation s;
    s.initUniform(40, 40, 2.f, 0.1f, 0.9f);
    CHECK(s.fireSources().empty());
    s.ignite(-20.f, -20.f);
    s.ignite(20.f, 20.f);
    run(s, calm(), 20.f);
    const auto fires = s.fireSources(8, 4);
    CHECK(fires.size() >= 2);
    CHECK(fires.size() <= 8);
    bool nearA = false, nearB = false;
    for (const auto& f : fires) {
        CHECK(f.temperature >= 1200.f && f.temperature <= 1600.f);
        CHECK(f.radius > 0.f);
        if (std::fabs(f.position.x + 20.f) < 8.f && std::fabs(f.position.z + 20.f) < 8.f) nearA = true;
        if (std::fabs(f.position.x - 20.f) < 8.f && std::fabs(f.position.z - 20.f) < 8.f) nearB = true;
    }
    CHECK(nearA && nearB);
    CHECK(s.fireSources(1).size() == 1);
}

void testSimulationRuntime() {
    // --- frame-split independence: the same total time -> the same whole fixed steps -> the same hash ---
    auto makeSim = [](WorldSimulation& s) {
        s.initUniform(32, 32, 2.f, 0.1f, 0.9f);
        s.ignite(-10.f, -10.f);
        s.ignite(12.f, 8.f);
    };
    const SimInputs windy = [] {
        SimInputs in = calm();
        in.sun = 1.f;
        in.windSpeed = 5.f;
        return in;
    }();
    WorldSimulation a, b, c;
    makeSim(a);
    makeSim(b);
    makeSim(c);
    fuhglgraphics::world::SimulationRuntime ra, rb, rc;
    ra.bind(&a);
    rb.bind(&b);
    rc.bind(&c);
    ra.setManualInputs(windy);
    rb.setManualInputs(windy);
    rc.setManualInputs(windy);
    // 20 s as 320 x 1/16 s (exact in float), as 80 x 1/4 s (at the clamp) and as 40 x 1/2 s
    for (int i = 0; i < 320; ++i) ra.update(0.0625f);
    for (int i = 0; i < 80; ++i) rb.update(0.25f);
    for (int i = 0; i < 40; ++i) rc.update(0.5f); // 0.5 > maxFrameDt (0.25): clamped, so only half the time passes
    CHECK(a.stepCount() == 40 && b.stepCount() == 40);
    CHECK(a.hash() == b.hash());
    CHECK(ra.stats().stepsTotal == 40 && rb.stats().stepsTotal == 40);
    CHECK(c.stepCount() == 20); // clamp: 40 frames x 0.25 s
    // the manual-input run equals plain stepping
    WorldSimulation d;
    makeSim(d);
    for (int i = 0; i < 40; ++i) d.step(windy, d.params().fixedDt);
    CHECK(d.hash() == a.hash());

    // --- cap per update: a huge backlog is dropped, not replayed ---
    WorldSimulation e;
    makeSim(e);
    fuhglgraphics::world::SimulationRuntime re;
    fuhglgraphics::world::SimRuntimeParams p;
    p.maxFrameDt = 100.f;
    p.maxStepsPerUpdate = 4;
    re.setParams(p);
    re.bind(&e);
    re.setManualInputs(windy);
    re.update(50.f);
    CHECK(re.stats().stepsLast == 4 && e.stepCount() == 4 && re.stats().droppedBacklogs == 1);
    CHECK(re.accumulator() < e.params().fixedDt);

    // --- pause: no steps, no accumulator growth side effects ---
    WorldSimulation f;
    makeSim(f);
    fuhglgraphics::world::SimulationRuntime rf;
    rf.bind(&f);
    rf.setManualInputs(windy);
    f.setPaused(true);
    rf.update(0.25f);
    rf.update(0.25f);
    CHECK(f.stepCount() == 0 && rf.stats().stepsLast == 0 && rf.accumulator() == 0.f); // pause accumulates nothing
    f.setPaused(false);
    rf.update(0.25f);
    rf.update(0.25f);
    CHECK(f.stepCount() == 1);

    // --- fires: FireComponent nodes follow the simulation, the count changes only when needed ---
    fuhglgraphics::scene::Scene scene;
    fuhglgraphics::scene::Node& parent = scene.root().createChild("fires");
    WorldSimulation g;
    g.initUniform(40, 40, 2.f, 0.1f, 0.9f);
    g.ignite(-20.f, -20.f);
    g.ignite(20.f, 20.f);
    fuhglgraphics::world::SimulationRuntime rg;
    rg.bind(&g, &parent);
    rg.setManualInputs(calm());
    for (int i = 0; i < 40; ++i) rg.update(0.5f);
    CHECK(rg.stats().fires >= 2 && parent.childCount() == static_cast<std::size_t>(rg.stats().fires));
    const auto* firstFire = parent.children().front()->find<fuhglgraphics::scene::FireComponent>();
    CHECK(firstFire != nullptr && firstFire->fire.radius <= 2.5f && firstFire->fire.time > 0.f);
    const std::size_t nodes = parent.childCount();
    rg.update(0.f); // nothing advanced: the nodes stay
    CHECK(parent.childCount() == nodes);
    // rebinding removes the nodes of the old parent
    rg.bind(&g, nullptr);
    CHECK(parent.childCount() == 0);
}

void testDeterminism() {
    auto runOnce = [](std::uint32_t seed) {
        SimParams p;
        p.seed = seed;
        WorldSimulation s;
        s.initUniform(48, 48, 2.f, 0.15f, 0.7f, 0.5f, p);
        s.ignite(0.f, 0.f);
        SimInputs in = calm();
        in.windSpeed = 4.f;
        in.windDirection = 0.6f;
        in.sun = 0.7f;
        // uneven dt: the fixed internal step makes the result independent of frame timing
        for (int i = 0; i < 200; ++i) s.step(in, (i % 3 == 0) ? 0.25f : 0.375f);
        return s.hash();
    };
    const std::uint64_t a = runOnce(5u), b = runOnce(5u), c = runOnce(6u);
    CHECK(a == b);
    CHECK(a != c);
}

void testGeneratedWorld() {
    using namespace fuhglgraphics::procedural;
    WorldGenParams p;
    p.mode = WorldGenParams::Mode::Landscape;
    p.seed = 42u;
    p.worldSize = 120.f;
    p.terrainGrid = 65;
    p.terrainHeight = 12.f;
    p.waterLevel = 0.35f;
    p.treeCount = 0;
    p.bushCount = 0;
    p.settlementCount = 0;
    p.stopAfter = WorldStage::Climate;
    const GeneratedWorld world = generateWorld(p);
    WorldSimulation s;
    CHECK(!s.init(GeneratedWorld{}));
    SimParams sp;
    sp.resolution = 64;
    CHECK(s.init(world, sp));
    CHECK(s.width() == 64 && s.height() == 64);
    const auto st = s.stats();
    CHECK(st.waterCells > 0);              // the lake
    CHECK(st.waterCells < st.cells);
    CHECK(st.meanVegetation > 0.05f);
    // water cells never burn
    for (int i = 0; i < s.width() * s.height(); ++i)
        if (s.moisture()[static_cast<std::size_t>(i)] == 1.f && s.vegetation()[static_cast<std::size_t>(i)] == 0.f) {
            const float x = -60.f + (static_cast<float>(i % s.width()) + 0.5f) * s.cellSize();
            const float z = -60.f + (static_cast<float>(i / s.width()) + 0.5f) * s.cellSize();
            if (s.isWater(x, z)) { CHECK(!s.ignite(x, z)); break; }
        }
    // after rain and a long dry spell the drainage channels stay wetter than the rest
    SimInputs rain = calm();
    rain.rain = 1.f;
    run(s, rain, 300.f);
    SimInputs sun = calm();
    sun.sun = 1.f;
    sun.airTemperature = 0.7f;
    run(s, sun, 600.f);
    double chan = 0.0, open = 0.0;
    int nc = 0, no = 0;
    const auto& fm = world.flowmap;
    for (int z = 0; z < s.height(); ++z)
        for (int x = 0; x < s.width(); ++x) {
            const float wx = -60.f + (static_cast<float>(x) + 0.5f) * s.cellSize();
            const float wz = -60.f + (static_cast<float>(z) + 0.5f) * s.cellSize();
            if (s.isWater(wx, wz)) continue;
            const int gx = std::min(64, static_cast<int>((wx / 120.f + 0.5f) * 64.f + 0.5f));
            const int gz = std::min(64, static_cast<int>((wz / 120.f + 0.5f) * 64.f + 0.5f));
            const float flow = fm[static_cast<std::size_t>(gx + 65 * gz)];
            const float m = s.moisture()[static_cast<std::size_t>(x + s.width() * z)];
            if (flow > 0.3f) { chan += m; ++nc; }
            else if (flow < 0.02f) { open += m; ++no; }
        }
    CHECK(nc > 0 && no > 0);
    if (nc > 0 && no > 0) CHECK(chan / nc > open / no + 0.1);
    // same world + same inputs -> same state
    WorldSimulation s2;
    s2.init(world, sp);
    run(s2, rain, 300.f);
    run(s2, sun, 600.f);
    CHECK(s.hash() == s2.hash());
}

void testSerialization() {
    using namespace fuhglgraphics::world;
    using fuhglgraphics::weather::WeatherSystem;
    using fuhglgraphics::weather::WeatherType;
    // scenario: burning world with wind + sun, stepped a while
    SimParams p;
    p.seed = 7u;
    WorldSimulation s;
    s.initUniform(48, 48, 2.f, 0.15f, 0.7f, 0.5f, p);
    CHECK(s.ignite(0.f, 0.f));
    SimInputs in = calm();
    in.windSpeed = 4.f;
    in.windDirection = 0.6f;
    in.sun = 0.7f;
    for (int i = 0; i < 120; ++i) s.step(in, 0.5f);

    // serialize / restore: identical state, queries, stats and hash
    std::vector<unsigned char> blob;
    s.serialize(blob);
    WorldSimulation r;
    r.initUniform(48, 48, 2.f, 0.99f, 0.1f, 0.5f, SimParams{}); // different state before load
    std::string err;
    CHECK(r.deserialize(blob, &err));
    CHECK(r.hash() == s.hash());
    CHECK(r.width() == s.width() && r.height() == s.height() && r.cellSize() == s.cellSize());
    CHECK(r.moistureAt(1.f, 1.f) == s.moistureAt(1.f, 1.f));
    CHECK(r.vegetationAt(10.f, 5.f) == s.vegetationAt(10.f, 5.f));
    CHECK(r.charAt(1.f, 1.f) == s.charAt(1.f, 1.f));
    CHECK(r.stats().steps == s.stats().steps);
    CHECK(r.stats().burningCells == s.stats().burningCells);
    CHECK(r.stats().strikes == s.stats().strikes);

    // the restored simulation evolves bit-identically to the original
    SimInputs rest = in;
    for (int i = 0; i < 60; ++i) s.step(rest, 0.5f);
    for (int i = 0; i < 60; ++i) r.step(rest, 0.5f);
    CHECK(r.hash() == s.hash());
    CHECK(r.stats().burntCells == s.stats().burntCells);

    // corrupt blob rejected (flipped byte in the middle of the dynamic fields)
    std::vector<unsigned char> broken = blob;
    broken[broken.size() / 2] ^= 0xFF;
    WorldSimulation brokenSim;
    brokenSim.initUniform(48, 48, 2.f, 0.15f, 0.7f, 0.5f, p); // fresh state (steps 0)
    CHECK(!brokenSim.deserialize(broken, &err));              // corrupt blob rejected
    CHECK(brokenSim.stats().steps == 0);                      // state untouched by the failed load

    // weather roundtrip: params + RNG continuation are identical
    WeatherSystem w(3u);
    w.setTarget(WeatherType::Rain, 5.f);
    w.update(1.f);
    w.update(1.f);
    std::vector<unsigned char> wblob;
    w.serialize(wblob);
    WeatherSystem w2(99u); // different construction seed: state comes from the blob
    CHECK(w2.deserialize(wblob, &err));
    CHECK(w2.params().rainIntensity == w.params().rainIntensity);
    CHECK(w2.timeOfDay() == w.timeOfDay());
    for (int i = 0; i < 200; ++i) {
        w.update(0.016f);
        w2.update(0.016f);
    }
    CHECK(w2.params().rainIntensity == w.params().rainIntensity);
    CHECK(w2.lightningFlash() == w.lightningFlash()); // the seeded flash schedule continues

    // world-state file: sim + weather in one reproducible container
    const std::string path =
        (std::filesystem::temp_directory_path() / "fgg_world_state_test.bin").string();
    CHECK(saveWorldState(path, s, w, &err));
    WorldSimulation fs;
    fs.initUniform(48, 48, 2.f, 0.1f, 0.2f, 0.5f, SimParams{});
    WeatherSystem fw(123u);
    CHECK(loadWorldState(path, fs, fw, &err));
    CHECK(fs.hash() == s.hash());
    CHECK(fw.params().rainIntensity == w.params().rainIntensity);
    // corrupt file rejected, neither object modified
    std::string content;
    {
        std::ifstream in(path, std::ios::binary);
        content.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    {
        std::ofstream out(path, std::ios::binary);
        std::string brokenContent = content;
        brokenContent[brokenContent.size() / 2] ^= 0xFF;
        out << brokenContent;
    }
    WorldSimulation fx;
    fx.initUniform(48, 48, 2.f, 0.15f, 0.7f, 0.5f, p);
    WeatherSystem wx(1u);
    CHECK(!loadWorldState(path, fx, wx, &err)); // corrupt container rejected
    CHECK(fx.stats().steps == 0);               // neither object modified
}

void testRenderOutputs() {
    using fuhgl::math::Vec3;
    WorldSimulation s;
    s.initUniform(40, 40, 2.f, 0.1f, 0.8f);
    const Vec3 grass{0.20f, 0.45f, 0.15f}, rock{0.42f, 0.40f, 0.38f};
    // untouched: full health, everything survives, moist-enough ground keeps its color
    CHECK_NEAR(s.vegetationHealth(0.f, 0.f), 1.f, 1e-5f);
    int kept = 0;
    for (std::uint32_t id = 0; id < 200; ++id) kept += s.survives(0.f, 0.f, id) ? 1 : 0;
    CHECK(kept == 200);
    // drought (moisture 0.1): green turns to straw (red up, green down), rock unchanged
    const Vec3 dry = s.surfaceTint(grass, 0.f, 0.f);
    CHECK(dry.x > grass.x + 0.05f);
    CHECK(dry.y / dry.x < grass.y / grass.x);
    const Vec3 r = s.surfaceTint(rock, 0.f, 0.f);
    CHECK_NEAR(r.x, rock.x, 1e-5f);
    // after a fire: scars go dark, trees there mostly die
    s.ignite(-30.f, 0.f);
    run(s, calm(), 400.f);
    const float health = s.vegetationHealth(-30.f, 0.f);
    CHECK(health < 0.3f);
    const Vec3 scar = s.surfaceTint(rock, -30.f, 0.f);
    CHECK(scar.x < 0.5f * rock.x);
    kept = 0;
    for (std::uint32_t id = 0; id < 200; ++id) kept += s.survives(-30.f, 0.f, id) ? 1 : 0;
    CHECK(kept < 60);
    // survival is deterministic per id
    for (std::uint32_t id = 0; id < 50; ++id) CHECK(s.survives(-30.f, 0.f, id) == s.survives(-30.f, 0.f, id));
}

void testPerformance() {
    WorldSimulation s;
    s.initUniform(128, 128, 2.f, 0.15f, 0.8f);
    s.ignite(0.f, 0.f);
    SimInputs in = calm();
    in.sun = 0.8f;
    in.windSpeed = 3.f;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 200; ++i) s.step(in, 0.5f);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 200.0;
    std::fprintf(stderr, "world simulation: 128x128 cells, %.3f ms per step\n", ms);
    CHECK(ms < 50.0); // generous: Debug builds / slow CI
}

} // namespace

void runWorldSimulationTests() {
    testRainAndDrying();
    testCanopyShade();
    testVegetationFollowsWater();
    testFireNeedsDryFuel();
    testWindDrivesSpread();
    testRainExtinguishes();
    testWaterIsFirebreak();
    testLightning();
    testWeatherCoupling();
    testFireSources();
    testSimulationRuntime();
    testDeterminism();
    testSerialization();
    testGeneratedWorld();
    testRenderOutputs();
    testPerformance();
}
