// Unit tests for the G5 particle system's pure CPU core (CpuSim — the same math as the
// emit/integrate compute shaders, no GL context needed): emission rate accumulation,
// integration (gravity/wind/drag/aging), compaction of dead particles, determinism.

#include "test_framework.hpp"

#include <fuhglgraphics/particles/particle_system.hpp>
#include <fuhglgraphics/render/ribbon.hpp>

#include <cmath>
#include <limits>
#include <fuhgl/cam/first_person.hpp>

using namespace fuhglgraphics::particles;

namespace {

void testCpuSimEmit() {
    EmitterConfig cfg;
    cfg.position = {1.f, 2.f, 3.f};
    cfg.direction = {0.f, 1.f, 0.f};
    cfg.speed = 2.f;
    cfg.rate = 100.f;
    cfg.lifetime = 2.f;
    CpuSim sim(42u);
    CHECK(sim.alive() == 0);
    sim.emit(cfg, 0.5f); // 50 particles
    CHECK(sim.alive() == 50);
    for (const auto& p : sim.particles) {
        CHECK_NEAR(p.pos.x, 1.f, 1e-6);
        CHECK_NEAR(p.pos.y, 2.f, 1e-6);
        CHECK_NEAR(p.pos.z, 3.f, 1e-6);
        CHECK(p.life > 0.f && p.life <= cfg.lifetime * 1.5f + 1e-6);
        CHECK(p.size == cfg.size);
        // velocity along +Y with spread
        CHECK(p.vel.y > 0.f);
    }
    // fractional accumulation: 0.1s at rate 100 -> 10
    CpuSim sim2(1u);
    sim2.emit(cfg, 0.1f);
    CHECK(sim2.alive() == 10);
    // determinism: same seed -> same first particle velocity
    CpuSim a(7u), b(7u);
    a.emit(cfg, 0.1f);
    b.emit(cfg, 0.1f);
    CHECK(a.alive() == b.alive());
    if (!a.particles.empty() && !b.particles.empty())
        CHECK_NEAR(a.particles[0].vel.x, b.particles[0].vel.x, 1e-6);
}

void testCpuSimIntegrate() {
    EmitterConfig cfg;
    cfg.direction = {0.f, 1.f, 0.f};
    cfg.speed = 1.f;
    cfg.spread = 0.f;
    cfg.rate = 10.f;
    cfg.lifetime = 1.f;
    cfg.gravity = -10.f;
    cfg.wind = {1.f, 0.f, 0.f};
    cfg.drag = 0.f;
    cfg.size = 0.1f;
    cfg.grow = 1.f;
    CpuSim sim(3u);
    sim.emit(cfg, 1.f); // 10 particles, life 0.5..1.5
    const int before = sim.alive();
    CHECK(before == 10);
    sim.integrate(cfg, 0.1f);
    CHECK(sim.alive() == before); // none dead yet
    // pos moved up (speed 1 up, gravity -10 -> after 0.1s vel.y = 1 - 1 = 0, pos.y += ~0.95)
    CHECK(sim.particles[0].pos.y > 2.f * 0.9f - 1.f); // moved up from 0
    CHECK(sim.particles[0].pos.x > 0.f);              // wind pushed +x
    // size grew by grow*age
    const float age = sim.particles[0].maxLife - sim.particles[0].life;
    CHECK_NEAR(sim.particles[0].size, cfg.size + cfg.grow * age, 1e-5);
    // run past all lifetimes -> all dead and compacted
    for (int i = 0; i < 40; ++i) sim.integrate(cfg, 0.1f);
    CHECK(sim.alive() == 0);
}

} // namespace

