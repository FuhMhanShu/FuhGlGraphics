#include <fuhglgraphics/procedural/spawn.hpp>

#include <fuhglgraphics/math/deterministic.hpp>
#include <fuhglgraphics/procedural/hairgen.hpp>
#include <fuhglgraphics/procedural/humangen.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>

namespace fuhglgraphics::procedural {

namespace {

using fuhgl::math::Vec3;
using fuhgl::render::MeshData;

constexpr float kPi = 3.14159265358979f;

/// splitmix64: tiny, platform-independent, no transcendental functions.
struct Rng {
    std::uint64_t s;
    explicit Rng(std::uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 0xA5A5ull) {}
    std::uint64_t next() {
        s += 0x9E3779B97F4A7C15ull;
        std::uint64_t z = s;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    float uni() { return static_cast<float>(next() >> 40) / 16777216.f; } ///< [0,1)
    int below(int n) { return n <= 1 ? 0 : static_cast<int>(next() % static_cast<std::uint64_t>(n)); }
};

int clampi(int v, int lo, int hi) { return std::min(hi, std::max(lo, v)); }

struct Disc {
    float x, z, r;
};

/// Circumscribed footprint radius of a placed mesh (XZ), in world units.
float footprintRadius(const MeshData& md, float scale) {
    float mnx = 1e30f, mxx = -1e30f, mnz = 1e30f, mxz = -1e30f;
    const std::size_t n = md.vertexCount();
    for (std::size_t i = 0; i < n; ++i) {
        const float* v = &md.vertices[i * MeshData::kFloatsPerVertex];
        mnx = std::min(mnx, v[0]);
        mxx = std::max(mxx, v[0]);
        mnz = std::min(mnz, v[2]);
        mxz = std::max(mxz, v[2]);
    }
    if (n == 0) return 0.f;
    return std::min(14.f, 0.5f * std::sqrt((mxx - mnx) * (mxx - mnx) + (mxz - mnz) * (mxz - mnz)) * scale);
}

struct WorldView {
    const GeneratedWorld& w;
    float halfX, halfZ;

