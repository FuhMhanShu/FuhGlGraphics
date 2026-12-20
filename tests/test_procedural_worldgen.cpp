// Unit tests for the world generator helper (label "unit"): generateWorld() in both modes —
// landscape (heightmap size/range, heightAt bilinear sampling + clamping, lake basin, tree
// placement rules) and city (WFC layout validity incl. border tag, block->building mapping,
// road slabs, district plates, street-facing houses, city gates), the composed Mode::World
// (settlement hierarchy, leveled city plate, house pads, one road network) — plus determinism
// per seed and mode dispatch.

#include "test_framework.hpp"

#include <fuhglgraphics/procedural/noise.hpp>
#include <fuhglgraphics/procedural/terrain_palette.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>

#include <cmath>
#include <thread>

#include <algorithm>
#include <set>
#include <string>

namespace {

using namespace fuhglgraphics::procedural;

WorldGenParams landscapeParams() {
    WorldGenParams p;
    p.mode = WorldGenParams::Mode::Landscape;
    p.seed = 42u;
    p.worldSize = 120.f;
    p.terrainGrid = 65;
    p.terrainHeight = 12.f;
    p.waterLevel = 0.35f;
    p.treeCount = 40;
    p.bushCount = 25;
    p.treeMinDist = 5.f;
    return p;
}

WorldGenParams cityParams() {
    WorldGenParams p;
    p.mode = WorldGenParams::Mode::City;
    p.seed = 777u;
    p.cityGrid = 10;
    p.cellSize = 8.f;
    p.buildingHeight = 6.f;
    p.blocksPerDistrict = 24;
    p.parkBushesPerPlaza = 3;
    return p;
}

void testLandscapeHeightmap() {
    const WorldGenParams p = landscapeParams();
    const GeneratedWorld w = generateWorld(p);
    CHECK(w.mode == WorldGenParams::Mode::Landscape);
    CHECK(w.seed == p.seed);
    CHECK(w.gridW == p.terrainGrid && w.gridH == p.terrainGrid);
    CHECK(w.heightmap.size() == static_cast<std::size_t>(p.terrainGrid) * p.terrainGrid);
    CHECK(w.sizeX == p.worldSize && w.heightScale == p.terrainHeight);
    CHECK(w.waterLevelWorld > 0.f);
    for (const float h : w.heightmap) {
        CHECK(h >= 0.f && h <= 1.f);
    }
    // island falloff: the border ring lands on the shore (slightly above the water level
    // when a lake is carved, near zero otherwise); erosion may deposit a little sediment there
    const int g = w.gridW;
    const float borderMax = p.waterLevel > 0.f ? p.waterLevel * 1.05f + 0.15f : 0.2f;
    for (int i = 0; i < g; ++i) {
        CHECK(w.heightmap[i] <= borderMax);
        CHECK(w.heightmap[i + g * (g - 1)] <= borderMax);
        CHECK(w.heightmap[g * i] <= borderMax);
        CHECK(w.heightmap[g * i + g - 1] <= borderMax);
    }
    // lake basin: with waterLevel > 0 some samples end below the water level
    float minH = 1.f;
    for (const float h : w.heightmap) minH = std::min(minH, h);
    CHECK(minH < p.waterLevel);
    // splatmap + flowmap exist and are in range
    CHECK(w.splatmap.size() == static_cast<std::size_t>(g) * g * 4);
    CHECK(w.flowmap.size() == static_cast<std::size_t>(g) * g);
    int snowPixels = 0, rockPixels = 0;
    for (std::size_t i = 0; i < w.splatmap.size(); i += 4) {
        if (w.splatmap[i + 3] > 200) ++snowPixels; // A = snow
        if (w.splatmap[i + 1] > 150) ++rockPixels; // G = rock
    }
    CHECK(snowPixels > 0);  // high peaks are snow-covered
    CHECK(rockPixels > 0);  // steep slopes are rock
}

void testHeightAt() {
    WorldGenParams p = landscapeParams();
    p.waterLevel = 0.f;
    const GeneratedWorld w = generateWorld(p);
    // grid-node sample: heightAt at the exact node position equals sample * heightScale
    const float x = -w.sizeX * 0.5f + 10.f * (w.sizeX / (w.gridW - 1)); // node x=10
    const float z = -w.sizeZ * 0.5f + 20.f * (w.sizeZ / (w.gridH - 1)); // node z=20
    const float expect = w.heightmap[10 + w.gridW * 20] * w.heightScale;
    CHECK_NEAR(w.heightAt(x, z), expect, 1e-3f);
    // clamping: far outside the rect clamps to the edge column/row, never NaN
    CHECK_NEAR(w.heightAt(-1e6f, 0.f), w.heightAt(-w.sizeX, 0.f), 1e-3f);
    CHECK_NEAR(w.heightAt(1e6f, 1e6f), w.heightAt(w.sizeX, w.sizeZ), 1e-3f);
    CHECK(std::isfinite(w.heightAt(0.f, 0.f)));
}

void testErosionAndScatter() {
    WorldGenParams p = landscapeParams();
    p.settlementCount = 0; // isolate the erosion + scatter mechanics from the road mask
    p.erosionDroplets = 1500;
    p.thermalPasses = 3;
    const GeneratedWorld w = generateWorld(p);
    // heightmap still valid after erosion
    for (const float h : w.heightmap) CHECK(h >= 0.f && h <= 1.f);
    // flow map was produced and normalized
    float maxFlow = 0.f;
    for (const float f : w.flowmap) maxFlow = std::max(maxFlow, f);
    CHECK(maxFlow > 0.f && maxFlow <= 1.f + 1e-6f);
    // poisson scatter: min distance respected among trees
    for (std::size_t i = 0; i < w.trees.size(); ++i)
        for (std::size_t j = i + 1; j < w.trees.size(); ++j) {
            const float dx = w.trees[i].position.x - w.trees[j].position.x;
            const float dz = w.trees[i].position.z - w.trees[j].position.z;
            CHECK(dx * dx + dz * dz >= p.treeMinDist * p.treeMinDist * 0.9f);
        }
    // rocks scattered and on the ground
    CHECK(!w.rocks.empty());
    for (const auto& r : w.rocks) {
        CHECK(r.mesh.vertexCount() > 0);
        CHECK_NEAR(r.position.y, w.heightAt(r.position.x, r.position.z) + 0.1f, 0.5f);
    }
    // determinism with erosion
    const GeneratedWorld w2 = generateWorld(p);
    CHECK(w2.heightmap == w.heightmap);
    CHECK(w2.splatmap == w.splatmap);
}

void testLandscapeTrees() {
    const WorldGenParams p = landscapeParams();
    const GeneratedWorld w = generateWorld(p);
    CHECK(!w.trees.empty());
    CHECK(w.trees.size() <= static_cast<std::size_t>(p.treeCount));
    CHECK(!w.bushes.empty());
    CHECK(w.bushes.size() <= static_cast<std::size_t>(p.bushCount));
    for (const auto& b : w.bushes) {
        CHECK(b.mesh.vertexCount() > 0);
        CHECK_NEAR(b.position.y, w.heightAt(b.position.x, b.position.z), 1e-2f);
        CHECK(b.position.y >= w.waterLevelWorld);
    }
    const float half = p.worldSize * 0.5f;
    for (const auto& t : w.trees) {
        CHECK(t.mesh.vertexCount() > 0);
        CHECK(t.mesh.indices.size() >= 3);
        CHECK(t.position.x >= -half && t.position.x <= half);
        CHECK(t.position.z >= -half && t.position.z <= half);
        // trees stand on the terrain and not in the lake
        CHECK_NEAR(t.position.y, w.heightAt(t.position.x, t.position.z), 1e-2f);
        CHECK(t.position.y >= w.waterLevelWorld);
        CHECK(t.scale > 0.f);
    }
    // min distance respected
    for (std::size_t i = 0; i < w.trees.size(); ++i)
        for (std::size_t j = i + 1; j < w.trees.size(); ++j) {
            const float dx = w.trees[i].position.x - w.trees[j].position.x;
            const float dz = w.trees[i].position.z - w.trees[j].position.z;
            CHECK(dx * dx + dz * dz >= p.treeMinDist * p.treeMinDist * 0.99f);
        }
}

void testCityLayout() {
    const WorldGenParams p = cityParams();
    const GeneratedWorld w = generateWorld(p);
    CHECK(w.mode == WorldGenParams::Mode::City);
    CHECK(w.cells.size() == static_cast<std::size_t>(p.cityGrid) * p.cityGrid);
    CHECK(w.cityW == p.cityGrid && w.cityCellSize == p.cellSize);
    CHECK(!w.tiles.empty());
    CHECK(w.cityGround.vertexCount() > 0);
    CHECK(w.roads.vertexCount() > 0);      // street slabs (textured app-side)
    CHECK(w.pavements.vertexCount() > 0);  // sidewalk + lot plates + lawn
    CHECK(w.districts.vertexCount() > 0); // blocksPerDistrict > 0

    // every solved cell references a valid tile; adjacent edge tags match (incl. border "s")
    int solved = 0, blocks = 0, streets = 0;
    const auto tag = [&](int x, int z, int dir) -> std::string {
        if (x < 0 || x >= w.cityW || z < 0 || z >= w.cityH) return "s";
        const WfcCell& c = w.cells[x + w.cityW * z];
        if (c.tile < 0) return "";
        return wfcRotatedTags(w.tiles[c.tile], c.rot)[dir];
    };
    for (int z = 0; z < w.cityH; ++z)
        for (int x = 0; x < w.cityW; ++x) {
            const WfcCell& c = w.cells[x + w.cityW * z];
            if (c.tile < 0) continue;
            ++solved;
            CHECK(c.tile >= 0 && c.tile < static_cast<int>(w.tiles.size()));
            CHECK(c.rot >= 0 && c.rot < 4);
            const std::string& n = w.tiles[c.tile].name;
            if (n == "block") ++blocks;
            else if (n != "plaza") ++streets;
            if (x + 1 < w.cityW) {
                const std::string e = tag(x, z, 0), ww = tag(x + 1, z, 2);
                if (!e.empty() && !ww.empty()) CHECK(e == ww);
            }
            if (z + 1 < w.cityH) {
                const std::string s = tag(x, z, 1), nn = tag(x, z + 1, 3);
                if (!s.empty() && !nn.empty()) CHECK(s == nn);
            }
        }
    CHECK(solved == p.cityGrid * p.cityGrid); // city tile set is always solvable
    CHECK(blocks > 0);
    CHECK(streets > 0);
    // border ring carries the border tag "s" on its outward edges
    for (int x = 0; x < w.cityW; ++x) {
        CHECK(tag(x, 0, 3) == "s" || tag(x, 0, 3).empty());
        CHECK(tag(x, w.cityH - 1, 1) == "s" || tag(x, w.cityH - 1, 1).empty());
    }
    for (int z = 0; z < w.cityH; ++z) {
        CHECK(tag(0, z, 2) == "s" || tag(0, z, 2).empty());
        CHECK(tag(w.cityW - 1, z, 0) == "s" || tag(w.cityW - 1, z, 0).empty());
    }
    // houses on non-park block cells; park cells (plaza tiles + converted interior blocks)
    // carry lawn + bushes instead
    int plazaTiles = 0;
    for (const auto& c : w.cells)
        if (c.tile >= 0 && w.tiles[c.tile].name == "plaza") ++plazaTiles;
    CHECK(w.parkCellCount >= plazaTiles);
    // every block cell is a house, a park or a civic building (school / hall / church ...)
    CHECK(w.buildings.size() + static_cast<std::size_t>(w.parkCellCount) + w.landmarks.size() ==
          static_cast<std::size_t>(blocks));
    std::set<int> roofTypes;
    int withGlass = 0, facades[6] = {0, 0, 0, 0, 0, 0};
    for (const auto& b : w.buildings) {
        CHECK(b.mesh.vertexCount() >= 24);      // walls box (highrise may add a setback box)
        CHECK(b.detailMesh.vertexCount() > 0);  // door/windows/chimney
        CHECK(b.detailMesh.indices.size() >= 3);
        CHECK(b.roofMesh.vertexCount() > 0);    // roof
        CHECK(b.roofType >= 0 && b.roofType <= 3); // RoofType cast (flat = arid climate)
        roofTypes.insert(b.roofType);
        CHECK(b.facade >= 0 && b.facade <= 5);  // FacadeMaterial cast (biome-driven: wood/adobe/concrete too)
        ++facades[b.facade];
        if (b.glassMesh.vertexCount() > 0) ++withGlass; // reflective window panes
        const float gx = (b.position.x / p.cellSize) + (p.cityGrid - 1) * 0.5f;
        const float gz = (b.position.z / p.cellSize) + (p.cityGrid - 1) * 0.5f;
        CHECK_NEAR(gx, std::round(gx), 1e-3f);
        CHECK_NEAR(gz, std::round(gz), 1e-3f);
    }
    // park greenery: bushes on every park cell
    CHECK(w.bushes.size() == static_cast<std::size_t>(w.parkCellCount) * p.parkBushesPerPlaza);
    CHECK(w.parkCellCount > 0); // parkFraction guarantees parks for interior blocks
    CHECK(!roofTypes.empty());
    CHECK(withGlass > 0); // at least some houses carry window glass
    CHECK(facades[0] + facades[1] + facades[2] + facades[3] + facades[4] + facades[5] ==
          static_cast<int>(w.buildings.size()));
}

// average wall height (max y of the walls mesh) of the generated houses
float avgWallHeight(WorldGenParams p) {
    const GeneratedWorld w = generateWorld(p);
    double sum = 0;
    for (const auto& b : w.buildings) {
        float maxY = 0.f;
        for (std::size_t i = 0; i < b.mesh.vertexCount(); ++i)
            maxY = std::max(maxY, b.mesh.vertices[i * 11 + 1]);
        sum += maxY;
    }
    return w.buildings.empty() ? 0.f : static_cast<float>(sum / w.buildings.size());
}

void testHouseStyles() {
    WorldGenParams base = cityParams();
    base.houseStyle = HouseStyle::Village;
    const float villageH = avgWallHeight(base);
    base.houseStyle = HouseStyle::Town;
    const float townH = avgWallHeight(base);
    base.houseStyle = HouseStyle::Highrise;
    const GeneratedWorld hr = generateWorld(base);
    const float highriseH = avgWallHeight(base);
    CHECK(villageH > 0.f && townH > 0.f && highriseH > 0.f);
    CHECK(villageH < townH);      // village houses are lower than town houses
    CHECK(highriseH > townH * 2); // highrise towers over town houses
    for (const auto& b : hr.buildings) { // highrise: flat roofs + window grid details
        CHECK(b.roofType == static_cast<int>(RoofType::Flat));
        CHECK(b.detailMesh.vertexCount() > 24);
    }
    base.houseStyle = HouseStyle::Town;
    const GeneratedWorld town = generateWorld(base);
    bool anyGable = false, anyShed = false;
    for (const auto& b : town.buildings) {
        if (b.roofType == 0) anyGable = true; // Satteldach
        if (b.roofType == 1) anyShed = true;  // Schleppdach
    }
    CHECK(anyGable);
    CHECK(anyShed); // both roof variants occur with seed 777
}

void testCityTilesSolvable() {
    // the city tile set alone (default params) always solves a 12x12 grid
    Wfc wfc(12, 12, "s");
    for (const auto& t : makeCityTiles()) wfc.addTile(t);
    const auto cells = wfc.solve(1u);
    for (const auto& c : cells) CHECK(c.tile >= 0);
}

void testDeterminismAndModes() {
    const GeneratedWorld a = generateWorld(landscapeParams());
    const GeneratedWorld b = generateWorld(landscapeParams());
    CHECK(a.heightmap == b.heightmap);
    CHECK(a.trees.size() == b.trees.size());
    for (std::size_t i = 0; i < a.trees.size(); ++i)
        CHECK(a.trees[i].position.x == b.trees[i].position.x &&
              a.trees[i].mesh.vertices == b.trees[i].mesh.vertices);

    const GeneratedWorld c1 = generateWorld(cityParams());
    const GeneratedWorld c2 = generateWorld(cityParams());
    CHECK(c1.cells.size() == c2.cells.size());
    for (std::size_t i = 0; i < c1.cells.size(); ++i)
        CHECK(c1.cells[i].tile == c2.cells[i].tile && c1.cells[i].rot == c2.cells[i].rot);
    CHECK(c1.buildings.size() == c2.buildings.size());

    // different seed -> different landscape
    WorldGenParams p = landscapeParams();
    p.seed = 43u;
    const GeneratedWorld other = generateWorld(p);
    CHECK(other.heightmap != a.heightmap);

    // districts off -> empty mesh
    WorldGenParams cp = cityParams();
    cp.blocksPerDistrict = 0;
    CHECK(generateWorld(cp).districts.vertexCount() == 0);
}

void testSpline1D() {
    Spline1D sp;
    sp.pts = {{0.f, 0.f}, {0.4f, 0.f}, {0.45f, 0.03f}, {0.7f, 0.38f}, {1.f, 1.f}};
    CHECK_NEAR(sp.eval(-1.f), 0.f, 1e-6f); // clamped left
    CHECK_NEAR(sp.eval(2.f), 1.f, 1e-6f);  // clamped right
    CHECK_NEAR(sp.eval(0.4f), 0.f, 1e-6f); // exact knot
    CHECK_NEAR(sp.eval(1.f), 1.f, 1e-6f);
    const float mid = sp.eval(0.575f);     // between the 0.45 and 0.7 knots
    CHECK(mid > 0.03f && mid < 0.38f);
    float prev = sp.eval(0.f);             // monotonic non-decreasing sweep
    for (int i = 1; i <= 100; ++i) {
        const float v = sp.eval(i / 100.f);
        CHECK(v >= prev - 1e-6f);
        prev = v;
    }
    Spline1D empty;
    CHECK_NEAR(empty.eval(0.5f), 0.5f, 1e-6f); // identity fallback
}

void testLandscapeClimateAndRivers() {
    WorldGenParams p = landscapeParams();
    p.settlementCount = 0; // isolate the river carving from the road bench carving
    p.erosionDroplets = 0; // isolate the river flow from the droplet flow
    const GeneratedWorld w = generateWorld(p);
    const std::size_t n = w.heightmap.size();
    // climate maps present, sized and in range; biome ids valid
    CHECK(w.temperature.size() == n && w.humidity.size() == n && w.biome.size() == n);
    CHECK(w.pondMask.size() == n);
    int ocean = 0, land = 0;
    for (float t : w.temperature) CHECK(t >= 0.f && t <= 1.f);
    for (float h : w.humidity) CHECK(h >= 0.f && h <= 1.f);
    for (std::size_t i = 0; i < n; ++i) {
        const unsigned char b = w.biome[i];
        CHECK(b <= static_cast<unsigned char>(Biome::Snow));
        if (b == static_cast<unsigned char>(Biome::Ocean)) ++ocean;
        if (w.heightmap[i] >= p.waterLevel) ++land;
    }
    CHECK(ocean > 0 && land > 0);
    // lapse rate: low cells are warmer on average than high cells
    double tLow = 0, tHigh = 0;
    int nLow = 0, nHigh = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (w.heightmap[i] < 0.4f) { tLow += w.temperature[i]; ++nLow; }
        if (w.heightmap[i] > 0.75f) { tHigh += w.temperature[i]; ++nHigh; }
    }
    CHECK(nLow > 0 && nHigh > 0);
    CHECK(tLow / nLow > tHigh / nHigh);
    // humidity: near-water cells are wetter on average than high inland cells
    double hWater = 0, hInland = 0;
    int nW = 0, nI = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (w.heightmap[i] < p.waterLevel + 0.03f) { hWater += w.humidity[i]; ++nW; }
        if (w.heightmap[i] > 0.6f) { hInland += w.humidity[i]; ++nI; }
    }
    CHECK(nW > 0 && nI > 0);
    CHECK(hWater / nW > hInland / nI);
    // rivers: strong flow channels exist and the carving removed material
    float maxFlow = 0.f;
    int strongFlow = 0;
    double sumH = 0;
    for (std::size_t i = 0; i < n; ++i) {
        maxFlow = std::max(maxFlow, w.flowmap[i]);
        if (w.flowmap[i] > 0.4f) ++strongFlow;
        sumH += w.heightmap[i];
    }
    CHECK(maxFlow > 0.9f);   // flow map is normalized
    CHECK(strongFlow > 20);  // river channels carved
    WorldGenParams pn = p;
    pn.riverCount = 0;
    const GeneratedWorld wn = generateWorld(pn);
    double sumN = 0;
    for (float h : wn.heightmap) sumN += h;
    CHECK(sumH < sumN); // carving lowers the total terrain volume
    // climateMaps off -> maps empty
    WorldGenParams pc = landscapeParams();
    pc.climateMaps = false;
    const GeneratedWorld wc = generateWorld(pc);
    CHECK(wc.temperature.empty() && wc.humidity.empty() && wc.biome.empty());
    CHECK(wc.pondMask.size() == wc.heightmap.size());
}

