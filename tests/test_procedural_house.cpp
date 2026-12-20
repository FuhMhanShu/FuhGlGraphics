// Unit tests for the class-based house generator (label "unit"): mesh validity (indices in
// range, finite unit normals), determinism per seed, variant richness (many distinct houses
// across seeds), roof-type coverage, feature flags (bay/dormer/annex/porch/chimney/timber
// frame), style height ordering (village < town < highrise), the interior pipeline (BSP
// floorplan, room types, spanning-tree door connectivity, exterior-only windows with min
// distances, wall shell with real openings, CSG slabs/frames/leaves/furniture), and the
// BuildingContext rules: climate -> roof pitch/overhang/gutter/flat+parapet/window
// size/shutters/chimney, flood zone -> stilts, local resources/biome -> facade material,
// density -> storeys/shop front/fence, wealth -> patches/cornice/wall jitter.

#include "test_framework.hpp"

#include <fuhglgraphics/procedural/building_materials.hpp>
#include <fuhglgraphics/procedural/house.hpp>

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace fuhglgraphics::procedural;

void checkMeshValid(const fuhgl::render::MeshData& md) {
    CHECK(md.vertexCount() > 0);
    CHECK(md.indices.size() >= 3);
    CHECK(md.indices.size() % 3 == 0);
    for (const std::uint32_t idx : md.indices) CHECK(idx < md.vertexCount());
    for (std::size_t i = 0; i < md.vertexCount(); ++i) {
        const float* v = &md.vertices[i * 11];
        for (int k = 0; k < 11; ++k) CHECK(std::isfinite(v[k]));
        const float nl = std::sqrt(v[3] * v[3] + v[4] * v[4] + v[5] * v[5]);
        CHECK_NEAR(nl, 1.f, 1e-3f); // unit normals (winding-derived)
    }
}

std::string specSignature(const HouseSpec& s) {
    return std::to_string(static_cast<int>(s.roofType)) + "/" + std::to_string(s.floors) + "/" +
           std::to_string(static_cast<int>(s.facade)) + "/" +
           (s.hasBay ? "B" : "") + (s.hasAnnex ? "A" : "") + (s.hasPorch ? "P" : "") +
           (s.hasDormers ? "D" : "") + (s.hasChimney ? "C" : "") + (s.timberFrame ? "F" : "") +
           (s.hasGutter ? "G" : "") + (s.hasShutters ? "S" : "") + (s.hasGarage ? "X" : "") +
           (s.hasBalcony ? "K" : "") + (s.wallIrregular ? "I" : "") + (s.hasParapet ? "p" : "") +
           (s.onStilts ? "T" : "") + (s.hasShopFront ? "L" : "") + (s.hasFence ? "Z" : "") +
           (s.hasPatches ? "W" : "") + (s.hasCornice ? "O" : "") +
           (s.beveled ? "b" : "") + (s.warped ? "v" : "") + (s.hasPlinth ? "s" : "") +
           (s.hasLintels ? "t" : "") + (s.hasOverhang ? "u" : "") + (s.hasSolar ? "y" : "") +
           (s.hasRoofWindow ? "f" : "") + (s.hasIvy ? "e" : "") + std::to_string(s.props) +
           (s.hasInterior ? "I" : "") + std::to_string(s.roomCount) + "/" +
           std::to_string(s.doorCount) + "/" + std::to_string(s.windowCount);
}

void testValidityAndDeterminism() {
    HouseGenerator gen;
    HouseGenerator::Params p;
    p.style = HouseStyle::Town;
    p.width = 6.f; p.depth = 4.5f; p.floors = 2; p.seed = 42u;
    const HouseMesh a = gen.generate(p);
    checkMeshValid(a.walls);
    checkMeshValid(a.details);
    checkMeshValid(a.roof);
    CHECK(a.spec.wallHeight > 0.f);
    CHECK(a.spec.width == p.width && a.spec.depth == p.depth && a.spec.floors == p.floors);
    const HouseMesh b = gen.generate(p);
    CHECK(a.walls.vertices == b.walls.vertices && a.walls.indices == b.walls.indices);
    CHECK(a.details.vertices == b.details.vertices);
    CHECK(a.roof.vertices == b.roof.vertices);
    CHECK(a.glass.vertices == b.glass.vertices);
    CHECK(a.interior.vertices == b.interior.vertices);
    CHECK(a.doors.vertices == b.doors.vertices);
    CHECK(specSignature(a.spec) == specSignature(b.spec));
    CHECK(a.glass.vertexCount() > 0); // window glass panes exist for reflective material
    CHECK(a.spec.wallIrregular);      // default wallIrregularity > 0 -> flag set (jitter on interior mesh)
    // interior pipeline on by default for Town: real floorplan + shell + interior + door leaves
    CHECK(a.spec.hasInterior);
    CHECK(a.spec.roomCount >= 2 && a.spec.doorCount >= a.spec.roomCount && a.spec.windowCount > 0);
    checkMeshValid(a.interior);
    CHECK(a.doors.vertexCount() > 0);
    CHECK(a.floorplan.rooms.size() == static_cast<std::size_t>(a.spec.roomCount));
}

