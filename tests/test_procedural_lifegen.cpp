// Unit tests for the G39b ambient-life sims (label "unit"): shared wind field (base + gust
// fronts + turbulence, deterministic), boids (separation/alignment/cohesion, bounded,
// wind-advected, deterministic), curl-noise insects (bounded tumbling paths, divergence-free
// field), biome-mapped ambient particles (kind mapping, respawn, bounds, snow sinks),
// and determinism of all sims at fixed dt.

#include "test_framework.hpp"

#include <fuhglgraphics/procedural/ambient_life.hpp>
#include <fuhglgraphics/procedural/lifegen.hpp>

#include <algorithm>
#include <cmath>
#include <set>

namespace {

using namespace fuhglgraphics::procedural;
using fuhgl::math::Vec3;

float dot3(const Vec3& a, const Vec3& b) { return fuhgl::math::dot(a, b); }

void testWindField() {
    WindFieldParams p;
    p.baseDir = {1.f, 0.f, 0.f};
    p.baseSpeed = 3.f;
    p.gustAmp = 2.f;
    WindField wf(p);
    // base flow along +x, magnitude in [baseSpeed, baseSpeed+gustAmp] plus turbulence
    const Vec3 w0 = wf.sample(0.f, 10.f, 0.f, 0.f);
    CHECK(w0.x > 1.5f && w0.x < 6.f);
    // gust front travels: wind at a fixed point changes over time
    const Vec3 a = wf.sample(0.f, 10.f, 0.f, 0.f);
    const Vec3 b = wf.sample(0.f, 10.f, 0.f, 3.7f);
    CHECK(std::fabs(a.x - b.x) > 1e-3f);
    // determinism
    CHECK(wf.sample(5.f, 2.f, -3.f, 1.25f).x == wf.sample(5.f, 2.f, -3.f, 1.25f).x);
    // gust front moves downstream: the max-gust position travels +x over time. Scan only one
    // gust wavelength (the gust is periodic, so a wider scan would find several equal peaks).
    // (turbulence off, so the gust peak is cleanly trackable)
    WindFieldParams pg = p;
    pg.turbulenceAmp = 0.f;
    WindField wfg(pg);
    float bestX0 = 0.f, bestX1 = 0.f;
    float v0 = wfg.sample(0.f, 10.f, 0.f, 0.f).x;
    float v1 = wfg.sample(0.f, 10.f, 0.f, 5.f).x;
    for (float x = 1.f; x < pg.gustWavelength; x += 1.f) {
        const float a = wfg.sample(x, 10.f, 0.f, 0.f).x;
        const float b = wfg.sample(x, 10.f, 0.f, 5.f).x;
        if (a > v0) { v0 = a; bestX0 = x; }
        if (b > v1) { v1 = b; bestX1 = x; }
    }
    CHECK(bestX1 > bestX0 + 5.f); // front moved downwind (peak at lambda/4 + gustSpeed*t)
}

void testBoids() {
    BoidsParams p;
    p.seed = 11u;
    p.count = 30;
    p.center = {0.f, 20.f, 0.f};
    p.radius = 15.f;
    BoidsSim sim(p);
    WindField wf;
    const auto& p0 = sim.positions();
    CHECK(p0.size() == 30);
    // step 600 fixed steps (10 s)
    for (int i = 0; i < 600; ++i) sim.step(1.f / 60.f, wf, i / 60.f);
    const auto& ps = sim.positions();
    const auto& vs = sim.velocities();
    CHECK(ps.size() == 30);
    // bounded: flock stays near its center (soft boundary + cohesion)
    for (const auto& q : ps) {
        CHECK(std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z));
        CHECK(std::hypot(q.x - p.center.x, q.z - p.center.z) < p.radius * 2.5f);
        CHECK(q.y > 0.f);
    }
    // separation: no two boids collapse onto each other
    float minD = 1e9f;
    for (std::size_t i = 0; i < ps.size(); ++i)
        for (std::size_t j = i + 1; j < ps.size(); ++j) {
            const Vec3 d = ps[i] - ps[j];
            minD = std::min(minD, std::sqrt(dot3(d, d)));
        }
    CHECK(minD > 0.05f);
    // speeds stay in a sane band (cruise speed enforced)
    for (const auto& v : vs) {
        const float s = std::sqrt(dot3(v, v));
        CHECK(s > p.speed * 0.3f && s < p.speed * 2.0f);
    }
    // cohesion: flock centroid stays near the center
    Vec3 cen{0.f, 0.f, 0.f};
    for (const auto& q : ps) cen = cen + q;
    cen = cen * (1.f / ps.size());
    CHECK(std::hypot(cen.x - p.center.x, cen.z - p.center.z) < p.radius * 2.f);
    // determinism at fixed dt
    BoidsSim a(p), b(p);
    for (int i = 0; i < 120; ++i) { a.step(1.f / 60.f, wf, i / 60.f); b.step(1.f / 60.f, wf, i / 60.f); }
    for (std::size_t i = 0; i < a.positions().size(); ++i)
        CHECK(a.positions()[i].x == b.positions()[i].x && a.positions()[i].z == b.positions()[i].z);
}