void testLandscapeTerracing() {
    WorldGenParams p = landscapeParams();
    p.terraceSteps = 10;
    p.terraceStrength = 1.f;
    p.erosionDroplets = 0; // keep the peaks high so the quantized zone is populated
    p.thermalPasses = 0;
    p.riverCount = 0;
    p.settlementCount = 0; // isolate the terracing from the road bench + house pad leveling
    const GeneratedWorld w = generateWorld(p);
    for (float h : w.heightmap) CHECK(h >= 0.f && h <= 1.f);
    // high terrain is quantized to the step grid (blend reaches 1 at h=0.85)
    int checked = 0;
    for (float h : w.heightmap)
        if (h > 0.84f) {
            const float frac = std::fabs(h * 10.f - std::round(h * 10.f));
            CHECK(frac < 0.05f);
            ++checked;
        }
    CHECK(checked > 0);
    // terracing changes the terrain vs off
    WorldGenParams p0 = p;
    p0.terraceSteps = 0;
    CHECK(generateWorld(p0).heightmap != w.heightmap);
}

void testCityRoads() {
    // default: plaza (path) tiles are dropped from the tile set, so paths can never
    // interrupt the road network; the solved road cells form one connected component
    WorldGenParams p = cityParams();
    const GeneratedWorld w = generateWorld(p);
    CHECK(w.roadSurface == p.roadSurface);
    CHECK(w.wetRoads == p.wetRoads);
    for (const auto& t : w.tiles) CHECK(t.name != "plaza");
    CHECK(wfcRoadsConnected(w.cells, w.tiles, w.cityW, w.cityH));

    // allowPathCuts=true keeps plaza tiles in the set and skips the connectivity repair, so
    // the raw solve (possibly fragmented roads) is accepted as-is
    WorldGenParams pc = cityParams();
    pc.allowPathCuts = true;
    const GeneratedWorld wc = generateWorld(pc);
    bool hasPlazaTile = false;
    for (const auto& t : wc.tiles)
        if (t.name == "plaza") hasPlazaTile = true;
    CHECK(hasPlazaTile);
    for (const auto& c : wc.cells) CHECK(c.tile >= 0);

    // synthetic connectivity checks: two streetH cells side by side share an "r" edge and are
    // connected; two streetV cells side by side touch via "s" edges and are not
    const std::vector<WfcTile> tiles = {
        {"streetH", 1.f, {"r", "s", "r", "s"}},
        {"streetV", 1.f, {"s", "r", "s", "r"}},
    };
    const std::vector<WfcCell> hh = {{0, 0}, {0, 0}};
    CHECK(wfcRoadsConnected(hh, tiles, 2, 1));
    const std::vector<WfcCell> vv = {{1, 0}, {1, 0}};
    CHECK(!wfcRoadsConnected(vv, tiles, 2, 1));

    // road damage: damage=1 adds a pothole quad on every street cell -> strictly more vertices
    WorldGenParams pd = cityParams();
    pd.roadDamage = 0.f;
    const GeneratedWorld w0 = generateWorld(pd);
    pd.roadDamage = 1.f;
    const GeneratedWorld w1 = generateWorld(pd);
    CHECK(w1.roads.vertexCount() > w0.roads.vertexCount());

    // irregular street edges change the slab geometry
    WorldGenParams pi = cityParams();
    pi.roadIrregularity = 0.f;
    const GeneratedWorld wi0 = generateWorld(pi);
    pi.roadIrregularity = 0.06f;
    const GeneratedWorld wi1 = generateWorld(pi);
    CHECK(wi0.roads.vertices != wi1.roads.vertices);

    // surface + wet flags are echoed and change the slab colors stored per vertex
    WorldGenParams ps = cityParams();
    ps.roadSurface = RoadSurface::Cobble;
    ps.wetRoads = true;
    const GeneratedWorld ws = generateWorld(ps);
    CHECK(ws.roadSurface == RoadSurface::Cobble && ws.wetRoads);
    const GeneratedWorld wa = generateWorld(cityParams()); // asphalt, dry
    CHECK(ws.roads.vertices != wa.roads.vertices);

    // roadSurfaceStyle: uv scale per surface, wet darkens the slab color
    fuhgl::math::Vec3 cA, cW;
    float uvA = 0.f, uvW = 0.f;
    roadSurfaceStyle(RoadSurface::Asphalt, false, cA, uvA);
    roadSurfaceStyle(RoadSurface::Asphalt, true, cW, uvW);
    CHECK_NEAR(uvA, uvW, 1e-6f);
    CHECK(cW.x < cA.x && cW.y < cA.y && cW.z < cA.z);
    fuhgl::math::Vec3 cc, cp, cd;
    float uvC = 0.f, uvP = 0.f, uvD = 0.f;
    roadSurfaceStyle(RoadSurface::Cobble, false, cc, uvC);
    roadSurfaceStyle(RoadSurface::Paving, false, cp, uvP);
    roadSurfaceStyle(RoadSurface::Dirt, false, cd, uvD);
    CHECK(uvA > 0.f && uvC > 0.f && uvP > 0.f && uvD > 0.f);
    CHECK(uvC != uvA && uvP != uvA && uvD != uvA);
}