    int cell(float x, float z) const {
        if (w.gridW < 2 || w.gridH < 2 || w.sizeX <= 0.f || w.sizeZ <= 0.f) return -1;
        const int ix = clampi(static_cast<int>(std::lround((x / w.sizeX + 0.5f) * (w.gridW - 1))), 0, w.gridW - 1);
        const int iz = clampi(static_cast<int>(std::lround((z / w.sizeZ + 0.5f) * (w.gridH - 1))), 0, w.gridH - 1);
        return ix + w.gridW * iz;
    }
    int biomeAt(float x, float z) const {
        const int c = cell(x, z);
        return (c >= 0 && static_cast<std::size_t>(c) < w.biome.size()) ? static_cast<int>(w.biome[static_cast<std::size_t>(c)]) : -1;
    }
    float roadMaskAt(float x, float z) const {
        const int c = cell(x, z);
        return (c >= 0 && static_cast<std::size_t>(c) < w.roadMask.size()) ? w.roadMask[static_cast<std::size_t>(c)] : 0.f;
    }
    bool pondAt(float x, float z) const {
        const int c = cell(x, z);
        return c >= 0 && static_cast<std::size_t>(c) < w.pondMask.size() && w.pondMask[static_cast<std::size_t>(c)] != 0;
    }
    bool inside(float x, float z) const { return std::fabs(x) <= halfX - 2.f && std::fabs(z) <= halfZ - 2.f; }
    float slopeRatio(float x, float z) const {
        const float d = 1.0f;
        const float dx = (w.heightAt(x + d, z) - w.heightAt(x - d, z)) / (2.f * d);
        const float dz = (w.heightAt(x, z + d) - w.heightAt(x, z - d)) / (2.f * d);
        return std::sqrt(dx * dx + dz * dz);
    }
};

bool creatureSpecFor(int biome, CreatureBiome& cb, Climate& cl) {
    switch (static_cast<Biome>(biome)) {
    case Biome::Grassland: cb = CreatureBiome::Savanna; cl = Climate::Temperate; return true;
    case Biome::Forest: cb = CreatureBiome::TemperateForest; cl = Climate::Temperate; return true;
    case Biome::Jungle: cb = CreatureBiome::Jungle; cl = Climate::Tropical; return true;
    case Biome::Taiga: cb = CreatureBiome::TemperateForest; cl = Climate::Polar; return true;
    case Biome::Tundra: cb = CreatureBiome::Tundra; cl = Climate::Polar; return true;
    case Biome::Desert: cb = CreatureBiome::Desert; cl = Climate::Arid; return true;
    case Biome::Rock: cb = CreatureBiome::Mountains; cl = Climate::Temperate; return true;
    default: return false; // ocean, shore, snow
    }
}

const char* biomeLabel(CreatureBiome b) {
    switch (b) {
    case CreatureBiome::Desert: return "desert";
    case CreatureBiome::Savanna: return "savanna";
    case CreatureBiome::TemperateForest: return "forest";
    case CreatureBiome::Jungle: return "jungle";
    case CreatureBiome::Tundra: return "tundra";
    case CreatureBiome::Mountains: return "mountain";
    case CreatureBiome::Swamp: return "swamp";
    case CreatureBiome::CoastalOcean: return "coast";
    }
    return "wild";
}

SpawnPrototype humanPrototype(const SpawnParams& p, int v) {
    static const float kAges[6] = {34.f, 58.f, 26.f, 66.f, 14.f, 44.f};
    Rng r(static_cast<std::uint64_t>(p.seed) * 7919ull + static_cast<std::uint64_t>(v) * 104729ull + 17ull);
    SpawnPrototype pr;
    pr.kind = SpawnKind::Human;
    pr.seed = static_cast<unsigned>(r.next() & 0x7fffffffu);
    pr.male = (v % 2) == 0;
    pr.ageYears = kAges[v % 6];
    pr.skinTone = 0.05f + 0.8f * r.uni();
    pr.hairTone = r.uni();
    pr.label = std::string("human ") + (pr.male ? "m" : "f") + std::to_string(static_cast<int>(pr.ageYears));
    return pr;
}

SpawnPrototype creaturePrototype(const SpawnParams& p, CreatureBiome cb, Climate cl, int v) {
    static const Diet kDiets[3] = {Diet::Herbivore, Diet::Omnivore, Diet::Carnivore};
    static const float kMass[3] = {80.f, 30.f, 45.f};
    SpawnPrototype pr;
    pr.kind = SpawnKind::Creature;
    pr.biome = cb;
    pr.climate = cl;
    pr.diet = kDiets[v % 3];
    pr.massKg = kMass[v % 3] * (1.f + 0.25f * static_cast<float>(v / 3));
    pr.seed = static_cast<unsigned>((static_cast<std::uint64_t>(p.seed) * 1000003ull + static_cast<std::uint64_t>(cb) * 101ull +
                                     static_cast<std::uint64_t>(v) * 7919ull) & 0x7fffffffu);
    const char* d = pr.diet == Diet::Herbivore ? "herbivore" : (pr.diet == Diet::Carnivore ? "carnivore" : "omnivore");
    pr.label = std::string(biomeLabel(cb)) + " " + d;
    return pr;
}

} // namespace

SpawnPlan planSpawns(const GeneratedWorld& world, const SpawnParams& params) {
    SpawnPlan plan;
    if (world.mode == WorldGenParams::Mode::City || world.gridW < 2 || world.gridH < 2 ||
        static_cast<int>(world.heightmap.size()) != world.gridW * world.gridH)
        return plan;

    const int wantHumans = clampi(params.humans, 0, 400);
    const int wantCreatures = clampi(params.creatures, 0, 800);
    const int humanVariants = clampi(params.humanVariants, 1, 12);
    const int creatureVariants = clampi(params.creatureVariants, 1, 6);
    const int maxCreatureProtos = clampi(params.maxCreaturePrototypes, 1, 64);
    const float minSpacing2 = std::max(0.f, params.minSpacing) * std::max(0.f, params.minSpacing);
    const float maxSlope = math::dmath::tan(std::min(80.f, std::max(1.f, params.maxSlopeDeg)) * kPi / 180.f);
    const WorldView wv{world, world.sizeX * 0.5f, world.sizeZ * 0.5f};
    Rng rng(params.seed);

    // --- obstacles: every house / rock / tree footprint (settlement houses, city houses, rocks, trees)
    std::vector<Disc> obstacles;
    auto addHouses = [&](const std::vector<PlacedMesh>& v, const Vec3& origin) {
        for (const PlacedMesh& pm : v)
            obstacles.push_back({origin.x + pm.position.x, origin.z + pm.position.z,
                                 footprintRadius(world.houseOf(pm).mesh, pm.scale) + 0.8f});
    };
    addHouses(world.buildings, {0.f, 0.f, 0.f});
    for (const PlacedCity& c : world.cities) {
        addHouses(c.buildings, c.origin);
        addHouses(c.landmarks, c.origin);
    }
    addHouses(world.landmarks, {0.f, 0.f, 0.f});
    for (const PlacedMesh& pm : world.rocks)
        obstacles.push_back({pm.position.x, pm.position.z, footprintRadius(world.meshOf(pm), pm.scale) + 0.5f});
    for (const PlacedMesh& pm : world.trees) obstacles.push_back({pm.position.x, pm.position.z, 0.9f});

    auto blocked = [&](float x, float z) {
        for (const Disc& d : obstacles) {
            const float dx = x - d.x, dz = z - d.z;
            if (dx * dx + dz * dz < d.r * d.r) return true;
        }
        return false;
    };
    auto tooClose = [&](float x, float z) {
        for (const SpawnPoint& s : plan.points) {
            const float dx = x - s.position.x, dz = z - s.position.z;
            if (dx * dx + dz * dz < minSpacing2) return true;
        }
        return false;
    };
    // land checks shared by humans and creatures
    auto standable = [&](float x, float z, float& y) {
        if (!wv.inside(x, z)) return false;
        y = world.heightAt(x, z);
        if (y < world.waterLevelWorld + params.waterMargin) return false;
        const int b = wv.biomeAt(x, z);
        if (b == static_cast<int>(Biome::Ocean) || b == static_cast<int>(Biome::Shore)) return false;
        if (wv.pondAt(x, z)) return false;
        if (wv.slopeRatio(x, z) > maxSlope) return false;
        return !blocked(x, z) && !tooClose(x, z);
    };

    // --- humans -------------------------------------------------------------------------
    if (wantHumans > 0) {
        const int firstHuman = static_cast<int>(plan.prototypes.size());
        for (int v = 0; v < humanVariants; ++v) plan.prototypes.push_back(humanPrototype(params, v));

        struct Site {
            float x, z, radius, weight;
            bool square;
        };
        std::vector<Site> sites;
        for (const Settlement& s : world.settlements) {
            if (s.kind == SettlementKind::City && s.city >= 0 && static_cast<std::size_t>(s.city) < world.cities.size()) {
                const PlacedCity& c = world.cities[static_cast<std::size_t>(s.city)];
                sites.push_back({c.origin.x, c.origin.z, c.halfExtent * 0.95f, 6.f + 0.5f * static_cast<float>(c.buildings.size()), true});
            } else {
                sites.push_back({s.center.x, s.center.y, std::max(6.f, s.radius * 1.1f),
                                 4.f + static_cast<float>(s.houseCount) + 3.f * s.importance, false});
            }
        }
        float totalW = 0.f;
        for (const Site& s : sites) totalW += s.weight;

        int placed = 0;
        for (int tries = 0; placed < wantHumans && tries < wantHumans * 120; ++tries) {
            float x, z;
            if (!sites.empty()) {
                float pick = rng.uni() * totalW;
                const Site* site = &sites.back();
                for (const Site& s : sites) {
                    if (pick < s.weight) {
                        site = &s;
                        break;
                    }
                    pick -= s.weight;
                }
                if (site->square) {
                    x = site->x + (rng.uni() * 2.f - 1.f) * site->radius;
                    z = site->z + (rng.uni() * 2.f - 1.f) * site->radius;
                } else {
                    const float a = rng.uni() * 2.f * kPi, rr = std::sqrt(rng.uni()) * site->radius;
                    x = site->x + math::dmath::cos(a) * rr;
                    z = site->z + math::dmath::sin(a) * rr;
                }
            } else { // no settlements: wanderers on land
                x = (rng.uni() * 2.f - 1.f) * (wv.halfX - 3.f);
                z = (rng.uni() * 2.f - 1.f) * (wv.halfZ - 3.f);
            }
            // roads preferred (people walk on them); a minority stands off the road
            if (!world.roadMask.empty() && wv.roadMaskAt(x, z) < 0.15f && rng.uni() < 0.55f) continue;
            float y;
            if (!standable(x, z, y)) continue;
            SpawnPoint sp;
            sp.kind = SpawnKind::Human;
            sp.position = {x, y, z};
            sp.rotY = rng.uni() * 2.f * kPi;
            sp.prototype = firstHuman + rng.below(humanVariants);
            sp.biome = wv.biomeAt(x, z);
            plan.points.push_back(sp);
            ++placed;
        }
        plan.humansPlaced = placed;
    }

    // --- creatures ----------------------------------------------------------------------
    if (wantCreatures > 0) {
        std::map<std::pair<int, int>, int> protoOf; // (creature biome, variant) -> prototype index
        std::map<int, std::vector<int>> protosOfBiome;
        int creatureProtos = 0;
        auto prototypeFor = [&](CreatureBiome cb, Climate cl) {
            const int v = rng.below(creatureVariants);
            const std::pair<int, int> key{static_cast<int>(cb) * 16 + static_cast<int>(cl), v};
            const auto it = protoOf.find(key);
            if (it != protoOf.end()) return it->second;
            if (creatureProtos >= maxCreatureProtos) { // cap reached: reuse a prototype of this biome, else any
                const std::vector<int>& same = protosOfBiome[static_cast<int>(cb) * 16 + static_cast<int>(cl)];
                if (!same.empty()) return same[static_cast<std::size_t>(rng.below(static_cast<int>(same.size())))];
                if (!protoOf.empty()) return protoOf.begin()->second;
            }
            plan.prototypes.push_back(creaturePrototype(params, cb, cl, v));
            const int idx = static_cast<int>(plan.prototypes.size()) - 1;
            protoOf[key] = idx;
            protosOfBiome[static_cast<int>(cb) * 16 + static_cast<int>(cl)].push_back(idx);
            ++creatureProtos;
            return idx;
        };
        int placed = 0;
        for (int tries = 0; placed < wantCreatures && tries < wantCreatures * 160; ++tries) {
            const float x = (rng.uni() * 2.f - 1.f) * (wv.halfX - 3.f);
            const float z = (rng.uni() * 2.f - 1.f) * (wv.halfZ - 3.f);
            const int biome = wv.biomeAt(x, z);
            CreatureBiome cb;
            Climate cl;
            if (!creatureSpecFor(biome, cb, cl)) continue;
            bool nearSettlement = false;
            for (const Settlement& s : world.settlements) {
                const float dx = x - s.center.x, dz = z - s.center.y;
                const float lim = s.radius * 1.3f + params.creatureSettlementDistance;
                if (dx * dx + dz * dz < lim * lim) { nearSettlement = true; break; }
            }
            if (nearSettlement) continue;
            for (const PlacedCity& c : world.cities) {
                const float lim = c.halfExtent * 1.5f + params.creatureSettlementDistance;
                if (std::fabs(x - c.origin.x) < lim && std::fabs(z - c.origin.z) < lim) { nearSettlement = true; break; }
            }
            if (nearSettlement) continue;
            if (!world.roadDistance.empty() && world.roadDistanceAt(x, z) < params.creatureRoadDistance) continue;
            float y;
            if (!standable(x, z, y)) continue;
            SpawnPoint sp;
            sp.kind = SpawnKind::Creature;
            sp.position = {x, y, z};
            sp.rotY = rng.uni() * 2.f * kPi;
            sp.prototype = prototypeFor(cb, cl);
            sp.biome = biome;
            plan.points.push_back(sp);
            ++placed;
        }
        plan.creaturesPlaced = placed;
    }
    return plan;
}

namespace {

/// Feet on y = 0, centered on x/z.
void groundAndCenter(MeshData& md) {
    const std::size_t n = md.vertexCount();
    if (n == 0) return;
    float mnx = 1e30f, mxx = -1e30f, mny = 1e30f, mnz = 1e30f, mxz = -1e30f;
    for (std::size_t i = 0; i < n; ++i) {
        const float* v = &md.vertices[i * MeshData::kFloatsPerVertex];
        mnx = std::min(mnx, v[0]);
        mxx = std::max(mxx, v[0]);
        mny = std::min(mny, v[1]);
        mnz = std::min(mnz, v[2]);
        mxz = std::max(mxz, v[2]);
    }
    const float cx = 0.5f * (mnx + mxx), cz = 0.5f * (mnz + mxz);
    for (std::size_t i = 0; i < n; ++i) {
        float* v = &md.vertices[i * MeshData::kFloatsPerVertex];
        v[0] -= cx;
        v[1] -= mny;
        v[2] -= cz;
    }
}

} // namespace

MeshData buildSpawnPrototype(const SpawnPrototype& proto, int resolution, bool hair) {
    const int res = clampi(resolution, 16, 96);
    SurfaceMasks surf;
    if (proto.kind == SpawnKind::Human) {
        HumanTraits t;
        t.sex = proto.male ? Sex::Male : Sex::Female;
        t.ageYears = proto.ageYears;
        t.skinTone = proto.skinTone;
        t.hairTone = proto.hairTone;
        HumanBlueprint hb = deriveHumanBlueprint(t, proto.seed);
        hb.strandHair = hair;
        Skeleton skel = buildHumanSkeleton(hb);
        const Anatomy an = deriveHumanAnatomy(hb);
        const HumanLook look = deriveHumanLook(t, proto.seed);
        surf = extractSurface(skel, an, res, Vec3{1.f, 1.f, 1.f});
        paintHuman(surf, skel, hb, look, an);
        if (hair && look.hairDensity > 0.f) appendMesh(surf.mesh, generateHair(skel, hb, look, an, {}, proto.seed));
    } else {
        Ecology eco;
        eco.bodyMassKg = proto.massKg;
        eco.locomotion = Locomotion::Quadruped;
        eco.diet = proto.diet;
        eco.climate = proto.climate;
        eco.biome = proto.biome;
        const Blueprint bp = deriveBlueprint(eco, proto.seed);
        const Skeleton skel = buildBlueprintSkeleton(bp);
        const Anatomy an = deriveAnatomy(bp);
        const Palette pal = derivePalette(eco);
        Pattern pt = derivePattern(eco, proto.seed);
        pt.iterations = 200;
        surf = extractSurface(skel, an, res, Vec3{1.f, 1.f, 1.f});
        paintSurface(surf, skel, an, pal, pt);
    }
    groundAndCenter(surf.mesh);
    return std::move(surf.mesh);
}

} // namespace fuhglgraphics::procedural