void testCurlNoiseInsects() {
    Noise n(3u);
    // curl field is bounded and varies smoothly (finite difference divergence ~ 0)
    const Vec3 c0 = curlNoise3(n, 1.f, 2.f, 3.f);
    const Vec3 c1 = curlNoise3(n, 1.05f, 2.f, 3.f);
    CHECK(std::isfinite(c0.x) && std::isfinite(c0.y) && std::isfinite(c0.z));
    CHECK(std::fabs(c0.x) < 25.f && std::fabs(c0.y) < 25.f && std::fabs(c0.z) < 25.f);
    CHECK(std::hypot(c1.x - c0.x, c1.y - c0.y, c1.z - c0.z) < 1.5f); // smooth
    // divergence of the curl field ~ 0 (div curl = 0 analytically): numeric check stays small
    const float e = 0.1f;
    const auto divAt = [&](float x, float y, float z) {
        return (curlNoise3(n, x + e, y, z).x - curlNoise3(n, x - e, y, z).x) / (2 * e) +
               (curlNoise3(n, x, y + e, z).y - curlNoise3(n, x, y - e, z).y) / (2 * e) +
               (curlNoise3(n, x, y, z + e).z - curlNoise3(n, x, y, z - e).z) / (2 * e);
    };
    CHECK(std::fabs(divAt(1.f, 2.f, 3.f)) < 2.0f);
    CHECK(std::fabs(divAt(-4.f, 1.f, 5.f)) < 2.0f);
    // swarm stays bounded and near the ground layer
    InsectSwarmParams ip;
    ip.seed = 12u;
    ip.count = 40;
    ip.center = {0.f, 2.f, 0.f};
    ip.radius = 8.f;
    InsectSwarm swarm(ip);
    WindField wf;
    for (int i = 0; i < 600; ++i) swarm.step(1.f / 60.f, wf, i / 60.f);
    for (const auto& q : swarm.positions()) {
        CHECK(std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z));
        CHECK(std::hypot(q.x - ip.center.x, q.z - ip.center.z) < ip.radius * 3.f);
        CHECK(q.y >= 0.1f);
    }
}

void testAmbientParticles() {
    // biome -> kind mapping
    CHECK(ambientKindFor(2, 0.2f) == AmbientKind::Sand);    // desert
    CHECK(ambientKindFor(9, 0.2f) == AmbientKind::Snow);    // snow
    CHECK(ambientKindFor(4, 0.8f) == AmbientKind::Seed);    // wet forest
    CHECK(ambientKindFor(4, 0.3f) == AmbientKind::Leaf);    // dry forest
    CHECK(ambientKindFor(3, 0.7f) == AmbientKind::Pollen);  // humid grassland
    CHECK(ambientKindFor(0, 0.8f) == AmbientKind::Spray);   // coast
    // sim: constant alive count with respawn, bounded box, snow sinks
    AmbientParticleParams p;
    p.seed = 13u;
    p.count = 80;
    p.center = {0.f, 10.f, 0.f};
    p.halfExtent = {20.f, 8.f, 20.f};
    p.kind = AmbientKind::Snow;
    p.fallSpeed = 0.5f;
    AmbientParticleSim sim(p);
    WindField wf;
    CHECK(sim.alive() == 80);
    for (int i = 0; i < 300; ++i) sim.step(1.f / 30.f, wf, i / 30.f);
    CHECK(sim.alive() == 80); // respawn keeps the count
    double vySum = 0;
    for (std::size_t i = 0; i < sim.positions().size(); ++i) {
        const Vec3& q = sim.positions()[i];
        CHECK(std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z));
        CHECK(std::fabs(q.x - p.center.x) <= p.halfExtent.x + 1.f);
        CHECK(std::fabs(q.z - p.center.z) <= p.halfExtent.z + 1.f);
        CHECK(q.y <= p.center.y + p.halfExtent.y + 1.f && q.y > -3.f);
        vySum += sim.velocities()[i].y;
    }
    CHECK(vySum / sim.positions().size() < 0.f); // snow sinks on average
    // determinism
    AmbientParticleSim a(p), b(p);
    for (int i = 0; i < 60; ++i) { a.step(1.f / 30.f, wf, i / 30.f); b.step(1.f / 30.f, wf, i / 30.f); }
    for (std::size_t i = 0; i < a.positions().size(); ++i)
        CHECK(a.positions()[i].x == b.positions()[i].x && a.positions()[i].y == b.positions()[i].y);
}

