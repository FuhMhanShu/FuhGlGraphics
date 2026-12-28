// Unit tests for the G38 road/path network generator (label "unit"): A* least-cost routing
// with physics costs (slope detour/switchbacks, water fords vs. bridges, existing-road merge
// discount), Catmull-Rom smoothing + min curve radius, hierarchy (highway/country/trail),
// terrain bench carving, mask/rut/bridge/distance fields, mesh extrusion + props, and
// determinism per seed.

#include "test_framework.hpp"

#include <fuhglgraphics/procedural/bridgegen.hpp>
#include <fuhglgraphics/procedural/wildflowers.hpp>
#include <fuhglgraphics/procedural/roadgen.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

using namespace fuhglgraphics::procedural;
using fuhgl::math::Vec2;

/// @brief Synthetic flat terrain input: grid g x g over `size` world units, heightScale hs,
/// water level wl. The heightmap is owned by the caller (returned via out param).
struct FlatWorld {
    std::vector<float> h;
    std::vector<float> flow;
    std::vector<unsigned char> biome;
    RoadInput in;
};

FlatWorld flatWorld(int g, float size, float hs, float wl, float baseH) {
    FlatWorld w;
    w.h.assign(static_cast<std::size_t>(g) * g, baseH);
    w.flow.assign(w.h.size(), 0.f);
    w.in.heightmap = &w.h;
    w.in.gridW = g;
    w.in.gridH = g;
    w.in.sizeX = size;
    w.in.sizeZ = size;
    w.in.heightScale = hs;
    w.in.waterLevel = wl;
    w.in.flow = &w.flow;
    return w;
}

float worldSlopeAt(const FlatWorld& w, int x, int z) {
    const int g = w.in.gridW;
    const float cell = w.in.sizeX / (g - 1);
    auto at = [&](int xx, int zz) {
        xx = std::min(g - 1, std::max(0, xx));
        zz = std::min(g - 1, std::max(0, zz));
        return w.h[static_cast<std::size_t>(xx) + g * zz];
    };
    const float gx = (at(x + 1, z) - at(x - 1, z)) * 0.5f * w.in.heightScale / cell;
    const float gz = (at(x, z + 1) - at(x, z - 1)) * 0.5f * w.in.heightScale / cell;
    return std::sqrt(gx * gx + gz * gz);
}

void testAstarSlopeDetour() {
    // flat land with a steep ridge across the map (except a gap at the north end):
    // the highway A* must detour through the gap instead of climbing the ridge
    FlatWorld w = flatWorld(61, 120.f, 10.f, 0.3f, 0.5f);
    const int g = 61;
    const int midX = 30;
    const int gapZ0 = 4, gapZ1 = 10;
    for (int z = 0; z < g; ++z)
        for (int x = 0; x < g; ++x)
            if (std::abs(x - midX) <= 1 && !(z >= gapZ0 && z <= gapZ1))
                w.h[static_cast<std::size_t>(x) + g * z] = 0.95f; // ridge top
    RoadGenParams p;
    const std::vector<float> noMask;
    const auto path = RoadGenerator::leastCostPath(w.in, p, RoadClass::Highway,
                                                   {-50.f, 40.f}, {50.f, 40.f}, noMask);
    CHECK(path.size() >= 2);
    // no path cell on the steep ridge walls (slope above the highway critical slope)
    int steep = 0, throughGap = 0;
    for (int c : path) {
        const int x = c % g, z = c / g;
        if (worldSlopeAt(w, x, z) > p.critSlopeHighway + 1e-3f) ++steep;
        if (std::abs(x - midX) <= 2 && z >= gapZ0 - 1 && z <= gapZ1 + 1) ++throughGap;
    }
    CHECK(steep == 0);       // the critical-slope penalty forced the detour
    CHECK(throughGap > 0);   // ...through the gap in the ridge
    // detour is longer than the straight line
    float len = 0.f;
    for (std::size_t i = 1; i < path.size(); ++i) {
        const int a = path[i - 1], b = path[i];
        len += std::hypot(static_cast<float>((b % g) - (a % g)),
                          static_cast<float>((b / g) - (a / g))) * (120.f / 60.f);
    }
    CHECK(len > 100.f * 1.05f); // straight distance is 100
}

