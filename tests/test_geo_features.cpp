// Geo import step 2: OpenStreetMap rivers, lakes and roads on imported terrain
// (parsing, coordinate mapping, clipping, river/lake water, fixed roads with bridges).

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/procedural/geo_features.hpp>
#include <fuhglgraphics/procedural/heightmap_import.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>

#include <cmath>
#include <memory>
#include <string>

using namespace fuhglgraphics;
using fuhgl::math::Vec2;

namespace {

/// A 129x129 DEM, 4 m per pixel (512 m wide): falls to the south, with a valley along x = 64.
std::shared_ptr<procedural::ImportedHeightmap> valleyDem() {
    auto hm = std::make_shared<procedural::ImportedHeightmap>();
    hm->width = 129;
    hm->height = 129;
    hm->metersPerPixel = 4.f;
    hm->meters.resize(129u * 129u);
    for (int y = 0; y < 129; ++y)
        for (int x = 0; x < 129; ++x)
            hm->meters[static_cast<std::size_t>(x) + 129u * y] =
                800.f - 0.1f * (4.f * y) + 0.08f * std::fabs(4.f * (x - 64));
    hm->minMeters = 800.f - 51.2f;
    hm->maxMeters = 800.f + 0.08f * 256.f;
    return hm;
}

const char* kFeatures = R"({
  "format":"fuhgl-geo-features","version":1,"coordinates":"heightmap-pixels",
  "heightmapWidth":129,"heightmapHeight":129,"attribution":"test",
  "rivers":[{"waterway":"river","name":"Testach","width":12,"tunnel":false,
             "points":[[64,4],[64.5,40],[63.5,80],[64,110]]},
            {"waterway":"stream","name":"","width":0,"tunnel":true,"points":[[10,10],[20,20]]}],
  "lakes":[{"name":"Testsee","rings":[[[44,104],[84,104],[84,126],[44,126],[44,104]]]}],
  "roads":[{"highway":"secondary","name":"West","bridge":false,"tunnel":false,"points":[[6,50],[57,50]]},
           {"highway":"secondary","name":"Bridge","bridge":true,"tunnel":false,"points":[[57,50],[71,50]]},
           {"highway":"secondary","name":"East","bridge":false,"tunnel":false,"points":[[71,50],[124,50]]},
           {"highway":"residential","name":"","bridge":false,"tunnel":false,"points":[[100,8],[100,98]]},
           {"highway":"footway","footway":"sidewalk","name":"","points":[[30,20],[30,60]]},
           {"highway":"primary","name":"Tunnel","tunnel":true,"points":[[20,90],[40,90]]}],
  "buildings":[{"building":"house","name":"","levels":3,"height":0,"roofShape":"","ring":[[20,44],[23,44],[23,47],[20,47],[20,44]]},
               {"building":"yes","name":"","levels":0,"height":0,"roofShape":"","ring":[[30,40],[36,40],[36,42],[32,42],[32,46],[30,46],[30,40]]},
               {"building":"shed","name":"","levels":0,"height":0,"roofShape":"","ring":[[64,30],[66,30],[66,32],[64,32],[64,30]]},
               {"building":"kiosk","name":"","levels":0,"height":0,"roofShape":"","ring":[[40,20],[40.3,20],[40.3,20.3],[40,20.3]]}],
  "landuse":[{"kind":"forest","rings":[[[4,58],[44,58],[44,100],[4,100],[4,58]]]},
             {"kind":"meadow","rings":[[[80,58],[120,58],[120,100],[80,100],[80,58]]]},
             {"kind":"rock","rings":[[[106,4],[126,4],[126,30],[106,30],[106,4]]]},
             {"kind":"skatepark","rings":[[[0,0],[2,0],[2,2],[0,2]]]}]
})";