void testVariantRichness() {
    HouseGenerator gen;
    std::set<std::string> sigs;
    std::set<int> roofTypes;
    int bays = 0, dormers = 0, annexes = 0, porches = 0, chimneys = 0, timber = 0;
    int gutters = 0, shutters = 0, garages = 0, balconies = 0;
    std::set<int> facades;
    for (unsigned seed = 1; seed <= 40; ++seed) {
        HouseGenerator::Params p = HouseGenerator::randomParams(HouseStyle::Village, 8.f, seed);
        p.seed = seed * 7u + 1u;
        p.interior = false; // facade-variant richness (bay/dormer/...) on the hollow shell
        const HouseMesh hm = gen.generate(p);
        checkMeshValid(hm.walls);
        checkMeshValid(hm.details);
        checkMeshValid(hm.roof);
        if (hm.glass.vertexCount() > 0) checkMeshValid(hm.glass);
        sigs.insert(specSignature(hm.spec) + std::to_string(hm.walls.vertexCount()));
        roofTypes.insert(static_cast<int>(hm.spec.roofType));
        facades.insert(static_cast<int>(hm.spec.facade));
        if (hm.spec.hasBay) ++bays;
        if (hm.spec.hasDormers) ++dormers;
        if (hm.spec.hasAnnex) ++annexes;
        if (hm.spec.hasPorch) ++porches;
        if (hm.spec.hasChimney) ++chimneys;
        if (hm.spec.timberFrame) ++timber;
        if (hm.spec.hasGutter) ++gutters;
        if (hm.spec.hasShutters) ++shutters;
        if (hm.spec.hasGarage) ++garages;
        if (hm.spec.hasBalcony) ++balconies;
        CHECK(hm.glass.vertexCount() > 0); // every windowed house has glass panes
    }
    CHECK(sigs.size() >= 12);   // many distinct houses across seeds
    CHECK(roofTypes.size() >= 3); // gable, shed and hipped all occur
    CHECK(facades.size() == 3);   // brick, plaster and stone all occur
    CHECK(bays > 0 && dormers > 0 && annexes > 0 && porches > 0 && chimneys > 0 && timber > 0);
    CHECK(gutters > 0 && shutters > 0 && garages > 0 && balconies > 0); // new features occur
}

void testWallJitterAndFacade() {
    HouseGenerator gen;
    // flat walls when wallIrregularity == 0 (hollow-shell mode: the interior pipeline keeps the
    // shell watertight and jitters the interior mesh instead)
    HouseGenerator::Params p;
    p.style = HouseStyle::Town;
    p.width = 6.f; p.depth = 4.5f; p.floors = 2; p.seed = 77u;
    p.interior = false;
    p.wallIrregularity = 0.f;
    const HouseMesh flat = gen.generate(p);
    CHECK(!flat.spec.wallIrregular);
    // jittered walls: same box has vertices at varying x/z
    p.wallIrregularity = 0.02f;
    const HouseMesh rough = gen.generate(p);
    CHECK(rough.spec.wallIrregular);
    float minX = 1e9f, maxX = -1e9f;
    for (std::size_t i = 0; i < rough.walls.vertexCount(); ++i) {
        const float x = rough.walls.vertices[i * 11];
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
    }
    CHECK(maxX - minX > p.width - 0.01f); // jitter widens the silhouette slightly
    // stone relief comes from the texture set (metric UVs + POM), not from boxes on the wall:
    // the geometry of a stone and a brick house is identical, only material + UV tile differ
    p.facade = FacadeMaterial::Stone;
    const HouseMesh stone = gen.generate(p);
    p.facade = FacadeMaterial::Brick;
    const HouseMesh brick = gen.generate(p);
    CHECK(stone.details.vertexCount() == brick.details.vertexCount());
    CHECK(stone.spec.facade == FacadeMaterial::Stone);
    CHECK(stone.spec.roofMaterial == RoofMaterial::Slate || stone.spec.roofMaterial == RoofMaterial::Membrane ||
          stone.spec.roofMaterial == RoofMaterial::Metal);
}

void testStyles() {
    HouseGenerator gen;
    float villageH = 0, townH = 0, highriseH = 0;
    int highriseFlat = 0;
    for (unsigned seed = 1; seed <= 10; ++seed) {
        HouseGenerator::Params pv = HouseGenerator::randomParams(HouseStyle::Village, 8.f, seed);
        HouseGenerator::Params pt = HouseGenerator::randomParams(HouseStyle::Town, 8.f, seed);
        HouseGenerator::Params ph = HouseGenerator::randomParams(HouseStyle::Highrise, 8.f, seed);
        const HouseMesh hv = gen.generate(pv);
        const HouseMesh ht = gen.generate(pt);
        const HouseMesh hh = gen.generate(ph);
        villageH += hv.spec.wallHeight;
        townH += ht.spec.wallHeight;
        highriseH += hh.spec.wallHeight;
        CHECK(hh.spec.roofType == RoofType::Flat);
        if (hh.spec.roofType == RoofType::Flat) ++highriseFlat;
        checkMeshValid(hh.walls);
        checkMeshValid(hh.details);
        CHECK(hh.details.vertexCount() > 24); // window grid
    }
    villageH /= 10.f; townH /= 10.f; highriseH /= 10.f;
    CHECK(villageH < townH);
    CHECK(highriseH > townH * 2.f);
    CHECK(highriseFlat == 10);
}

void testClimateRules() {
    HouseGenerator gen;
    HouseGenerator::Params p;
    p.style = HouseStyle::Town;
    p.width = 6.f; p.depth = 4.5f; p.floors = 2; p.seed = 9u;

    // wet + cold (lots of snow): steep gable/hipped roof, wide eaves, gutter always
    BuildingContext wet;
    wet.temperature = 0.1f; wet.precipitation = 0.95f; wet.humidity = 0.9f;
    p.context = wet;
    const HouseMesh w = gen.generate(p);
    CHECK(w.spec.roofType == RoofType::Gable || w.spec.roofType == RoofType::Hipped);
    CHECK(w.spec.hasGutter);
    CHECK(w.spec.roofOverhang >= 0.25f);
    CHECK(w.spec.roofHeight >= 1.2f); // steep
    CHECK(w.spec.windowScale > 1.1f); // cold: big windows
    CHECK(w.spec.hasChimney);         // heating

    // arid + hot: flat roof with parapet, small windows, shutters
    BuildingContext arid;
    arid.temperature = 0.95f; arid.precipitation = 0.08f; arid.humidity = 0.1f;
    p.context = arid;
    const HouseMesh a = gen.generate(p);
    CHECK(a.spec.roofType == RoofType::Flat);
    CHECK(a.spec.hasParapet);
    CHECK(!a.spec.hasGutter);
    CHECK(a.spec.windowScale < 0.8f);  // hot: small windows keep the heat out
    CHECK(a.spec.hasShutters);

    // determinism with a context
    const HouseMesh w2 = gen.generate(p);
    CHECK(a.walls.vertices == w2.walls.vertices);
    CHECK(specSignature(a.spec) == specSignature(w2.spec));
}