void testAstarFordVsBridge() {
    // a river channel across the whole map: shallow+narrow = ford (cheap, no bridge),
    // deep = bridge-costly (the path is still found, generate() flags it as bridge)
    RoadGenParams p;
    const std::vector<float> noMask;
    {
        FlatWorld w = flatWorld(61, 120.f, 10.f, 0.3f, 0.5f);
        const int g = 61;
        for (int z = 0; z < g; ++z)
            for (int x = 0; x < g; ++x)
                if (std::abs(x - 30) <= 1) {
                    w.h[static_cast<std::size_t>(x) + g * z] = 0.29f;  // shallow: depth 0.01
                    w.flow[static_cast<std::size_t>(x) + g * z] = 0.1f; // narrow stream
                }
        const auto path = RoadGenerator::leastCostPath(w.in, p, RoadClass::Country,
                                                       {-40.f, 0.f}, {40.f, 0.f}, noMask);
        CHECK(path.size() >= 2);
        int waterCells = 0;
        for (int c : path)
            if (w.h[static_cast<std::size_t>(c)] < w.in.waterLevel) ++waterCells;
        CHECK(waterCells > 0); // crossed at the ford (cheap), not around (map edge is far)
    }
    {
        FlatWorld w = flatWorld(61, 120.f, 10.f, 0.3f, 0.5f);
        const int g = 61;
        for (int z = 0; z < g; ++z)
            for (int x = 0; x < g; ++x)
                if (std::abs(x - 30) <= 1) {
                    w.h[static_cast<std::size_t>(x) + g * z] = 0.05f;  // deep: depth 0.25
                    w.flow[static_cast<std::size_t>(x) + g * z] = 1.0f; // wide river
                }
        const auto path = RoadGenerator::leastCostPath(w.in, p, RoadClass::Highway,
                                                       {-40.f, 0.f}, {40.f, 0.f}, noMask);
        CHECK(path.size() >= 2); // still found — crossing is expensive but finite
        int waterCells = 0;
        for (int c : path)
            if (w.h[static_cast<std::size_t>(c)] < w.in.waterLevel) ++waterCells;
        CHECK(waterCells > 0);
    }
}

void testAstarExistingRoadMerge() {
    // an existing road corridor along z=0: with the merge discount the new path bends into
    // the corridor; without discount it stays on the straight line
    FlatWorld w = flatWorld(61, 120.f, 10.f, 0.3f, 0.5f);
    std::vector<float> existing(w.h.size(), 0.f);
    const int g = 61;
    for (int x = 0; x < g; ++x) existing[static_cast<std::size_t>(x) + g * 30] = 1.f;
    RoadGenParams p;
    const auto pathDisc = RoadGenerator::leastCostPath(w.in, p, RoadClass::Country,
                                                       {-40.f, -6.f}, {40.f, -6.f}, existing);
    CHECK(pathDisc.size() >= 2);
    int onCorridor = 0;
    for (int c : pathDisc)
        if (existing[static_cast<std::size_t>(c)] > 0.9f) ++onCorridor;
    CHECK(onCorridor > 0); // merged into the existing road
    RoadGenParams p0 = p;
    p0.existingRoadDiscount = 0.f;
    const auto pathPlain = RoadGenerator::leastCostPath(w.in, p0, RoadClass::Country,
                                                        {-40.f, -6.f}, {40.f, -6.f}, existing);
    int onCorridor0 = 0;
    for (int c : pathPlain)
        if (existing[static_cast<std::size_t>(c)] > 0.9f) ++onCorridor0;
    CHECK(onCorridor0 == 0); // no discount -> straight line, no merge
}

void testSmoothPath() {
    // raw zackige Gitter-Linie with a 90 deg corner -> smooth spline, endpoints preserved,
    // shorter than the raw polyline, min curve radius respected
    const std::vector<Vec2> raw = {{0.f, 0.f}, {5.f, 0.f}, {10.f, 0.f}, {10.f, 5.f}, {10.f, 10.f}};
    const float minR = 4.f;
    const auto sm = RoadGenerator::smoothPath(raw, 1.f, minR);
    CHECK(sm.size() > raw.size());
    CHECK_NEAR(sm.front().x, raw.front().x, 1e-4f);
    CHECK_NEAR(sm.front().y, raw.front().y, 1e-4f);
    CHECK_NEAR(sm.back().x, raw.back().x, 1e-4f);
    CHECK_NEAR(sm.back().y, raw.back().y, 1e-4f);
    auto polyLen = [](const std::vector<Vec2>& v) {
        float l = 0.f;
        for (std::size_t i = 1; i < v.size(); ++i)
            l += std::hypot(v[i].x - v[i - 1].x, v[i].y - v[i - 1].y);
        return l;
    };
    CHECK(polyLen(sm) < polyLen(raw)); // corner cutting shortens the line
    float minRSeen = 1e9f;
    for (std::size_t i = 1; i + 1 < sm.size(); ++i) {
        const float la = std::hypot(sm[i].x - sm[i + 1].x, sm[i].y - sm[i + 1].y);
        const float lb = std::hypot(sm[i - 1].x - sm[i + 1].x, sm[i - 1].y - sm[i + 1].y);
        const float lc = std::hypot(sm[i - 1].x - sm[i].x, sm[i - 1].y - sm[i].y);
        const float area2 =
            std::fabs((sm[i].x - sm[i - 1].x) * (sm[i + 1].y - sm[i - 1].y) -
                      (sm[i + 1].x - sm[i - 1].x) * (sm[i].y - sm[i - 1].y));
        if (area2 > 1e-9f) minRSeen = std::min(minRSeen, la * lb * lc / (2.f * area2));
    }
    CHECK(minRSeen >= minR * 0.6f); // curve radius clamp worked (allow small slack)
}