void testParse() {
    procedural::GeoFeatures f;
    std::string err;
    CHECK(procedural::parseGeoFeatures(kFeatures, f, &err));
    CHECK(f.rivers.size() == 2u);
    CHECK(f.lakes.size() == 1u);
    CHECK(f.roads.size() == 6u);
    CHECK(f.attribution == "test");
    CHECK(f.rivers[0].name == "Testach" && f.rivers[0].points.size() == 4u);
    CHECK_NEAR(f.rivers[0].widthMeters, 12.f, 1e-6);
    CHECK(f.rivers[1].tunnel);
    CHECK(f.roads[1].bridge);
    CHECK(f.roads[4].footway == "sidewalk");
    CHECK(f.lakes[0].rings.size() == 1u && f.lakes[0].rings[0].size() == 5u);
    CHECK(f.buildings.size() == 4u);
    CHECK(f.landuse.size() == 4u);
    CHECK(f.buildings[0].levels == 3 && f.buildings[0].type == "house");
    CHECK(f.landuse[0].kind == "forest");
    CHECK(procedural::geoLanduseFromName("forest") == procedural::GeoLanduse::Forest);
    CHECK(procedural::geoLanduseFromName("skatepark") == procedural::GeoLanduse::None);
    procedural::GeoBuilding gbt;
    gbt.levels = 3;
    CHECK(procedural::geoBuildingFloors(gbt) == 3);
    gbt.levels = 0;
    gbt.heightMeters = 12.f;
    CHECK(procedural::geoBuildingFloors(gbt) == 4);
    gbt.heightMeters = 0.f;
    gbt.type = "garage";
    CHECK(procedural::geoBuildingFloors(gbt) == 1);
    gbt.type = "yes";
    CHECK(procedural::geoBuildingFloors(gbt) == 2);
    gbt.type = "apartments";
    CHECK(procedural::geoBuildingFloors(gbt) == 4);
    CHECK(!procedural::parseGeoFeatures(R"({"format":"geojson"})", f, &err));
    CHECK(!procedural::parseGeoFeatures("{", f, &err));
    CHECK(!procedural::loadGeoFeatures("does_not_exist_geo.json", f, &err));

    CHECK(procedural::roadClassOfHighway("primary") == procedural::RoadClass::Highway);
    CHECK(procedural::roadClassOfHighway("residential") == procedural::RoadClass::Country);
    CHECK(procedural::roadClassOfHighway("footway") == procedural::RoadClass::Trail);
    procedural::GeoFeatures g;
    CHECK(procedural::parseGeoFeatures(kFeatures, g));
    CHECK(!procedural::skipGeoRoad(g.roads[0]));
    CHECK(procedural::skipGeoRoad(g.roads[4])); // sidewalk
    CHECK(procedural::skipGeoRoad(g.roads[5])); // tunnel
    // paving and width
    procedural::GeoLine gl;
    gl.type = "residential";
    CHECK(procedural::geoRoadPaved(gl));
    CHECK_NEAR(procedural::geoRoadWidthMeters(gl), 5.5f, 1e-6);
    gl.surface = "gravel";
    CHECK(!procedural::geoRoadPaved(gl));
    gl.type = "track";
    gl.surface.clear();
    CHECK(!procedural::geoRoadPaved(gl));
    gl.type = "footway";
    CHECK(procedural::geoRoadPaved(gl));
    gl.type = "path";
    gl.surface = "asphalt";
    CHECK(procedural::geoRoadPaved(gl));
    gl.lanes = 2;
    CHECK_NEAR(procedural::geoRoadWidthMeters(gl), 6.f, 1e-6);
    gl.widthMeters = 40.f;
    CHECK_NEAR(procedural::geoRoadWidthMeters(gl), 25.f, 1e-6);
    CHECK_NEAR(procedural::defaultWaterwayWidth("river"), 20.f, 1e-6);
    CHECK_NEAR(procedural::defaultWaterwayWidth("ditch"), 1.5f, 1e-6);
}