void testMaterialRules() {
    HouseGenerator gen;
    HouseGenerator::Params p;
    p.style = HouseStyle::Village;
    p.width = 6.f; p.depth = 4.5f; p.floors = 2; p.seed = 5u;

    // explicit local material wins
    BuildingContext wood;
    wood.localMaterial = LocalMaterial::Wood;
    p.context = wood;
    const HouseMesh h = gen.generate(p);
    CHECK(h.spec.facade == FacadeMaterial::Wood);
    CHECK(!h.spec.timberFrame); // board-clad timber house: corner boards / log ends, no Fachwerk
    CHECK(h.spec.roofMaterial == RoofMaterial::WoodShingles || h.spec.roofMaterial == RoofMaterial::Metal ||
          h.spec.roofMaterial == RoofMaterial::Membrane);

    // biome-driven Auto resolution (worldgen Biome cast): 2 = desert -> adobe, 8 = rock -> stone
    BuildingContext desert;
    desert.biome = 2; desert.temperature = 0.9f; desert.precipitation = 0.1f;
    p.context = desert;
    const HouseMesh d = gen.generate(p);
    CHECK(d.spec.facade == FacadeMaterial::Adobe);
    CHECK(d.spec.roofType == RoofType::Flat); // arid via climate

    BuildingContext rock;
    rock.biome = 8; rock.temperature = 0.2f; rock.precipitation = 0.8f;
    p.context = rock;
    const HouseMesh r = gen.generate(p);
    CHECK(r.spec.facade == FacadeMaterial::Stone);

    // metropole override: high density + high wealth -> concrete even in a forest biome
    BuildingContext metro;
    metro.biome = 4; metro.density = 0.95f; metro.wealth = 0.85f;
    p.context = metro;
    p.style = HouseStyle::Highrise;
    const HouseMesh m = gen.generate(p);
    CHECK(m.spec.facade == FacadeMaterial::Concrete);
}

void testSocioEconomyRules() {
    HouseGenerator gen;
    // high density -> many storeys + ground-floor shop front
    BuildingContext dense;
    dense.density = 0.9f; dense.wealth = 0.5f; dense.temperature = 0.5f; dense.precipitation = 0.5f;
    HouseGenerator::Params p = HouseGenerator::randomParams(HouseStyle::Town, 8.f, 77u, dense);
    CHECK(p.floors >= 4);
    const HouseMesh h = gen.generate(p);
    CHECK(h.spec.hasShopFront);

    // low density -> detached house with garden fence
    BuildingContext sparse;
    sparse.density = 0.1f; sparse.wealth = 0.5f;
    p = HouseGenerator::randomParams(HouseStyle::Village, 8.f, 78u, sparse);
    CHECK(p.floors <= 2);
    const HouseMesh s = gen.generate(p);
    CHECK(s.spec.hasFence);

    // low wealth -> patched walls + rougher walls; high wealth -> cornice bands, cleaner walls
    BuildingContext poor;
    poor.wealth = 0.1f; poor.density = 0.5f;
    p = HouseGenerator::randomParams(HouseStyle::Town, 8.f, 79u, poor);
    p.wallIrregularity = 0.02f;
    const HouseMesh lo = gen.generate(p);
    CHECK(lo.spec.hasPatches);
    BuildingContext rich;
    rich.wealth = 0.95f; rich.density = 0.5f;
    p = HouseGenerator::randomParams(HouseStyle::Town, 8.f, 79u, rich);
    p.wallIrregularity = 0.02f;
    const HouseMesh hi = gen.generate(p);
    CHECK(hi.spec.hasCornice);
    CHECK(!hi.spec.hasPatches);
}

void testStilts() {
    HouseGenerator gen;
    HouseGenerator::Params p;
    p.style = HouseStyle::Town;
    p.width = 6.f; p.depth = 4.5f; p.floors = 2; p.seed = 11u;
    BuildingContext flood;
    flood.waterProximity = 0.9f; // flood zone / coast
    p.context = flood;
    const HouseMesh h = gen.generate(p);
    CHECK(h.spec.onStilts);
    CHECK(h.spec.stiltHeight > 1.0f);
    // the windows/glass are lifted with the house, above the foundation (the stilt posts in
    // details intentionally reach down to the foundation, so check the glass instead)
    CHECK(h.glass.vertexCount() > 0);
    float minGlassY = 1e9f;
    for (std::size_t i = 0; i < h.glass.vertexCount(); ++i)
        minGlassY = std::min(minGlassY, h.glass.vertices[i * 11 + 1]);
    CHECK(minGlassY > h.spec.stiltHeight * 0.9f);
    checkMeshValid(h.walls);
    checkMeshValid(h.details);
    checkMeshValid(h.roof);
}