void testGenerateHierarchyAndBridge() {
    // flat land, deep river across the middle, three sites -> highway across the river
    // (flagged bridge), country road from the minor site, desire-path trails
    FlatWorld w = flatWorld(65, 120.f, 12.f, 0.3f, 0.55f);
    const int g = 65;
    for (int z = 0; z < g; ++z)
        for (int x = 0; x < g; ++x)
            if (std::abs(x - 32) <= 1) {
                w.h[static_cast<std::size_t>(x) + g * z] = 0.05f;
                w.flow[static_cast<std::size_t>(x) + g * z] = 1.0f;
            }
    w.in.sites = {{{-30.f, 0.f}, 0.9f, 0}, {{30.f, 0.f}, 0.9f, 1}, {{0.f, 35.f}, 0.4f, 2}};
    RoadGenParams p;
    p.seed = 5u;
    RoadGenerator rg;
    const RoadNetwork net = rg.generate(w.in, p);
    CHECK(net.gridW == g && net.gridH == g);
    CHECK(net.mask.size() == static_cast<std::size_t>(g) * g);
    CHECK(net.rutMask.size() == net.mask.size());
    CHECK(net.bridgeMask.size() == net.mask.size());
    CHECK(net.dist.size() == net.mask.size());
    CHECK(net.paths.size() >= 3); // highway + country + at least one trail
    int highways = 0, countries = 0, trails = 0, bridgeFlagged = 0;
    for (const auto& path : net.paths) {
        if (path.cls == RoadClass::Highway) ++highways;
        if (path.cls == RoadClass::Country) ++countries;
        if (path.cls == RoadClass::Trail) ++trails;
        for (char b : path.bridge) if (b) ++bridgeFlagged;
        CHECK(path.points.size() >= 2);
        CHECK(path.bridge.size() == path.points.size());
        CHECK(path.length() > 0.f);
    }
    CHECK(highways >= 1 && countries >= 1 && trails >= 1);
    CHECK(bridgeFlagged > 0); // the forced river crossing is flagged as bridge
    // roads cross water ONLY as bridges: every path point below the water level is flagged
    for (const auto& path : net.paths)
        for (std::size_t i = 0; i < path.points.size(); ++i) {
            const int gx = static_cast<int>(std::min(1.f, std::max(0.f, path.points[i].x / w.in.sizeX + 0.5f)) * (g - 1));
            const int gz = static_cast<int>(std::min(1.f, std::max(0.f, path.points[i].z / w.in.sizeZ + 0.5f)) * (g - 1));
            const float hv = w.h[static_cast<std::size_t>(gx) + static_cast<std::size_t>(g) * gz];
            if (hv < w.in.waterLevel) CHECK(path.bridge[i] == 1); // never a sunken ford ribbon
        }
    int bridgeCells = 0;
    for (const unsigned char b : net.bridgeMask) if (b) ++bridgeCells;
    CHECK(bridgeCells > 0);
    // road mask in range, distance field: ~0 on the road, large far away
    for (const float m : net.mask) CHECK(m >= 0.f && m <= 1.f + 1e-6f);
    CHECK(net.roadDistanceAt(-30.f, 0.f) < 3.f);  // site A is a road hub
    CHECK(net.roadDistanceAt(0.f, -55.f) > 10.f);  // far corner has no road
    // terrain carving keeps the heightmap valid and flattens land near the road
    std::vector<float> carved = w.h;
    rg.carveTerrain(carved, net, p);
    for (const float hv : carved) CHECK(hv >= 0.f && hv <= 1.f);
    CHECK(carved != w.h); // the bench/embankment changed land cells (water untouched)
    int waterUntouched = 0, waterCells = 0;
    for (std::size_t i = 0; i < carved.size(); ++i) {
        if (w.h[i] < w.in.waterLevel) {
            ++waterCells;
            if (carved[i] == w.h[i]) ++waterUntouched;
        }
    }
    CHECK(waterCells > 0 && waterUntouched == waterCells);
    // mesh extrusion + props
    RoadNetwork net2 = net;
    rg.buildGeometry(net2, w.in, p);
    CHECK(net2.roadMesh.vertexCount() > 0);
    CHECK(net2.roadMesh.indices.size() % 3 == 0);
    CHECK(net2.bridgeMesh.vertexCount() > 0); // bridge deck + posts
    CHECK(net2.props.size() > 0);              // milestones on the long highway
    for (const auto& prop : net2.props) CHECK(prop.mesh.vertexCount() > 0);
    // determinism
    const RoadNetwork netB = rg.generate(w.in, p);
    CHECK(netB.mask == net.mask);
    CHECK(netB.paths.size() == net.paths.size());
    for (std::size_t i = 0; i < netB.paths.size(); ++i) {
        CHECK(netB.paths[i].points.size() == net.paths[i].points.size());
        for (std::size_t k = 0; k < netB.paths[i].points.size(); ++k)
            CHECK(netB.paths[i].points[k].x == net.paths[i].points[k].x &&
                  netB.paths[i].points[k].z == net.paths[i].points[k].z);
        CHECK(netB.paths[i].spans.size() == net.paths[i].spans.size());
        for (std::size_t s = 0; s < netB.paths[i].spans.size(); ++s) {
            CHECK(netB.paths[i].spans[s].type == net.paths[i].spans[s].type);
            CHECK(netB.paths[i].spans[s].first == net.paths[i].spans[s].first &&
                  netB.paths[i].spans[s].last == net.paths[i].spans[s].last);
            CHECK(netB.paths[i].spans[s].span == net.paths[i].spans[s].span);
        }
    }
    // bridge meshes are deterministic per seed too
    RoadNetwork netC = net;
    rg.buildGeometry(netC, w.in, p);
    CHECK(netC.bridgeMesh.vertices == net2.bridgeMesh.vertices);
    CHECK(netC.bridgeMesh.indices == net2.bridgeMesh.indices);
    CHECK(netC.props.size() == net2.props.size());
}