void testCpuSimSpawnBox() {
    // G38: particles spawn uniformly inside the box around the position (rain volume)
    EmitterConfig cfg;
    cfg.position = {10.f, 20.f, -5.f};
    cfg.spawnBox = {4.f, 1.f, 2.f};
    cfg.rate = 400.f;
    CpuSim sim(7u);
    sim.emit(cfg, 1.f);
    CHECK(sim.alive() == 400);
    float minX = 1e9f, maxX = -1e9f;
    bool inside = true;
    for (const auto& p : sim.particles) {
        inside = inside && std::fabs(p.pos.x - 10.f) <= 4.f + 1e-4f && std::fabs(p.pos.y - 20.f) <= 1.f + 1e-4f &&
                 std::fabs(p.pos.z + 5.f) <= 2.f + 1e-4f;
        minX = std::min(minX, p.pos.x);
        maxX = std::max(maxX, p.pos.x);
    }
    CHECK(inside);
    CHECK(maxX - minX > 6.f); // actually spread over the box
    // default (no box) keeps the point emitter and its random sequence
    EmitterConfig point;
    point.rate = 10.f;
    CpuSim a(3u), b(3u);
    a.emit(point, 1.f);
    b.emit(point, 1.f);
    CHECK(a.alive() == b.alive());
    CHECK_NEAR(a.particles[0].vel.x, b.particles[0].vel.x, 1e-7f);
}

void testForwardEmptyPass() {
    // Invalid dimensions and a list without ready systems are headless no-ops.
    fuhgl::FirstPersonCamera camera;
    CHECK(drawForwardParticles(camera, 1.f, {}) == 0);
    CHECK(drawForwardParticles(camera, 1.f, {nullptr}) == 0);
    CHECK(drawForwardParticles(camera, 0.f, {nullptr}) == 0);
    CHECK(drawForwardParticles(camera, std::numeric_limits<float>::quiet_NaN(), {nullptr}) == 0);
}

void testCpuSimResetAndCapacity() {
    EmitterConfig cfg;
    cfg.rate = 3.f;
    cfg.lifetime = 2.f;
    CpuSim sim(91u);
    sim.particles.reserve(8);
    sim.emit(cfg, 0.9f, 8);
    CHECK(sim.alive() == 2 && sim.emitAcc > 0.f);
    const auto storage = sim.particles.capacity();
    sim.reset(0u);
    CHECK(sim.alive() == 0 && sim.emitAcc == 0.f && sim.rng == 1u);
    CHECK(sim.particles.capacity() == storage);
    CpuSim fresh(0u);
    for (int step = 0; step < 3; ++step) {
        sim.emit(cfg, 0.25f, 8);
        fresh.emit(cfg, 0.25f, 8);
        sim.integrate(cfg, 0.25f);
        fresh.integrate(cfg, 0.25f);
    }
    CHECK(sim.alive() == fresh.alive() && sim.rng == fresh.rng);
    CHECK(sim.emitAcc == fresh.emitAcc);
    CHECK(sim.alive() == 2);
    for (int i = 0; i < sim.alive(); ++i) {
        CHECK(sim.particles[i].life == fresh.particles[i].life);
        CHECK(sim.particles[i].pos.x == fresh.particles[i].pos.x);
        CHECK(sim.particles[i].pos.y == fresh.particles[i].pos.y);
        CHECK(sim.particles[i].seed == fresh.particles[i].seed);
    }
    cfg.rate = std::numeric_limits<float>::max();
    sim.emit(cfg, 2.f, 8); // overflowing rate*dt still cannot allocate beyond the limit
    CHECK(sim.alive() == 8);
    sim.emit(cfg, 1.f, 8);
    CHECK(sim.alive() == 8 && sim.emitAcc == 0.f);
    sim.integrate(cfg, 4.f);
    CHECK(sim.alive() == 0);
    cfg.rate = 1.f;
    sim.emit(cfg, 0.25f, 8); // no queued births after capacity is freed
    CHECK(sim.alive() == 0);
    sim.emit(cfg, std::numeric_limits<float>::quiet_NaN(), 8);
    sim.emit(cfg, -1.f, 8);
    cfg.rate = std::numeric_limits<float>::infinity();
    sim.emit(cfg, 1.f, 8);
    CHECK(sim.alive() == 0 && sim.emitAcc == 0.25f);
    cfg.rate = 10.f;
    cfg.lifetime = 0.f;
    sim.emit(cfg, 1.f, 8);
    CHECK(sim.alive() == 0);
    ParticleSystem uncreated;
    CHECK(!uncreated.reset(cfg));
    CHECK(!uncreated.setSpriteTexture(nullptr) && !uncreated.spriteTexture());
    CHECK(!uncreated.create(0, cfg));
    CHECK(!uncreated.create(maxParticleCapacity + 1, cfg));
    CHECK(!uncreated.create(8, cfg)); // no GL context is required for these checks
    CHECK(!uncreated.isReady());
}