// bilinear sample of a gridW*gridH float map (same layout as the worldgen maps)
float sampleMap(const std::vector<float>& map, int g, float size, float x, float z) {
    if (map.empty()) return 0.f;
    const float u = std::min(1.f, std::max(0.f, x / size + 0.5f)) * (g - 1);
    const float v = std::min(1.f, std::max(0.f, z / size + 0.5f)) * (g - 1);
    const int x0 = static_cast<int>(u), z0 = static_cast<int>(v);
    const int x1 = std::min(g - 1, x0 + 1), z1 = std::min(g - 1, z0 + 1);
    const float tx = u - x0, tz = v - z0;
    const auto at = [&](int xx, int zz) { return map[static_cast<std::size_t>(xx) + g * zz]; };
    return (at(x0, z0) * (1.f - tx) + at(x1, z0) * tx) * (1.f - tz) +
           (at(x0, z1) * (1.f - tx) + at(x1, z1) * tx) * tz;
}

void testLandscapeSettlementsAndRoads() {
    // default landscape params: settlements + G38 road network are part of the world
    const WorldGenParams p = landscapeParams();
    const GeneratedWorld w = generateWorld(p);
    const int g = w.gridW;
    CHECK(!w.settlements.empty());
    CHECK(w.settlements.size() <= static_cast<std::size_t>(p.settlementCount));
    CHECK(!w.buildings.empty()); // hamlet houses
    CHECK(w.roads.vertexCount() > 0);   // landscape road ribbons (G38 extruded profiles)
    CHECK(w.roads.indices.size() % 3 == 0);
    CHECK(w.roadMask.size() == static_cast<std::size_t>(g) * g);
    CHECK(w.rutMask.size() == w.roadMask.size());
    CHECK(w.bridgeMask.size() == w.roadMask.size());
    CHECK(w.roadDistance.size() == w.roadMask.size());
    for (const float m : w.roadMask) CHECK(m >= 0.f && m <= 1.f + 1e-6f);
    for (const auto& s : w.settlements) {
        CHECK(s.houseCount > 0);
        CHECK(s.firstHouse + s.houseCount <= w.buildings.size());
        CHECK(s.importance > 0.f && s.importance <= 1.f);
        // the settlement center is a road hub of the network
        CHECK(w.roadDistanceAt(s.center.x, s.center.y) < 6.f);
        for (std::size_t k = s.firstHouse; k < s.firstHouse + s.houseCount; ++k) {
            const auto& b = w.buildings[k];
            CHECK(b.mesh.vertexCount() > 0);
            CHECK(std::hypot(b.position.x - s.center.x, b.position.z - s.center.y) <=
                  s.radius + 3.f);
            CHECK_NEAR(b.position.y, w.heightAt(b.position.x, b.position.z), 1e-2f);
            CHECK(b.position.y >= w.waterLevelWorld);
            // houses keep off the carriageway (strict placements keep the full corridor)
            CHECK(w.roadDistanceAt(b.position.x, b.position.z) > p.roads.highwayWidth * 0.5f * 0.9f);
        }
    }
    // vegetation keeps off the roads (trees/rocks only where the road mask is below the
    // documented carriageway limit — the scatter refuses those cells outright)
    const float roadLimit = GeneratedWorld::kVegetationRoadMaskLimit;
    for (const auto& t : w.trees)
        CHECK(sampleMap(w.roadMask, g, w.sizeX, t.position.x, t.position.z) < roadLimit);
    for (const auto& r : w.rocks)
        CHECK(sampleMap(w.roadMask, g, w.sizeX, r.position.x, r.position.z) < roadLimit);
    // road props (milestones/lanterns/signs/walls) exist and carry meshes
    for (const auto& prop : w.roadProps) CHECK(prop.mesh.vertexCount() > 0);
    // determinism of the whole road/settlement phase
    const GeneratedWorld w2 = generateWorld(p);
    CHECK(w2.roadMask == w.roadMask);
    CHECK(w2.rutMask == w.rutMask);
    CHECK(w2.settlements.size() == w.settlements.size());
    CHECK(w2.buildings.size() == w.buildings.size());
    CHECK(w2.roadProps.size() == w.roadProps.size());
    CHECK(w2.roads.vertices == w.roads.vertices);
    // off switch: no settlements -> no roads, no hamlet houses, empty masks
    WorldGenParams p0 = landscapeParams();
    p0.settlementCount = 0;
    const GeneratedWorld w0 = generateWorld(p0);
    CHECK(w0.settlements.empty());
    CHECK(w0.buildings.empty());
    CHECK(w0.roadProps.empty());
    CHECK(w0.roads.vertexCount() == 0);
    CHECK(w0.bridges.vertexCount() == 0);
    CHECK(w0.roadMask.empty() && w0.rutMask.empty() && w0.bridgeMask.empty() &&
          w0.roadDistance.empty());
    CHECK(w0.roadDistanceAt(0.f, 0.f) > 1e8f);
    // roadDistanceAt is ~0 on a settlement and large far away from any road
    CHECK(w.roadDistanceAt(w.settlements[0].center.x, w.settlements[0].center.y) <
          w.roadDistanceAt(0.f, 0.f) + 1e9f); // sanity: finite
}

