// Unit tests for the G37 ecophysiological vegetation generator (label "unit"):
// climate-to-geometry rules (cold->needle/conical/droop, wet->drip tips, dry->thorn/succulent,
// wind->lean+reduced height, density->high crown base+self-pruning), space colonization
// (open tree broad crown vs. dense stand tall narrow crown with pruned bottom), Da Vinci pipe
// model (R^2 = sum r_i^2), determinism per seed, mesh validity, leaf/bark tint helpers.

#include "test_framework.hpp"

#include <fuhglgraphics/procedural/foliage.hpp>
#include <fuhglgraphics/procedural/grass.hpp>
#include <fuhglgraphics/procedural/vegetation.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>

#include <set>

#include <algorithm>
#include <cmath>

namespace {

using namespace fuhglgraphics::procedural;
using fuhgl::math::Vec3;

float clamp01f(float x) { return std::min(1.f, std::max(0.f, x)); }

void checkMeshValid(const fuhgl::render::MeshData& md) {
    CHECK(md.vertexCount() > 0);
    CHECK(md.indices.size() >= 3 && md.indices.size() % 3 == 0);
    for (const std::uint32_t idx : md.indices) CHECK(idx < md.vertexCount());
    for (std::size_t i = 0; i < md.vertexCount(); ++i) {
        const float* v = &md.vertices[i * 11];
        for (int k = 0; k < 11; ++k) CHECK(std::isfinite(v[k]));
    }
}

// crown width of the leaf-mesh vertices in a height band [y0,y1]
float crownWidth(const fuhgl::render::MeshData& leaves, float y0, float y1) {
    float minX = 1e9f, maxX = -1e9f, minZ = 1e9f, maxZ = -1e9f;
    for (std::size_t i = 0; i < leaves.vertexCount(); ++i) {
        const float* v = &leaves.vertices[i * 11];
        if (v[1] < y0 || v[1] > y1) continue;
        minX = std::min(minX, v[0]); maxX = std::max(maxX, v[0]);
        minZ = std::min(minZ, v[2]); maxZ = std::max(maxZ, v[2]);
    }
    if (maxX < minX) return 0.f;
    return std::max(maxX - minX, maxZ - minZ);
}

// number of branch-mesh vertices below y (self-pruning check: dense stand has none in the
// lower trunk region, an open tree has branches there)
int branchVerticesBelow(const fuhgl::render::MeshData& branches, float y) {
    int n = 0;
    for (std::size_t i = 0; i < branches.vertexCount(); ++i)
        if (branches.vertices[i * 11 + 1] < y) ++n;
    return n;
}

void testClimateToGeometry() {
    // cold/snowy -> needles, conical narrow crown, drooping branches
    EcoEnvironment cold;
    cold.temperature = 0.05f;
    cold.humidity = 0.5f;
    const GrowthForm fc = deriveGrowthForm(cold);
    CHECK(fc.leaf == LeafMorphology::Needle);
    CHECK(fc.branchAngleDeg > 100.f); // branches hang downward
    CHECK(fc.droop > 0.3f);
    // very wet tropics -> drip-tip leaves, big and thin
    EcoEnvironment tropic;
    tropic.temperature = 0.9f;
    tropic.humidity = 0.95f;
    const GrowthForm ft = deriveGrowthForm(tropic);
    CHECK(ft.leaf == LeafMorphology::DripTip);
    CHECK(ft.dripTip > 0.9f);
    CHECK(ft.leafThickness < 0.3f);
    CHECK(ft.leafSize > 0.9f);
    // dry steppe -> small waxy leaves; very dry -> thorns or succulent
    EcoEnvironment dry;
    dry.temperature = 0.8f;
    dry.humidity = 0.22f;
    const GrowthForm fd = deriveGrowthForm(dry);
    CHECK(fd.leaf == LeafMorphology::Broad);
    CHECK(fd.leafThickness > 0.9f);
    CHECK(fd.leafSize < 0.45f);
    EcoEnvironment desert;
    desert.temperature = 0.9f;
    desert.humidity = 0.05f;
    const GrowthForm fde = deriveGrowthForm(desert);
    CHECK(fde.leaf == LeafMorphology::None || fde.leaf == LeafMorphology::Thorn);
    CHECK(fde.succulent || fde.leaf == LeafMorphology::Thorn);
    // warm frost-free -> broad leaves, wide horizontal branches
    EcoEnvironment warm;
    warm.temperature = 0.85f;
    warm.humidity = 0.5f;
    const GrowthForm fw = deriveGrowthForm(warm);
    CHECK(fw.leaf == LeafMorphology::Broad);
    CHECK(fw.branchAngleDeg < 80.f);
    // wind exposure -> constant wind vector on the growth direction + reduced max height
    EcoEnvironment windy;
    windy.temperature = 0.5f;
    windy.humidity = 0.5f;
    windy.windExposure = 0.9f;
    windy.windDir = {1.f, 0.f, 0.f};
    const GrowthForm fwi = deriveGrowthForm(windy);
    CHECK(fwi.windLean.x > 0.5f);
    CHECK(fwi.maxHeight < deriveGrowthForm(EcoEnvironment{0.5f, 0.5f, 0.f, {1.f, 0.f, 0.f}, 0.f, 0.f, 1u}).maxHeight * 0.7f);
    // dense stand -> high crown base + self-pruning on
    EcoEnvironment dense;
    dense.temperature = 0.5f;
    dense.humidity = 0.5f;
    dense.standDensity = 0.9f;
    const GrowthForm fdn = deriveGrowthForm(dense);
    CHECK(fdn.selfPrune);
    CHECK(fdn.pruneBelow > 0.4f * fdn.maxHeight * 0.9f);
}

void testSpaceColonizationCompetition() {
    VegetationGenerator gen;
    // open meadow: light from all sides -> broad, wide crown
    EcoEnvironment open;
    open.temperature = 0.8f;
    open.humidity = 0.5f;
    open.standDensity = 0.f;
    open.seed = 11u;
    VegetationParams po = VegetationGenerator::randomParams(open, 11u);
    po.scale = 1.f;
    const VegetationMesh mo = gen.generate(po);
    checkMeshValid(mo.branches);
    CHECK(mo.leaves.vertexCount() > 0);
    CHECK(mo.height > 2.f);
    CHECK(mo.attractorsLeft < po.sca.attractors); // attractors were consumed

    // dense forest: light only from above -> tall straight trunk, small top crown, lower
    // branches pruned away
    EcoEnvironment forest;
    forest.temperature = 0.8f;
    forest.humidity = 0.5f;
    forest.standDensity = 0.95f;
    forest.seed = 11u;
    VegetationParams pf = VegetationGenerator::randomParams(forest, 11u);
    pf.scale = 1.f;
    const VegetationMesh mf = gen.generate(pf);
    checkMeshValid(mf.branches);
    // crown much narrower than the open tree's, and the dense-stand tree grows taller
    // (kerzengerade hoch, erst oben die kleine Krone)
    const float wOpen = crownWidth(mo.leaves, 0.f, mo.height);
    const float wForest = crownWidth(mf.leaves, 0.f, mf.height);
    CHECK(wForest < wOpen * 0.75f);
    CHECK(mf.height > mo.height * 0.9f);
    // crown sits high: little leaf mass in the lower half
    const float lowerLeaves = crownWidth(mf.leaves, 0.f, mf.height * 0.5f);
    const float upperLeaves = crownWidth(mf.leaves, mf.height * 0.5f, mf.height);
    CHECK(lowerLeaves < upperLeaves);
    // self-pruning: almost no branch vertices in the lower trunk region
    CHECK(branchVerticesBelow(mf.branches, mf.form.pruneBelow * 0.5f) <= branchVerticesBelow(mo.branches, mf.form.pruneBelow * 0.5f));
}

void testPipeModel() {
    // R^n = sum of children radii^n at every internal node (Da Vinci rule, n = 2)
    EcoEnvironment eco;
    eco.temperature = 0.8f;
    eco.humidity = 0.5f;
    eco.seed = 7u;
    VegetationParams p = VegetationGenerator::randomParams(eco, 7u);
    p.scale = 1.f;
    const GrowthForm form = deriveGrowthForm(eco);
    ScaParams sca = p.sca;
    ScaTree tree = spaceColonization(form, eco, sca, eco.seed);
    const float tip = 0.03f;
    applyPipeModel(tree, tip, 2.f);
    for (std::size_t i = 0; i < tree.nodes.size(); ++i) {
        const ScaNode& nd = tree.nodes[i];
        if (!nd.alive) continue;
        float sum = 0.f;
        int kids = 0;
        for (std::size_t c = i + 1; c < tree.nodes.size(); ++c)
            if (tree.nodes[c].parent == static_cast<int>(i) && tree.nodes[c].alive) {
                sum += tree.nodes[c].radius * tree.nodes[c].radius;
                ++kids;
            }
        if (kids == 0) {
            CHECK_NEAR(nd.radius, tip, 1e-5f); // leaf tip keeps the bud radius
        } else {
            // parent cross-section = sum of children cross-sections (area, n=2)
            CHECK_NEAR(nd.radius * nd.radius, sum, 1e-4f);
            CHECK(nd.radius > 0.f);
        }
    }
    // trunk is the thickest part
    float maxR = 0.f;
    for (const ScaNode& nd : tree.nodes) maxR = std::max(maxR, nd.radius);
    CHECK_NEAR(tree.nodes[0].radius, maxR, 1e-5f);
}

void testWindFlaggedTree() {
    VegetationGenerator gen;
    EcoEnvironment windy;
    windy.temperature = 0.5f;
    windy.humidity = 0.4f;
    windy.windExposure = 1.f;
    windy.windDir = {1.f, 0.f, 0.f};
    windy.seed = 5u;
    VegetationParams p = VegetationGenerator::randomParams(windy, 5u);
    p.scale = 1.f;
    const VegetationMesh m = gen.generate(p);
    checkMeshValid(m.branches);
    // the crown leans into the wind (+x) and the tree stays low
    float meanX = 0.f;
    int n = 0;
    for (std::size_t i = 0; i < m.branches.vertexCount(); ++i) {
        const float* v = &m.branches.vertices[i * 11];
        if (v[1] > m.height * 0.5f) { meanX += v[0]; ++n; }
    }
    CHECK(n > 0);
    meanX /= static_cast<float>(n);
    CHECK(meanX > 0.05f); // crown displaced downwind
    CHECK(m.height < 6.f); // reduced max height
}

void testMaterialAndTints() {
    VegetationMaterial m;
    // autumn ramp: green -> yellow -> orange -> red-brown
    const Vec3 c0 = autumnRampColor(m, 0.f);
    const Vec3 c1 = autumnRampColor(m, 0.5f);
    const Vec3 c2 = autumnRampColor(m, 1.f);
    CHECK(c0.y > c0.x * 0.9f);            // greenish base at t=0 (ramp starts from leafOld green)
    CHECK(c1.y > 0.4f && c1.y > c1.z);     // yellow/orange mid
    CHECK(c2.x > c2.y && c2.y > c2.z);     // red-brown at t=1
    // leaf tint: young tips lighter (higher green) than old inner leaves
    const Vec3 young = leafTint(m, 1.f, 0.f);
    const Vec3 old = leafTint(m, 0.f, 0.f);
    CHECK(young.y > old.y);
    // full autumn overrides the green with the ramp color
    const Vec3 autumn = leafTint(m, 0.5f, 1.f);
    CHECK(autumn.x > autumn.z);
    // wet side: faces the incoming wind (normal . -windDir)
    CHECK_NEAR(wetSideFactor({-1.f, 0.f, 0.f}, {1.f, 0.f, 0.f}), 1.f, 1e-5f);
    CHECK_NEAR(wetSideFactor({1.f, 0.f, 0.f}, {1.f, 0.f, 0.f}), 0.f, 1e-5f);
    CHECK_NEAR(wetSideFactor({0.f, 1.f, 0.f}, {1.f, 0.f, 0.f}), 0.f, 1e-5f);
}

void testDeterminismAndVariety() {
    VegetationGenerator gen;
    EcoEnvironment eco;
    eco.temperature = 0.7f;
    eco.humidity = 0.6f;
    eco.seed = 3u;
    VegetationParams p = VegetationGenerator::randomParams(eco, 3u);
    p.scale = 1.f;
    const VegetationMesh a = gen.generate(p);
    const VegetationMesh b = gen.generate(p);
    CHECK(a.branches.vertices == b.branches.vertices); // deterministic per seed
    CHECK(a.branches.indices == b.branches.indices);
    CHECK(a.leaves.vertices == b.leaves.vertices);
    CHECK_NEAR(a.height, b.height, 1e-6f);
    // different seed -> different tree
    VegetationParams p2 = VegetationGenerator::randomParams(eco, 4u);
    p2.scale = 1.f;
    const VegetationMesh c = gen.generate(p2);
    CHECK(a.branches.vertices != c.branches.vertices);
    // succulent (desert) has no leaves but a fat trunk
    EcoEnvironment desert;
    desert.temperature = 0.9f;
    desert.humidity = 0.05f;
    desert.seed = 8u;
    VegetationParams pd = VegetationGenerator::randomParams(desert, 8u);
    pd.scale = 1.f;
    const VegetationMesh ms = gen.generate(pd);
    CHECK(ms.leaves.vertexCount() == 0);
    checkMeshValid(ms.branches);
    CHECK(ms.form.succulent);
}

// --- life forms, species, foliage, grass ------------------------------------------------------

EcoEnvironment ecoOf(float t, float h, unsigned seed, float water = 0.f) {
    EcoEnvironment e;
    e.temperature = t;
    e.humidity = h;
    e.waterProximity = water;
    e.seed = seed;
    return e;
}

void testClassicScaGrowth() {
    // every crown shape reaches its target height with a real crown (the old one-attractor-per-
    // iteration loop stalled narrow crowns at a handful of nodes)
    VegetationGenerator gen;
    int checked = 0;
    for (unsigned seed = 1; seed <= 24; ++seed) {
        const EcoEnvironment eco = ecoOf(seed % 3 == 0 ? 0.2f : 0.55f, 0.5f, seed);
        VegetationParams p = VegetationGenerator::randomParams(eco, seed, PlantHabit::Tree);
        const GrowthForm f = deriveGrowthForm(p.eco, p.habit);
        GrowthForm fs = f;
        const ScaTree t = spaceColonization(fs, p.eco, p.sca, seed);
        int alive = 0;
        for (const auto& n : t.nodes) alive += n.alive ? 1 : 0;
        CHECK(t.height > f.maxHeight * 0.75f);
        CHECK(alive > 25);
        // a living crown: the tree is not one bare stick
        const VegetationMesh m = gen.generate(p);
        CHECK(m.leaves.vertexCount() > 200);
        ++checked;
    }
    CHECK(checked == 24);
}

void testSpeciesVariety() {
    // one temperate climate, many seeds -> several crown architectures (no clone forest)
    std::set<int> crowns;
    for (unsigned seed = 1; seed <= 30; ++seed)
        crowns.insert(static_cast<int>(deriveGrowthForm(ecoOf(0.55f, 0.5f, seed), PlantHabit::Tree).crown));
    CHECK(crowns.size() >= 3);
    // climate picks the families: cold -> conifers, dry-hot -> umbrella/round, water -> willows
    for (unsigned seed = 1; seed <= 20; ++seed) {
        const GrowthForm cold = deriveGrowthForm(ecoOf(0.15f, 0.5f, seed), PlantHabit::Tree);
        CHECK(cold.leaf == LeafMorphology::Needle);
        CHECK(cold.crown == CrownShape::Conical || cold.crown == CrownShape::Columnar);
    }
    int umbrella = 0, weeping = 0, palms = 0;
    for (unsigned seed = 1; seed <= 40; ++seed) {
        umbrella += deriveGrowthForm(ecoOf(0.85f, 0.25f, seed), PlantHabit::Tree).crown == CrownShape::Umbrella;
        weeping += deriveGrowthForm(ecoOf(0.55f, 0.6f, seed, 1.f), PlantHabit::Tree).crown == CrownShape::Weeping;
        palms += deriveGrowthForm(ecoOf(0.9f, 0.85f, seed, 1.f), PlantHabit::Tree).habit == PlantHabit::Palm;
    }
    CHECK(umbrella > 10);
    CHECK(weeping > 5);
    CHECK(palms > 10);
    // no palms away from water or in the cold
    for (unsigned seed = 1; seed <= 40; ++seed) {
        CHECK(deriveGrowthForm(ecoOf(0.9f, 0.85f, seed, 0.f), PlantHabit::Tree).habit != PlantHabit::Palm);
        CHECK(deriveGrowthForm(ecoOf(0.2f, 0.85f, seed, 1.f), PlantHabit::Tree).habit != PlantHabit::Palm);
    }
}

void testShrubsAndPalms() {
    VegetationGenerator gen;
    // shrub: multi-stemmed, low, leafy; climate decides leaves (needles cold, thorns dry)
    const VegetationMesh s = gen.generate(VegetationGenerator::randomParams(ecoOf(0.55f, 0.6f, 5u), 5u, PlantHabit::Shrub));
    CHECK(s.form.habit == PlantHabit::Shrub && s.form.stems >= 3);
    CHECK(s.height > 0.4f && s.height < 3.2f);
    CHECK(s.leaves.vertexCount() > 500);
    checkMeshValid(s.branches);
    const VegetationMesh cold = gen.generate(VegetationGenerator::randomParams(ecoOf(0.15f, 0.5f, 6u), 6u, PlantHabit::Shrub));
    CHECK(cold.form.leaf == LeafMorphology::Needle);
    const VegetationMesh dry = gen.generate(VegetationGenerator::randomParams(ecoOf(0.85f, 0.15f, 7u), 7u, PlantHabit::Shrub));
    CHECK(dry.form.leaf == LeafMorphology::Thorn || dry.form.leaf == LeafMorphology::None);
    // shade makes understory shrubs taller + more open
    EcoEnvironment shaded = ecoOf(0.55f, 0.6f, 5u);
    shaded.shade = 1.f;
    CHECK(deriveGrowthForm(shaded, PlantHabit::Shrub).maxHeight > deriveGrowthForm(ecoOf(0.55f, 0.6f, 5u), PlantHabit::Shrub).maxHeight);
    // palm: tall unbranched trunk + fronds
    const VegetationMesh pm = gen.generate(VegetationGenerator::randomParams(ecoOf(0.9f, 0.9f, 3u), 3u, PlantHabit::Palm));
    CHECK(pm.form.habit == PlantHabit::Palm);
    CHECK(pm.height > 4.f);
    CHECK(pm.leaves.vertexCount() > 100);
    checkMeshValid(pm.branches);
}

// share of triangles whose CCW winding agrees with the (mean) vertex normal: the renderer culls
// back faces, so an inverted mesh shows its far side (inner tube walls, leaf backs)
float windingAgreement(const fuhgl::render::MeshData& m) {
    int ok = 0, n = 0;
    for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const float* a = &m.vertices[m.indices[t] * 11];
        const float* b = &m.vertices[m.indices[t + 1] * 11];
        const float* c = &m.vertices[m.indices[t + 2] * 11];
        const Vec3 e1{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const Vec3 g = fuhgl::math::cross(e1, e2);
        if (fuhgl::math::lengthSq(g) < 1e-14f) continue;
        const Vec3 vn{a[3] + b[3] + c[3], a[4] + b[4] + c[4], a[5] + b[5] + c[5]};
        ++n;
        if (fuhgl::math::dot(g, vn) > 0.f) ++ok;
    }
    return n ? static_cast<float>(ok) / static_cast<float>(n) : 1.f;
}

void testDoubleSidedFoliage() {
    // every leaf triangle exists twice: same corners, opposite winding (back faces are culled by
    // the renderer, a single-sided leaf would vanish from behind)
    VegetationGenerator gen;
    const VegetationMesh m = gen.generate(VegetationGenerator::randomParams(ecoOf(0.55f, 0.5f, 9u), 9u));
    CHECK(m.leaves.indices.size() % 6 == 0);
    int paired = 0, total = 0;
    const std::size_t tris = m.leaves.indices.size() / 3;
    for (std::size_t t = 0; t < tris && total < 400; ++t) {
        const std::uint32_t* f = &m.leaves.indices[t * 3];
        const float* p0 = &m.leaves.vertices[f[0] * 11];
        ++total;
        // the back copy follows the front copy of the same leaf: search a small window ahead
        for (std::size_t u = t + 1; u < std::min(tris, t + 40); ++u) {
            const std::uint32_t* g = &m.leaves.indices[u * 3];
            const float* q0 = &m.leaves.vertices[g[0] * 11];
            const float* q1 = &m.leaves.vertices[g[1] * 11];
            const float* q2 = &m.leaves.vertices[g[2] * 11];
            const float* p1 = &m.leaves.vertices[f[1] * 11];
            const float* p2 = &m.leaves.vertices[f[2] * 11];
            auto same = [](const float* x, const float* y) {
                return std::fabs(x[0] - y[0]) < 1e-6f && std::fabs(x[1] - y[1]) < 1e-6f && std::fabs(x[2] - y[2]) < 1e-6f;
            };
            if (same(p0, q0) && same(p1, q2) && same(p2, q1)) {
                ++paired;
                break;
            }
        }
        t += 0; // fronts and backs both count; a back finds no later twin
    }
    CHECK(paired * 2 >= total - 2); // half of the triangles (the fronts) find their reversed twin
}

void testWindingMatchesNormals() {
    // branches (all plant forms), leaves, palms and grass: CCW winding = the stored normal side
    VegetationGenerator gen;
    for (unsigned seed : {3u, 9u, 21u}) {
        for (const EcoEnvironment& e : {ecoOf(0.55f, 0.5f, seed), ecoOf(0.05f, 0.5f, seed), ecoOf(0.85f, 0.1f, seed),
                                        ecoOf(0.9f, 0.9f, seed)}) {
            const VegetationMesh m = gen.generate(VegetationGenerator::randomParams(e, seed));
            CHECK(windingAgreement(m.branches) > 0.99f);
            if (!m.leaves.indices.empty()) {
                CHECK(windingAgreement(m.leaves) > 0.99f);
            }
        }
    }
    for (GrassKind k : {GrassKind::Meadow, GrassKind::Lush, GrassKind::Dry, GrassKind::Alpine})
        CHECK(windingAgreement(makeGrassTuft(k, 4u)) > 0.99f);
}

void testGrass() {
    // tufts: valid, height ordering by kind, double-sided blades
    const auto lush = makeGrassTuft(GrassKind::Lush, 1u);
    const auto dry = makeGrassTuft(GrassKind::Dry, 1u);
    checkMeshValid(lush);
    checkMeshValid(dry);
    auto top = [](const fuhgl::render::MeshData& md) {
        float y = 0.f;
        for (std::size_t i = 0; i < md.vertexCount(); ++i) y = std::max(y, md.vertices[i * 11 + 1]);
        return y;
    };
    CHECK(top(lush) > top(dry));
    CHECK(grassKindFor(ecoOf(0.2f, 0.5f, 1u)) == GrassKind::Alpine);
    CHECK(grassKindFor(ecoOf(0.6f, 0.2f, 1u)) == GrassKind::Dry);
    CHECK(grassKindFor(ecoOf(0.8f, 0.8f, 1u)) == GrassKind::Lush);
    CHECK(grassKindFor(ecoOf(0.5f, 0.5f, 1u)) == GrassKind::Meadow);
    // scatter over a generated landscape: dense, only on grassland above water, off roads
    WorldGenParams wp;
    wp.seed = 42u;
    wp.worldSize = 120.f;
    wp.terrainGrid = 65;
    wp.terrainHeight = 12.f;
    wp.waterLevel = 0.3f;
    wp.treeCount = 20;
    wp.bushCount = 20;
    wp.clutterCount = 0;
    const GeneratedWorld w = generateWorld(wp);
    GrassParams gp;
    gp.density = 2.f;
    gp.focus = {{{0.f, 0.f}, 30.f}};
    const GrassField f = scatterGrass(w, gp);
    CHECK(f.total > 500);
    std::size_t sum = 0;
    for (const auto& l : f.layers) {
        CHECK(l.tuft.vertexCount() > 0);
        sum += l.transforms.size();
        for (const auto& m : l.transforms) {
            const float x = m.m[12], y = m.m[13], z = m.m[14];
            CHECK(std::hypot(x, z) <= 30.01f);
            CHECK(y >= w.waterLevelWorld + 0.05f);
            CHECK_NEAR(y, w.heightAt(x, z) - 0.02f, 0.05f);
        }
    }
    CHECK(sum == f.total);
    // determinism + cap
    CHECK(scatterGrass(w, gp).total == f.total);
    gp.maxTufts = 100;
    CHECK(scatterGrass(w, gp).total <= 100u);
    // bushes of the world come from the vegetation system now (leafy multi-stem shrubs)
    CHECK(!w.bushes.empty());
}

void testLeafCards() {
    std::vector<LeafTuft> tufts(10);
    for (std::size_t i = 0; i < tufts.size(); ++i) {
        tufts[i].center = {static_cast<float>(i), 2.f, 0.f};
        tufts[i].seed = static_cast<unsigned>(i) + 1u;
    }
    for (const auto kind : {LeafCardKind::Broad, LeafCardKind::Needles}) {
        fuhgl::render::MeshData md;
        md.vertices.assign(33, 0.f); // a triangle of wood before the cards
        md.indices = {0, 1, 2};
        appendLeafTufts(md, tufts, kind, 3);
        CHECK(leafCardCount(md) == 30u);
        CHECK(md.indices.size() == 3u + 30u * kLeafCardTriangles * 3u);
        const auto far = thinLeafCards(md, 0.4f);
        CHECK(leafCardCount(far) == 12u);
        CHECK(far.vertexCount() == 3u + 12u * 8u);
        for (const auto i : far.indices) CHECK(i < far.vertexCount());
        // leaves with holes between them, nothing in the corners at the tip
        const float base = kind == LeafCardKind::Broad ? -20.f : -24.f;
        int covered = 0;
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) covered += leafCardCovers(base + (static_cast<float>(x) + 0.5f) / 64.f, (static_cast<float>(y) + 0.5f) / 64.f);
        CHECK(covered > 64 * 64 / 5);
        CHECK(covered < 64 * 64 * 4 / 5);
        CHECK(!leafCardCovers(base + 0.01f, 0.99f));
        CHECK(!leafCardCovers(base + 0.99f, 0.99f));
    }
}