void testSimsTerrainAware() {
    // a hill under the flock: boids keep their altitude above the terrain
    const GroundHeightFn hill = [](float x, float z) { return 12.f * std::exp(-(x * x + z * z) / 400.f); };
    WindField wf;
    BoidsParams bp;
    bp.seed = 21u;
    bp.count = 24;
    bp.center = {0.f, 16.f, 0.f};
    bp.radius = 20.f;
    bp.ground = hill;
    bp.minAltitude = 3.f;
    BoidsSim birds(bp);
    float minClear = 1e9f;
    for (int i = 0; i < 900; ++i) {
        birds.step(1.f / 60.f, wf, i / 60.f);
        for (const auto& q : birds.positions()) minClear = std::min(minClear, q.y - hill(q.x, q.z));
    }
    CHECK(minClear > 0.1f);
    CHECK(birds.flapPhases().size() == 24);
    // fish stay below the water surface
    BoidsParams fp = bp;
    fp.seed = 22u;
    fp.center = {0.f, -2.f, 0.f};
    fp.radius = 5.f;
    fp.speed = 1.3f;
    fp.ground = [](float, float) { return -4.f; };
    fp.minAltitude = 0.2f;
    fp.maxY = -0.2f;
    fp.windWeight = 0.f;
    BoidsSim fish(fp);
    for (int i = 0; i < 600; ++i) fish.step(1.f / 60.f, wf, i / 60.f);
    for (const auto& q : fish.positions()) CHECK(q.y <= -0.2f + 1e-4f && q.y >= -4.f);
    // insects hover inside their band above the terrain, velocities exported
    InsectSwarmParams ip;
    ip.seed = 23u;
    ip.count = 30;
    ip.center = {5.f, 0.f, 5.f};
    ip.radius = 6.f;
    ip.ground = hill;
    InsectSwarm sw(ip);
    for (int i = 0; i < 600; ++i) sw.step(1.f / 60.f, wf, i / 60.f);
    CHECK(sw.velocities().size() == sw.positions().size());
    for (const auto& q : sw.positions()) {
        const float h = q.y - hill(q.x, q.z);
        CHECK(h >= 0.05f && h < ip.maxHover + 1.5f);
    }
    // firefly blink: in [0,1], mostly dark, but every firefly flashes within ~6 s
    int lit = 0, samples = 0;
    for (int i = 0; i < 20; ++i) {
        float best = 0.f;
        for (int k = 0; k < 600; ++k) {
            const float g = fireflyGlow(5u, i, k * 0.01f);
            CHECK(g >= 0.f && g <= 1.f);
            best = std::max(best, g);
            lit += g > 0.05f;
            ++samples;
        }
        CHECK(best > 0.5f);
    }
    CHECK(lit < samples / 3);
}

void testAmbientParticlesFollowAndRng() {
    // respawn positions must not repeat (persistent rng) and the box can follow the viewer
    AmbientParticleParams p;
    p.seed = 31u;
    p.count = 60;
    p.kind = AmbientKind::Leaf;
    p.halfExtent = {10.f, 6.f, 10.f};
    p.maxAge = 1.0f; // force frequent respawns
    AmbientParticleSim sim(p);
    WindField wf;
    std::set<float> xs;
    for (int i = 0; i < 240; ++i) {
        sim.step(1.f / 60.f, wf, i / 60.f);
        for (const auto& q : sim.positions()) xs.insert(q.x);
    }
    CHECK(xs.size() > 1000);
    sim.setCenter({200.f, 0.f, -50.f});
    for (int i = 0; i < 60; ++i) sim.step(1.f / 60.f, wf, 4.f + i / 60.f);
    for (const auto& q : sim.positions()) {
        CHECK(std::fabs(q.x - 200.f) <= 10.f + 1e-3f);
        CHECK(std::fabs(q.z + 50.f) <= 10.f + 1e-3f);
    }
    CHECK(sim.spins().size() == 60 && sim.ages().size() == 60 && sim.variations().size() == 60);
}