void testMappingAndClip() {
    procedural::ImportedHeightmap hm;
    hm.width = 201;
    hm.height = 101; // center crop: columns 50..150
    hm.meters.assign(201u * 101u, 0.f);
    const Vec2 a = procedural::importedPixelToWorld(hm, 100.f, {50.f, 0.f});
    const Vec2 b = procedural::importedPixelToWorld(hm, 100.f, {150.f, 100.f});
    const Vec2 c = procedural::importedPixelToWorld(hm, 100.f, {100.f, 50.f});
    CHECK_NEAR(a.x, -50.f, 1e-4);
    CHECK_NEAR(a.y, -50.f, 1e-4);
    CHECK_NEAR(b.x, 50.f, 1e-4);
    CHECK_NEAR(b.y, 50.f, 1e-4);
    CHECK_NEAR(c.x, 0.f, 1e-4);
    CHECK_NEAR(c.y, 0.f, 1e-4);

    // in -> out -> in: two pieces, cut at the border, flags carried
    const std::vector<Vec2> line{{0.f, 0.f}, {20.f, 0.f}, {20.f, 5.f}, {0.f, 5.f}};
    const std::vector<char> flags{1, 0, 0, 1};
    std::vector<std::vector<char>> outFlags;
    const auto pieces = procedural::clipPolylineToSquare(line, 10.f, &flags, &outFlags);
    CHECK(pieces.size() == 2u);
    if (pieces.size() == 2u) {
        CHECK_NEAR(pieces[0].back().x, 10.f, 1e-4);
        CHECK_NEAR(pieces[1].front().x, 10.f, 1e-4);
        CHECK(outFlags[0].front() == 1);
        CHECK(outFlags[1].back() == 1);
        CHECK(outFlags[0].size() == pieces[0].size());
    }
    CHECK(procedural::clipPolylineToSquare({{20.f, 20.f}, {30.f, 20.f}}, 10.f).empty());
}

procedural::WorldGenParams geoParams(std::shared_ptr<const procedural::ImportedHeightmap> hm,
                                     std::shared_ptr<const procedural::GeoFeatures> f) {
    procedural::WorldGenParams p = procedural::importedTerrainParams(std::move(hm), 3u);
    p.worldSize = 512.f; // real scale: 1 unit = 1 m
    p.terrainGrid = 129;
    p.geoFeatures = std::move(f);
    p.settlementCount = 0;
    p.treeCount = 30;
    p.bushCount = 30;
    p.rockCount = 10;
    p.stopAfter = procedural::WorldStage::Settlements;
    return p;
}