void testLandscapeAmbientLife() {
    // default landscape: G39 clutter + life zones are part of the world
    const WorldGenParams p = landscapeParams();
    const GeneratedWorld w = generateWorld(p);
    CHECK(!w.clutter.empty());
    CHECK(w.clutter.size() <= static_cast<std::size_t>(p.clutterCount));
    for (const auto& it : w.clutter) {
        CHECK(it.mesh.vertexCount() > 0);
        CHECK(static_cast<int>(it.kind) >= 0 && static_cast<int>(it.kind) <= 12);
        CHECK(it.scale > 0.f);
        CHECK(std::isfinite(it.position.x) && std::isfinite(it.position.y) &&
              std::isfinite(it.position.z));
        // land clutter sits on/above the terrain, riverbed clutter may sit in the bed
        if (it.kind != ClutterKind::Pebble && it.kind != ClutterKind::Driftwood &&
            it.kind != ClutterKind::Reed)
            CHECK(it.position.y >= w.waterLevelWorld - 0.5f);
    }
    // litter spawns under trees (parent-child): some clutter within a tree's litter radius
    int underTree = 0;
    for (const auto& it : w.clutter)
        for (const auto& t : w.trees)
            if (std::hypot(it.position.x - t.position.x, it.position.z - t.position.z) < 4.f) {
                ++underTree;
                break;
            }
    CHECK(!w.trees.empty());
    CHECK(underTree > 0);
    // life zones: birds over water + fish in a river + insects + ambient particles
    CHECK(!w.lifeZones.empty());
    std::set<int> kinds;
    for (const auto& z : w.lifeZones) {
        kinds.insert(static_cast<int>(z.kind));
        CHECK(z.count > 0 && z.radius > 0.f);
        CHECK(std::isfinite(z.center.x) && std::isfinite(z.center.y) && std::isfinite(z.center.z));
    }
    CHECK(kinds.count(static_cast<int>(LifeZone::Kind::BirdFlock)) == 1);  // waterLevel > 0
    CHECK(kinds.count(static_cast<int>(LifeZone::Kind::FishSchool)) == 1); // rivers carved
    // wind params echoed
    CHECK(w.windParams.baseSpeed > 0.f);
    // determinism of clutter + life zones
    const GeneratedWorld w2 = generateWorld(p);
    CHECK(w2.clutter.size() == w.clutter.size());
    for (std::size_t i = 0; i < w.clutter.size(); ++i)
        CHECK(w2.clutter[i].kind == w.clutter[i].kind &&
              w2.clutter[i].position.x == w.clutter[i].position.x &&
              w2.clutter[i].mesh.vertices == w.clutter[i].mesh.vertices);
    CHECK(w2.lifeZones.size() == w.lifeZones.size());
    // off switches
    WorldGenParams p0 = landscapeParams();
    p0.clutterCount = 0;
    p0.lifeZones = false;
    const GeneratedWorld w0 = generateWorld(p0);
    CHECK(w0.clutter.empty() && w0.lifeZones.empty());
}