void testCpuSimBursts() {
    EmitterConfig cfg;
    cfg.rate = 0.f;
    cfg.lifetime = 5.f;
    CpuSim sim(42u), fresh(42u);
    sim.emit(cfg, 0.01f, 16, 5);
    fresh.emit(cfg, 0.25f, 16, 5);
    CHECK(sim.alive() == 5 && fresh.alive() == 5);
    CHECK(sim.rng == fresh.rng && sim.emitAcc == 0.f && fresh.emitAcc == 0.f);
    for (int i = 0; i < sim.alive(); ++i)
        CHECK(sim.particles[i].seed == fresh.particles[i].seed);
    sim.emit(cfg, 0.1f, 16);
    sim.emit(cfg, 0.1f, 16, -100);
    CHECK(sim.alive() == 5);
    const auto rng = sim.rng;
    sim.emit(cfg, 0.f, 16, 8);
    sim.emit(cfg, -1.f, 16, 8);
    sim.emit(cfg, std::numeric_limits<float>::quiet_NaN(), 16, 8);
    sim.emit(cfg, std::numeric_limits<float>::infinity(), 16, 8);
    cfg.lifetime = 0.f;
    sim.emit(cfg, 1.f, 16, 8);
    CHECK(sim.alive() == 5 && sim.rng == rng && sim.emitAcc == 0.f);

    // The fractional rate survives the burst, including at a full capacity.
    sim.reset(42u);
    cfg.lifetime = 5.f;
    cfg.rate = 2.f;
    sim.emit(cfg, 0.25f, 16);
    CHECK(sim.alive() == 0 && sim.emitAcc == 0.5f);
    sim.emit(cfg, 0.25f, 16, 5);
    CHECK(sim.alive() == 6 && sim.emitAcc == 0.f);
    sim.emit(cfg, 0.125f, 16, std::numeric_limits<int>::max());
    CHECK(sim.alive() == 16 && sim.emitAcc == 0.25f);
    sim.emit(cfg, 0.125f, 16, std::numeric_limits<int>::max());
    CHECK(sim.alive() == 16 && sim.emitAcc == 0.5f);
    sim.integrate(cfg, 8.f);
    CHECK(sim.alive() == 0);
    sim.emit(cfg, 0.25f, 16);
    CHECK(sim.alive() == 1 && sim.emitAcc == 0.f); // only the normal rate
    sim.reset(42u);
    cfg.rate = std::numeric_limits<float>::max();
    sim.emit(cfg, 2.f, 16, std::numeric_limits<int>::max());
    CHECK(sim.alive() == 16 && sim.emitAcc == 0.f);
    sim.reset(42u);
    cfg.rate = std::numeric_limits<float>::infinity();
    sim.emit(cfg, 0.1f, 16, 4); // independent of an invalid rate
    CHECK(sim.alive() == 4 && sim.emitAcc == 0.f);
    sim.reset(42u);
    cfg.rate = 0.f;
    sim.emit(cfg, 0.1f, 0, std::numeric_limits<int>::max());
    CHECK(sim.alive() == 0);
    sim.emit(cfg, 0.01f, 16, 5);
    CHECK(sim.alive() == fresh.alive() && sim.rng == fresh.rng);
    for (int i = 0; i < sim.alive(); ++i) {
        CHECK(sim.particles[i].seed == fresh.particles[i].seed);
        CHECK(sim.particles[i].life == fresh.particles[i].life);
    }
}