void testOrganicFeatures() {
    HouseGenerator gen;
    // bevel: chamfered wall body has many more vertices than a plain box (24) and outward normals
    // (hollow-shell mode; with interiors the shell is segmented around real openings instead)
    HouseGenerator::Params p;
    p.style = HouseStyle::Town;
    p.width = 6.f; p.depth = 4.5f; p.floors = 2; p.seed = 21u;
    p.interior = false;
    const HouseMesh bv = gen.generate(p);
    CHECK(bv.spec.beveled);
    CHECK(bv.walls.vertexCount() > 24); // 96 for the chamfered box
    CHECK(bv.spec.warped);
    CHECK(bv.spec.hasPlinth);  // every house gets the massive plinth
    CHECK(bv.spec.hasLintels); // lintels above door/windows
    const float cy = bv.spec.wallHeight * 0.5f; // box center after the shiftY
    for (std::size_t i = 0; i < 96 && i < bv.walls.vertexCount(); ++i) { // bevel box = first 96 verts (annexes follow)
        const float* v = &bv.walls.vertices[i * 11];
        // bevel verts: normal points away from the (shifted) box center
        CHECK(v[3] * v[0] + v[4] * (v[1] - cy) + v[5] * v[2] > -0.01f);
    }
    p.bevelEdges = false;
    p.warpAmount = 0.f;
    const HouseMesh pl = gen.generate(p);
    CHECK(!pl.spec.beveled && !pl.spec.warped);
    CHECK(pl.walls.vertexCount() < bv.walls.vertexCount()); // plain box (24) + annexes < chamfered
    p.bevelEdges = true;
    p.warpAmount = 0.045f;

    // growth phases + roof penetrations + clutter occur across seeds; ivy follows humidity
    int overhangs = 0, solars = 0, roofWins = 0, props = 0, ivies = 0;
    for (unsigned seed = 1; seed <= 40; ++seed) {
        HouseGenerator::Params q = HouseGenerator::randomParams(HouseStyle::Village, 8.f, seed);
        q.seed = seed * 13u + 3u;
        q.clutter = 1.f;
        BuildingContext hum;
        hum.humidity = 0.9f; // humid -> ivy
        q.context = hum;
        const HouseMesh h = gen.generate(q);
        checkMeshValid(h.walls);
        checkMeshValid(h.details);
        checkMeshValid(h.roof);
        if (h.glass.vertexCount() > 0) checkMeshValid(h.glass);
        if (h.spec.hasOverhang) ++overhangs;
        if (h.spec.hasSolar) ++solars;
        if (h.spec.hasRoofWindow) ++roofWins;
        props += h.spec.props;
        if (h.spec.hasIvy) ++ivies;
    }
    CHECK(overhangs > 0);   // overhanging upper floors occur
    CHECK(solars > 0);      // solar panels occur
    CHECK(roofWins > 0);    // roof windows occur
    CHECK(props > 20);      // clutter props occur (flower boxes, AC, dish, firewood, line)
    CHECK(ivies > 20);      // humid climate -> ivy on most houses
    // dry climate -> no ivy
    HouseGenerator::Params q = HouseGenerator::randomParams(HouseStyle::Village, 8.f, 5u);
    BuildingContext dry;
    dry.humidity = 0.1f;
    q.context = dry;
    const HouseMesh d = gen.generate(q);
    CHECK(!d.spec.hasIvy);
    // clutter off -> no props
    HouseGenerator::Params q2 = HouseGenerator::randomParams(HouseStyle::Town, 8.f, 5u);
    q2.clutter = 0.f;
    const HouseMesh c0 = gen.generate(q2);
    CHECK(c0.spec.props == 0);
    // determinism with the new features
    const HouseMesh a = gen.generate(p);
    const HouseMesh b = gen.generate(p);
    CHECK(a.details.vertices == b.details.vertices);
    CHECK(specSignature(a.spec) == specSignature(b.spec));
}

// --- interior pipeline: floorplan, doors, windows, shell with real openings ---------------