void testGeoWorld() {
    const auto hm = valleyDem();
    auto f = std::make_shared<procedural::GeoFeatures>();
    CHECK(procedural::parseGeoFeatures(kFeatures, *f));
    const procedural::GeneratedWorld w = procedural::generateWorld(geoParams(hm, f));
    const int g = w.gridW;
    CHECK(g == 129);
    CHECK(w.waterMask.size() == static_cast<std::size_t>(g) * g);

    // river: one traced river (the tunnel stream is skipped), surface never rises downstream
    CHECK(w.geoRivers.size() == 1u);
    if (!w.geoRivers.empty()) {
        const auto& r = w.geoRivers[0];
        CHECK(r.path.size() > 20u);
        bool monotone = true;
        for (std::size_t i = 1; i < r.path.size(); ++i)
            monotone = monotone && r.path[i].pos.y <= r.path[i - 1].pos.y + 1e-4f;
        CHECK(monotone);
        CHECK(r.surface.vertexCount() > 0u);
        CHECK(r.drop > 0.f);
        // the river ends at the lake (pixel row ~104), not at its last OSM point (row 110)
        CHECK(r.mouth.z < procedural::importedPixelToWorld(*hm, 512.f, {64.f, 108.f}).y);
        // bed carved below the water surface, cells marked as water
        const Vec2 mid = procedural::importedPixelToWorld(*hm, 512.f, {64.f, 60.f});
        float surface = 0.f;
        for (const auto& pt : r.path)
            if (std::fabs(pt.pos.z - mid.y) < 3.f) surface = pt.pos.y;
        CHECK(w.heightAt(mid.x, mid.y) < surface);
        const int ci = static_cast<int>((mid.x + 256.f) / 4.f + 0.5f), cj = static_cast<int>((mid.y + 256.f) / 4.f + 0.5f);
        CHECK(w.waterMask[static_cast<std::size_t>(ci) + static_cast<std::size_t>(g) * cj] == 1);
        CHECK(w.biome[static_cast<std::size_t>(ci) + static_cast<std::size_t>(g) * cj] ==
              static_cast<unsigned char>(procedural::Biome::Ocean));
    }

    // lake: flat surface, basin below it, surface mesh
    CHECK(w.geoLakes.size() == 1u);
    if (!w.geoLakes.empty()) {
        const auto& lake = w.geoLakes[0];
        CHECK(lake.name == "Testsee");
        CHECK(lake.surface.indices.size() >= 6u);
        const Vec2 c = procedural::importedPixelToWorld(*hm, 512.f, {64.f, 115.f});
        CHECK(w.heightAt(c.x, c.y) < lake.level - 0.2f);
        for (std::size_t v = 0; v < lake.surface.vertexCount(); ++v)
            CHECK_NEAR(lake.surface.vertices[v * 11 + 1], lake.level, 1e-4);
    }

    // roads: the OSM network is drawn (no settlements), the bridge way crosses the river
    CHECK(w.roads.vertexCount() > 0u);
    CHECK(w.roadMask.size() == static_cast<std::size_t>(g) * g);
    const Vec2 onRoad = procedural::importedPixelToWorld(*hm, 512.f, {100.f, 30.f});
    const int ri = static_cast<int>((onRoad.x + 256.f) / 4.f + 0.5f), rj = static_cast<int>((onRoad.y + 256.f) / 4.f + 0.5f);
    CHECK(w.roadMask[static_cast<std::size_t>(ri) + static_cast<std::size_t>(g) * rj] > 0.5f);
    const Vec2 sidewalk = procedural::importedPixelToWorld(*hm, 512.f, {30.f, 40.f});
    const int si = static_cast<int>((sidewalk.x + 256.f) / 4.f + 0.5f), sj = static_cast<int>((sidewalk.y + 256.f) / 4.f + 0.5f);
    CHECK(w.roadMask[static_cast<std::size_t>(si) + static_cast<std::size_t>(g) * sj] < 0.05f); // skipped
    CHECK(w.bridges.vertexCount() > 0u);
    bool bridgeOverRiver = false;
    for (std::size_t i = 0; i < w.bridgeMask.size(); ++i) bridgeOverRiver = bridgeOverRiver || (w.bridgeMask[i] && w.waterMask[i]);
    CHECK(bridgeOverRiver);

    // buildings: house + L-shape placed (the shed in the river and the tiny kiosk skipped),
    // the house's front door faces the road to its south (+z: rotY ~ 0), it stands on the ground
    CHECK(w.buildings.size() == 2u);
    if (w.buildings.size() == 2u) {
        const auto& h = w.buildings[0];
        const Vec2 c = procedural::importedPixelToWorld(*hm, 512.f, {21.5f, 45.5f});
        CHECK_NEAR(h.position.x, c.x, 0.5);
        CHECK_NEAR(h.position.z, c.y, 0.5);
        CHECK(std::cos(h.rotY) > 0.7f);
        CHECK_NEAR(h.position.y, w.heightAt(h.position.x, h.position.z), 0.05);
        CHECK(h.mesh.vertexCount() > 0u && h.roofMesh.vertexCount() > 0u);
        CHECK(h.interiorMesh.vertexCount() == 0u); // geoBuildingInteriors off
        CHECK_NEAR(h.scale, 1.f, 1e-6);
    }
    // land use: codes, biome, ground cover
    CHECK(w.landuse.size() == static_cast<std::size_t>(g) * g);
    auto cellOf = [&](float px, float py) {
        const Vec2 c = procedural::importedPixelToWorld(*hm, 512.f, {px, py});
        const int i = static_cast<int>((c.x + 256.f) / 4.f + 0.5f), j = static_cast<int>((c.y + 256.f) / 4.f + 0.5f);
        return static_cast<std::size_t>(i) + static_cast<std::size_t>(g) * j;
    };
    CHECK(w.landuse[cellOf(20.f, 80.f)] == static_cast<unsigned char>(procedural::GeoLanduse::Forest));
    CHECK(w.biome[cellOf(20.f, 80.f)] == static_cast<unsigned char>(procedural::Biome::Forest));
    CHECK(w.landuse[cellOf(100.f, 80.f)] == static_cast<unsigned char>(procedural::GeoLanduse::Meadow));
    CHECK(w.landuse[cellOf(116.f, 15.f)] == static_cast<unsigned char>(procedural::GeoLanduse::Rock));
    CHECK(w.splatmap[cellOf(116.f, 15.f) * 4 + 1] > 200);
    CHECK(w.landuse[cellOf(60.f, 20.f)] == 0);

    // deterministic
    const procedural::GeneratedWorld again = procedural::generateWorld(geoParams(hm, f));
    CHECK(again.heightmap == w.heightmap);
    CHECK(again.roads.vertices == w.roads.vertices);

    // switches: no water/roads from OSM when turned off; without features nothing changes
    procedural::WorldGenParams off = geoParams(hm, f);
    off.geoRivers = false;
    off.geoLakes = false;
    off.geoRoads = false;
    const procedural::GeneratedWorld none = procedural::generateWorld(off);
    CHECK(none.geoRivers.empty() && none.geoLakes.empty());
    CHECK(none.roads.vertexCount() == 0u);
    procedural::WorldGenParams plain = geoParams(hm, nullptr);
    const procedural::GeneratedWorld bare = procedural::generateWorld(plain);
    CHECK(bare.waterMask.empty());
    CHECK(bare.heightmap == none.heightmap);

    // settlements + full pipeline on top of the OSM network
    procedural::WorldGenParams full = geoParams(hm, f);
    full.settlementCount = 2;
    full.stopAfter = procedural::WorldStage::Done;
    const procedural::GeneratedWorld all = procedural::generateWorld(full);
    CHECK(!all.cancelled);
    CHECK(all.roads.vertexCount() >= w.roads.vertexCount());
    // no tree stands in the river or the lake
    int wet = 0;
    for (const auto& t : all.trees) {
        const int ti = static_cast<int>((t.position.x + 256.f) / 4.f + 0.5f);
        const int tj = static_cast<int>((t.position.z + 256.f) / 4.f + 0.5f);
        if (ti >= 0 && tj >= 0 && ti < g && tj < g && all.waterMask[static_cast<std::size_t>(ti) + static_cast<std::size_t>(g) * tj]) ++wet;
    }
    CHECK(wet == 0);
    // land use drives the woods: far more trees in the forest than on the same-size meadow
    int inForest = 0, onMeadow = 0;
    const Vec2 f0 = procedural::importedPixelToWorld(*hm, 512.f, {4.f, 58.f}), f1 = procedural::importedPixelToWorld(*hm, 512.f, {44.f, 100.f});
    const Vec2 m0 = procedural::importedPixelToWorld(*hm, 512.f, {80.f, 58.f}), m1 = procedural::importedPixelToWorld(*hm, 512.f, {120.f, 100.f});
    for (const auto& t : all.trees) {
        if (t.position.x > f0.x && t.position.x < f1.x && t.position.z > f0.y && t.position.z < f1.y) ++inForest;
        if (t.position.x > m0.x && t.position.x < m1.x && t.position.z > m0.y && t.position.z < m1.y) ++onMeadow;
    }
    CHECK(inForest > 3 * onMeadow);
    CHECK(inForest > 5);
    // switches off: no OSM houses / land use
    procedural::WorldGenParams noB = geoParams(hm, f);
    noB.geoBuildings = false;
    noB.geoLanduse = false;
    const procedural::GeneratedWorld nb = procedural::generateWorld(noB);
    CHECK(nb.buildings.empty());
    CHECK(nb.landuse.empty());
}