void testParticleLifetimeCurve() {
    ParticleLifetimeCurve curve;
    CHECK(curve.size() == 0 && curve.sample(0.5f) == 1.f);
    CHECK(curve.setKeys({{0.f, 0.f}, {0.25f, 0.f}, {0.5f, 1.f}, {1.f, 0.f}}));
    CHECK(curve.size() == 4);
    CHECK_NEAR(curve.sample(0.375f), 0.5f, 1e-6f);
    CHECK_NEAR(curve.sample(0.75f), 0.5f, 1e-6f);
    CHECK(curve.sample(-1.f) == 0.f && curve.sample(2.f) == 0.f);
    CHECK(curve.sample(0.25f) == 0.f && curve.sample(0.5f) == 1.f);
    CHECK(curve.sample(std::numeric_limits<float>::quiet_NaN()) == 1.f);
    CHECK(!curve.setKeys({{0.f, 0.f}}));
    CHECK(!curve.setKeys({{0.1f, 0.f}, {1.f, 1.f}}));
    CHECK(!curve.setKeys({{0.f, 0.f}, {0.9f, 1.f}}));
    CHECK(!curve.setKeys({{0.f, 0.f}, {0.5f, 1.f}, {0.5f, 0.f}, {1.f, 1.f}}));
    CHECK(!curve.setKeys({{0.f, 0.f}, {0.75f, 1.f}, {0.5f, 0.f}, {1.f, 1.f}}));
    CHECK(!curve.setKeys({{0.f, -0.01f}, {1.f, 1.f}}));
    CHECK(!curve.setKeys({{0.f, 0.f}, {1.f, 1.01f}}));
    CHECK(!curve.setKeys({{0.f, std::numeric_limits<float>::infinity()}, {1.f, 1.f}}));
    CHECK(!curve.setKeys({{0.f, 0.f}, {std::numeric_limits<float>::quiet_NaN(), 1.f}, {1.f, 1.f}}));
    CHECK(!curve.setKeys(nullptr, 2));
    CHECK(curve.size() == 4 && curve.sample(0.5f) == 1.f); // invalid writes are atomic
    std::array<ParticleCurveKey, ParticleLifetimeCurve::maxKeys + 1> keys{};
    for (std::size_t i = 0; i < keys.size() - 1; ++i)
        keys[i] = {float(i) / float(keys.size() - 2), 0.5f};
    CHECK(curve.setKeys(keys.data(), keys.size() - 1));
    CHECK(curve.size() == ParticleLifetimeCurve::maxKeys && curve.sample(0.8f) == 0.5f);
    CHECK(!curve.setKeys(keys.data(), keys.size()));
    const auto copied = curve;
    CHECK(curve.setKeys({}));
    CHECK(curve.size() == 0 && curve.sample(0.8f) == 1.f && copied.sample(0.8f) == 0.5f);
    // Size-over-life is a visual factor, not part of the simulated state.
    EmitterConfig cfg, visual = cfg;
    CHECK(visual.sizeOverLife.setKeys({{0.f, 0.f}, {1.f, 1.f}}));
    CpuSim plain(42), curved(42);
    plain.emit(cfg, 0.2f);
    curved.emit(visual, 0.2f);
    plain.integrate(cfg, 0.3f);
    curved.integrate(visual, 0.3f);
    CHECK(plain.alive() > 0 && plain.alive() == curved.alive() && plain.rng == curved.rng);
    for (int i = 0; i < plain.alive(); ++i) {
        CHECK(plain.particles[i].size == curved.particles[i].size);
        CHECK(plain.particles[i].life == curved.particles[i].life);
    }
}