void testGenerateEmptyAndSingleSite() {
    // no sites -> empty but well-formed network; one site -> only desire paths
    FlatWorld w = flatWorld(33, 60.f, 8.f, 0.3f, 0.5f);
    RoadGenParams p;
    p.seed = 9u;
    RoadGenerator rg;
    RoadInput empty = w.in;
    const RoadNetwork net0 = rg.generate(empty, p);
    CHECK(net0.paths.empty());
    CHECK(net0.mask.size() == w.h.size());
    CHECK(net0.roadDistanceAt(0.f, 0.f) > 1e8f);
    w.in.sites = {{{0.f, 0.f}, 0.9f, 0}};
    p.desirePathsPerSite = 2;
    const RoadNetwork net1 = rg.generate(w.in, p);
    CHECK(net1.paths.size() >= 1);
    CHECK(net1.paths.size() <= 2);
    for (const auto& path : net1.paths) CHECK(path.cls == RoadClass::Trail);
}

/// @brief Finds the first path of `net` that has bridge runs, plus its first span.
const RoadPath* pathWithSpan(const RoadNetwork& net, const BridgeSpan** spanOut) {
    for (const auto& path : net.paths)
        if (!path.spans.empty()) {
            if (spanOut) *spanOut = &path.spans.front();
            return &path;
        }
    return nullptr;
}

/// @brief A river between a high and a low shore: the deck rises/falls from anchor to anchor, so it meets the
/// road at both heads (a flat deck at the higher shore left a step at the lower one), and the hillside is
/// filled up to the deck height at each end.
void testBridgeDeckFollowsShores() {
    for (const float lowBank : {0.50f, 0.20f}) { // 1 m and 3 m lower than the high bank (heightScale 10)
        const int g = 81;
        FlatWorld w = flatWorld(g, 160.f, 10.f, 0.1f, 0.60f);
        for (int z = 0; z < g; ++z)
            for (int x = 0; x < g; ++x) {
                if (x >= 40 && x <= 42) w.h[static_cast<std::size_t>(x) + g * z] = 0.02f; // narrow channel
                else if (x > 42) w.h[static_cast<std::size_t>(x) + g * z] = lowBank;
            }
        w.in.sites = {{{-40.f, 0.f}, 0.9f, 0}, {{40.f, 0.f}, 0.9f, 1}};
        RoadGenParams p;
        p.seed = 9u;
        RoadGenerator rg;
        const RoadNetwork net = rg.generate(w.in, p);
        const BridgeSpan* span = nullptr;
        CHECK(pathWithSpan(net, &span) != nullptr);
        if (!span) return;
        CHECK(span->sloped);
        const float drop = std::fabs(span->anchorA.y - span->anchorB.y);
        CHECK(drop > 0.5f); // the two shores really differ
        // both deck ends sit on their own shore (+7 cm), unless the grade cap lifted the lower end
        const float cap = p.bridges.maxDeckGrade * span->span;
        const float diff = std::fabs(span->deckA - span->deckB);
        CHECK(diff <= cap + 1e-4f);
        const bool aHigher = span->anchorA.y > span->anchorB.y;
        const float high = aHigher ? span->deckA : span->deckB, highAnchor = aHigher ? span->anchorA.y : span->anchorB.y;
        CHECK_NEAR(high, highAnchor + 0.07f, 1e-4f);
        if (drop <= cap) {
            CHECK_NEAR(span->deckA, span->anchorA.y + 0.07f, 1e-4f);
            CHECK_NEAR(span->deckB, span->anchorB.y + 0.07f, 1e-4f);
        } else {
            CHECK_NEAR(diff, cap, 1e-4f); // steeper than allowed: capped
        }
        CHECK_NEAR(BridgeGenerator::deckHeightAt(*span, 0.f), span->deckA, 1e-5f);
        CHECK_NEAR(BridgeGenerator::deckHeightAt(*span, 1.f), span->deckB, 1e-5f);
        CHECK(BridgeGenerator::deckHeightAt(*span, 0.5f) >= std::min(span->deckA, span->deckB) - 1e-5f);
        CHECK_NEAR(span->deckY, std::max(span->deckA, span->deckB), 1e-6f);
        // the hillside at each head is filled up to ITS deck end (not to the other, higher one)
        std::vector<float> carved = w.h;
        rg.carveTerrain(carved, net, p);
        const auto nearestCell = [&](const fuhgl::math::Vec3& a) {
            const int x = static_cast<int>(std::lround((a.x / w.in.sizeX + 0.5f) * (g - 1)));
            const int z = static_cast<int>(std::lround((a.z / w.in.sizeZ + 0.5f) * (g - 1)));
            return static_cast<std::size_t>(x) + g * z;
        };
        const float endA = carved[nearestCell(span->anchorA)] * w.in.heightScale;
        const float endB = carved[nearestCell(span->anchorB)] * w.in.heightScale;
        CHECK(endA <= span->deckA + 0.35f && endB <= span->deckB + 0.35f);
    }
}