// C3b: vegetation prototype pools keep the placement, share the meshes, stay deterministic
void testVegetationPrototypes() {
    const WorldGenParams base = landscapeParams();
    WorldGenParams pooled = base;
    pooled.vegetationVariants = 2;
    const GeneratedWorld u = generateWorld(base);
    const GeneratedWorld a = generateWorld(pooled);
    const GeneratedWorld b = generateWorld(pooled);
    CHECK(u.vegetationPrototypes.empty());
    CHECK(!a.vegetationPrototypes.empty());
    CHECK(a.trees.size() == u.trees.size() && a.bushes.size() == u.bushes.size());
    // same placement as without pooling (the RNG stream is untouched)
    bool samePlacement = true;
    for (std::size_t i = 0; i < a.trees.size(); ++i)
        samePlacement = samePlacement && a.trees[i].position.x == u.trees[i].position.x &&
                        a.trees[i].position.z == u.trees[i].position.z && a.trees[i].rotY == u.trees[i].rotY;
    for (std::size_t i = 0; i < a.bushes.size(); ++i)
        samePlacement = samePlacement && a.bushes[i].position.x == u.bushes[i].position.x;
    CHECK(samePlacement);
    // every plant references a prototype, has no own mesh, meshOf() resolves it
    bool refs = true;
    for (const auto* list : {&a.trees, &a.bushes})
        for (const PlacedMesh& pm : *list)
            refs = refs && pm.prototype >= 0 && pm.prototype < static_cast<int>(a.vegetationPrototypes.size()) &&
                   pm.mesh.vertices.empty() && !a.meshOf(pm).vertices.empty() && pm.scale > 0.f;
    CHECK(refs);
    CHECK(a.vegetationPrototypes.size() < a.trees.size() + a.bushes.size()); // actually shared
    // bounded by habit x 3 x 3 x 2 buckets x variants
    CHECK(a.vegetationPrototypes.size() <= 2u * 3u * 3u * 2u * 2u);
    // deterministic
    bool same = a.vegetationPrototypes.size() == b.vegetationPrototypes.size();
    for (std::size_t i = 0; same && i < a.vegetationPrototypes.size(); ++i)
        same = a.vegetationPrototypes[i].vertices == b.vegetationPrototypes[i].vertices;
    for (std::size_t i = 0; same && i < a.trees.size(); ++i)
        same = a.trees[i].prototype == b.trees[i].prototype && a.trees[i].scale == b.trees[i].scale;
    CHECK(same);
    // unique mode: meshOf() is the plant's own mesh
    CHECK(!u.trees.empty() && &u.meshOf(u.trees[0]) == &u.trees[0].mesh && u.trees[0].prototype == -1);
}

