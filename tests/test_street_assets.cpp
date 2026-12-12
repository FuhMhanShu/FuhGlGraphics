// Unit tests for the street asset kit (label "unit"): street POM texture sets (sizes, real
// relief, determinism), every asset generator (non-empty, valid indices, finite unit normals,
// determinism), light hints (lamps, hazards, police beacons, shed windows), the slot routing
// (burnt car without glass, broken lamp without glow) and the sign images (sizes, row 0 =
// bottom of the bus-stop disc).

#include "test_framework.hpp"

#include <fuhglgraphics/procedural/street_assets.hpp>
#include <fuhglgraphics/procedural/street_materials.hpp>

#include <cmath>
#include <functional>
#include <vector>

using namespace fuhglgraphics::procedural;

namespace {

bool validMesh(const fuhgl::render::MeshData& m) {
    if (m.vertices.size() % 11 != 0) return false;
    const std::size_t n = m.vertices.size() / 11;
    for (unsigned i : m.indices)
        if (i >= n) return false;
    if (m.indices.size() % 3 != 0) return false;
    for (std::size_t v = 0; v < n; ++v) {
        const float* p = &m.vertices[v * 11];
        for (int k = 0; k < 11; ++k)
            if (!std::isfinite(p[k])) return false;
        if (std::fabs(std::sqrt(p[3] * p[3] + p[4] * p[4] + p[5] * p[5]) - 1.f) > 1e-3f) return false;
    }
    return true;
}

bool validAsset(const StreetAsset& a) {
    for (const auto& s : a.slots)
        if (!validMesh(s)) return false;
    return a.vertexCount() > 0;
}

int countLights(const StreetAsset& a, StreetLightHint::Kind k) {
    int n = 0;
    for (const StreetLightHint& h : a.lights) n += h.kind == k ? 1 : 0;
    return n;
}

void testStreetTextures() {
    for (int i = 0; i < static_cast<int>(StreetSurface::Count); ++i) {
        const StreetSurface s = static_cast<StreetSurface>(i);
        const MaterialTextureSet t = makeStreetTextures(s, 64, 3u);
        CHECK(t.size == 64);
        CHECK(t.albedo.size() == 64u * 64u * 4u && t.height.size() == t.albedo.size() && t.normal.size() == t.albedo.size());
        CHECK(t.parallaxScale > 0.f && t.roughness > 0.f);
        CHECK(streetTileMeters(s).x > 0.f && streetTileMeters(s).y > 0.f);
        CHECK(streetSurfaceName(s) != nullptr);
        int hmin = 255, hmax = 0;
        for (std::size_t k = 0; k < t.height.size(); k += 4) {
            hmin = std::min<int>(hmin, t.height[k]);
            hmax = std::max<int>(hmax, t.height[k]);
        }
        CHECK(hmax - hmin > 20); // real relief for POM / normal mapping
        CHECK(makeStreetTextures(s, 32, 3u).albedo == makeStreetTextures(s, 32, 3u).albedo);
    }
}

void testGenerators() {
    const std::vector<std::function<StreetAsset()>> gens = {
        [] { return generateCar({}); },
        [] { return generateStreetLamp({}); },
        [] { return generateBusShelter(1u); },
        [] { return generateSignPost(1.f, 0.2f, 0, 2.5f, true); },
        [] { return generateSignPost(0.6f, 0.6f, 1, 2.2f, false); },
        [] { return generateSignPost(0.9f, 0.9f, 2, 2.1f, false); },
        [] { return generateAdvertisingPillar(2u); },
        [] { return generateRecyclingContainers(2u); },
        [] { return generateBench(2u); },
        [] { return generateBollard(); },
        [] { return generateHydrant(); },
        [] { return generateBikeStand(4); },
        [] { return generateConstructionBarrier(2.f); },
        [] { return generateBarricade(6.f, 2u); },
        [] { return generateMailbox({0.5f, 0.5f, 0.5f}); },
        [] { return generateGardenShed({}); },
        [] { return generateGreenhouse(2u); },
        [] { return generateRaisedBed(2u); },
        [] { return generateRainBarrel(2u); },
        [] { return generateGardenGnome(2u); },
        [] { return generateCompostBin(2u); },
        [] { return generatePicketFence(4.f, 1.f, 2.f, 2u); },
    };
    for (const auto& g : gens) {
        const StreetAsset a = g(), b = g();
        CHECK(validAsset(a));
        bool same = a.lights.size() == b.lights.size();
        for (int s = 0; s < kStreetSlotCount; ++s) same = same && a.slots[s].vertices == b.slots[s].vertices;
        CHECK(same); // deterministic
    }
    for (CarBody body : {CarBody::Hatchback, CarBody::Sedan, CarBody::Estate, CarBody::Compact, CarBody::Van}) {
        CarParams cp;
        cp.body = body;
        cp.driverDoor = 1.f;
        cp.crumple = 0.3f;
        CHECK(validAsset(generateCar(cp)));
    }
}

void testSlotsAndLights() {
    using K = StreetLightHint::Kind;
    CarParams cp;
    const StreetAsset car = generateCar(cp);
    CHECK(countLights(car, K::Headlight) == 2 && countLights(car, K::Hazard) == 2);
    CHECK(!car.slots[static_cast<int>(StreetSlot::Glass)].vertices.empty());
    cp.burnt = true;
    const StreetAsset burnt = generateCar(cp);
    CHECK(burnt.slots[static_cast<int>(StreetSlot::Glass)].vertices.empty());
    CHECK(burnt.lights.empty());
    cp = CarParams{};
    cp.police = true;
    const StreetAsset police = generateCar(cp);
    CHECK(countLights(police, K::Beacon) == 1 && !police.slots[static_cast<int>(StreetSlot::Beacon)].vertices.empty());
    StreetLampParams lp;
    CHECK(countLights(generateStreetLamp(lp), K::Lamp) == 1);
    lp.broken = true;
    const StreetAsset broken = generateStreetLamp(lp);
    CHECK(broken.lights.empty() && broken.slots[static_cast<int>(StreetSlot::LampGlow)].vertices.empty());
    GardenShedParams gp;
    gp.litWindow = true;
    CHECK(countLights(generateGardenShed(gp), K::Window) == 1);
    // appendStreetAsset moves geometry and hints by the transform
    StreetAsset dst;
    appendStreetAsset(dst, generateStreetLamp({}), fuhgl::math::translate({10.f, 0.f, 0.f}));
    CHECK(dst.lights.size() == 1 && dst.lights[0].position.x > 8.f);
    CHECK(dst.vertexCount() == generateStreetLamp({}).vertexCount());
}

void testSigns() {
    const SignImage t = makeTextSign("Am Milmesgrund", {});
    CHECK(t.width > t.height && t.rgba.size() == static_cast<std::size_t>(t.width) * t.height * 4u);
    const SignImage r = makeRoundSign("30", 64);
    CHECK(r.width == 64 && r.height == 64);
    const SignImage tri = makeTriangleSign("!", 64);
    CHECK(tri.rgba.size() == 64u * 64u * 4u);
    const SignImage b = makeBusStopSign(64);
    // inside the ring above the "H" is yellow, the corner is the green ring
    const unsigned char* c = &b.rgba[(12u * 64u + 32u) * 4u];
    const unsigned char* corner = &b.rgba[0];
    CHECK(c[0] > 200 && c[2] < 60);
    CHECK(corner[1] > corner[0]);
}

} // namespace

void runStreetAssetTests() {
    testStreetTextures();
    testGenerators();
    testSlotsAndLights();
    testSigns();
}