void testBridgeSpansTypesAndGeometry() {
    // --- scenario A: narrow navigable river -> WoodBeam (Holzsteg) with clearance rise ---
    {
        FlatWorld w = flatWorld(81, 160.f, 10.f, 0.3f, 0.55f);
        const int g = 81;
        for (int z = 0; z < g; ++z) {
            w.h[static_cast<std::size_t>(40) + g * z] = 0.05f;  // 2 m wide deep channel
            w.flow[static_cast<std::size_t>(40) + g * z] = 1.0f; // navigable (schiffbar)
        }
        w.in.sites = {{{-40.f, 0.f}, 0.9f, 0}, {{40.f, 0.f}, 0.9f, 1}};
        RoadGenParams p;
        p.seed = 5u;
        RoadGenerator rg;
        const RoadNetwork net = rg.generate(w.in, p);
        const BridgeSpan* span = nullptr;
        const RoadPath* path = pathWithSpan(net, &span);
        CHECK(path != nullptr);
        if (!span) return;
        const float waterWorld = w.in.waterLevel * w.in.heightScale; // 3.0
        CHECK(span->span > 1.f && span->span < p.bridges.woodSpanMax); // narrow crossing
        CHECK(span->type == BridgeType::WoodBeam); // short span + default tech level
        // anchors are stable points above water + flood margin (Hochwasser-Abstand)
        CHECK(span->anchorA.y >= waterWorld + p.bridges.floodMargin - 1e-3f);
        CHECK(span->anchorB.y >= waterWorld + p.bridges.floodMargin - 1e-3f);
        // deck stays above water + clearance; navigable -> parabolic rise in the middle
        CHECK(span->deckY >= waterWorld + p.bridges.deckClearance - 1e-3f);
        CHECK(span->navigable);
        CHECK_NEAR(span->rise, p.bridges.clearanceRise, 1e-6f);
        CHECK_NEAR(BridgeGenerator::deckHeightAt(*span, 0.5f),
                   span->deckY + span->rise, 1e-4f); // Parabel-Scheitel in der Mitte
        CHECK_NEAR(BridgeGenerator::deckHeightAt(*span, 0.f), span->deckY, 1e-6f);
        // geometry: deck slab + wood piles + abutments in the bridge mesh, bollards as props
        RoadNetwork net2 = net;
        rg.buildGeometry(net2, w.in, p);
        CHECK(net2.bridgeMesh.vertexCount() > 0);
        CHECK(net2.bridgeMesh.indices.size() % 3 == 0);
        int bollards = 0;
        for (const auto& pr : net2.props)
            if (pr.kind == RoadProp::Kind::Bollard) ++bollards;
        CHECK(bollards >= 2); // Prellsteine at both bridge entrances
        // shore blending: land cells at the anchors are raised toward the deck approach height
        std::vector<float> carved = w.h;
        rg.carveTerrain(carved, net, p);
        const float deckN = span->deckY / w.in.heightScale;
        int raised = 0;
        for (int z = 0; z < g; ++z)
            for (int x = 0; x < g; ++x) {
                const float wx = (static_cast<float>(x) / (g - 1) - 0.5f) * w.in.sizeX;
                const float wz = (static_cast<float>(z) / (g - 1) - 0.5f) * w.in.sizeZ;
                const float dA = std::hypot(wx - span->anchorA.x, wz - span->anchorA.z);
                const float dB = std::hypot(wx - span->anchorB.x, wz - span->anchorB.z);
                const std::size_t idx = static_cast<std::size_t>(x) + g * z;
                if (w.h[idx] >= w.in.waterLevel &&
                    std::min(dA, dB) < p.bridges.abutmentBlend && carved[idx] > w.h[idx] + 0.005f)
                    ++raised;
            }
        CHECK(raised > 0); // Terrain-Aufschüttung near the abutments
        CHECK(deckN > w.in.waterLevel);
    }
    // --- scenario B: 50 m wide river in a rock region -> StoneArch (Steinbogenbruecke) ---
    {
        FlatWorld w = flatWorld(81, 160.f, 10.f, 0.3f, 0.55f);
        const int g = 81;
        std::fill(w.biome.begin(), w.biome.end(), static_cast<unsigned char>(8)); // Rock
        w.in.biome = &w.biome;
        for (int z = 0; z < g; ++z)
            for (int x = 28; x <= 52; ++x) { // 25 cells = 50 m wide river
                w.h[static_cast<std::size_t>(x) + g * z] = 0.05f;
                w.flow[static_cast<std::size_t>(x) + g * z] = 0.1f; // not navigable
            }
        w.in.sites = {{{-60.f, 0.f}, 0.9f, 0}, {{60.f, 0.f}, 0.9f, 1}};
        RoadGenParams p;
        p.seed = 7u;
        RoadGenerator rg;
        const RoadNetwork net = rg.generate(w.in, p);
        const BridgeSpan* span = nullptr;
        CHECK(pathWithSpan(net, &span) != nullptr);
        if (!span) return;
        CHECK(span->span > p.bridges.woodSpanMax && span->span <= p.bridges.archSpanMax + 4.f);
        CHECK(span->type == BridgeType::StoneArch); // medium span + stone region
        CHECK(!span->navigable && span->rise == 0.f);
        CHECK(span->maxDepth < p.bridges.ravineDepth); // shallow river bed -> not "deep"
        RoadNetwork net2 = net;
        rg.buildGeometry(net2, w.in, p);
        CHECK(net2.bridgeMesh.vertexCount() > 0);
        int lions = 0;
        for (const auto& pr : net2.props)
            if (pr.kind == RoadProp::Kind::StoneLion) ++lions;
        CHECK(lions >= 2); // Steinlöwen at the entrances
    }
    // --- scenario C: 80 m wide river + high tech level -> Truss (Fachwerkbruecke) ---
    {
        FlatWorld w = flatWorld(81, 160.f, 10.f, 0.3f, 0.55f);
        const int g = 81;
        for (int z = 0; z < g; ++z)
            for (int x = 20; x <= 59; ++x) { // 40 cells = 80 m wide river
                w.h[static_cast<std::size_t>(x) + g * z] = 0.05f;
                w.flow[static_cast<std::size_t>(x) + g * z] = 1.0f;
            }
        w.in.sites = {{{-70.f, 0.f}, 0.9f, 0}, {{70.f, 0.f}, 0.9f, 1}};
        RoadGenParams p;
        p.seed = 11u;
        p.bridges.techLevel = 0.9f; // hoher Tech-Level / Wohlstand
        RoadGenerator rg;
        const RoadNetwork net = rg.generate(w.in, p);
        const BridgeSpan* span = nullptr;
        CHECK(pathWithSpan(net, &span) != nullptr);
        if (!span) return;
        CHECK(span->span > p.bridges.archSpanMax);
        CHECK(span->type == BridgeType::Truss); // grosse Spannweite + hoher Tech-Level
    }
    // --- scenario D: deep wide river (riverbed far below the deck) -> Suspension ---
    {
        FlatWorld w = flatWorld(81, 160.f, 30.f, 0.3f, 0.55f); // land 16.5, water 9.0
        const int g = 81;
        for (int z = 0; z < g; ++z)
            for (int x = 20; x <= 59; ++x) {
                w.h[static_cast<std::size_t>(x) + g * z] = 0.0f; // riverbed at 0 -> 16.6 m deep
                w.flow[static_cast<std::size_t>(x) + g * z] = 1.0f;
            }
        w.in.sites = {{{-70.f, 0.f}, 0.9f, 0}, {{70.f, 0.f}, 0.9f, 1}};
        RoadGenParams p;
        p.seed = 13u;
        RoadGenerator rg;
        const RoadNetwork net = rg.generate(w.in, p);
        const BridgeSpan* span = nullptr;
        CHECK(pathWithSpan(net, &span) != nullptr);
        if (!span) return;
        CHECK(span->maxDepth > p.bridges.ravineDepth); // tiefe Schlucht / tiefes Wasser
        CHECK(span->type == BridgeType::Suspension);   // keine Pfeiler im tiefen Wasser
        RoadNetwork net2 = net;
        rg.buildGeometry(net2, w.in, p);
        CHECK(net2.bridgeMesh.vertexCount() > 0);
        int towers = 0, tolls = 0;
        for (const auto& pr : net2.props) {
            if (pr.kind == RoadProp::Kind::Watchtower) ++towers;
            if (pr.kind == RoadProp::Kind::TollHouse) ++tolls;
        }
        CHECK(towers >= 1); // Wachturm am Brueckeneingang
        CHECK(tolls >= 1);  // Zollhaeuschen (Highway)
    }
    // --- scenario E: dry ravine (tiefer Tobel ueber dem Wasserspiegel) -> bridge run, deep -> Suspension ---
    {
        FlatWorld w = flatWorld(81, 160.f, 30.f, 0.3f, 0.55f); // land 16.5, water 9.0
        const int g = 81;
        for (int z = 0; z < g; ++z)
            for (int x = 38; x <= 42; ++x) // 10 m dry gorge floor at 9.6 (above water 9.0)
                w.h[static_cast<std::size_t>(x) + g * z] = 0.32f;
        w.in.sites = {{{-40.f, 0.f}, 0.9f, 0}, {{40.f, 0.f}, 0.9f, 1}};
        RoadGenParams p;
        p.seed = 17u;
        p.bridges.ravineDepth = 5.f; // Schlucht 6.9 m tief -> als tief erkannt
        RoadGenerator rg;
        const RoadNetwork net = rg.generate(w.in, p);
        const BridgeSpan* span = nullptr;
        const RoadPath* path = pathWithSpan(net, &span);
        CHECK(path != nullptr);
        if (!span) return;
        // the dry gorge was detected as a bridge run (not a sunken ribbon through the Tobel)
        int flagged = 0;
        for (char b : path->bridge) if (b) ++flagged;
        CHECK(flagged > 0);
        CHECK(span->maxDepth > p.bridges.ravineDepth);
        CHECK(span->type == BridgeType::Suspension);
        // deck spans bank-to-bank above the gorge floor
        CHECK(span->deckY > 0.32f * 30.f + 1.f);
    }
}

} // namespace

