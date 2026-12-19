// Unit tests for Water 2.0 (no GL context needed): procedural rivers (course, monotone
// water surface, hydraulics, waterfall detection, ballistic curtains, plunge pools), the
// RiverCarver, the flow-map phase helper and scene::FlowWaterComponent::fill.

#include "test_framework.hpp"

#include <fuhglgraphics/scene/scene.hpp>
#include <fuhglgraphics/water/flow_water.hpp>
#include <fuhglgraphics/water/river.hpp>

#include <algorithm>
#include <cmath>

using namespace fuhglgraphics;
using fuhgl::math::Vec2;
using fuhgl::math::Vec3;

namespace {

float sstep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

// a valley falling toward +z with a 12 m cliff at z = -40 and a lake beyond z = 40
float valley(float x, float z) {
    float floor = 40.f - 0.08f * (z + 150.f) - 12.f * sstep(-41.5f, -38.5f, z);
    if (z > 40.f) floor -= (z - 40.f) * 0.5f;
    const float side = std::max(std::fabs(x) - 6.f, 0.f);
    return floor + 0.3f * std::pow(side, 1.3f);
}

bool finite3(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

} // namespace

void runWaterFlowTests() {
    water::RiverParams rp;
    rp.source = {0.f, -150.f};
    rp.initialDir = {0.f, 1.f};
    rp.step = 1.2f;
    rp.sinkLevel = 0.3f;
    rp.fallMinHeight = 3.f;
    rp.fallMaxRun = 6.f;
    rp.seed = 7u;
    const water::River r = water::traceRiver(valley, rp);

    // --- course: reaches the lake, water never flows uphill ---------------------------
    CHECK(r.path.size() > 50);
    CHECK(r.reachedSink);
    CHECK(r.length > 150.f);
    bool monotone = true, finite = true;
    for (std::size_t i = 1; i < r.path.size(); ++i) {
        monotone = monotone && r.path[i].pos.y <= r.path[i - 1].pos.y + 1e-4f;
        finite = finite && finite3(r.path[i].pos);
    }
    CHECK(monotone);
    CHECK(finite);
    CHECK(r.drop > 30.f);
    CHECK_NEAR(r.mouth.y, rp.sinkLevel, 1e-3f);
    // the course stays in the valley (meanders, but does not climb the walls)
    float maxAbsX = 0.f;
    for (const auto& p : r.path) maxAbsX = std::max(maxAbsX, std::fabs(p.pos.x));
    CHECK(maxAbsX < 12.f);

    // --- hydraulics: discharge grows, widths/speeds sane, speed follows Manning ------------
    bool qGrows = true, sane = true;
    for (std::size_t i = 1; i < r.path.size(); ++i) {
        qGrows = qGrows && r.path[i].discharge >= r.path[i - 1].discharge;
        const auto& p = r.path[i];
        sane = sane && p.width >= 1.2f && p.width <= 90.f && p.speed >= rp.minSpeed - 1e-4f &&
               p.speed <= rp.maxSpeed + 1e-4f && p.depth > 0.f && p.foam >= 0.f && p.foam <= 1.f;
    }
    CHECK(qGrows);
    CHECK(sane);
    CHECK_NEAR(water::manningSpeed(1.f, 0.01f, 0.035f, 0.f, 100.f), 1.f / 0.035f * 0.1f, 1e-3f);
    CHECK_NEAR(water::manningSpeed(1.f, 0.f, 0.035f, 0.4f, 6.f), 0.4f, 1e-6f); // floor
    CHECK_NEAR(water::manningSpeed(9.f, 0.5f, 0.03f, 0.4f, 6.f), 6.f, 1e-6f);  // cap
    CHECK_NEAR(water::waterfallThrow(2.f, 9.81f * 0.5f), 2.f, 1e-4f);         // t = 1 s
    CHECK_NEAR(water::waterfallThrow(3.f, 0.f), 0.f, 1e-6f);

    // --- waterfall: one fall at the cliff, ~12 m, ballistic curtain + plunge pool ---------
    CHECK(r.falls.size() == 1);
    if (!r.falls.empty()) {
        const water::Waterfall& wf = r.falls.front();
        CHECK_NEAR(wf.lip.z, -40.f, 6.f);
        CHECK(wf.height > 9.f && wf.height < 15.f);
        CHECK(r.path[static_cast<std::size_t>(wf.pathIndex)].lip);
        CHECK_NEAR(wf.throwDistance, water::waterfallThrow(wf.speed, wf.height), 1e-4f);
        CHECK_NEAR(wf.impactSpeed, std::sqrt(wf.speed * wf.speed + 2.f * 9.81f * wf.height), 1e-3f);
        CHECK(wf.base.y < wf.lip.y - 9.f);
        CHECK(!r.sprayPoints.empty());
        // foam right below the fall, calmer water far downstream
        float foamNear = 0.f, foamFar = 1.f;
        const float baseDist = r.path[static_cast<std::size_t>(wf.pathIndex)].distance + wf.throwDistance;
        for (const auto& p : r.path) {
            if (p.distance > baseDist + 1.f && p.distance < baseDist + 4.f) foamNear = std::max(foamNear, p.foam);
            if (p.distance > baseDist + 60.f) foamFar = std::min(foamFar, p.foam);
        }
        CHECK(foamNear > 0.5f);
        CHECK(foamFar < 0.1f);
    }

    // --- meshes: valid indices, flow attributes ------------------------------------------
    const int cols = rp.crossSegments + 1;
    CHECK(r.surface.vertexCount() > 0 && r.surface.vertexCount() % static_cast<std::size_t>(cols) == 0);
    CHECK(!r.surface.indices.empty() && r.surface.indices.size() % 3 == 0);
    CHECK(!r.curtains.indices.empty() && r.curtains.indices.size() % 3 == 0);
    bool idxOk = true;
    for (unsigned i : r.surface.indices) idxOk = idxOk && i < r.surface.vertexCount();
    for (unsigned i : r.curtains.indices) idxOk = idxOk && i < r.curtains.vertexCount();
    CHECK(idxOk);
    bool downstream = true, unitN = true, foamRange = true;
    for (std::size_t i = 0; i < r.surface.vertexCount(); ++i) {
        const water::FlowVertex v = water::flowVertex(r.surface, i);
        unitN = unitN && std::fabs(fuhgl::math::length(v.normal) - 1.f) < 1e-3f && v.normal.y > 0.5f;
        downstream = downstream && finite3(v.velocity) && v.velocity.z > 0.f; // the valley runs +z
        foamRange = foamRange && v.foam >= 0.f && v.foam <= 1.f && v.depth >= 0.f;
    }
    CHECK(unitN);
    CHECK(downstream);
    CHECK(foamRange);
    // the curtain falls: the last row is far below the first, its velocity points down
    if (r.curtains.vertexCount() > static_cast<std::size_t>(cols)) {
        const water::FlowVertex top = water::flowVertex(r.curtains, 0);
        const water::FlowVertex bot = water::flowVertex(r.curtains, r.curtains.vertexCount() - 1);
        CHECK(top.pos.y - bot.pos.y > 9.f);
        CHECK(bot.velocity.y < -10.f);
        CHECK(bot.foam > top.foam);
        CHECK(std::fabs(bot.normal.y) < 0.5f); // the sheet hangs (nearly) vertical at the bottom
        // sideways position is stored in |normal| = 1 + edge: the normal itself stays unit length
        bool curtainEdge = true, sawMiddle = false, sawSide = false;
        for (std::size_t i = 0; i < r.curtains.vertexCount(); ++i) {
            const water::FlowVertex v = water::flowVertex(r.curtains, i);
            curtainEdge = curtainEdge && std::fabs(fuhgl::math::length(v.normal) - 1.f) < 1e-3f &&
                          v.edge >= 0.f && v.edge <= 1.f;
            sawMiddle = sawMiddle || v.edge < 0.1f;
            sawSide = sawSide || v.edge > 0.9f;
        }
        CHECK(curtainEdge);
        CHECK(sawMiddle && sawSide);
    }

    // --- determinism -----------------------------------------------------------------------
    {
        const water::River r2 = water::traceRiver(valley, rp);
        CHECK(r2.path.size() == r.path.size());
        CHECK(r2.surface.vertices == r.surface.vertices);
        water::RiverParams other = rp;
        other.seed = 99u;
        const water::River r3 = water::traceRiver(valley, other);
        bool differs = r3.path.size() != r.path.size();
        for (std::size_t i = 0; !differs && i < r.path.size(); ++i)
            differs = std::fabs(r3.path[i].pos.x - r.path[i].pos.x) > 1e-4f;
        CHECK(differs); // the meander follows the seed
    }

    // --- carver: bed below the water, untouched far away, deep plunge pool --------------
    {
        const water::RiverCarver carver(r);
        const water::RiverPoint& mid = r.path[r.path.size() / 4];
        const float h0 = valley(mid.pos.x, mid.pos.z);
        const float hc = carver.carve(mid.pos.x, mid.pos.z, h0);
        CHECK(hc < mid.pos.y - 0.05f);
        CHECK(hc <= h0);
        CHECK_NEAR(carver.carve(200.f, 0.f, 55.f), 55.f, 1e-6f);
        float surf = 0.f, foam = 0.f, speed = 0.f;
        CHECK(carver.waterAt(mid.pos.x, mid.pos.z, &surf, &foam, &speed));
        CHECK_NEAR(surf, mid.pos.y, 0.05f);
        CHECK(speed > 0.f);
        CHECK(!carver.waterAt(200.f, 0.f, &surf));
        // banks: beside the channel (0.8 width = 1.6 half-widths) the terrain is lowered to the bank top
        const Vec2 perp{-mid.dir.y, mid.dir.x};
        const float bx = mid.pos.x + perp.x * mid.width * 0.8f, bz = mid.pos.z + perp.y * mid.width * 0.8f;
        CHECK(carver.carve(bx, bz, valley(bx, bz)) < mid.pos.y + 0.65f); // bank: <= 0.6 m above the water
        if (!r.falls.empty()) {
            const water::Waterfall& wf = r.falls.front();
            const float pool = carver.carve(wf.base.x, wf.base.z, valley(wf.base.x, wf.base.z));
            CHECK(pool < wf.base.y - 1.5f);
        }
    }

    // --- bounds: a river without a sink stops at the bounds ------------------------------
    {
        water::RiverParams b = rp;
        b.boundsMin = {-50.f, -160.f};
        b.boundsMax = {50.f, -60.f};
        const water::River rb = water::traceRiver(valley, b);
        CHECK(!rb.reachedSink);
        CHECK(!rb.path.empty() && rb.path.back().pos.z <= -60.f + 1e-3f);
        CHECK(rb.falls.empty());
        CHECK(water::traceRiver(water::HeightFn{}, rp).path.empty());
    }

    // --- flow-map phases -------------------------------------------------------------------
    {
        bool sum1 = true, ranged = true;
        for (int i = 0; i < 100; ++i) {
            const float t = 0.037f * static_cast<float>(i);
            const water::FlowPhase ph = water::flowPhase(t, 1.6f);
            sum1 = sum1 && std::fabs(ph.weight0 + ph.weight1 - 1.f) < 1e-5f;
            ranged = ranged && ph.offset0 >= 0.f && ph.offset0 < 1.6f && ph.offset1 >= 0.f && ph.offset1 < 1.6f;
        }
        CHECK(sum1);
        CHECK(ranged);
        CHECK_NEAR(water::flowPhase(0.f, 2.f).weight0, 0.f, 1e-6f); // phase 0 wraps: invisible
        CHECK_NEAR(water::flowPhase(1.f, 2.f).weight0, 1.f, 1e-6f);
        CHECK_NEAR(water::flowPhase(1.f, 2.f).offset1, 0.f, 1e-6f); // phase 1 wraps half a cycle later
    }

    // --- brink drawdown + physical curtain ------------------------------------------------
    if (!r.falls.empty()) {
        const water::Waterfall& wf = r.falls.front();
        const water::RiverPoint& lip = r.path[static_cast<std::size_t>(wf.pathIndex)];
        CHECK(wf.baseIndex > wf.pathIndex);
        // this steep valley is supercritical (Fr > 1): no drawdown, the depth is unchanged
        CHECK(lip.depth <= lip.baseDepth + 1e-5f);
        CHECK_NEAR(wf.brinkDepth, lip.depth, 1e-6f);
        CHECK(wf.breakupLength > 1.5f);
        CHECK(wf.power > 0.f && wf.sprayRadius > wf.width * 0.5f && wf.mistHeight > 0.f);
        CHECK(wf.curtainRows >= 8);
        // brink depth = 0.715 * critical depth (q = 1 m^2/s -> yc = 0.4672 m)
        CHECK_NEAR(water::brinkDepth(1.f), 0.715f * std::cbrt(1.f / 9.81f), 1e-5f);
        // the sheet thins as it accelerates; fall time is decodable from the velocity
        const water::FlowVertex top = water::flowVertex(r.curtains, static_cast<std::size_t>(cols / 2));
        const water::FlowVertex bot = water::flowVertex(r.curtains, r.curtains.vertexCount() - 1 - static_cast<std::size_t>(cols / 2));
        CHECK(bot.depth < top.depth);
        CHECK_NEAR(water::curtainFallTime(top.velocity), 0.f, 1e-6f);
        CHECK(water::curtainFallTime(bot.velocity) > 1.f);
    }

    // --- brink drawdown on a mild (subcritical) river before a 6 m step -----------------
    {
        auto mild = [](float x, float z) {
            const float side = std::max(std::fabs(x) - 8.f, 0.f);
            return 20.f - 0.004f * (z + 100.f) - 6.f * sstep(-1.f, 1.f, z) + 0.3f * std::pow(side, 1.3f);
        };
        water::RiverParams mp;
        mp.source = {0.f, -100.f};
        mp.initialDir = {0.f, 1.f};
        mp.step = 1.f;
        mp.sourceDischarge = 6.f;
        mp.fallMinHeight = 3.f;
        mp.meander = 0.f;
        mp.boundsMin = {-50.f, -110.f};
        mp.boundsMax = {50.f, 40.f};
        const water::River m = water::traceRiver(mild, mp);
        CHECK(m.falls.size() == 1);
        if (!m.falls.empty()) {
            const water::Waterfall& wf = m.falls.front();
            const water::RiverPoint& lip = m.path[static_cast<std::size_t>(wf.pathIndex)];
            const water::RiverPoint& up = m.path[static_cast<std::size_t>(std::max(wf.pathIndex - 8, 0))];
            CHECK_NEAR(lip.depth, water::brinkDepth(wf.unitDischarge), 1e-3f); // brink depth at the edge
            CHECK(lip.depth < up.depth * 0.7f);   // the surface sags toward the edge ...
            CHECK(lip.speed > up.speed * 1.5f);   // ... and the water accelerates
            CHECK_NEAR(wf.speed, lip.speed, 1e-5f);
        }
    }

    // --- flow state animation: re-hydraulics without re-tracing, stable topology ---------
    {
        water::River a = water::traceRiver(valley, rp);
        const std::size_t vs = a.surface.vertices.size(), is = a.surface.indices.size();
        const std::size_t vc = a.curtains.vertices.size(), ic = a.curtains.indices.size();
        // the reference state reproduces the traced river exactly
        water::updateRiverFlow(a, rp, water::RiverFlowState{});
        CHECK(a.surface.vertices == r.surface.vertices);
        CHECK(a.curtains.vertices == r.curtains.vertices);
        const water::RiverPoint m0 = a.path[a.path.size() / 3];
        const float throw0 = a.falls.empty() ? 0.f : a.falls.front().throwDistance;
        water::RiverFlowState flood;
        flood.dischargeScale = 3.f;
        water::updateRiverFlow(a, rp, flood);
        const water::RiverPoint& m1 = a.path[a.path.size() / 3];
        CHECK(m1.discharge > m0.discharge * 2.9f);
        CHECK(m1.depth > m0.depth && m1.pos.y > m0.pos.y); // higher water
        CHECK(m1.width > m0.width);
        CHECK(a.surface.vertices.size() == vs && a.surface.indices == r.surface.indices && is == r.surface.indices.size());
        CHECK(a.curtains.vertices.size() == vc && a.curtains.indices.size() == ic);
        if (!a.falls.empty()) CHECK(a.falls.front().power > r.falls.front().power * 2.f);
        bool mono = true;
        for (std::size_t i = 1; i < a.path.size(); ++i) mono = mono && a.path[i].pos.y <= a.path[i - 1].pos.y + 1e-4f;
        CHECK(mono);
        water::RiverFlowState dry;
        dry.dischargeScale = 0.2f;
        dry.levelOffset = -0.1f;
        water::updateRiverFlow(a, rp, dry);
        CHECK(a.path[a.path.size() / 3].pos.y < m0.pos.y - 0.1f);
        CHECK(a.surface.vertices.size() == vs && a.curtains.vertices.size() == vc);
        if (!a.falls.empty()) CHECK(a.falls.front().throwDistance < throw0 + 1e-4f);
        CHECK(a.flow.dischargeScale == 0.2f);
    }

    // --- curtain start / stop + vertex animation twins ---------------------------------
    {
        water::FlowWaterAnimation an;
        an.curtain = true;
        CHECK_NEAR(water::curtainCoverage(an, 1.f), 1.f, 1e-6f); // default: everything falls
        water::animateCurtain(an, 0.5f, 1.f);                     // before the start
        CHECK(water::curtainCoverage(an, 0.f) < 0.01f);
        water::animateCurtain(an, 2.f, 1.f);                      // 1 s after the start
        CHECK_NEAR(an.curtainFront, 1.f, 1e-6f);
        CHECK(water::curtainCoverage(an, 0.5f) > 0.99f);
        CHECK(water::curtainCoverage(an, 1.5f) < 0.01f);
        water::animateCurtain(an, 5.f, 1.f, 4.f);                 // stopped 1 s ago
        CHECK_NEAR(an.curtainTail, 1.f, 1e-6f);
        CHECK(water::curtainCoverage(an, 0.5f) < 0.01f);          // the lip has run dry
        CHECK(water::curtainCoverage(an, 2.f) > 0.99f);           // the last water still falls
        // displacement: bounded, animated, zero without flow
        const Vec3 pos{3.f, 1.f, 2.f}, vel{0.f, -9.81f, 2.f};
        const float d0 = water::flowDisplacement(an, pos, vel, 0.5f, 0.f);
        const float d1 = water::flowDisplacement(an, pos, vel, 0.5f, 0.3f);
        CHECK(std::fabs(d0 - d1) > 1e-4f);
        CHECK(std::fabs(d0) <= an.curtainWobble * 2.f + 1e-5f);
        water::FlowWaterAnimation still;
        still.flowRate = 0.f;
        CHECK_NEAR(water::flowDisplacement(still, pos, Vec3{1.f, 0.f, 0.f}, 1.f, 0.7f), 0.f, 1e-6f);
        water::FlowWaterAnimation rap;
        CHECK_NEAR(water::flowDisplacement(rap, pos, Vec3{1.f, 0.f, 0.f}, 0.f, 0.7f), 0.f, 1e-6f); // calm water
        CHECK(std::fabs(water::flowDisplacement(rap, pos, Vec3{1.f, 0.f, 0.f}, 1.f, 0.7f)) <= rap.standingWaves + 1e-6f);
    }

    // --- scene: FlowWaterComponent fills FrameData::flowWater only ------------------------
    {
        scene::Scene scene;
        fuhgl::render::Mesh mesh; // never uploaded: fill() only stores the pointer
        scene::Node& n = scene.root().createChild("river");
        n.translation = {1.f, 2.f, 3.f};
        auto& fw = n.attach<scene::FlowWaterComponent>();
        fw.mesh = &mesh;
        fw.material.foamStrength = 0.5f;
        fw.anim.flowRate = 0.4f;
        fw.update(0.25f);
        fw.update(0.25f);
        scene::FrameData frame;
        scene.fillFrame(frame, nullptr, 64, 64, false);
        CHECK(frame.flowWater.size() == 1);
        CHECK(frame.view.items.empty()); // not drawn into the G-buffer
        if (!frame.flowWater.empty()) {
            CHECK(frame.flowWater[0].mesh == &mesh);
            CHECK_NEAR(frame.flowWater[0].time, 0.5f, 1e-6f);
            CHECK_NEAR(frame.flowWater[0].material.foamStrength, 0.5f, 1e-6f);
            CHECK_NEAR(frame.flowWater[0].anim.flowRate, 0.4f, 1e-6f);
            CHECK_NEAR(frame.flowWater[0].model(3, 1), 2.f, 1e-6f);
        }
        fw.mesh = nullptr;
        scene::FrameData f2;
        scene.fillFrame(f2, nullptr, 64, 64, false);
        CHECK(f2.flowWater.empty());
    }
}