void testInteriorPipeline() {
    HouseGenerator gen;
    HouseGenerator::Params p;
    p.style = HouseStyle::Town;
    p.width = 7.f; p.depth = 5.5f; p.floors = 2; p.seed = 42u;
    p.floorHeight = 2.8f;
    const HouseMesh hm = gen.generate(p);
    CHECK(hm.spec.hasInterior);
    const Floorplan& fp = hm.floorplan;
    const float t = hm.spec.wallThickness;
    CHECK_NEAR(t, 0.24f, 1e-6f);
    // step 1: BSP rooms tile the inner rect exactly (no gaps/overlaps -> area sum matches)
    CHECK(fp.rooms.size() >= 2);
    float area = 0.f;
    for (const PlanRoom& r : fp.rooms) area += (r.x1 - r.x0) * (r.z1 - r.z0);
    CHECK_NEAR(area, (p.width - 2.f * t) * (p.depth - 2.f * t), 0.05f);
    CHECK(fp.hallRoom >= 0 && fp.hallRoom < static_cast<int>(fp.rooms.size()));
    // hall touches the street-facing (+z) side
    CHECK(std::fabs(fp.rooms[fp.hallRoom].z1 - (p.depth * 0.5f - t)) < 1e-3f);
    // multi-storey: a stairwell room is reserved
    if (fp.rooms.size() > 2) CHECK(fp.stairRoom >= 0);
    // step 2: front door on the +z exterior wall of the hall, ground floor only
    CHECK(!fp.doors.empty());
    const PlanDoor& front = fp.doors[0];
    CHECK(front.exterior);
    CHECK_NEAR(front.fixed, p.depth * 0.5f - t * 0.5f, 1e-3f);
    CHECK(front.floor0 == 0 && front.floor1 == 0);
    CHECK(front.center >= fp.rooms[fp.hallRoom].x0 && front.center <= fp.rooms[fp.hallRoom].x1);
    // spanning tree: BFS over the interior doors from the hall reaches every room
    {
        const int n = static_cast<int>(fp.rooms.size());
        std::vector<std::vector<int>> adj(n);
        int interiorDoors = 0;
        for (const PlanDoor& d : fp.doors)
            if (!d.exterior) {
                adj[d.roomA].push_back(d.roomB);
                adj[d.roomB].push_back(d.roomA);
                ++interiorDoors;
            }
        CHECK(interiorDoors >= n - 1); // spanning tree covers all rooms
        std::vector<char> seen(n, 0);
        std::vector<int> stack{fp.hallRoom};
        seen[fp.hallRoom] = 1;
        while (!stack.empty()) {
            const int u = stack.back();
            stack.pop_back();
            for (const int v : adj[u])
                if (!seen[v]) { seen[v] = 1; stack.push_back(v); }
        }
        for (char s : seen) CHECK(s); // every room reachable from the hall
    }
    // step 3: windows only on exterior walls (|fixed| = half extent minus half thickness),
    // with min distance to corners and to the doors on the same wall
    CHECK(!fp.windows.empty());
    for (const PlanWindow& win : fp.windows) {
        const float hw = p.width * 0.5f - t * 0.5f, hd = p.depth * 0.5f - t * 0.5f;
        const bool onExt = std::fabs(std::fabs(win.fixed) - hw) < 1e-3f ||
                           std::fabs(std::fabs(win.fixed) - hd) < 1e-3f;
        CHECK(onExt);
        CHECK(win.center - win.width * 0.5f > -p.width * 0.5f + 0.4f); // corner margin
        CHECK(win.center + win.width * 0.5f < p.width * 0.5f - 0.4f + 1.f);
    }
    // min distance window<->door on the same wall
    for (const PlanWindow& win : fp.windows)
        for (const PlanDoor& d : fp.doors)
            if (d.axis == win.axis && std::fabs(d.fixed - win.fixed) < 1e-3f &&
                d.floor0 <= win.floor1 && win.floor0 <= d.floor1)
                CHECK(std::fabs(win.center - d.center) >=
                      (win.width + d.width) * 0.5f + 0.2f);
    // storage rooms get no windows
    for (const PlanWindow& win : fp.windows)
        CHECK(fp.rooms[win.room].type != RoomType::Storage);
    // step 4: shell walls carry the openings — walls mesh outer faces at |z| = depth/2,
    // interior mesh has faces inside the footprint, door leaves + glass exist
    float maxAbsZ = 0.f;
    for (std::size_t i = 0; i < hm.walls.vertexCount(); ++i)
        maxAbsZ = std::max(maxAbsZ, std::fabs(hm.walls.vertices[i * 11 + 2]));
    CHECK_NEAR(maxAbsZ, p.depth * 0.5f, 1e-3f); // outer silhouette unchanged (facade POM fits)
    checkMeshValid(hm.walls);
    checkMeshValid(hm.interior);
    checkMeshValid(hm.doors);
    checkMeshValid(hm.glass);
    CHECK(hm.interior.vertexCount() > 0);
    CHECK(hm.doors.vertexCount() >= 24); // at least one leaf box (front door)
    CHECK(hm.glass.vertexCount() >= 24 * hm.spec.windowCount); // one pane box per window (floors)
    CHECK(hm.spec.furniture > 0); // rooms got furniture (CSG sub-meshes)
    // determinism incl. the plan
    const HouseMesh hm2 = gen.generate(p);
    CHECK(hm2.interior.vertices == hm.interior.vertices);
    CHECK(hm2.doors.vertices == hm.doors.vertices);
    CHECK(hm2.floorplan.rooms.size() == fp.rooms.size());
    CHECK(hm2.floorplan.doors.size() == fp.doors.size());
}

void testInteriorModes() {
    HouseGenerator gen;
    // interior off -> old hollow shell, empty plan
    HouseGenerator::Params p;
    p.style = HouseStyle::Town;
    p.width = 6.f; p.depth = 4.5f; p.floors = 2; p.seed = 5u;
    p.interior = false;
    HouseMesh hm = gen.generate(p);
    CHECK(!hm.spec.hasInterior);
    CHECK(hm.floorplan.rooms.empty());
    CHECK(hm.interior.vertexCount() == 0 && hm.doors.vertexCount() == 0);
    CHECK(hm.walls.vertexCount() > 0);
    // highrises get real storeys too: floorplan + openings + CSG slabs on every floor
    p.interior = true;
    p.style = HouseStyle::Highrise;
    p.floors = 6;
    hm = gen.generate(p);
    CHECK(hm.spec.hasInterior);
    CHECK(hm.spec.roofType == RoofType::Flat);
    CHECK(hm.spec.windowCount > 0 && hm.spec.roomCount > 0);
    {
        float topY = 0.f; // the interior (slabs, inner walls) spans all six storeys
        for (std::size_t i = 0; i < hm.interior.vertexCount(); ++i)
            topY = std::max(topY, hm.interior.vertices[i * 11 + 1]);
        CHECK(topY > 5.f * p.floorHeight);
    }
    // footprints without a walkable room (< 1.9 m) fall back to the hollow shell ...
    p.style = HouseStyle::Village;
    p.floors = 1;
    p.width = 1.6f; p.depth = 1.6f;
    hm = gen.generate(p);
    CHECK(!hm.spec.hasInterior);
    // ... but a small cabin is already a walkable single room with a front door
    p.width = 2.0f; p.depth = 2.0f;
    hm = gen.generate(p);
    CHECK(hm.spec.hasInterior && hm.spec.roomCount == 1 && hm.spec.doorCount >= 1);
    // stairwell: upper-floor slab keeps the opening -> the interior mesh has geometry above
    // floor 0 in the stair room; just check the interior mesh spans multiple floors
    p.width = 7.f; p.depth = 5.5f; p.floors = 3;
    hm = gen.generate(p);
    CHECK(hm.spec.hasInterior);
    float maxY = 0.f;
    for (std::size_t i = 0; i < hm.interior.vertexCount(); ++i)
        maxY = std::max(maxY, hm.interior.vertices[i * 11 + 1]);
    CHECK(maxY > 2.f * p.floorHeight); // slabs/stairs reach the upper floors
}