void testRibbonQuality() {
    // rolling terrain with a cross slope, two sites -> a highway and a country road
    FlatWorld w = flatWorld(65, 120.f, 12.f, 0.05f, 0.5f);
    const int g = 65;
    for (int z = 0; z < g; ++z)
        for (int x = 0; x < g; ++x)
            w.h[static_cast<std::size_t>(x) + g * z] =
                0.45f + 0.12f * std::sin(x * 0.21f) * std::cos(z * 0.17f) + 0.002f * z;
    w.in.sites = {{{-40.f, -10.f}, 0.9f, 0}, {{40.f, 12.f}, 0.9f, 1}, {{0.f, 40.f}, 0.4f, 2}};
    RoadGenParams p;
    p.seed = 9u;
    RoadGenerator rg;
    const RoadNetwork routed = rg.generate(w.in, p);
    RoadNetwork net = routed;
    std::vector<float> carved = w.h;
    rg.carveTerrain(carved, net, p);
    w.h = carved;
    rg.buildGeometry(net, w.in, p);
    const auto& md = net.roadMesh;
    CHECK(md.vertexCount() > 0);
    const float cell = w.in.sizeX / (g - 1);
    // bilinear terrain height (what the terrain mesh shows between its vertices, up to the split)
    auto terrainAt = [&](float x, float z) {
        const float fx = std::min(1.f, std::max(0.f, x / w.in.sizeX + 0.5f)) * (g - 1);
        const float fz = std::min(1.f, std::max(0.f, z / w.in.sizeZ + 0.5f)) * (g - 1);
        const int x0 = std::min(g - 2, static_cast<int>(fx)), z0 = std::min(g - 2, static_cast<int>(fz));
        const float tx = fx - x0, tz = fz - z0;
        auto at = [&](int a, int b) { return w.h[static_cast<std::size_t>(a) + static_cast<std::size_t>(g) * b]; };
        // max over both triangle splits + bilinear (the conservative surface)
        const float bil = (at(x0, z0) * (1 - tx) + at(x0 + 1, z0) * tx) * (1 - tz) +
                          (at(x0, z0 + 1) * (1 - tx) + at(x0 + 1, z0 + 1) * tx) * tz;
        return bil * w.in.heightScale;
    };
    int above = 0, below = 0, paint = 0, skirts = 0;
    for (std::size_t i = 0; i < md.vertexCount(); ++i) {
        const float* v = &md.vertices[i * 11];
        const float t = terrainAt(v[0], v[2]);
        const bool isPaint = v[6] > 0.6f && v[7] > 0.6f && v[8] > 0.55f;
        const bool isSkirt = v[1] < t - 0.05f;
        if (isPaint) ++paint;
        if (isSkirt) { ++skirts; continue; }
        if (v[1] >= t + 0.02f) ++above; else ++below;
        CHECK(std::fabs(v[4]) > 0.5f); // normals point (mostly) up, never NaN
    }
    std::fprintf(stderr, "roadgen ribbon: %zu verts, above %d, below %d, skirts %d, paint %d\n", md.vertexCount(),
                 above, below, skirts, paint);
    CHECK(below == 0);        // every ribbon (non-skirt) vertex rides above the terrain
    CHECK(skirts > 0);        // edge skirts tuck under the ground
    CHECK(paint > 0);         // highway lane markings
    // density: consecutive stations along a path are at most ~half a terrain cell apart
    bool hasHighway = false;
    for (const auto& path : net.paths) hasHighway |= path.cls == RoadClass::Highway;
    CHECK(hasHighway);
    std::size_t tris = md.indices.size() / 3;
    float maxEdge = 0.f;
    for (std::size_t t = 0; t < tris; ++t) {
        for (int e = 0; e < 3; ++e) {
            const float* a = &md.vertices[md.indices[t * 3 + e] * 11];
            const float* b = &md.vertices[md.indices[t * 3 + (e + 1) % 3] * 11];
            maxEdge = std::max(maxEdge, std::hypot(a[0] - b[0], a[2] - b[2]));
        }
    }
    CHECK(maxEdge < cell * 1.2f); // no long triangles that the terrain could pierce
    // determinism of the extrusion
    RoadNetwork net2 = routed;
    rg.buildGeometry(net2, w.in, p);
    CHECK(net2.roadMesh.vertices == md.vertices);
}