void testParticleAlphaOverLife() {
    EmitterConfig cfg, visual = cfg;
    CHECK(cfg.alphaOverLife.size() == 0 && cfg.alphaOverLife.sample(0.6f) == 1.f);
    CHECK(visual.sizeOverLife.setKeys({{0.f, 1.f}, {1.f, 0.f}}));
    CHECK(visual.alphaOverLife.setKeys({{0.f, 0.f}, {0.25f, 1.f}, {1.f, 0.f}}));
    CHECK_NEAR(visual.alphaOverLife.sample(0.125f), 0.5f, 1e-6f);
    CHECK(!visual.alphaOverLife.setKeys({{0.f, 0.f}, {0.25f, 1.1f}, {1.f, 0.f}}));
    CHECK(visual.alphaOverLife.size() == 3 && visual.alphaOverLife.sample(0.25f) == 1.f);
    CHECK_NEAR(visual.sizeOverLife.sample(0.25f), 0.75f, 1e-6f);
    const auto copied = visual;
    CHECK(visual.alphaOverLife.setKeys({}));
    CHECK(visual.alphaOverLife.sample(0.25f) == 1.f && visual.sizeOverLife.size() == 2);
    CHECK(copied.alphaOverLife.sample(0.f) == 0.f && copied.alphaOverLife.sample(1.f) == 0.f);
    // Alpha factors are evaluated only for drawing, not stored in CPU/compute slots.
    CpuSim plain(42), curved(42);
    plain.emit(cfg, 0.2f);
    curved.emit(copied, 0.2f);
    plain.integrate(cfg, 0.3f);
    curved.integrate(copied, 0.3f);
    CHECK(plain.alive() > 0 && plain.alive() == curved.alive() && plain.rng == curved.rng);
    for (int i = 0; i < plain.alive(); ++i) {
        CHECK(plain.particles[i].alpha == curved.particles[i].alpha);
        CHECK(plain.particles[i].life == curved.particles[i].life);
        CHECK(plain.particles[i].size == curved.particles[i].size);
        CHECK(plain.particles[i].pos.x == curved.particles[i].pos.x);
    }
}