// phase 17: world hash — same seed + params => same hash (also generated concurrently),
// another seed => another hash; parts name the stage that changed
void testWorldHash() {
    WorldGenParams p = landscapeParams();
    p.settlementCount = 2;
    p.housesPerSettlement = 2;
    p.clutterCount = 60;
    GeneratedWorld t1, t2;
    std::thread a([&] { t1 = generateWorld(p); });
    std::thread b([&] { t2 = generateWorld(p); });
    a.join();
    b.join();
    const WorldHash h1 = worldHash(t1), h2 = worldHash(t2), h3 = worldHash(generateWorld(p));
    CHECK(h1.exact == h2.exact && h1.quantized == h2.quantized && h1.exact == h3.exact);
    CHECK(h1.parts.size() >= 10 && h1.hex().size() == 16);
    WorldGenParams q = p;
    q.seed = p.seed + 1;
    CHECK(worldHash(generateWorld(q)).quantized != h1.quantized);
    // pooling vegetation changes only the vegetation stage
    WorldGenParams v = p;
    v.vegetationVariants = 2;
    const WorldHash hv = worldHash(generateWorld(v));
    bool onlyVegetation = hv.parts.size() == h1.parts.size();
    for (std::size_t k = 0; onlyVegetation && k < hv.parts.size(); ++k)
        onlyVegetation = (hv.parts[k].first == "vegetation") == (hv.parts[k].second != h1.parts[k].second);
    CHECK(onlyVegetation);
    // quantization tolerates a last-bit change, the exact hash does not
    // (a value away from a rounding boundary: values within one ulp of quantum/2 may flip)
    GeneratedWorld nudged = t1;
    nudged.heightmap[5] = 0.1234f;
    const WorldHash base = worldHash(nudged);
    nudged.heightmap[5] = std::nextafter(0.1234f, 2.f);
    const WorldHash hn = worldHash(nudged);
    CHECK(hn.exact != base.exact && hn.quantized == base.quantized);
    nudged.heightmap[5] = 0.1334f;
    CHECK(worldHash(nudged).quantized != base.quantized);
}

// Phase 11: explicit pipeline stages — order, timing/hash report, stopAfter previews, hooks
// that modify the shared world data, divergence detection, city mode
void testWorldPipeline() {
    WorldGenParams p = landscapeParams();
    p.settlementCount = 1;
    p.housesPerSettlement = 2;
    WorldGenReport r1, r2;
    const GeneratedWorld full = generateWorld(p, &r1);
    generateWorld(p, &r2);
    const WorldStage order[] = {WorldStage::Terrain, WorldStage::Hydrology, WorldStage::Climate,
                                WorldStage::Settlements, WorldStage::Vegetation, WorldStage::Life};
    CHECK(r1.stages.size() == 6);
    bool inOrder = r1.stages.size() == 6;
    for (std::size_t k = 0; inOrder && k < 6; ++k) inOrder = r1.stages[k].stage == order[k] && r1.stages[k].ms >= 0.0;
    CHECK(inOrder);
    CHECK(r1.firstDivergence(r2) == WorldStage::Done);             // deterministic, stage by stage
    CHECK(r1.stages.back().hash == worldHash(full).quantized);       // last stage = final world
    CHECK(std::string(worldStageName(WorldStage::Hydrology)) == "hydrology");
    // the plain overload produces the same world
    CHECK(worldHash(generateWorld(p)).quantized == worldHash(full).quantized);

    // stopAfter: terrain-only / climate previews
    WorldGenParams t = p;
    t.stopAfter = WorldStage::Terrain;
    WorldGenReport rt;
    const GeneratedWorld terrainOnly = generateWorld(t, &rt);
    CHECK(rt.stages.size() == 1 && !terrainOnly.heightmap.empty() && terrainOnly.trees.empty() &&
          terrainOnly.splatmap.empty() && rt.stages[0].hash == r1.stages[0].hash);
    t.stopAfter = WorldStage::Climate;
    const GeneratedWorld climate = generateWorld(t);
    CHECK(!climate.splatmap.empty() && climate.trees.empty() && climate.settlements.empty());

    // hooks: called once per stage with the shared data; an edit after Hydrology reaches the
    // later stages (here: the whole world is lifted -> the climate/vegetation results change)
    int calls = 0;
    WorldGenParams h = p;
    h.stageHooks.push_back([&](WorldStage, GeneratedWorld&) { ++calls; });
    generateWorld(h);
    CHECK(calls == 6);
    WorldGenParams lifted = p;
    lifted.stageHooks.push_back([](WorldStage s, GeneratedWorld& w) {
        if (s == WorldStage::Vegetation)
            for (PlacedMesh& tree : w.trees) tree.position.y += 1.f; // a custom "planting" pass
    });
    WorldGenReport rl;
    const GeneratedWorld lw = generateWorld(lifted, &rl);
    CHECK(rl.firstDivergence(r1) == WorldStage::Vegetation); // earlier stages untouched
    CHECK(!lw.trees.empty() && lw.trees[0].position.y == full.trees[0].position.y + 1.f);

    // phase 11b: parallel vegetation meshes — the world does not depend on the thread count
    std::uint64_t byThreads[3] = {0, 0, 0};
    const int counts[3] = {1, 3, 8};
    for (int k = 0; k < 3; ++k) {
        WorldGenParams tp = p;
        tp.workerThreads = counts[k];
        byThreads[k] = worldHash(generateWorld(tp)).exact;
    }
    CHECK(byThreads[0] == byThreads[1] && byThreads[1] == byThreads[2]);
    WorldGenParams pooledThreads = p;
    pooledThreads.vegetationVariants = 2;
    pooledThreads.workerThreads = 1;
    const std::uint64_t seqPooled = worldHash(generateWorld(pooledThreads)).exact;
    pooledThreads.workerThreads = 4;
    CHECK(worldHash(generateWorld(pooledThreads)).exact == seqPooled);

    // city mode: one stage
    WorldGenParams c;
    c.mode = WorldGenParams::Mode::City;
    c.seed = 3u;
    c.cityGrid = 8;
    WorldGenReport rc;
    generateWorld(c, &rc);
    CHECK(rc.stages.size() == 1 && rc.stages[0].stage == WorldStage::City);
}

} // namespace

// --- improvements: street-facing city houses, footprint-aware hamlets, city gates, Mode::World

// front direction (local +z) of a placed mesh in world XZ
void frontDir(const PlacedMesh& b, float& fx, float& fz) {
    fx = std::sin(b.rotY);
    fz = std::cos(b.rotY);
}

bool hasRoadEdge(const std::vector<WfcCell>& cells, const std::vector<WfcTile>& tiles, int idx) {
    const WfcCell& c = cells[static_cast<std::size_t>(idx)];
    if (c.tile < 0) return false;
    for (const auto& t : wfcRotatedTags(tiles[static_cast<std::size_t>(c.tile)], c.rot))
        if (t == "r") return true;
    return false;
}