// Every house is walkable: an exterior door, and every room reachable from the hall through the doors
// (over all styles and sizes down to a small cabin).
void testWalkable() {
    HouseGenerator gen;
    int houses = 0;
    for (int st = 0; st < 3; ++st)
        for (float size : {2.0f, 2.6f, 3.5f, 5.f, 7.5f})
            for (unsigned seed = 1; seed <= 4; ++seed) {
                HouseGenerator::Params p;
                p.style = static_cast<HouseStyle>(st);
                p.width = size;
                p.depth = size * 0.85f + 0.2f;
                p.floors = st == 2 ? 4 : 1 + static_cast<int>(seed % 2);
                p.seed = seed;
                const HouseMesh hm = gen.generate(p);
                ++houses;
                CHECK(hm.spec.hasInterior);
                const Floorplan& fp = hm.floorplan;
                bool ext = false;
                for (const PlanDoor& d : fp.doors) ext = ext || d.exterior;
                CHECK(ext);
                CHECK(fp.hallRoom >= 0);
                std::vector<char> seen(fp.rooms.size(), 0);
                std::vector<int> todo{fp.hallRoom};
                if (fp.hallRoom >= 0) seen[static_cast<std::size_t>(fp.hallRoom)] = 1;
                while (!todo.empty()) {
                    const int r = todo.back();
                    todo.pop_back();
                    for (const PlanDoor& d : fp.doors) {
                        if (d.exterior) continue;
                        const int o = d.roomA == r ? d.roomB : d.roomB == r ? d.roomA : -1;
                        if (o >= 0 && !seen[static_cast<std::size_t>(o)]) { seen[static_cast<std::size_t>(o)] = 1; todo.push_back(o); }
                    }
                }
                for (char c : seen) CHECK(c);
            }
    CHECK(houses == 60);
}

// Roof variety: town houses of a normal climate also get the barn-style gambrel roof; its mesh rises to the
// stated height and its gable ends are closed (the roof, walls and trim stay finite and non-empty).
void testGambrelRoof() {
    HouseGenerator gen;
    int counts[5] = {0, 0, 0, 0, 0};
    for (unsigned seed = 1; seed <= 120; ++seed) {
        HouseGenerator::Params p = HouseGenerator::randomParams(HouseStyle::Town, 12.f, seed);
        p.floors = 2;
        const HouseMesh hm = gen.generate(p);
        ++counts[static_cast<int>(hm.spec.roofType)];
        if (hm.spec.roofType != RoofType::Gambrel) continue;
        CHECK(hm.roof.vertexCount() > 0 && hm.roof.indices.size() % 3 == 0);
        float top = 0.f;
        for (std::size_t i = 0; i < hm.roof.vertexCount(); ++i) {
            for (int c = 0; c < 11; ++c) CHECK(std::isfinite(hm.roof.vertices[i * 11 + c]));
            top = std::max(top, hm.roof.vertices[i * 11 + 1]);
        }
        CHECK(top > hm.spec.wallHeight + 0.8f * hm.spec.roofHeight);
        CHECK(top < hm.spec.wallHeight + hm.spec.roofHeight + 0.5f);
    }
    CHECK(counts[static_cast<int>(RoofType::Gambrel)] > 0);
    CHECK(counts[static_cast<int>(RoofType::Gable)] > 0 && counts[static_cast<int>(RoofType::Hipped)] > 0);
}

// Slots + fit-out switches: furniture slots are recorded whether or not the pieces are placed, doors and
// windows can be left as bare openings, and the builders produce the parts for a later fit.
void testSlotsAndFitOut() {
    HouseGenerator gen;
    HouseGenerator::Params p;
    p.style = HouseStyle::Town;
    p.width = 8.f; p.depth = 6.5f; p.floors = 2; p.seed = 12u;
    const HouseMesh full = gen.generate(p);
    CHECK(!full.floorplan.furniture.empty());
    for (const FurnitureSlot& s : full.floorplan.furniture) {
        CHECK(s.placed);
        const PlanRoom& r = full.floorplan.rooms[static_cast<std::size_t>(s.room)];
        CHECK(s.x > r.x0 - 0.01f && s.x < r.x1 + 0.01f && s.z > r.z0 - 0.01f && s.z < r.z1 + 0.01f);
        CHECK(s.floor >= 0 && s.floor < p.floors && std::fabs(s.y - s.floor * p.floorHeight) < 1e-4f);
        CHECK(s.halfX > 0.f && s.halfZ > 0.f);
    }
    // empty house: same openings and slots, no furniture / frames / leaves / glass in the meshes
    HouseGenerator::Params q = p;
    q.furnish = false; q.fitDoors = false; q.fitWindows = false;
    const HouseMesh bare = gen.generate(q);
    CHECK(bare.spec.doorCount == full.spec.doorCount && bare.spec.windowCount == full.spec.windowCount);
    CHECK(bare.spec.furniture == 0 && full.spec.furniture > 0);
    CHECK(bare.floorplan.furniture.size() == full.floorplan.furniture.size());
    for (std::size_t i = 0; i < bare.floorplan.furniture.size(); ++i) {
        const FurnitureSlot& a = bare.floorplan.furniture[i];
        const FurnitureSlot& b = full.floorplan.furniture[i];
        CHECK(!a.placed && a.kind == b.kind && a.room == b.room && a.x == b.x && a.z == b.z && a.rotY == b.rotY);
    }
    CHECK(bare.doors.vertexCount() == 0 && bare.glass.vertexCount() < full.glass.vertexCount());
    CHECK(full.doors.vertexCount() > 0 && full.glass.vertexCount() > 0);
    CHECK(bare.interior.vertexCount() < full.interior.vertexCount());
    CHECK(bare.details.vertexCount() < full.details.vertexCount());
    // the parts for a later fit-out: every opening, every slot
    fuhgl::render::MeshData det, doorLeaves, glass;
    for (const PlanDoor& d : bare.floorplan.doors)
        HouseGenerator::buildDoor(d, bare.spec.wallThickness, p.floorHeight, det, doorLeaves);
    for (const PlanWindow& w : bare.floorplan.windows)
        HouseGenerator::buildWindow(w, bare.spec.wallThickness, p.floorHeight, det, glass, true);
    CHECK(det.vertexCount() > 0 && doorLeaves.vertexCount() > 0 && glass.vertexCount() > 0);
    // all pieces are inside their stated footprint
    for (int k = 0; k <= static_cast<int>(FurnitureKind::Toilet); ++k) {
        const FurnitureKind kind = static_cast<FurnitureKind>(k);
        const fuhgl::render::MeshData m = HouseGenerator::buildFurniture(kind);
        const fuhgl::math::Vec2 he = HouseGenerator::furnitureHalfExtents(kind);
        CHECK(m.vertexCount() > 0);
        for (std::size_t i = 0; i < m.vertexCount(); ++i) {
            CHECK(std::fabs(m.vertices[i * 11]) <= he.x + 0.02f);
            CHECK(std::fabs(m.vertices[i * 11 + 2]) <= he.y + 0.02f);
            CHECK(m.vertices[i * 11 + 1] >= -0.01f);
        }
    }
    // determinism of the default path: the switches default to the old behaviour
    const HouseMesh again = gen.generate(p);
    CHECK(again.walls.vertices == full.walls.vertices && again.interior.vertices == full.interior.vertices);
}

} // namespace