void testSmoothLimbs() {
    VegetationParams p;
    p.eco.seed = 77;
    const VegetationGenerator gen;
    const auto plain = gen.generate(p);
    p.smoothLimbs = true;
    const auto smooth = gen.generate(p);
    CHECK(!smooth.branches.indices.empty());
    CHECK(smooth.branches.indices.size() < plain.branches.indices.size());
    CHECK(smooth.leaves.vertices == plain.leaves.vertices); // only the wood changes
    // seen from outside: the winding agrees with the normals
    int inward = 0, faces = 0;
    const auto& b = smooth.branches;
    for (std::size_t i = 0; i + 2 < b.indices.size(); i += 3) {
        const float* q[3] = {&b.vertices[b.indices[i] * 11], &b.vertices[b.indices[i + 1] * 11], &b.vertices[b.indices[i + 2] * 11]};
        const Vec3 u{q[1][0] - q[0][0], q[1][1] - q[0][1], q[1][2] - q[0][2]}, v{q[2][0] - q[0][0], q[2][1] - q[0][1], q[2][2] - q[0][2]};
        const Vec3 n = fuhgl::math::cross(u, v);
        if (fuhgl::math::length(n) < 1e-9f) continue;
        ++faces;
        inward += n.x * q[0][3] + n.y * q[0][4] + n.z * q[0][5] < 0.f;
    }
    CHECK(faces > 100);
    CHECK(inward * 50 < faces);
}

} // namespace

void runProceduralVegetationTests() {
    testLeafCards();
    testSmoothLimbs();
    testClimateToGeometry();
    testSpaceColonizationCompetition();
    testPipeModel();
    testWindFlaggedTree();
    testMaterialAndTints();
    testDeterminismAndVariety();
    testClassicScaGrowth();
    testSpeciesVariety();
    testShrubsAndPalms();
    testDoubleSidedFoliage();
    testWindingMatchesNormals();
    testGrass();
}