void testSnowline() {
    const auto hm = valleyDem(); // 749 .. 820 m: no snow at a 2300 m snowline
    procedural::WorldGenParams p = geoParams(hm, nullptr);
    p.stopAfter = procedural::WorldStage::Climate;
    const procedural::GeneratedWorld w = procedural::generateWorld(p);
    int snow = 0;
    for (std::size_t i = 0; i < w.splatmap.size(); i += 4) snow += w.splatmap[i + 3] > 10 ? 1 : 0;
    CHECK(snow == 0);
    p.importedSnowlineMeters = 760.f; // snowline inside the range: the upper part is white
    const procedural::GeneratedWorld s = procedural::generateWorld(p);
    snow = 0;
    for (std::size_t i = 0; i < s.splatmap.size(); i += 4) snow += s.splatmap[i + 3] > 10 ? 1 : 0;
    CHECK(snow > 0);
}

} // namespace

void testPavedFixedRoad() {
    // flat 129x129 terrain (0.5 m cells), 64 x 64 world units: one paved 6 m street, one track
    const int n = 129;
    std::vector<float> hm(static_cast<std::size_t>(n) * n, 0.5f);
    procedural::RoadInput in;
    in.heightmap = &hm;
    in.gridW = in.gridH = n;
    in.sizeX = in.sizeZ = 64.f;
    in.heightScale = 10.f;
    in.waterLevel = 0.f;
    procedural::FixedRoad street;
    street.points = {{-30.f, -10.f}, {30.f, -10.f}};
    street.paved = true;
    street.width = 6.f;
    procedural::FixedRoad track;
    track.points = {{-30.f, 12.f}, {30.f, 12.f}};
    in.fixedRoads = {street, track};
    procedural::RoadGenParams rp;
    procedural::RoadGenerator gen;
    procedural::RoadNetwork net = gen.generate(in, rp);
    CHECK(net.paths.size() == 2u);
    if (net.paths.size() != 2u) return;
    CHECK(net.paths[0].paved && !net.paths[1].paved);
    CHECK_NEAR(procedural::roadPathHalfWidth(rp, net.paths[0]), 3.f, 1e-6);
    CHECK_NEAR(procedural::roadPathHalfWidth(rp, net.paths[1]), rp.countryWidth * 0.5f, 1e-6);
    auto at = [&](const std::vector<float>& m, float x, float z) {
        const int gx = static_cast<int>((x / 64.f + 0.5f) * (n - 1) + 0.5f);
        const int gz = static_cast<int>((z / 64.f + 0.5f) * (n - 1) + 0.5f);
        return m[static_cast<std::size_t>(gx) + static_cast<std::size_t>(n) * gz];
    };
    // no wheel ruts on the paved street, ruts on the track
    float rutStreet = 0.f, rutTrack = 0.f;
    for (int z = 0; z < n; ++z)
        for (int x = 0; x < n; ++x) {
            const float wz = (static_cast<float>(z) / (n - 1) - 0.5f) * 64.f;
            const float r = net.rutMask[static_cast<std::size_t>(x) + static_cast<std::size_t>(n) * z];
            if (std::fabs(wz + 10.f) < 5.f) rutStreet = std::max(rutStreet, r);
            if (std::fabs(wz - 12.f) < 5.f) rutTrack = std::max(rutTrack, r);
        }
    CHECK(rutStreet == 0.f);
    CHECK(rutTrack > 0.5f);
    // the 6 m street covers 2.5 m off its center, the 3.6 m track does not
    CHECK(at(net.mask, 0.f, -10.f + 2.5f) > 0.9f);
    CHECK(at(net.mask, 0.f, 12.f + 2.5f) < 0.9f);
    gen.buildGeometry(net, in, rp);
    CHECK(net.roadMesh.vertexCount() > 0u);
    // the street ribbon is dark asphalt (modern era)
    float darkest = 1.f;
    for (std::size_t i = 0; i < net.roadMesh.vertexCount(); ++i) {
        const float* v = &net.roadMesh.vertices[i * fuhgl::render::MeshData::kFloatsPerVertex];
        if (std::fabs(v[2] + 10.f) < 1.f) darkest = std::min(darkest, v[6]); // z, red
    }
    CHECK(darkest < 0.2f);
}

void runGeoFeaturesTests() {
    testParse();
    testMappingAndClip();
    testGeoWorld();
    testSnowline();
    testPavedFixedRoad();
}