// --- realism pass: metric UVs, gable walls, environment-aware materials, texture sets --------

void testMetricUVsAndGables() {
    HouseGenerator gen;
    HouseGenerator::Params p;
    p.style = HouseStyle::Village;
    p.width = 7.f; p.depth = 5.5f; p.floors = 2; p.seed = 11u;
    p.facade = FacadeMaterial::Brick;
    p.warpAmount = 0.f; // straight walls: exact UV checks
    const HouseMesh hm = gen.generate(p);
    const fuhgl::math::Vec2 tile = facadeTileMeters(FacadeMaterial::Brick);
    // every front-facing (+z) wall vertex: u = x / tile.x, v = y / tile.y (metric, never 0..1 per quad)
    int front = 0;
    for (std::size_t i = 0; i < hm.walls.vertexCount(); ++i) {
        const float* v = &hm.walls.vertices[i * 11];
        if (v[5] < 0.99f) continue;
        ++front;
        CHECK_NEAR(v[9], v[0] / tile.x, 1e-3f);
        CHECK_NEAR(v[10], v[1] / tile.y, 1e-3f);
    }
    CHECK(front > 0);
    // the wall shell reaches above the eave: gable ends are facade (walls mesh), not roof tiles
    float wallTop = 0.f;
    for (std::size_t i = 0; i < hm.walls.vertexCount(); ++i)
        wallTop = std::max(wallTop, hm.walls.vertices[i * 11 + 1]);
    if (hm.spec.roofType == RoofType::Gable || hm.spec.roofType == RoofType::Shed)
        CHECK(wallTop > hm.spec.wallHeight + 0.3f);
    // roof UVs: metric along the slope (span of u over the roof ~ roof width / tile)
    const fuhgl::math::Vec2 rt = roofTileMeters(hm.spec.roofMaterial);
    float umin = 1e9f, umax = -1e9f;
    for (std::size_t i = 0; i < hm.roof.vertexCount(); ++i) {
        umin = std::min(umin, hm.roof.vertices[i * 11 + 9]);
        umax = std::max(umax, hm.roof.vertices[i * 11 + 9]);
    }
    CHECK(umax - umin > p.width / rt.x * 0.9f);
}

void testEnvironmentMaterials() {
    // hot + humid "paradise": timber / plaster, never massive stone, tropical roofs; stilts by
    // the water are timber piles (no stone block)
    int stone = 0, thatch = 0, wood = 0;
    HouseGenerator gen;
    for (unsigned seed = 1; seed <= 60; ++seed) {
        BuildingContext c;
        c.temperature = 0.85f; c.humidity = 0.8f; c.precipitation = 0.7f;
        c.biome = static_cast<int>(seed % 10); // any biome: the climate wins
        const FacadeMaterial f = HouseGenerator::resolveFacadeMaterial(c, seed);
        if (f == FacadeMaterial::Stone) ++stone;
        if (f == FacadeMaterial::Wood) ++wood;
        if (HouseGenerator::resolveRoofMaterial(f, RoofType::Gable, c, seed) == RoofMaterial::Thatch) ++thatch;
    }
    CHECK(stone == 0);
    CHECK(wood > 20);
    CHECK(thatch > 0);
    // cold rock: stone + slate
    BuildingContext rock;
    rock.temperature = 0.2f; rock.biome = 8;
    CHECK(HouseGenerator::resolveFacadeMaterial(rock, 3u) == FacadeMaterial::Stone);
    CHECK(HouseGenerator::resolveRoofMaterial(FacadeMaterial::Stone, RoofType::Gable, rock, 3u) == RoofMaterial::Slate);
    CHECK(HouseGenerator::resolveRoofMaterial(FacadeMaterial::Brick, RoofType::Flat, rock, 3u) == RoofMaterial::Membrane);
    // tropical pile dwelling: timber piles + deck, nothing in the walls below the floor
    HouseGenerator::Params p;
    p.style = HouseStyle::Village;
    p.width = 6.f; p.depth = 5.f; p.floors = 1; p.seed = 4u;
    p.context.temperature = 0.85f; p.context.humidity = 0.8f; p.context.waterProximity = 0.9f;
    p.context.localMaterial = LocalMaterial::Wood;
    const HouseMesh hm = gen.generate(p);
    CHECK(hm.spec.onStilts && hm.spec.facade == FacadeMaterial::Wood);
    float wallMinY = 1e9f;
    for (std::size_t i = 0; i < hm.walls.vertexCount(); ++i) wallMinY = std::min(wallMinY, hm.walls.vertices[i * 11 + 1]);
    CHECK(wallMinY >= hm.spec.stiltHeight - 1e-3f); // no stone foundation block in the facade
    // cold timber: log construction with crossed log ends
    p.context.temperature = 0.3f; p.context.waterProximity = 0.f;
    CHECK(gen.generate(p).spec.logCorners);
}