void testAmbientLifeSystem() {
    std::vector<LifeZone> zones;
    LifeZone b; b.kind = LifeZone::Kind::BirdFlock; b.center = {0.f, 12.f, 0.f}; b.radius = 20.f; b.count = 16;
    LifeZone f; f.kind = LifeZone::Kind::FishSchool; f.center = {0.f, -1.f, 0.f}; f.radius = 4.f; f.count = 20;
    LifeZone i; i.kind = LifeZone::Kind::InsectSwarm; i.center = {10.f, 2.f, 0.f}; i.radius = 6.f; i.count = 20;
    LifeZone ff; ff.kind = LifeZone::Kind::Fireflies; ff.center = {-10.f, 1.f, 0.f}; ff.radius = 6.f; ff.count = 20;
    LifeZone a; a.kind = LifeZone::Kind::AmbientParticles; a.center = {0.f, 0.f, 0.f}; a.count = 40;
    a.ambientKind = static_cast<int>(AmbientKind::Leaf);
    zones = {b, f, i, ff, a};
    const GroundHeightFn ground = [](float, float) { return -3.f; };
    AmbientLifeParams lp;
    lp.warmup = 1.f;
    AmbientLifeSystem life(zones, WindFieldParams{}, ground, 0.f, lp);
    CHECK(life.birdFlocks().size() == 1 && life.fishSchools().size() == 1);
    CHECK(life.insectSwarms().size() == 1 && life.fireflySwarms().size() == 1);
    CHECK(life.particleSims().size() == 1);
    CHECK(life.entityCount() == 16 + 20 + 20 + 20 + 120);
    CHECK(std::fabs(life.time() - 1.f) < 0.05f);
    // fixed-step accumulator: 0.5 s in odd frame steps -> 30 steps
    const float t0 = life.time();
    for (int k = 0; k < 10; ++k) life.update(0.05f);
    CHECK(std::fabs(life.time() - t0 - 0.5f) < 1.5f / 60.f);
    // hitch: a 10 s frame is capped by maxSubsteps
    const float t1 = life.time();
    life.update(10.f);
    CHECK(life.time() - t1 <= lp.maxSubsteps * lp.fixedDt + 1e-4f);
    life.setViewer({3.f, 0.f, 3.f});
    fuhgl::render::MeshData body, glow;
    life.buildMesh(body, glow, {0.f, 2.f, -15.f});
    CHECK(body.vertexCount() > 1000);
    CHECK(body.indices.size() % 3 == 0 && glow.indices.size() % 3 == 0);
    for (std::size_t k = 0; k < body.vertices.size(); ++k) CHECK(std::isfinite(body.vertices[k]));
    for (const unsigned idx : body.indices) CHECK(idx < body.vertexCount());
    // distance culling
    fuhgl::render::MeshData farBody, farGlow;
    life.buildMesh(farBody, farGlow, {5000.f, 0.f, 5000.f});
    CHECK(farBody.vertexCount() == 0);
    // determinism
    AmbientLifeSystem l2(zones, WindFieldParams{}, ground, 0.f, lp);
    AmbientLifeSystem l3(zones, WindFieldParams{}, ground, 0.f, lp);
    for (int k = 0; k < 30; ++k) { l2.update(1.f / 60.f); l3.update(1.f / 60.f); }
    fuhgl::render::MeshData m2, g2, m3, g3;
    l2.buildMesh(m2, g2, {0.f, 2.f, -15.f});
    l3.buildMesh(m3, g3, {0.f, 2.f, -15.f});
    CHECK(m2.vertices == m3.vertices && g2.vertices == g3.vertices);
    // switches
    AmbientLifeParams off = lp;
    off.birds = off.fish = off.insects = off.fireflies = off.particles = false;
    AmbientLifeSystem none(zones, WindFieldParams{}, ground, 0.f, off);
    CHECK(none.entityCount() == 0);
}

} // namespace

void runProceduralLifegenTests() {
    testWindField();
    testBoids();
    testCurlNoiseInsects();
    testAmbientParticles();
    testSimsTerrainAware();
    testAmbientParticlesFollowAndRng();
    testAmbientLifeSystem();
}
