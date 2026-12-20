// Unit tests for the world-era landmarks (label "unit"): church / temple / city wall geometry
// and their integration into Mode::City / Mode::World cities. No GL.

#include "test_framework.hpp"

#include <fuhglgraphics/procedural/landmarks.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <queue>
#include <vector>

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


// --- walkability: can a person walk from outside to the middle of the interior at head height? ---
// A 2D grid (0.25 m) over the building; a cell is blocked when a triangle of walls / roof / details
// reaches into the head slab [floor + 0.9, floor + 1.8] there (triangle bounding boxes: all
// landmark parts are axis-aligned boxes, columns and cones, so this is only slightly conservative).
bool reachableInside(const LandmarkMesh& lm) {
    if (lm.interior.vertexCount() == 0) return false;
    // floor level = top of the lowest floor slab
    float floorY = 1e9f;
    for (std::size_t i = 0; i < lm.interior.vertexCount(); ++i) {
        const float y = lm.interior.vertices[i * 11 + 1];
        // slab tops: the lowest `top` among slabs = the lowest vertex plus the slab height (0.08)
        floorY = std::min(floorY, y);
    }
    floorY += 0.08f;
    const float lo = floorY + 0.9f, hi = floorY + 1.8f;
    float bx0 = 1e9f, bx1 = -1e9f, bz0 = 1e9f, bz1 = -1e9f;
    const fuhgl::render::MeshData* parts[3] = {&lm.walls, &lm.roof, &lm.details};
    for (const auto* md : parts)
        for (std::size_t i = 0; i < md->vertexCount(); ++i) {
            const float* v = &md->vertices[i * 11];
            bx0 = std::min(bx0, v[0]); bx1 = std::max(bx1, v[0]); bz0 = std::min(bz0, v[2]); bz1 = std::max(bz1, v[2]);
        }
    const float cs = 0.25f, pad = 3.f;
    bx0 -= pad; bx1 += pad; bz0 -= pad; bz1 += pad;
    const int nx = static_cast<int>((bx1 - bx0) / cs) + 1, nz = static_cast<int>((bz1 - bz0) / cs) + 1;
    std::vector<char> blocked(static_cast<std::size_t>(nx) * nz, 0);
    for (const auto* md : parts)
        for (std::size_t t = 0; t + 2 < md->indices.size(); t += 3) {
            float tx0 = 1e9f, tx1 = -1e9f, tz0 = 1e9f, tz1 = -1e9f, ty0 = 1e9f, ty1 = -1e9f;
            for (int k = 0; k < 3; ++k) {
                const float* v = &md->vertices[md->indices[t + k] * 11];
                tx0 = std::min(tx0, v[0]); tx1 = std::max(tx1, v[0]); tz0 = std::min(tz0, v[2]); tz1 = std::max(tz1, v[2]);
                ty0 = std::min(ty0, v[1]); ty1 = std::max(ty1, v[1]);
            }
            if (ty1 < lo || ty0 > hi) continue;
            const int ix0 = std::max(0, static_cast<int>((tx0 - bx0) / cs)), ix1 = std::min(nx - 1, static_cast<int>((tx1 - bx0) / cs));
            const int iz0 = std::max(0, static_cast<int>((tz0 - bz0) / cs)), iz1 = std::min(nz - 1, static_cast<int>((tz1 - bz0) / cs));
            for (int iz = iz0; iz <= iz1; ++iz)
                for (int ix = ix0; ix <= ix1; ++ix) blocked[static_cast<std::size_t>(iz) * nx + ix] = 1;
        }
    // the person is 0.5 m wide: grow the blocked cells by one cell (0.25 m) on each side
    std::vector<char> grown = blocked;
    for (int iz = 0; iz < nz; ++iz)
        for (int ix = 0; ix < nx; ++ix)
            if (blocked[static_cast<std::size_t>(iz) * nx + ix])
                for (int dz = -1; dz <= 1; ++dz)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int jx = ix + dx, jz = iz + dz;
                        if (jx >= 0 && jz >= 0 && jx < nx && jz < nz) grown[static_cast<std::size_t>(jz) * nx + jx] = 1;
                    }
    // flood fill from outside; every floor slab (= room) must be reached at its middle
    std::vector<char> seen(grown.size(), 0);
    std::queue<std::pair<int, int>> q;
    q.push({0, 0});
    seen[0] = 1;
    while (!q.empty()) {
        const auto [cx, cz] = q.front();
        q.pop();
        const int dxs[4] = {1, -1, 0, 0}, dzs[4] = {0, 0, 1, -1};
        for (int k = 0; k < 4; ++k) {
            const int jx = cx + dxs[k], jz = cz + dzs[k];
            if (jx < 0 || jz < 0 || jx >= nx || jz >= nz) continue;
            const std::size_t id = static_cast<std::size_t>(jz) * nx + jx;
            if (seen[id] || grown[id]) continue;
            seen[id] = 1;
            q.push({jx, jz});
        }
    }
    const std::size_t boxes = lm.interior.indices.size() / 36; // each floor slab is one box
    if (boxes == 0) return false;
    const std::size_t per = lm.interior.vertexCount() / boxes;
    for (std::size_t b = 0; b < boxes; ++b) {
        float sx0 = 1e9f, sx1 = -1e9f, sz0 = 1e9f, sz1 = -1e9f;
        for (std::size_t i = b * per; i < (b + 1) * per; ++i) {
            const float* v = &lm.interior.vertices[i * 11];
            sx0 = std::min(sx0, v[0]); sx1 = std::max(sx1, v[0]); sz0 = std::min(sz0, v[2]); sz1 = std::max(sz1, v[2]);
        }
        const int tx = static_cast<int>((0.5f * (sx0 + sx1) - bx0) / cs), tz = static_cast<int>((0.5f * (sz0 + sz1) - bz0) / cs);
        if (!seen[static_cast<std::size_t>(tz) * nx + tx]) return false;
    }
    return true;
}

void testLandmarksWalkable() {
    for (Era era : {Era::Modern, Era::Medieval, Era::Antique})
        for (CivicKind k : {CivicKind::Church, CivicKind::Temple, CivicKind::Manor, CivicKind::MarketHall, CivicKind::School,
                            CivicKind::Castle})
            for (float lot : {12.f, 18.f}) {
                const LandmarkMesh lm = makeCivicBuilding(k, era, lot, 5u);
                CHECK(valid(lm.interior));
                // the medieval market hall is an open arcade (nothing to hollow out): it has no floor slab
                if (k == CivicKind::MarketHall && era == Era::Medieval) continue;
                const bool ok = reachableInside(lm);
                if (!ok) std::fprintf(stderr, "not walkable: %s era %d lot %.0f\n", civicKindName(k), static_cast<int>(era), lot);
                CHECK(ok);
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
    testLandmarksWalkable();
    testChurchAndTemple();
    testCityWall();
    testEraCities();
}