void testCityHousesFaceStreets() {
    const WorldGenParams p = cityParams();
    const GeneratedWorld w = generateWorld(p);
    int facing = 0, withRoadNeighbor = 0;
    for (const auto& b : w.buildings) {
        const int gx = static_cast<int>(std::lround(b.position.x / p.cellSize + (p.cityGrid - 1) * 0.5f));
        const int gz = static_cast<int>(std::lround(b.position.z / p.cellSize + (p.cityGrid - 1) * 0.5f));
        bool anyRoad = false;
        const int dx[4] = {1, 0, -1, 0}, dz[4] = {0, 1, 0, -1};
        for (int d = 0; d < 4; ++d) {
            const int nx = gx + dx[d], nz = gz + dz[d];
            if (nx >= 0 && nz >= 0 && nx < w.cityW && nz < w.cityH && hasRoadEdge(w.cells, w.tiles, nx + w.cityW * nz))
                anyRoad = true;
        }
        if (!anyRoad) continue;
        ++withRoadNeighbor;
        float fx, fz;
        frontDir(b, fx, fz);
        const int nx = gx + static_cast<int>(std::lround(fx)), nz = gz + static_cast<int>(std::lround(fz));
        CHECK(std::fabs(std::fabs(fx) + std::fabs(fz) - 1.f) < 1e-3f); // axis aligned
        if (nx >= 0 && nz >= 0 && nx < w.cityW && nz < w.cityH && hasRoadEdge(w.cells, w.tiles, nx + w.cityW * nz))
            ++facing;
    }
    CHECK(withRoadNeighbor > 0);
    CHECK(facing == withRoadNeighbor); // every house with a street next to it faces that street
    // the tile set has a corner (L-bend) tile
    bool corner = false;
    for (const auto& t : makeCityTiles()) corner = corner || t.name == "cornerES";
    CHECK(corner);
}

void testOpenCityGate() {
    const WorldGenParams p = cityParams();
    for (int side = 0; side < 4; ++side) {
        GeneratedWorld w = generateWorld(p);
        std::vector<WfcCell> cells = w.cells;
        const int gate = openCityGate(cells, w.tiles, w.cityW, side, w.cityW / 2);
        CHECK(gate >= 0);
        if (gate < 0) continue;
        const int gx = gate % w.cityW, gz = gate / w.cityW;
        CHECK(side == 0 ? gx == w.cityW - 1 : side == 2 ? gx == 0 : side == 1 ? gz == w.cityH - 1 : gz == 0);
        // the gate cell has an "r" edge towards the outside
        const auto tags = wfcRotatedTags(w.tiles[static_cast<std::size_t>(cells[gate].tile)], cells[gate].rot);
        CHECK(tags[static_cast<std::size_t>(side)] == "r");
        // all interior edges still match (valid layout), only the gate edge faces the border
        int borderRoads = 0;
        for (int z = 0; z < w.cityH; ++z)
            for (int x = 0; x < w.cityW; ++x) {
                const auto& c = cells[static_cast<std::size_t>(x) + w.cityW * z];
                const auto t = wfcRotatedTags(w.tiles[static_cast<std::size_t>(c.tile)], c.rot);
                if (x + 1 < w.cityW) {
                    const auto& e = cells[static_cast<std::size_t>(x + 1) + w.cityW * z];
                    CHECK(t[0] == wfcRotatedTags(w.tiles[static_cast<std::size_t>(e.tile)], e.rot)[2]);
                } else if (t[0] == "r") ++borderRoads;
                if (z + 1 < w.cityH) {
                    const auto& s2 = cells[static_cast<std::size_t>(x) + w.cityW * (z + 1)];
                    CHECK(t[1] == wfcRotatedTags(w.tiles[static_cast<std::size_t>(s2.tile)], s2.rot)[3]);
                } else if (t[1] == "r") ++borderRoads;
                if (x == 0 && t[2] == "r") ++borderRoads;
                if (z == 0 && t[3] == "r") ++borderRoads;
            }
        CHECK(borderRoads == 1);
        // the gate street is part of the one connected street network
        CHECK(wfcRoadsConnected(cells, w.tiles, w.cityW, w.cityH));
    }
}

void testHamletHousesFootprints() {
    const WorldGenParams p = landscapeParams();
    const GeneratedWorld w = generateWorld(p);
    CHECK(!w.buildings.empty());
    // houses never overlap (footprint spacing) and nothing grows inside them
    for (std::size_t i = 0; i < w.buildings.size(); ++i) {
        for (std::size_t j = i + 1; j < w.buildings.size(); ++j)
            CHECK(std::hypot(w.buildings[i].position.x - w.buildings[j].position.x,
                             w.buildings[i].position.z - w.buildings[j].position.z) > 4.f);
        for (const auto& t : w.trees)
            CHECK(std::hypot(w.buildings[i].position.x - t.position.x,
                             w.buildings[i].position.z - t.position.z) > 3.f);
        for (const auto& r : w.rocks)
            CHECK(std::hypot(w.buildings[i].position.x - r.position.x,
                             w.buildings[i].position.z - r.position.z) > 3.f);
    }
    // the house pad is level: the ground around the center matches the house base
    int facingRoad = 0, nearRoad = 0;
    for (const auto& b : w.buildings) {
        for (int a = 0; a < 4; ++a) {
            const float ang = a * 1.5708f;
            CHECK_NEAR(w.heightAt(b.position.x + std::cos(ang) * 1.5f, b.position.z + std::sin(ang) * 1.5f),
                       b.position.y, 0.15f);
        }
        // houses at the road face it (front door towards decreasing road distance)
        const float rd = w.roadDistanceAt(b.position.x, b.position.z);
        if (rd < 14.f) {
            ++nearRoad;
            float fx, fz;
            frontDir(b, fx, fz);
            if (w.roadDistanceAt(b.position.x + fx * 2.f, b.position.z + fz * 2.f) < rd) ++facingRoad;
        }
    }
    CHECK(nearRoad == 0 || facingRoad * 10 >= nearRoad * 8);
}

WorldGenParams worldTestParams() {
    WorldGenParams p = worldPresetParams(1u);
    p.treeCount = 160;   // keep the unit test fast
    p.bushCount = 120;
    p.clutterCount = 300;
    return p;
}