void testMaterialTextureSets() {
    for (int m = 0; m < 6; ++m) {
        const MaterialTextureSet f = makeFacadeTextures(static_cast<FacadeMaterial>(m), 128);
        const MaterialTextureSet r = makeRoofTextures(static_cast<RoofMaterial>(m), 128);
        for (const MaterialTextureSet* t : {&f, &r}) {
            CHECK(t->size == 128);
            CHECK(t->albedo.size() == 128u * 128u * 4u && t->height.size() == t->albedo.size() &&
                  t->normal.size() == t->albedo.size());
            CHECK(t->tileMeters.x > 0.f && t->tileMeters.y > 0.f && t->parallaxScale > 0.f);
            int hmin = 255, hmax = 0;
            for (std::size_t i = 0; i < t->height.size(); i += 4) {
                hmin = std::min<int>(hmin, t->height[i]);
                hmax = std::max<int>(hmax, t->height[i]);
            }
            CHECK(hmax - hmin > 20); // real relief for POM
            // seamless tiling: the wrap-around step (last -> first column) is no larger than the
            // largest step inside the tile
            double wrap = 0, inner = 0;
            for (int y = 0; y < 128; ++y) {
                const auto H = [&](int x) { return static_cast<double>(t->height[(static_cast<std::size_t>(y) * 128 + x) * 4]); };
                wrap = std::max(wrap, std::fabs(H(127) - H(0)));
                for (int x = 0; x + 1 < 128; ++x) inner = std::max(inner, std::fabs(H(x + 1) - H(x)));
            }
            CHECK(wrap <= inner + 1.0);
        }
    }
    // brick: 25 x 7.5 cm bricks -> 8 x 8 per 2.0 x 0.6 m tile
    CHECK_NEAR(facadeTileMeters(FacadeMaterial::Brick).x / 8.f, 0.25f, 1e-4f);
    CHECK_NEAR(facadeTileMeters(FacadeMaterial::Brick).y / 8.f, 0.075f, 1e-4f);
    // determinism
    CHECK(makeFacadeTextures(FacadeMaterial::Wood, 32).albedo == makeFacadeTextures(FacadeMaterial::Wood, 32).albedo);
}

void testEraRules() {
    // the same 120 sites (styles incl. Highrise, all densities / wealth / climates) per era
    CHECK(std::string(eraName(Era::Medieval)) == "medieval");
    Era e = Era::Modern;
    CHECK(eraFromName("antique", e) && e == Era::Antique);
    CHECK(!eraFromName("futuristic", e));
    HouseGenerator gen;
    int modernModern = 0; // modern installations seen in the modern era (the rules must remove them)
    for (Era era : {Era::Modern, Era::Medieval, Era::Antique}) {
        int gable = 0, total = 0;
        for (unsigned i = 0; i < 120; ++i) {
            BuildingContext ctx;
            ctx.era = era;
            ctx.temperature = (i % 7) / 6.f;
            ctx.humidity = (i % 5) / 4.f;
            ctx.precipitation = (i % 3) / 2.f;
            ctx.wealth = (i % 11) / 10.f;
            ctx.density = (i % 13) / 12.f;
            const HouseStyle style = i % 3 == 0 ? HouseStyle::Highrise : (i % 3 == 1 ? HouseStyle::Town : HouseStyle::Village);
            HouseGenerator::Params hp = HouseGenerator::randomParams(style, 10.f, 100u + i, ctx);
            hp.interior = false;
            const HouseMesh hm = gen.generate(hp);
            const HouseSpec& sp = hm.spec;
            CHECK(sp.context.era == era);
            ++total;
            const bool modernStuff = sp.hasSolar || sp.hasGarage || sp.hasShopFront || sp.hasGutter || sp.hasRoofWindow;
            if (era == Era::Modern) {
                if (modernStuff) ++modernModern;
                continue;
            }
            CHECK(!modernStuff);
            CHECK(sp.facade != FacadeMaterial::Concrete);
            CHECK(sp.roofMaterial != RoofMaterial::Metal && sp.roofMaterial != RoofMaterial::Membrane);
            if (era == Era::Medieval) {
                CHECK(sp.floors <= 4);
            } else {
                CHECK(sp.floors <= 3);
                CHECK(sp.facade == FacadeMaterial::Plaster || sp.facade == FacadeMaterial::Stone ||
                      sp.facade == FacadeMaterial::Adobe);
                CHECK(sp.roofMaterial == RoofMaterial::ClayTiles);
                CHECK(sp.roofType == RoofType::Hipped || sp.roofType == RoofType::Flat);
                if (sp.roofType != RoofType::Flat) CHECK(sp.roofHeight <= hp.depth * 0.5f * 0.36f + 0.2f + 1e-4f);
            }
            if (sp.roofType == RoofType::Gable) ++gable;
        }
        CHECK(total == 120);
    }
    CHECK(modernModern > 20); // the modern rules really produce these installations
    // determinism per era
    BuildingContext ctx;
    ctx.era = Era::Medieval;
    const HouseGenerator::Params hp = HouseGenerator::randomParams(HouseStyle::Town, 10.f, 7u, ctx);
    CHECK(gen.generate(hp).walls.vertices == gen.generate(hp).walls.vertices);
}

void runProceduralHouseTests() {
    testValidityAndDeterminism();
    testVariantRichness();
    testStyles();
    testWallJitterAndFacade();
    testClimateRules();
    testMaterialRules();
    testSocioEconomyRules();
    testStilts();
    testOrganicFeatures();
    testInteriorPipeline();
    testInteriorModes();
    testMetricUVsAndGables();
    testEnvironmentMaterials();
    testMaterialTextureSets();
    testEraRules();
    testWalkable();
    testSlotsAndFitOut();
    testGambrelRoof();
}