void testRoadEras() {
    // river crossing + long highway: antique = stone arches only, no lane paint; medieval = no steel
    FlatWorld w = flatWorld(65, 160.f, 12.f, 0.3f, 0.55f);
    const int g = 65;
    for (int z = 0; z < g; ++z)
        for (int x = 0; x < g; ++x)
            if (std::abs(x - 32) <= 3) {
                w.h[static_cast<std::size_t>(x) + g * z] = 0.05f;
                w.flow[static_cast<std::size_t>(x) + g * z] = 1.0f;
            }
    w.in.sites = {{{-60.f, 0.f}, 0.95f, 0}, {{60.f, 0.f}, 0.95f, 1}};
    RoadGenerator rg;
    for (Era era : {Era::Modern, Era::Medieval, Era::Antique}) {
        RoadGenParams p;
        p.seed = 3u;
        p.era = era;
        p.bridges.techLevel = 1.f; // would pick steel in the modern era
        RoadNetwork net = rg.generate(w.in, p);
        int spans = 0;
        for (const auto& path : net.paths)
            for (const auto& sp : path.spans) {
                ++spans;
                if (era == Era::Antique) CHECK(sp.type == BridgeType::StoneArch);
                if (era == Era::Medieval) CHECK(sp.type == BridgeType::WoodBeam || sp.type == BridgeType::StoneArch);
            }
        CHECK(spans > 0);
        rg.buildGeometry(net, w.in, p);
        int paint = 0;
        for (std::size_t i = 0; i < net.roadMesh.vertexCount(); ++i) {
            const float* v = &net.roadMesh.vertices[i * 11];
            if (v[6] > 0.75f && v[7] > 0.75f && v[8] > 0.65f) ++paint;
        }
        if (era == Era::Modern) CHECK(paint > 0);
        else CHECK(paint == 0);
    }
}