void testWorldMode() {
    const WorldGenParams p = worldTestParams();
    const GeneratedWorld w = generateWorld(p);
    CHECK(w.mode == WorldGenParams::Mode::World);
    CHECK(w.gridW == p.terrainGrid);
    // hierarchy: one city + villages + hamlets
    CHECK(w.cities.size() == 1u);
    int nCity = 0, nVillage = 0, nHamlet = 0;
    for (const auto& s : w.settlements) {
        if (s.kind == SettlementKind::City) ++nCity;
        else if (s.kind == SettlementKind::Village) ++nVillage;
        else ++nHamlet;
        // every settlement is a hub of the one road network
        CHECK(w.roadDistanceAt(s.roadHub.x, s.roadHub.y) < 4.f);
        if (s.kind != SettlementKind::City) CHECK(s.houseCount > 0);
        else CHECK(s.city >= 0 && s.city < static_cast<int>(w.cities.size()));
    }
    CHECK(nCity == 1);
    CHECK(nVillage >= 1);
    CHECK(nHamlet >= 1);
    const PlacedCity& c = w.cities[0];
    CHECK(c.grid == p.cityGrid);
    CHECK(!c.buildings.empty());
    CHECK(c.roads.vertexCount() > 0);
    CHECK(c.gateCells.size() == 1u && c.gates.size() == 1u);
    CHECK(c.origin.y >= w.waterLevelWorld + 1.f);
    // the plate sits flush on the leveled terrain, no road runs across the plate
    for (int k = 0; k < 64; ++k) {
        const float x = c.origin.x + ((k % 8) / 7.f - 0.5f) * 2.f * (c.halfExtent - 2.f);
        const float z = c.origin.z + ((k / 8) / 7.f - 0.5f) * 2.f * (c.halfExtent - 2.f);
        CHECK_NEAR(w.heightAt(x, z), c.origin.y, 0.02f);
        CHECK(sampleMap(w.roadMask, w.gridW, w.sizeX, x, z) < 0.05f);
    }
    // the gate hub lies just outside the plate edge
    const float gdx = std::fabs(c.gates[0].x - c.origin.x), gdz = std::fabs(c.gates[0].y - c.origin.z);
    CHECK(std::max(gdx, gdz) > c.halfExtent && std::max(gdx, gdz) < c.halfExtent + c.cellSize * 1.5f);
    // vegetation keeps off the city plate and every house
    for (const auto& t : w.trees) {
        CHECK(!(std::fabs(t.position.x - c.origin.x) < c.halfExtent && std::fabs(t.position.z - c.origin.z) < c.halfExtent));
        for (const auto& b : w.buildings)
            CHECK(std::hypot(t.position.x - b.position.x, t.position.z - b.position.z) > 3.f);
    }
    for (const auto& it : w.clutter)
        CHECK(!(std::fabs(it.position.x - c.origin.x) < c.halfExtent - 1.f &&
                std::fabs(it.position.z - c.origin.z) < c.halfExtent - 1.f));
    for (const auto& b : w.buildings) {
        CHECK_NEAR(b.position.y, w.heightAt(b.position.x, b.position.z), 1e-2f);
        CHECK(b.position.y >= w.waterLevelWorld);
    }
    // determinism
    const GeneratedWorld w2 = generateWorld(p);
    CHECK(w2.heightmap == w.heightmap);
    CHECK(w2.buildings.size() == w.buildings.size());
    CHECK(w2.cities.size() == w.cities.size());
    CHECK(w2.cities[0].buildings.size() == c.buildings.size());
    CHECK(w2.roads.vertices == w.roads.vertices);
    // a different seed gives a different world
    WorldGenParams p3 = p;
    p3.seed = 2u;
    CHECK(generateWorld(p3).heightmap != w.heightmap);
    // cityCount = 0 / villageCount = 0: hamlets only (still a valid world)
    WorldGenParams p0 = p;
    p0.cityCount = 0;
    p0.villageCount = 0;
    const GeneratedWorld w0 = generateWorld(p0);
    CHECK(w0.cities.empty());
    for (const auto& s : w0.settlements) CHECK(s.kind == SettlementKind::Hamlet);
}

void testWorldEras() {
    // the same landscape seed in all three eras: modern unchanged, pre-modern worlds follow
    // the era rules everywhere (houses, roads, bridges) and differ in their hash
    WorldGenParams p = landscapeParams();
    p.settlementCount = 3;
    p.housesPerSettlement = 6;
    p.treeCount = 10;
    p.bushCount = 5;
    const GeneratedWorld modern = generateWorld(p);
    WorldGenParams pm = p;
    pm.era = Era::Modern;
    CHECK(worldHash(generateWorld(pm)).quantized == worldHash(modern).quantized);
    for (Era era : {Era::Medieval, Era::Antique}) {
        WorldGenParams pe = p;
        pe.era = era;
        const GeneratedWorld w = generateWorld(pe);
        CHECK(w.buildings.size() > 0);
        for (const auto& b : w.buildings) {
            CHECK(b.facade != static_cast<int>(FacadeMaterial::Concrete));
            CHECK(b.roofMaterial != static_cast<int>(RoofMaterial::Metal) &&
                  b.roofMaterial != static_cast<int>(RoofMaterial::Membrane));
            if (era == Era::Antique) CHECK(b.roofMaterial == static_cast<int>(RoofMaterial::ClayTiles));
        }
        CHECK(w.roadSurface != RoadSurface::Asphalt);
        CHECK(worldHash(w).quantized != worldHash(modern).quantized);
        // same era twice -> identical
        CHECK(worldHash(generateWorld(pe)).quantized == worldHash(w).quantized);
    }
}

// terrainAlbedoAt: natural ground colour instead of raw splat weights: deterministic, inside 0..1,
// clamped at the border, and a world without splatmap gets a height ramp (higher = paler).
void testTerrainPalette() {
    WorldGenParams p;
    p.seed = 11;
    const GeneratedWorld w = generateWorld(p);
    CHECK(!w.splatmap.empty());
    for (int j = 0; j < w.gridH; j += 3)
        for (int i = 0; i < w.gridW; i += 3) {
            const fuhgl::math::Vec3 c = terrainAlbedoAt(w, i, j);
            CHECK(c.x >= 0.f && c.x <= 1.f && c.y >= 0.f && c.y <= 1.f && c.z >= 0.f && c.z <= 1.f);
            const fuhgl::math::Vec3 again = terrainAlbedoAt(w, i, j);
            CHECK(c.x == again.x && c.y == again.y && c.z == again.z);
            const std::size_t cell = static_cast<std::size_t>(i) + static_cast<std::size_t>(w.gridW) * j;
            const unsigned char* s = &w.splatmap[cell * 4];
            if (s[3] > 240 && s[0] < 10) CHECK(c.x > 0.6f && c.z > 0.6f); // snow cell: bright
        }
    CHECK(terrainAlbedoAt(w, -5, -5).x == terrainAlbedoAt(w, 0, 0).x);
    // the era tints the grass: same terrain, other colour (Modern unchanged), world echoes the era
    {
        WorldGenParams pa = p;
        pa.era = Era::Antique;
        GeneratedWorld wa = generateWorld(pa);
        CHECK(wa.era == Era::Antique && w.era == Era::Modern);
        wa.era = Era::Modern; // compare the same cells with and without the era tint
        GeneratedWorld wt = wa;
        wt.era = Era::Antique;
        int differs = 0;
        for (int i = 0; i < wa.gridW; i += 5) {
            const auto a = terrainAlbedoAt(wa, i, 7), t = terrainAlbedoAt(wt, i, 7);
            if (a.x != t.x || a.y != t.y || a.z != t.z) ++differs;
        }
        CHECK(differs > 0);
    }
    GeneratedWorld bare;
    bare.gridW = bare.gridH = 2;
    bare.heightmap = {0.f, 0.f, 1.f, 1.f};
    CHECK(terrainAlbedoAt(bare, 0, 1).x > terrainAlbedoAt(bare, 0, 0).x + 0.2f);
}

void runProceduralWorldgenTests() {
    testVegetationPrototypes();
    testWorldHash();
    testWorldPipeline();
    testLandscapeHeightmap();
    testHeightAt();
    testErosionAndScatter();
    testLandscapeTrees();
    testCityLayout();
    testHouseStyles();
    testCityTilesSolvable();
    testDeterminismAndModes();
    testCityRoads();
    testSpline1D();
    testLandscapeClimateAndRivers();
    testLandscapeTerracing();
    testLandscapeSettlementsAndRoads();
    testLandscapeAmbientLife();
    testCityHousesFaceStreets();
    testOpenCityGate();
    testHamletHousesFootprints();
    testWorldMode();
    testWorldEras();
    testTerrainPalette();
}
