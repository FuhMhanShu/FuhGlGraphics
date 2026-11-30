// Unit tests for the world-era landmarks (label "unit"): church / temple / city wall geometry
// and their integration into Mode::City / Mode::World cities. No GL.

#include "test_framework.hpp"

#include <fuhglgraphics/procedural/landmarks.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>

#include <cmath>

namespace {

using namespace fuhglgraphics::procedural;

float maxY(const fuhgl::render::MeshData& md) {
    float m = -1e9f;
    for (std::size_t i = 0; i < md.vertexCount(); ++i) m = std::max(m, md.vertices[i * 11 + 1]);
    return m;
}

bool valid(const fuhgl::render::MeshData& md) {
    if (md.indices.size() % 3 != 0) return false;
    for (std::uint32_t i : md.indices)
        if (i >= md.vertexCount()) return false;
    for (float v : md.vertices)
        if (!std::isfinite(v)) return false;
    return true;
}

void testChurchAndTemple() {
    const LandmarkMesh church = makeChurch(12.f, 3u);
    CHECK(valid(church.walls) && valid(church.roof) && valid(church.details));
    CHECK(church.walls.vertexCount() > 0 && church.roof.vertexCount() > 0);
    // the spire is the highest point: well above the nave roof
    CHECK(church.height > 12.f);
    CHECK(std::fabs(maxY(church.details) - church.height) < 0.5f); // the cross tops the spire
    const LandmarkMesh temple = makeTemple(12.f, 3u);
    CHECK(valid(temple.walls) && valid(temple.roof) && valid(temple.details));
    // low pediment: much lower than the church, columns in the details part
    CHECK(temple.height < church.height * 0.7f);
    CHECK(temple.details.vertexCount() > 26 * 26); // >= 26 columns x 13 rings x 2
    // deterministic, era dispatch
    CHECK(makeChurch(12.f, 3u).walls.vertices == church.walls.vertices);
    CHECK(makeEraLandmark(Era::Modern, 12.f, 1u).walls.vertexCount() == 0);
    CHECK(makeEraLandmark(Era::Antique, 12.f, 3u).roof.vertices == temple.roof.vertices);
    fuhgl::render::MeshData cyl;
    appendCylinder(cyl, 0.f, 0.f, 0.f, 2.f, 0.5f, 12, {1.f, 1.f, 1.f});
    CHECK(cyl.vertexCount() == 26 && cyl.indices.size() == 72 && valid(cyl));
}

void testCityWall() {
    const int grid = 8;
    const float cell = 9.f, half = grid * cell * 0.5f;
    // one gate on the +x side (x = grid-1, z = 3)
    const std::vector<int> gates = {(grid - 1) + grid * 3};
    const auto med = makeCityWall(Era::Medieval, half, grid, cell, gates, 1u);
    const auto ant = makeCityWall(Era::Antique, half, grid, cell, gates, 1u);
    CHECK(makeCityWall(Era::Modern, half, grid, cell, gates, 1u).vertexCount() == 0);
    CHECK(valid(med) && valid(ant) && med.vertexCount() > 0 && ant.vertexCount() > 0);
    CHECK(med.vertexCount() > ant.vertexCount()); // merlons on wall + towers
    // the gate opening is free: no wall geometry low in the gap on the +x wall line
    const float gz = (3 - (grid - 1) * 0.5f) * cell;
    int inGap = 0, onLine = 0;
    for (std::size_t i = 0; i < med.vertexCount(); ++i) {
        const float x = med.vertices[i * 11], y = med.vertices[i * 11 + 1], z = med.vertices[i * 11 + 2];
        if (std::fabs(x - (half + 0.9f)) > 1.5f || y > 3.f) continue;
        ++onLine;
        if (std::fabs(z - gz) < cell * 0.2f) ++inGap;
    }
    CHECK(onLine > 0);
    CHECK(inGap == 0);
    // the wall surrounds the plate: geometry on all four sides
    int sides[4] = {0, 0, 0, 0};
    for (std::size_t i = 0; i < med.vertexCount(); ++i) {
        const float x = med.vertices[i * 11], z = med.vertices[i * 11 + 2];
        if (x > half) ++sides[0];
        if (x < -half) ++sides[1];
        if (z > half) ++sides[2];
        if (z < -half) ++sides[3];
    }
    for (int sdx = 0; sdx < 4; ++sdx) CHECK(sides[sdx] > 0);
}

void testEraCities() {
    WorldGenParams p;
    p.mode = WorldGenParams::Mode::City;
    p.seed = 777u;
    p.cityGrid = 8;
    p.cellSize = 9.f;
    const GeneratedWorld modern = generateWorld(p);
    // modern: civic buildings (school, shopping hall, church) but no city wall
    CHECK(modern.landmarks.size() >= 2);
    CHECK(modern.cityWalls.vertexCount() == 0);
    WorldGenParams pOff = p;
    pOff.civicBuildings = false;
    CHECK(generateWorld(pOff).landmarks.empty());
    for (Era era : {Era::Medieval, Era::Antique}) {
        WorldGenParams pe = p;
        pe.era = era;
        const GeneratedWorld w = generateWorld(pe);
        const auto kinds = eraCivicBuildings(era);
        CHECK(w.landmarks.size() >= 2 && w.landmarks.size() <= kinds.size());
        CHECK(w.cityWalls.vertexCount() > 0);
        if (!w.landmarks.empty()) {
            // the main building stands near the centre; every civic lot is free of houses
            // (PlacedMesh::roofType carries the CivicKind; the main kind is listed first)
            const PlacedMesh* mainB = nullptr;
            for (const auto& l : w.landmarks)
                if (l.roofType == static_cast<int>(kinds.front())) mainB = &l;
            CHECK(mainB != nullptr);
            if (mainB) CHECK(std::hypot(mainB->position.x, mainB->position.z) < p.cellSize * 2.5f);
            for (const auto& l : w.landmarks)
                for (const auto& b : w.buildings)
                    CHECK(std::hypot(b.position.x - l.position.x, b.position.z - l.position.z) > p.cellSize * 0.5f);
        }
        CHECK(worldHash(generateWorld(pe)).quantized == worldHash(w).quantized);
    }
}

} // namespace

void testCivicBuildings() {
    for (Era era : {Era::Modern, Era::Medieval, Era::Antique})
        for (CivicKind k : {CivicKind::Church, CivicKind::Temple, CivicKind::Manor, CivicKind::MarketHall, CivicKind::School,
                            CivicKind::Castle}) {
            const LandmarkMesh lm = makeCivicBuilding(k, era, 12.f, 5u);
            CHECK(valid(lm.walls) && valid(lm.roof) && valid(lm.details));
            CHECK(lm.walls.vertexCount() + lm.roof.vertexCount() > 0);
            CHECK(lm.height > 3.f);
            CHECK(civicKindName(k)[0] != '?');
        }
    // the castle's keep towers over its walls; the palace (modern) is a wide low building
    CHECK(makeCastle(Era::Medieval, 30.f, 1u).height > 18.f);
    CHECK(makeCastle(Era::Modern, 30.f, 1u).height < 18.f);
    // ornaments: the temple has fluted columns, triglyphs, dentils -> far more detail vertices
    CHECK(makeTemple(12.f, 1u).details.vertexCount() > 4000);
}

void runProceduralLandmarkTests() {
    testCivicBuildings();
    testChurchAndTemple();
    testCityWall();
    testEraCities();
}