void testParticleColorOverLife() {
    ParticleColorCurve curve;
    using fuhgl::math::Vec3;
    const auto same = [](Vec3 a, Vec3 b) {
        return a.x == b.x && a.y == b.y && a.z == b.z;
    };
    CHECK(curve.size() == 0 && same(curve.sample(0.5f), Vec3(1.f)));
    CHECK(curve.setKeys({{0.f, {1.f, 0.f, 0.5f}}, {0.5f, {0.f, 1.f, 0.5f}}, {1.f, {0.f, 0.f, 1.f}}}));
    CHECK(same(curve.sample(-1.f), Vec3(1.f, 0.f, 0.5f)));
    CHECK(same(curve.sample(0.25f), Vec3(0.5f, 0.5f, 0.5f)));
    CHECK(same(curve.sample(0.75f), Vec3(0.f, 0.5f, 0.75f)));
    CHECK(same(curve.sample(2.f), Vec3(0.f, 0.f, 1.f)));
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(same(curve.sample(nan), Vec3(1.f)));
    CHECK(!curve.setKeys({{0.f, Vec3(1.f)}}));
    CHECK(!curve.setKeys(nullptr, 2));
    CHECK(!curve.setKeys({{0.1f, Vec3(1.f)}, {1.f, Vec3(1.f)}}));
    CHECK(!curve.setKeys({{0.f, Vec3(1.f)}, {0.9f, Vec3(1.f)}}));
    CHECK(!curve.setKeys({{0.f, Vec3(1.f)}, {0.f, Vec3(0.f)}, {1.f, Vec3(1.f)}}));
    CHECK(!curve.setKeys({{0.f, Vec3(1.f)}, {0.8f, Vec3(0.f)}, {0.7f, Vec3(1.f)}, {1.f, Vec3(1.f)}}));
    CHECK(!curve.setKeys({{0.f, Vec3(1.f)}, {nan, Vec3(1.f)}, {1.f, Vec3(1.f)}}));
    CHECK(!curve.setKeys({{0.f, {nan, 1.f, 1.f}}, {1.f, Vec3(1.f)}}));
    CHECK(!curve.setKeys({{0.f, Vec3(1.f)}, {1.f, {1.f, -0.1f, 1.f}}}));
    CHECK(!curve.setKeys({{0.f, Vec3(1.f)}, {1.f, {1.f, 1.f, 1.1f}}}));
    CHECK(!curve.setKeys({{0.f, Vec3(1.f)}, {1.f, {1.f, 1.f, std::numeric_limits<float>::infinity()}}}));
    CHECK(curve.size() == 3 && same(curve.sample(0.25f), Vec3(0.5f)));
    std::array<ParticleColorCurveKey, ParticleColorCurve::maxKeys + 1> keys{};
    for (std::size_t i = 0; i + 1 < keys.size(); ++i)
        keys[i] = {float(i) / float(keys.size() - 2), Vec3(0.5f)};
    CHECK(curve.setKeys(keys.data(), keys.size() - 1));
    CHECK(!curve.setKeys(keys.data(), keys.size()));
    CHECK(curve.size() == ParticleColorCurve::maxKeys && same(curve.sample(0.7f), Vec3(0.5f)));
    CHECK(curve.setKeys(curve.keys().data(), curve.size()));
    EmitterConfig cfg, visual = cfg;
    visual.colorOverLife = curve;
    CHECK(visual.sizeOverLife.setKeys({{0.f, 1.f}, {1.f, 0.f}}));
    CHECK(visual.alphaOverLife.setKeys({{0.f, 0.f}, {1.f, 1.f}}));
    auto copied = visual;
    CHECK(visual.colorOverLife.setKeys({}));
    CHECK(same(visual.colorOverLife.sample(0.5f), Vec3(1.f)) &&
          visual.sizeOverLife.size() == 2 && visual.alphaOverLife.size() == 2);
    CHECK(same(copied.colorOverLife.sample(0.5f), Vec3(0.5f)));
    // No RGB change in the particle's stored attributes or simulation.
    CpuSim plain(42), curved(42);
    plain.emit(cfg, 0.2f); curved.emit(copied, 0.2f);
    plain.integrate(cfg, 0.3f); curved.integrate(copied, 0.3f);
    CHECK(plain.alive() > 0 && plain.alive() == curved.alive() && plain.rng == curved.rng);
    for (int i = 0; i < plain.alive(); ++i) {
        CHECK(same(plain.particles[i].color, curved.particles[i].color));
        CHECK(same(plain.particles[i].pos, curved.particles[i].pos));
        CHECK(same(plain.particles[i].vel, curved.particles[i].vel));
        CHECK(plain.particles[i].life == curved.particles[i].life &&
              plain.particles[i].alpha == curved.particles[i].alpha &&
              plain.particles[i].size == curved.particles[i].size);
    }
}