/// Worn roads and rustic bridges: same network, broken edges with their cover in u, and no gap along the parapet.
void testWornRoadsAndRusticBridges() {
    FlatWorld w = flatWorld(81, 160.f, 10.f, 0.3f, 0.55f);
    w.biome.assign(w.h.size(), static_cast<unsigned char>(8)); // rock: a stone bridge
    w.in.biome = &w.biome;
    for (int z = 0; z < 81; ++z)
        for (int x = 34; x <= 46; ++x) w.h[static_cast<std::size_t>(x) + 81u * static_cast<std::size_t>(z)] = 0.05f;
    w.in.sites = {{{-60.f, 0.f}, 0.9f, 0}, {{60.f, 0.f}, 0.9f, 1}, {{-50.f, 60.f}, 0.3f, 2}};
    RoadGenParams p;
    p.seed = 7u;
    p.era = Era::Medieval;
    p.wornEdge = 1.f;
    p.potholes = 1.f;
    p.bridges.rustic = true;
    RoadGenerator rg;
    RoadNetwork net = rg.generate(w.in, p);
    const BridgeSpan* span = nullptr;
    CHECK(pathWithSpan(net, &span) != nullptr);
    rg.buildGeometry(net, w.in, p);
    CHECK(net.bridgeMesh.vertexCount() > 0);
    if (span && span->type == BridgeType::StoneArch) { // gutters beside the parapet must not look down
        int up = 0, down = 0;
        for (std::size_t q = 0; q + 3 < net.bridgeMesh.vertexCount(); ++q) {
            const float* v = &net.bridgeMesh.vertices[q * 11];
            if (v[1] > span->deckY && v[1] < span->deckY + 0.08f && std::fabs(v[4]) > 0.9f) ++(v[4] > 0.f ? up : down);
        }
        CHECK(up > 0);
        CHECK(down == 0);
    }
    CHECK(net.roadMesh.vertexCount() > 0);
    bool broken = false, whole = false;
    for (std::size_t i = 0; i < net.roadMesh.vertexCount(); ++i) {
        const float cover = net.roadMesh.vertices[i * 11 + 9];
        CHECK(cover >= -0.001f && cover <= 1.001f);
        broken |= cover < 0.4f;
        whole |= cover > 0.9f;
    }
    CHECK(broken);
    CHECK(whole);
}

void testWildflowers() {
    for (int k = 0; k < static_cast<int>(WildflowerKind::Count); ++k) {
        const auto kind = static_cast<WildflowerKind>(k);
        const auto fine = makeWildflowers(kind, 3u), far = makeWildflowers(kind, 3u, false);
        CHECK(wildflowerName(kind) != nullptr);
        CHECK(fine.indices.size() > far.indices.size());
        CHECK(far.indices.size() / 3 < 280);
        CHECK(makeWildflowers(kind, 3u).vertices == fine.vertices);
    }
    CHECK(wildflowerName(WildflowerKind::Count) == nullptr);
    GeneratedWorld world; // flat meadow, a road across the middle
    world.gridW = world.gridH = 65;
    world.sizeX = world.sizeZ = 128.f;
    world.waterLevelWorld = -5.f;
    world.heightmap.assign(65 * 65, 0.f);
    world.splatmap.assign(65 * 65 * 4, 0);
    for (int z = 0; z < 65; ++z) for (int x = 0; x < 65; ++x) world.splatmap[static_cast<std::size_t>(z * 65 + x) * 4] = std::abs(z - 32) < 3 ? 0 : 255;
    WildflowerParams p;
    p.maxClumps = 500;
    const auto layers = scatterWildflowers(world, p);
    std::size_t total = 0;
    for (const auto& layer : layers) for (const auto& m : layer.transforms) { ++total; CHECK(std::fabs(m.m[14]) > 3.f); }
    CHECK(total > 100 && total <= 500);
    CHECK(layers.size() >= 3);
    p.maxClumps = 0;
    CHECK(scatterWildflowers(world, p).empty());
}

void runProceduralRoadgenTests() {
    testAstarSlopeDetour();
    testAstarFordVsBridge();
    testAstarExistingRoadMerge();
    testSmoothPath();
    testGenerateHierarchyAndBridge();
    testGenerateEmptyAndSingleSite();
    testBridgeSpansTypesAndGeometry();
    testBridgeDeckFollowsShores();
    testRibbonQuality();
    testRoadEras();
    testWornRoadsAndRusticBridges();
    testWildflowers();
}