void testRibbonGeometry() {
    using namespace fuhgl::math;
    using namespace fuhglgraphics::render;
    RibbonGeometry geometry;
    std::array<RibbonPoint, 4> points{{
        {{-2.f, 0.f, 0.f}, 0.4f, {1, 0, 0, 0.2f}},
        {{0.f, 0.f, 0.f}, 0.8f, {0, 1, 0, 0.5f}},
        {{0.f, 0.f, 0.f}, 1.f,   {1, 1, 1, 1}},
        {{0.f, 1.f, 0.f}, 0.2f, {0, 0, 1, 1}}
    }};
    CHECK(geometry.build(points.data(), points.size(), {0, 0, 1}));
    CHECK(geometry.vertexCount == 6);
    CHECK(geometry.vertices[0].uv == Vec2(0, 0));
    CHECK(geometry.vertices[5].uv == Vec2(1, 1));
    CHECK_NEAR(geometry.vertices[2].uv.x, 2.f / 3.f, 1e-6f);
    CHECK(geometry.vertices[2].color == points[1].color); // duplicate ignored
    CHECK(geometry.vertices[3].color == points[1].color);
    for (std::size_t i = 0; i < geometry.vertexCount; i += 2) {
        const auto& a = geometry.vertices[i];
        const auto& b = geometry.vertices[i + 1];
        const auto& source = points[i < 4 ? i / 2 : 3];
        CHECK_NEAR(length(a.position - b.position), source.width, 1e-6f);
        CHECK_NEAR(length((a.position + b.position) * 0.5f - source.position), 0.f, 1e-6f);
    }
    const auto original = geometry;
    CHECK(geometry.build(points.data(), points.size(), {0, 0, 10}));
    for (std::size_t i = 0; i < geometry.vertexCount; ++i)
        CHECK(geometry.vertices[i].position == original.vertices[i].position);

    // Reversing and camera-parallel paths remain finite, bounded and joined.
    points[2].position = {-2, 0, 0};
    points[3].position = {-2, 0, 1};
    CHECK(geometry.build(points.data(), points.size(), {0, 0, 1}));
    CHECK(geometry.vertexCount == 8);
    for (std::size_t i = 0; i < geometry.vertexCount; i += 2) {
        const Vec3 width = geometry.vertices[i + 1].position - geometry.vertices[i].position;
        CHECK(std::isfinite(length(width)));
        CHECK_NEAR(length(width), points[i / 2].width, 1e-5f);
        if (i) CHECK(dot(width, geometry.vertices[i - 1].position - geometry.vertices[i - 2].position) >= -1e-6f);
    }
    CHECK(geometry.build(points.data() + 2, 2, {0, 0, 1}));
    CHECK(geometry.vertexCount == 4); // no prior side, tangent parallel
    CHECK_NEAR(length(geometry.vertices[1].position - geometry.vertices[0].position), 1.f, 1e-6f);
    CHECK(geometry.build(points.data(), 0, {0, 0, 1}) && geometry.vertexCount == 0);
    CHECK(geometry.build(points.data(), 1, {0, 0, 1}) && geometry.vertexCount == 0);
    CHECK(!geometry.build(nullptr, 2, {0, 0, 1}) && geometry.vertexCount == 0);
    CHECK(!geometry.build(points.data(), maxRibbonPoints + 1, {0, 0, 1}));
    CHECK(!geometry.build(points.data(), 2, {}) && geometry.vertexCount == 0);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(!geometry.build(points.data(), 2, {nan, 0, 1}));
    points[0].width = -1.f;
    CHECK(!geometry.build(points.data(), 2, {0, 0, 1}));
    points[0].width = 0.f;
    CHECK(geometry.build(points.data(), 2, {0, 0, 1}));
    CHECK(geometry.vertices[0].position == geometry.vertices[1].position);
    points[0].position.x = nan;
    CHECK(!geometry.build(points.data(), 2, {0, 0, 1}) && geometry.vertexCount == 0);
    points[0].position.x = 2e6f;
    CHECK(!geometry.build(points.data(), 2, {0, 0, 1}));
    points[0].position.x = 0.f;
    points[0].color.w = 1.01f;
    CHECK(!geometry.build(points.data(), 2, {0, 0, 1}));
    points[0].color.w = 1.f;
    CHECK(geometry.build(points.data(), 2, {0, 0, 1}) && geometry.vertexCount == 0);

    std::array<RibbonPoint, maxRibbonPoints> longPath{};
    for (std::size_t i = 0; i < longPath.size(); ++i)
        longPath[i].position = {float(i), 0, 0};
    CHECK(geometry.build(longPath.data(), longPath.size(), {0, 0, 1}));
    CHECK(geometry.vertexCount == geometry.vertices.size());
    CHECK(geometry.vertices.back().uv == Vec2(1, 1));
    CHECK(!geometry.build(longPath.data(), longPath.size() + 1, {0, 0, 1}));
    CHECK(geometry.vertexCount == 0);
    RibbonRenderer unready;
    fuhgl::FirstPersonCamera camera;
    CHECK(!unready.isReady() && !unready.draw(camera, 1.f, points.data(), 2));
}

void runParticlesTests() {
    testRibbonGeometry();
    testParticleLifetimeCurve();
    testParticleAlphaOverLife();
    testParticleColorOverLife();
    testForwardEmptyPass();
    testCpuSimEmit();
    testCpuSimBursts();
    testCpuSimSpawnBox();
    testCpuSimIntegrate();
    testCpuSimResetAndCapacity();
}
