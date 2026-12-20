// Unit tests for the G32 procedural creature pipeline (label "unit", see
// docs/world/creatures.md): allometry monotonicity and ecological rules of
// deriveBlueprint, bilateral symmetry (+ micro-asymmetry bounds) of buildBlueprintSkeleton,
// anatomySdf sign/determinism/continuity, extractSurface (valid mesh, unit normals, finite
// curvature, keratin material mask), reactionDiffusion (range/determinism/pattern forms),
// bakeMaterial (sizes, alpha, determinism, countershading darker on the back), solveTwoBoneIk
// (reachability, clamped unreachable, degenerate), creatureGaitPose (determinism, feet on the
// terrain heightfield, legs out of phase).

#include "test_framework.hpp"
#include "../src/procedural/creature_internal.hpp"

#include <fuhglgraphics/procedural/creaturegen.hpp>
#include <fuhglgraphics/procedural/humangen.hpp>
#include <fuhglgraphics/procedural/creature_rig.hpp>
#include <fuhglgraphics/procedural/hairgen.hpp>
#include <fuhglgraphics/io/gltf.hpp>

#include <filesystem>
#include <tuple>

#include <cmath>
#include <string>

namespace {

using fuhglgraphics::procedural::Anatomy;
using fuhglgraphics::procedural::BakedMaps;
using fuhglgraphics::procedural::CreatureBiome;
using fuhglgraphics::procedural::BiomeInfo;
using fuhglgraphics::procedural::Blueprint;
using fuhglgraphics::procedural::PatternMode;
using fuhglgraphics::procedural::Climate;
using fuhglgraphics::procedural::Diet;
using fuhglgraphics::procedural::Ecology;
using fuhglgraphics::procedural::Gait;
using fuhglgraphics::procedural::Locomotion;
using fuhglgraphics::procedural::Palette;
using fuhglgraphics::procedural::Pattern;
using fuhglgraphics::procedural::Skeleton;
using fuhglgraphics::procedural::SurfaceMaterial;
using fuhglgraphics::procedural::anatomySdf;
using fuhglgraphics::procedural::bakeMaterial;
using fuhglgraphics::procedural::biomeInfo;
using fuhglgraphics::procedural::buildBlueprintSkeleton;
using fuhglgraphics::procedural::derivePalette;
using fuhglgraphics::procedural::derivePattern;
using fuhglgraphics::procedural::creatureGaitPose;
using fuhglgraphics::procedural::deriveBlueprint;
using fuhglgraphics::procedural::extractSurface;
using fuhglgraphics::procedural::reactionDiffusion;
using fuhglgraphics::procedural::solveTwoBoneIk;
using fuhgl::math::Vec3;

float lum(const unsigned char* p) {
    return 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2];
}

float lum(const Vec3& c) { return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; }

float satOf(const Vec3& c) {
    const float mx = std::fmax(c.x, std::fmax(c.y, c.z));
    const float mn = std::fmin(c.x, std::fmin(c.y, c.z));
    return mx > 1e-6f ? (mx - mn) / mx : 0.f;
}

float hueOf(const Vec3& c) {
    const float mx = std::fmax(c.x, std::fmax(c.y, c.z));
    const float mn = std::fmin(c.x, std::fmin(c.y, c.z));
    const float d = mx - mn;
    if (d < 1e-6f) return 0.f;
    float h = 0.f;
    if (mx == c.x) h = 60.f * std::fmod((c.y - c.z) / d, 6.f);
    else if (mx == c.y) h = 60.f * ((c.z - c.x) / d + 2.f);
    else h = 60.f * ((c.x - c.y) / d + 4.f);
    return h < 0.f ? h + 360.f : h;
}

float hueDist(float a, float b) {
    float d = std::fabs(a - b);
    return d > 180.f ? 360.f - d : d;
}

Skeleton demoSkeleton() {
    Ecology eco;
    eco.bodyMassKg = 80.f;
    eco.locomotion = Locomotion::Quadruped;
    eco.diet = Diet::Herbivore; // > 30 kg -> horns
    eco.climate = Climate::Temperate;
    return buildBlueprintSkeleton(deriveBlueprint(eco, 42u));
}

void testAllometry() {
    Ecology small, big;
    small.bodyMassKg = 5.f;
    big.bodyMassKg = 500.f;
    const Blueprint bs = deriveBlueprint(small, 1u);
    const Blueprint bb = deriveBlueprint(big, 1u);
    // heavier -> longer body, thicker bones (Galileo), longer legs — all monotonic
    CHECK(bb.bodyLength > bs.bodyLength);
    CHECK(bb.boneRadius > bs.boneRadius);
    CHECK(bb.legLength > bs.legLength);
    // bone radius grows faster than body length would predict under isometry (M^(1/3)):
    // exponent 0.36 > 0.27, so the ratio bone/body grows with mass
    CHECK(bb.boneRadius / bb.bodyLength > bs.boneRadius / bs.bodyLength);
    // diet -> eye position: predator frontal, prey lateral
    Ecology pred = small, prey = small;
    pred.diet = Diet::Carnivore;
    prey.diet = Diet::Herbivore;
    CHECK(deriveBlueprint(pred, 1u).eyeForward > deriveBlueprint(prey, 1u).eyeForward);
    // climate: polar animal has more fat and fur than a tropical one
    Ecology polar = small, tropical = small;
    polar.climate = Climate::Polar;
    tropical.climate = Climate::Tropical;
    const Blueprint bp = deriveBlueprint(polar, 1u);
    const Blueprint bt = deriveBlueprint(tropical, 1u);
    CHECK(bp.fatThickness > bt.fatThickness);
    CHECK(bp.furDensity > bt.furDensity);
    CHECK(bp.earSize < bt.earSize); // Allen's rule
    // locomotion
    Ecology biped = small, serpent = small;
    biped.locomotion = Locomotion::Biped;
    serpent.locomotion = Locomotion::Serpentine;
    CHECK(deriveBlueprint(biped, 1u).legPairs == 1 && deriveBlueprint(biped, 1u).upright);
    CHECK(deriveBlueprint(serpent, 1u).legPairs == 0);
    CHECK(deriveBlueprint(serpent, 1u).tailLength > deriveBlueprint(small, 1u).tailLength);
    // horns: large herbivore yes, small carnivore no
    Ecology bigHerb = big;
    bigHerb.diet = Diet::Herbivore;
    Ecology smallCarn = small;
    smallCarn.diet = Diet::Carnivore;
    CHECK(deriveBlueprint(bigHerb, 1u).horns);
    CHECK(!deriveBlueprint(smallCarn, 1u).horns);
}

void testSymmetry() {
    const Skeleton s = demoSkeleton();
    CHECK(s.finalized());
    CHECK(!s.nodes.empty() && !s.prims().empty());
    // every *L node has an *R partner with mirrored x offset (within the jitter bounds),
    // identical z (z is not jittered) — bilateral symmetry + controlled micro-asymmetry
    int pairs = 0;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        const std::string& name = s.nodes[i].name;
        if (name.empty() || name.back() != 'L') continue;
        const std::string rName = name.substr(0, name.size() - 1) + "R";
        int j = -1;
        for (int k = 0; k < static_cast<int>(s.nodes.size()); ++k)
            if (s.nodes[k].name == rName) { j = k; break; }
        CHECK(j >= 0);
        if (j < 0) continue;
        ++pairs;
        CHECK(s.nodes[i].parent >= 0 && s.nodes[j].parent >= 0);
        CHECK_NEAR(s.nodes[i].offset.z, s.nodes[j].offset.z, 1e-6f);
        const float tol = 0.05f * (0.5f + s.nodes[i].radius * 20.f);
        CHECK(std::fabs(s.nodes[i].offset.x + s.nodes[j].offset.x) < tol);
    }
    CHECK(pairs >= 6); // eyes, ears, horns, 2 leg chains x 3 nodes
    // spine nodes lie on the symmetry plane (|x| small vs. body size)
    Vec3 mn, mx;
    s.bounds(mn, mx);
    const float bodyR = 0.5f * (mx.x - mn.x);
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        const std::string& name = s.nodes[i].name;
        if (name == "torso" || name == "neck" || name == "head")
            CHECK(std::fabs(s.worldPos(i).x) < 0.05f * bodyR);
    }
}

void testAnatomySdf() {
    const Skeleton s = demoSkeleton();
    Anatomy an;
    an.seed = 7u;
    const Vec3 torso = s.worldPos(0);
    CHECK(anatomySdf(s, an, torso) < 0.f);               // inside the torso
    CHECK(anatomySdf(s, an, {100.f, 100.f, 100.f}) > 0.f); // far outside
    CHECK(anatomySdf(s, an, {0.31f, 1.2f, -0.2f}) == anatomySdf(s, an, {0.31f, 1.2f, -0.2f})); // deterministic
    // continuity along the spine: no jumps despite smin layers + noise detail
    const Vec3 a = s.worldPos(0);
    int head = -1;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
        if (s.nodes[i].name == "head") head = i;
    CHECK(head >= 0);
    const Vec3 b = s.worldPos(head);
    float prev = anatomySdf(s, an, a);
    float maxJump = 0.f;
    for (int k = 1; k <= 200; ++k) {
        const float t = static_cast<float>(k) / 200.f;
        const Vec3 p = a + (b - a) * t;
        const float d = anatomySdf(s, an, p);
        maxJump = std::fmax(maxJump, std::fabs(d - prev));
        prev = d;
    }
    const float step = fuhgl::math::length(b - a) / 200.f;
    CHECK(maxJump < 4.f * step + an.detailAmp * 2.f + an.scaleAmp); // Lipschitz-ish bound
    // detail is actually present: field differs from a detail-free variant
    Anatomy flat = an;
    flat.detailAmp = 0.f;
    flat.scaleAmp = 0.f;
    bool differs = false;
    for (int k = 0; k < 20 && !differs; ++k) {
        const Vec3 p = a + Vec3{0.05f * k, 0.02f * k, 0.03f * k};
        differs = anatomySdf(s, an, p) != anatomySdf(s, flat, p);
    }
    CHECK(differs);
}

void testExtractSurface() {
    const Skeleton s = demoSkeleton();
    Anatomy an;
    an.seed = 3u;
    const auto surf = extractSurface(s, an, 40);
    CHECK(!surf.mesh.indices.empty());
    CHECK(surf.mesh.indices.size() % 3 == 0);
    CHECK(surf.mesh.vertexCount() > 100);
    CHECK(surf.curvature.size() == surf.mesh.vertexCount());
    CHECK(surf.material.size() == surf.mesh.vertexCount());
    bool unitNormals = true, finiteCurv = true, sawKeratin = false, sawSkin = false;
    for (std::size_t i = 0; i < surf.mesh.vertexCount(); ++i) {
        const float* v = &surf.mesh.vertices[i * 11];
        const float nl = std::sqrt(v[3] * v[3] + v[4] * v[4] + v[5] * v[5]);
        if (std::fabs(nl - 1.f) > 1e-3f) unitNormals = false;
        if (!std::isfinite(surf.curvature[i])) finiteCurv = false;
        if (surf.material[i] == static_cast<unsigned char>(SurfaceMaterial::Keratin)) sawKeratin = true;
        if (surf.material[i] == static_cast<unsigned char>(SurfaceMaterial::Skin)) sawSkin = true;
        CHECK(surf.material[i] <= 2);
    }
    CHECK(unitNormals);
    CHECK(finiteCurv);
    CHECK(sawSkin);
    CHECK(sawKeratin); // the demo herbivore has horns -> sharp keratin prims on the surface
}

void testReactionDiffusion() {
    Pattern pt;
    pt.seed = 11u;
    pt.iterations = 400;
    const auto m1 = reactionDiffusion(pt);
    const auto m2 = reactionDiffusion(pt);
    CHECK(m1.size() == static_cast<std::size_t>(pt.gridU) * pt.gridV);
    CHECK(m1 == m2); // deterministic
    float mn = 1.f, mx = 0.f;
    double mean = 0.0, var = 0.0;
    for (float v : m1) {
        mn = std::fmin(mn, v);
        mx = std::fmax(mx, v);
        mean += v;
    }
    mean /= static_cast<double>(m1.size());
    for (float v : m1) var += (v - mean) * (v - mean);
    var /= static_cast<double>(m1.size());
    CHECK(mn >= 0.f && mx <= 1.f);
    CHECK(var > 1e-4); // a real Turing pattern formed (spots/stripes), not a flat field
    // anisotropy stretches the pattern along v: stripes variant correlates more along v
    Pattern stripes = pt;
    stripes.anisotropy = 6.f;
    const auto ms = reactionDiffusion(stripes);
    CHECK(ms.size() == m1.size());
    CHECK(ms != m1);
}

void testBakeMaterial() {
    const Skeleton s = demoSkeleton();
    Anatomy an;
    an.seed = 5u;
    Palette pal;
    Pattern pt;
    pt.seed = 9u;
    pt.iterations = 300;
    const int S = 96;
    const BakedMaps maps = bakeMaterial(s, an, pal, pt, S);
    CHECK(maps.size == S);
    CHECK(maps.albedo.size() == static_cast<std::size_t>(S) * S * 4);
    CHECK(maps.normal.size() == maps.albedo.size());
    CHECK(maps.material.size() == static_cast<std::size_t>(S) * S);
    bool alphaOk = true, varies = false;
    const unsigned char first = maps.albedo[0];
    for (std::size_t i = 0; i < maps.albedo.size(); i += 4) {
        alphaOk = alphaOk && maps.albedo[i + 3] == 255 && maps.normal[i + 3] == 255;
        if (maps.albedo[i] != first) varies = true;
    }
    CHECK(alphaOk);
    CHECK(varies);
    const BakedMaps maps2 = bakeMaterial(s, an, pal, pt, S);
    CHECK(maps2.albedo == maps.albedo && maps2.normal == maps.normal); // deterministic
    // countershading: average luminance on the back (u ~ 0.75, +y of the cross-section)
    // is darker than on the belly (u ~ 0.25)
    double backSum = 0.0, bellySum = 0.0;
    int cnt = 0;
    for (int j = 0; j < S; ++j)
        for (int i = 0; i < S; ++i) {
            const float u = (i + 0.5f) / S;
            const std::size_t idx = (static_cast<std::size_t>(j) * S + i) * 4;
            if (u > 0.70f && u < 0.80f) backSum += lum(&maps.albedo[idx]);
            if (u > 0.20f && u < 0.30f) bellySum += lum(&maps.albedo[idx]);
            ++cnt;
        }
    backSum /= cnt / 8.0;
    bellySum /= cnt / 8.0;
    CHECK(backSum < bellySum);
}

void testIk() {
    Vec3 mid;
    // reachable target: root (0,1,0), target (0,0,0.5), l1 = l2 = 0.6
    CHECK(solveTwoBoneIk({0.f, 1.f, 0.f}, {0.f, 0.f, 0.5f}, 0.6f, 0.6f, {1.f, 0.f, 0.f}, mid));
    CHECK_NEAR(fuhgl::math::length(mid - Vec3{0.f, 1.f, 0.f}), 0.6f, 1e-4f);
    CHECK_NEAR(fuhgl::math::length(Vec3{0.f, 0.f, 0.5f} - mid), 0.6f, 1e-4f);
    // unreachable: clamped to full stretch, still a valid solution
    CHECK(solveTwoBoneIk({0.f, 0.f, 0.f}, {10.f, 0.f, 0.f}, 0.5f, 0.5f, {0.f, 1.f, 0.f}, mid));
    CHECK_NEAR(fuhgl::math::length(mid), 0.5f, 1e-4f);
    // degenerate: zero-length target
    CHECK(!solveTwoBoneIk({0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, 0.5f, 0.5f, {0.f, 1.f, 0.f}, mid));
    // bend plane: (mid - root) stays perpendicular to the rotation axis cross(dir, bendAxis),
    // i.e. the solution lies in the plane spanned by the target direction and the bend axis
    const Vec3 ikRoot{0.f, 1.f, 0.f}, ikTarget{0.3f, 0.f, 0.2f};
    CHECK(solveTwoBoneIk(ikRoot, ikTarget, 0.6f, 0.6f, {0.f, 0.f, 1.f}, mid));
    const Vec3 ikDir = fuhgl::math::normalize(ikTarget - ikRoot);
    const Vec3 ikAxis = fuhgl::math::cross(ikDir, Vec3{0.f, 0.f, 1.f});
    CHECK_NEAR(fuhgl::math::dot(mid - ikRoot, ikAxis), 0.f, 1e-4f);
}

void testGaitPose() {
    const Skeleton s = demoSkeleton();
    Gait gait;
    gait.cycleHz = 1.2f;
    gait.strideLength = 0.4f;
    gait.liftHeight = 0.1f;
    gait.spineWaveAmp = 0.05f;
    gait.breathAmp = 0.03f;
    gait.breathHz = 0.4f;
    const auto flat = [](float, float) { return 0.f; };
    const auto hilly = [](float x, float z) { return 0.15f * std::sin(2.f * x) * std::cos(1.7f * z); };
    const auto p1 = creatureGaitPose(s, gait, 0.3f, hilly);
    const auto p2 = creatureGaitPose(s, gait, 0.3f, hilly);
    CHECK(p1.size() == s.nodes.size());
    CHECK(p1 == p2); // deterministic
    // feet rest on the terrain heightfield (foot center = ground + rest clearance of the foot
    // node, within the swing lift) — the sole never sinks into the ground
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        if (s.nodes[i].part != fuhglgraphics::procedural::BodyPart::Foot) continue;
        const float ground = hilly(p1[i].x, p1[i].z);
        const float clearance = s.worldPos(i).y;
        CHECK(clearance > 0.f);
        CHECK(p1[i].y >= ground + clearance - 1e-4f);
        CHECK(p1[i].y <= ground + clearance + gait.liftHeight + 1e-4f);
    }
    // legs are out of phase: two different legs at the same time are at different heights
    // or positions (not all feet identical)
    bool differ = false;
    for (int i = 0; i < static_cast<int>(s.nodes.size()) && !differ; ++i)
        for (int k = i + 1; k < static_cast<int>(s.nodes.size()); ++k)
            if (s.nodes[i].part == fuhglgraphics::procedural::BodyPart::Foot &&
                s.nodes[k].part == fuhglgraphics::procedural::BodyPart::Foot &&
                fuhgl::math::length(p1[i] - p1[k]) > 1e-6f)
                differ = true;
    CHECK(differ);
    // animation actually moves: pose at t and t + half cycle differ
    const auto p3 = creatureGaitPose(s, gait, 0.3f + 0.5f / gait.cycleHz, flat);
    bool moved = false;
    for (std::size_t i = 0; i < p1.size(); ++i)
        if (fuhgl::math::length(p1[i] - p3[i]) > 1e-6f) moved = true;
    CHECK(moved);
    // empty terrain function -> flat ground
    const auto p4 = creatureGaitPose(s, gait, 0.1f, {});
    CHECK(p4.size() == s.nodes.size());
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
        if (s.nodes[i].part == fuhglgraphics::procedural::BodyPart::Foot)
            CHECK(p4[i].y >= s.worldPos(i).y - 1e-4f &&
                  p4[i].y <= s.worldPos(i).y + gait.liftHeight + 1e-4f);
}

void testBiomeAndPalette() {
    // biome dominant colors: desert ochre (r>g>b), jungle green (g dominant), tundra pale
    const BiomeInfo desert = biomeInfo(CreatureBiome::Desert);
    CHECK(desert.baseColor.x > desert.baseColor.y && desert.baseColor.y > desert.baseColor.z);
    const BiomeInfo jungle = biomeInfo(CreatureBiome::Jungle);
    CHECK(jungle.baseColor.y > jungle.baseColor.x && jungle.baseColor.y > jungle.baseColor.z);
    const BiomeInfo tundra = biomeInfo(CreatureBiome::Tundra);
    CHECK(lum(tundra.baseColor) > 0.7f && satOf(tundra.baseColor) < 0.2f);
    CHECK(biomeInfo(CreatureBiome::Savanna).verticalStalks);
    CHECK(biomeInfo(CreatureBiome::Mountains).rocky);

    // background matching: the palette base starts at the biome color
    Ecology eco;
    eco.biome = CreatureBiome::Desert;
    eco.bodyMassKg = 20.f;
    const fuhglgraphics::procedural::Palette pDesert = derivePalette(eco);
    CHECK(hueDist(hueOf(pDesert.dorsal), hueOf(desert.baseColor)) < 25.f);

    // Gloger's rule: jungle (warm+humid) darker and more saturated than tundra (cold+dry)
    eco.biome = CreatureBiome::Jungle;
    const fuhglgraphics::procedural::Palette pJungle = derivePalette(eco);
    eco.biome = CreatureBiome::Tundra;
    const fuhglgraphics::procedural::Palette pTundra = derivePalette(eco);
    CHECK(lum(pJungle.dorsal) < lum(pTundra.dorsal));
    CHECK(satOf(pJungle.dorsal) > satOf(pTundra.dorsal));

    // nocturnal: cool shift (blue channel >= red) and clearly darker than diurnal
    eco.biome = CreatureBiome::TemperateForest;
    const fuhglgraphics::procedural::Palette pDay = derivePalette(eco);
    eco.nocturnal = true;
    const fuhglgraphics::procedural::Palette pNight = derivePalette(eco);
    CHECK(pNight.dorsal.z >= pNight.dorsal.x);
    CHECK(lum(pNight.dorsal) < lum(pDay.dorsal) * 0.8f);

    // aposematism: small toxic -> max-saturation pattern color, hard contrast to the base
    eco = Ecology{};
    eco.bodyMassKg = 2.f;
    eco.toxic = true;
    const fuhglgraphics::procedural::Palette pTox = derivePalette(eco);
    CHECK(satOf(pTox.patternColor) > 0.8f);
    const Vec3 dc = pTox.patternColor - pTox.dorsal;
    CHECK(fuhgl::math::length(dc) > 0.4f); // hard contrast in RGB space
    // large herbivore -> muted, desaturated earth tones (lower saturation than a small one)
    eco.toxic = false;
    eco.bodyMassKg = 500.f;
    eco.diet = Diet::Herbivore;
    const fuhglgraphics::procedural::Palette pBig = derivePalette(eco);
    eco.bodyMassKg = 2.f;
    eco.diet = Diet::Omnivore;
    const fuhglgraphics::procedural::Palette pSmall = derivePalette(eco);
    CHECK(satOf(pBig.dorsal) < satOf(pSmall.dorsal));

    // HSV harmony: belly = brighter (V~0.8) at ~half saturation; accent ~ complementary (+180)
    CHECK(lum(pDesert.ventral) > 0.7f);
    CHECK(satOf(pDesert.ventral) <= satOf(pDesert.dorsal) * 0.6f + 0.05f);
    CHECK_NEAR(hueDist(hueOf(pDesert.accent), hueOf(pDesert.dorsal)), 180.f, 30.f);
    CHECK_NEAR(hueDist(hueOf(pDesert.patternColor), hueOf(pDesert.dorsal)), 15.f, 8.f);

    // roughness from humidity: humid jungle glossier than dry desert
    CHECK(derivePalette([] { Ecology e; e.biome = CreatureBiome::Jungle; return e; }()).roughness <
          pDesert.roughness);
}

void testDerivePattern() {
    Ecology eco;
    eco.bodyMassKg = 20.f;
    // dense vegetation -> leopard spots preset
    eco.biome = CreatureBiome::Jungle;
    fuhglgraphics::procedural::Pattern pt = derivePattern(eco, 1u);
    CHECK(pt.mode == PatternMode::ReactionDiffusion);
    CHECK_NEAR(pt.feed, 0.030f, 1e-5f);
    CHECK_NEAR(pt.kill, 0.062f, 1e-5f);
    // tall grass -> zebra/tiger stripes preset + vertical anisotropy
    eco.biome = CreatureBiome::Savanna;
    pt = derivePattern(eco, 1u);
    CHECK_NEAR(pt.feed, 0.029f, 1e-5f);
    CHECK_NEAR(pt.kill, 0.057f, 1e-5f);
    CHECK(pt.anisotropy >= 2.f);
    // rocky mountains -> Voronoi disruptive cells
    eco.biome = CreatureBiome::Mountains;
    pt = derivePattern(eco, 1u);
    CHECK(pt.mode == PatternMode::VoronoiCells);
    // open terrain -> countershading only (no hard pattern)
    eco.biome = CreatureBiome::Desert;
    pt = derivePattern(eco, 1u);
    CHECK(pt.mode == PatternMode::CountershadingOnly);
    CHECK(pt.strength == 0.f);
    // body size -> feature size: heavier animal -> smaller frequencyScale (larger features)
    eco.biome = CreatureBiome::Jungle;
    const float fsSmall = derivePattern(eco, 1u).frequencyScale;
    eco.bodyMassKg = 500.f;
    const float fsBig = derivePattern(eco, 1u).frequencyScale;
    CHECK(fsBig < fsSmall);
    // Murray coupling on by default
    CHECK(derivePattern(eco, 1u).murrayCoupling);
    // the presets really produce different Turing masks
    fuhglgraphics::procedural::Pattern a, b;
    a.feed = 0.030f; a.kill = 0.062f; a.iterations = 300;
    b.feed = 0.029f; b.kill = 0.057f; b.iterations = 300;
    CHECK(reactionDiffusion(a) != reactionDiffusion(b));
    // regression: every RD preset of derivePattern really forms a pattern — neither dies out
    // (all 0, the former spot preset) nor saturates (all 1, the former stripe preset)
    const CreatureBiome rdBiomes[4] = {CreatureBiome::Jungle, CreatureBiome::Savanna,
                                       CreatureBiome::TemperateForest, CreatureBiome::Swamp};
    for (CreatureBiome b2 : rdBiomes) {
        eco.biome = b2;
        eco.bodyMassKg = 40.f;
        fuhglgraphics::procedural::Pattern p2 = derivePattern(eco, 3u);
        if (p2.mode != PatternMode::ReactionDiffusion) continue;
        const auto m = reactionDiffusion(p2);
        double mean = 0.0;
        for (float v : m) mean += v;
        mean /= static_cast<double>(m.size());
        CHECK(mean > 0.05 && mean < 0.9);
    }
}

void testBakeModes() {
    const Skeleton s = demoSkeleton();
    Anatomy an;
    an.seed = 5u;
    Ecology eco;
    eco.bodyMassKg = 80.f;
    eco.diet = Diet::Herbivore;
    eco.biome = CreatureBiome::Mountains;
    const Palette pal = derivePalette(eco);
    const int S = 64;
    // Voronoi mode: hard cell pattern -> strong albedo variation
    Pattern pt = derivePattern(eco, 3u);
    const BakedMaps mv = bakeMaterial(s, an, pal, pt, S);
    CHECK(mv.material.size() == static_cast<std::size_t>(S) * S);
    double mean = 0.0, var = 0.0;
    for (std::size_t i = 0; i < mv.albedo.size(); i += 4) mean += mv.albedo[i];
    mean /= mv.albedo.size() / 4;
    for (std::size_t i = 0; i < mv.albedo.size(); i += 4) {
        const double d = mv.albedo[i] - mean;
        var += d * d;
    }
    var /= mv.albedo.size() / 4;
    CHECK(var > 25.0); // real pattern, not a flat fill
    // countershading-only mode (desert): still dorsal-darker-than-ventral, deterministic
    eco.biome = CreatureBiome::Desert;
    const Palette palD = derivePalette(eco);
    Pattern ptD = derivePattern(eco, 3u);
    CHECK(ptD.mode == PatternMode::CountershadingOnly);
    const BakedMaps md = bakeMaterial(s, an, palD, ptD, S);
    const BakedMaps md2 = bakeMaterial(s, an, palD, ptD, S);
    CHECK(md.albedo == md2.albedo);
    double backSum = 0.0, bellySum = 0.0;
    int cnt = 0;
    for (int j = 0; j < S; ++j)
        for (int i = 0; i < S; ++i) {
            const float u = (i + 0.5f) / S;
            const std::size_t idx = (static_cast<std::size_t>(j) * S + i) * 4;
            if (u > 0.70f && u < 0.80f) backSum += lum(&md.albedo[idx]);
            if (u > 0.20f && u < 0.30f) bellySum += lum(&md.albedo[idx]);
            ++cnt;
        }
    CHECK(backSum / (cnt / 8.0) < bellySum / (cnt / 8.0));
}


// --- regression tests for the fixed generator -----------------------------------------

using fuhglgraphics::procedural::BodyPart;

int nodeIndex(const Skeleton& s, const std::string& name) {
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
        if (s.nodes[i].name == name) return i;
    return -1;
}

struct SkeletonNodeRef {
    float r;
    Vec3 ell;
};

/// lowest point of all ellipsoid prims (feet soles / belly)
float lowestBottom(const Skeleton& s) {
    float lo = 1e9f;
    for (const auto& p : s.prims())
        if (!p.capsule) lo = std::fmin(lo, p.a.y - p.ra * p.ell.y);
    return lo;
}

void testCreatureFixes() {
    Ecology eco;
    eco.bodyMassKg = 80.f;
    eco.diet = Diet::Herbivore;
    // realistic allometry: an 80 kg animal is not a 1.3 m thick ball
    const Blueprint bp = deriveBlueprint(eco, 3u);
    CHECK(bp.bodyRadius > 0.12f && bp.bodyRadius < 0.4f);
    CHECK(bp.bodyLength > 4.f * bp.bodyRadius);
    CHECK_NEAR(bp.bodyMassKg, 80.f, 1e-4f);
    // feet stand exactly on the ground (they used to sink by 0.15 R + foot radius)
    const Locomotion locs[3] = {Locomotion::Quadruped, Locomotion::Biped, Locomotion::Serpentine};
    for (Locomotion l : locs) {
        Ecology e = eco;
        e.locomotion = l;
        const Skeleton s = buildBlueprintSkeleton(deriveBlueprint(e, 5u));
        CHECK(std::fabs(lowestBottom(s)) < 1e-3f);
    }
    // bipeds stand on hind legs (hip/knee/footH), they used to get front legs only
    {
        Ecology e = eco;
        e.locomotion = Locomotion::Biped;
        const Skeleton s = buildBlueprintSkeleton(deriveBlueprint(e, 5u));
        CHECK(nodeIndex(s, "hipL") >= 0 && nodeIndex(s, "footHR") >= 0);
        CHECK(nodeIndex(s, "shoulderL") < 0);
        CHECK(s.nodes[0].ellipsoid.y > s.nodes[0].ellipsoid.z); // upright torso
        CHECK(s.worldPos(nodeIndex(s, "head")).y > s.worldPos(0).y);
    }
    // eyes and ears stick out of the head ellipsoid (they used to be buried inside)
    {
        const Skeleton s = buildBlueprintSkeleton(bp);
        const int head = nodeIndex(s, "head");
        const Vec3 hc = s.worldPos(head);
        const SkeletonNodeRef hn{s.nodes[head].radius, s.nodes[head].ellipsoid};
        const char* names[2] = {"eyeR", "earR"};
        for (const char* nm : names) {
            const int i = nodeIndex(s, nm);
            CHECK(i >= 0);
            const Vec3 c = s.worldPos(i);
            const Vec3 dir = fuhgl::math::normalize(c - hc);
            const float r = s.nodes[i].radius * std::fmax(s.nodes[i].ellipsoid.x,
                                                          std::fmax(s.nodes[i].ellipsoid.y, s.nodes[i].ellipsoid.z));
            const Vec3 tip = c + dir * r;
            const Vec3 q{(tip.x - hc.x) / (hn.r * hn.ell.x), (tip.y - hc.y) / (hn.r * hn.ell.y),
                         (tip.z - hc.z) / (hn.r * hn.ell.z)};
            CHECK(fuhgl::math::length(q) > 1.f);
        }
        // a link capsule belongs to the parent's segment: the shin is LegLower, not Foot
        for (const auto& p : s.prims())
            if (p.capsule) CHECK(p.part == s.nodes[s.nodes[p.node].parent].part);
    }
    // uvs: the unwrap axis runs through the torso, so both halves of u are used
    {
        const Skeleton s = buildBlueprintSkeleton(bp);
        const auto surf = extractSurface(s, deriveAnatomy(bp), 40);
        int lowU = 0, highU = 0;
        for (std::size_t i = 0; i < surf.mesh.vertexCount(); ++i)
            (surf.mesh.vertices[i * 11 + 9] < 0.5f ? lowU : highU)++;
        const int n = lowU + highU;
        CHECK(lowU > n / 5 && highU > n / 5);
    }
    // anatomy scales with the animal: blend radii proportional to the body radius
    {
        Ecology small = eco, big = eco;
        small.bodyMassKg = 2.f;
        big.bodyMassKg = 2000.f;
        const Anatomy as = deriveAnatomy(deriveBlueprint(small, 1u));
        const Anatomy ab = deriveAnatomy(deriveBlueprint(big, 1u));
        CHECK(ab.skinBlendK > 5.f * as.skinBlendK);
        CHECK(as.fatThickness > 0.f);
    }
}

void testGaitFixes() {
    const Skeleton s = demoSkeleton();
    Gait gait;
    gait.strideLength = 0.6f;  // far reach: the body must lower, feet stay attached
    gait.liftHeight = 0.05f;
    gait.spineWaveAmp = 0.f;
    gait.breathAmp = 0.f;
    const auto hilly = [](float x, float z) { return 0.1f * std::sin(1.3f * x + z); };
    for (float t : {0.f, 0.21f, 0.47f, 0.8f}) {
        const auto pose = creatureGaitPose(s, gait, t, hilly);
        for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
            if (s.nodes[i].part != BodyPart::Foot) continue;
            const int knee = s.nodes[i].parent;
            const int hip = s.nodes[knee].parent;
            // segment lengths preserved (no detached feet)
            const float l2 = fuhgl::math::length(s.worldPos(i) - s.worldPos(knee));
            const float l1 = fuhgl::math::length(s.worldPos(knee) - s.worldPos(hip));
            CHECK_NEAR(fuhgl::math::length(pose[i] - pose[knee]), l2, 2e-3f);
            CHECK_NEAR(fuhgl::math::length(pose[knee] - pose[hip]), l1, 2e-3f);
            // foot on the terrain (+ rest clearance)
            CHECK(pose[i].y >= hilly(pose[i].x, pose[i].z) + s.worldPos(i).y - 2e-3f);
            // knees bend in the sagittal plane (they used to bow sideways)
            CHECK(std::fabs(pose[knee].x - pose[hip].x) < 0.25f * l1);
        }
    }
    // mass -> gait scaling laws
    Ecology small, big;
    small.bodyMassKg = 2.f;
    big.bodyMassKg = 500.f;
    const Gait gs = fuhglgraphics::procedural::deriveGait(deriveBlueprint(small, 1u));
    const Gait gb = fuhglgraphics::procedural::deriveGait(deriveBlueprint(big, 1u));
    CHECK(gb.cycleHz < gs.cycleHz);
    CHECK(gb.strideLength > gs.strideLength);
    CHECK(gb.breathHz < gs.breathHz);
    // posed skeleton re-derives offsets: world positions equal the pose
    const auto pose = creatureGaitPose(s, gait, 0.3f, {});
    const Skeleton ps = fuhglgraphics::procedural::applyPose(s, pose);
    CHECK(ps.finalized());
    for (std::size_t i = 0; i < pose.size(); ++i)
        CHECK(fuhgl::math::length(ps.worldPos(static_cast<int>(i)) - pose[i]) < 1e-4f);
}

void testHumans() {
    using namespace fuhglgraphics::procedural;
    const auto bpOf = [](Sex sx, float age) {
        HumanTraits t;
        t.sex = sx;
        t.ageYears = age;
        return deriveHumanBlueprint(t, 7u);
    };
    // growth curve: monotonic in childhood, males taller as adults, shrinking in old age
    float prev = 0.f;
    for (float a : {0.f, 1.f, 3.f, 6.f, 10.f, 14.f, 18.f}) {
        const float h = bpOf(Sex::Female, a).stature;
        CHECK(h > prev);
        prev = h;
    }
    const HumanBlueprint woman = bpOf(Sex::Female, 30.f), man = bpOf(Sex::Male, 30.f);
    const HumanBlueprint baby = bpOf(Sex::Male, 0.5f), girl = bpOf(Sex::Female, 7.f);
    const HumanBlueprint oldMan = bpOf(Sex::Male, 85.f);
    CHECK(man.stature > woman.stature + 0.05f);
    CHECK(man.stature > 1.6f && man.stature < 1.95f);
    CHECK(oldMan.stature < man.stature);
    // proportions: big infant head, short infant legs
    CHECK(baby.headHeight / baby.stature > 1.5f * man.headHeight / man.stature);
    CHECK(baby.legLength / baby.stature < man.legLength / man.stature - 0.1f);
    // dimorphism after puberty only
    CHECK(woman.hipWidth / woman.shoulderWidth > man.hipWidth / man.shoulderWidth + 0.1f);
    CHECK(woman.breast > 0.2f && man.breast == 0.f && girl.breast == 0.f);
    CHECK(man.browRidge > 0.5f && woman.browRidge == 0.f);
    CHECK(girl.puberty < 0.01f && man.puberty > 0.99f);
    // build traits: dimorphism, frame, fat distribution, breast size (defaults keep the old look)
    {
        const auto bpT = [](Sex sx, auto&& edit) {
            HumanTraits t;
            t.sex = sx;
            t.ageYears = 30.f;
            edit(t);
            return deriveHumanBlueprint(t, 7u);
        };
        const auto none = [](HumanTraits&) {};
        const auto hipsOverShoulders = [](const HumanBlueprint& b) { return b.hipWidth / b.shoulderWidth; };
        // dimorphism: 0 = the two sexes meet, higher = further apart; the sex order never flips
        for (float d : {0.f, 0.75f, 1.f, 1.5f}) {
            const float f = hipsOverShoulders(bpT(Sex::Female, [d](HumanTraits& t) { t.dimorphism = d; }));
            const float m = hipsOverShoulders(bpT(Sex::Male, [d](HumanTraits& t) { t.dimorphism = d; }));
            CHECK(f >= m - 1e-4f);
        }
        const auto gap = [&](float d) {
            const auto e = [d](HumanTraits& t) { t.dimorphism = d; };
            return hipsOverShoulders(bpT(Sex::Female, e)) - hipsOverShoulders(bpT(Sex::Male, e));
        };
        CHECK(gap(0.f) < 0.02f);
        CHECK(gap(1.5f) > gap(1.f) + 0.03f);
        CHECK(gap(1.f) > gap(0.5f) + 0.03f);
        CHECK(bpT(Sex::Male, [](HumanTraits& t) { t.dimorphism = 0.f; }).browRidge < 0.5f * man.browRidge);
        CHECK(bpT(Sex::Female, [](HumanTraits& t) { t.dimorphism = 0.f; }).breast == 0.f);
        CHECK(bpT(Sex::Female, [](HumanTraits& t) { t.dimorphism = 1.5f; }).breast >
              bpT(Sex::Female, none).breast - 1e-4f);
        // frame: broader shoulders, hips, wrists; the stature does not change
        const HumanBlueprint slight = bpT(Sex::Male, [](HumanTraits& t) { t.frame = 0.f; });
        const HumanBlueprint broad = bpT(Sex::Male, [](HumanTraits& t) { t.frame = 1.f; });
        CHECK(broad.shoulderWidth > slight.shoulderWidth * 1.12f);
        CHECK(broad.hipWidth > slight.hipWidth * 1.1f);
        CHECK(broad.wristR > slight.wristR * 1.15f);
        CHECK_NEAR(broad.stature, slight.stature, 1e-6f);
        // fat distribution: central fat widens the waist, peripheral fat the hips and thighs
        const auto fatty = [&](Sex sx, float fd) {
            return bpT(sx, [fd](HumanTraits& t) { t.bodyFat = 0.85f; t.fatDistribution = fd; });
        };
        for (Sex sx : {Sex::Female, Sex::Male}) {
            const HumanBlueprint apple = fatty(sx, -1.f), mid = fatty(sx, 0.f), pear = fatty(sx, 1.f);
            CHECK(apple.waistWidth > mid.waistWidth && mid.waistWidth > pear.waistWidth);
            CHECK(apple.bellyFat > pear.bellyFat);
            CHECK(pear.hipWidth > mid.hipWidth && mid.hipWidth > apple.hipWidth);
            CHECK(pear.thighR > apple.thighR);
            CHECK(mid.waistWidth > bpT(sx, none).waistWidth * 1.2f); // body fat itself still shows
        }
        // children store fat evenly: with the same body fat the thighs gain at least as much as
        // the waist (no adult belt), while in adults the waist gains more than the thighs
        for (Sex sx : {Sex::Female, Sex::Male}) {
            const auto ratio = [&](float age, float fatv, auto get) {
                HumanTraits t;
                t.sex = sx;
                t.ageYears = age;
                t.bodyFat = fatv;
                return get(deriveHumanBlueprint(t, 5u));
            };
            const auto waist = [](const HumanBlueprint& b) { return b.waistWidth / b.stature; };
            const auto thigh = [](const HumanBlueprint& b) { return b.thighR / b.stature; };
            const float kw = ratio(6.f, 0.8f, waist) / ratio(6.f, 0.12f, waist), kt = ratio(6.f, 0.8f, thigh) / ratio(6.f, 0.12f, thigh);
            const float aw = ratio(30.f, 0.8f, waist) / ratio(30.f, 0.12f, waist), at = ratio(30.f, 0.8f, thigh) / ratio(30.f, 0.12f, thigh);
            CHECK(kt >= 0.97f * kw);
            CHECK(aw > at);
            CHECK(kw < aw); // the child's waist grows less than the adult's
        }
        // breast size override for any sex, scaled by puberty
        CHECK_NEAR(bpT(Sex::Male, [](HumanTraits& t) { t.breastSize = 0.6f; }).breast, 0.6f, 1e-4f);
        CHECK(bpT(Sex::Female, [](HumanTraits& t) { t.breastSize = 0.f; }).breast == 0.f);
        CHECK(bpT(Sex::Female, [](HumanTraits& t) { t.breastSize = 1.f; }).breast >
              bpT(Sex::Female, [](HumanTraits& t) { t.breastSize = 0.3f; }).breast);
        // muscle shows in the silhouette
        CHECK(bpT(Sex::Male, [](HumanTraits& t) { t.muscle = 1.f; }).upperArmR >
              1.2f * bpT(Sex::Male, [](HumanTraits& t) { t.muscle = 0.f; }).upperArmR);
        // every combination builds a valid, finalized skeleton with mirrored limbs
        for (Sex sx : {Sex::Female, Sex::Male})
            for (float d : {0.f, 1.5f})
                for (float fr : {0.f, 1.f}) {
                    HumanTraits t;
                    t.sex = sx;
                    t.dimorphism = d;
                    t.frame = fr;
                    t.bodyFat = 0.9f;
                    t.fatDistribution = -1.f;
                    const Skeleton sk = buildHumanSkeleton(deriveHumanBlueprint(t, 3u));
                    CHECK(sk.finalized());
                    int l = -1, r = -1;
                    for (int i = 0; i < static_cast<int>(sk.nodes.size()); ++i) {
                        if (sk.nodes[static_cast<std::size_t>(i)].name == "hipL") l = i;
                        if (sk.nodes[static_cast<std::size_t>(i)].name == "hipR") r = i;
                    }
                    CHECK(l >= 0 && r >= 0);
                    CHECK_NEAR(sk.worldPos(l).x, -sk.worldPos(r).x, 1e-4f);
                }
    }
    // ageing
    CHECK(oldMan.kyphosis > 0.3f && man.kyphosis == 0.f);
    CHECK(oldMan.elderly > 0.9f);

    for (const HumanBlueprint* bp : {&woman, &man, &baby, &oldMan}) {
        const Skeleton s = buildHumanSkeleton(*bp);
        CHECK(s.finalized());
        CHECK(std::fabs(lowestBottom(s)) < 1e-3f); // feet on the floor
        Vec3 mn, mx;
        s.bounds(mn, mx);
        CHECK(std::fabs(mx.y - bp->stature) < 0.1f * bp->stature); // height ~ stature
        CHECK(s.nodes[0].ellipsoid.y > s.nodes[0].ellipsoid.z);  // upright -> Y unwrap
        CHECK(nodeIndex(s, "handL") >= 0 && nodeIndex(s, "toeR") >= 0 && nodeIndex(s, "eyeL") >= 0);
        // bilateral symmetry of the L/R pairs
        for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
            const std::string& nm = s.nodes[i].name;
            if (nm.empty() || nm.back() != 'L') continue;
            const int j = nodeIndex(s, nm.substr(0, nm.size() - 1) + "R");
            CHECK(j >= 0);
            if (j >= 0) CHECK_NEAR(s.worldPos(i).x, -s.worldPos(j).x, 1e-4f);
        }
    }
    CHECK(nodeIndex(buildHumanSkeleton(woman), "breastL") >= 0);
    CHECK(nodeIndex(buildHumanSkeleton(man), "breastL") < 0);

    // mesh + paint: valid, deterministic, clothing differs from skin
    HumanTraits t;
    t.sex = Sex::Female;
    t.ageYears = 30.f;
    const Skeleton s = buildHumanSkeleton(woman);
    const Anatomy an = deriveHumanAnatomy(woman);
    CHECK(an.scaleAmp == 0.f);
    SurfaceMasks surf = extractSurface(s, an, 72);
    CHECK(surf.mesh.vertexCount() > 500);
    const HumanLook look = deriveHumanLook(t, 7u);
    CHECK(look.clothing == Clothing::ShirtTrousers);
    SurfaceMasks surf2 = surf;
    paintHuman(surf, s, woman, look, an);
    paintHuman(surf2, s, woman, look, an);
    CHECK(surf.mesh.vertices == surf2.mesh.vertices);
    int distinct = 0;
    for (std::size_t i = 0; i + 1 < surf.mesh.vertexCount(); i += 37)
        if (std::fabs(surf.mesh.vertices[i * 11 + 6] - surf.mesh.vertices[(i + 1) * 11 + 6]) > 0.05f) ++distinct;
    CHECK(distinct > 3);
    // looks by age: onesie for babies, grey hair for the elderly
    HumanTraits tb = t, to = t;
    tb.ageYears = 1.f;
    to.ageYears = 82.f;
    CHECK(deriveHumanLook(tb, 1u).clothing == Clothing::Onesie);
    CHECK(satOf(deriveHumanLook(to, 1u).hair) < satOf(look.hair));

    // walking: feet on the floor, arms swing opposite to the legs
    const Gait g = deriveHumanGait(man);
    const Skeleton ms = buildHumanSkeleton(man);
    const auto p0 = creatureGaitPose(ms, g, 0.f, {});
    const auto p1 = creatureGaitPose(ms, g, 0.5f / g.cycleHz, {});
    const int handL = nodeIndex(ms, "handL"), ankleL = nodeIndex(ms, "ankleL");
    CHECK(p0[ankleL].y >= ms.worldPos(ankleL).y - 2e-3f);
    const float dHand = p1[handL].z - p0[handL].z, dFoot = p1[ankleL].z - p0[ankleL].z;
    CHECK(std::fabs(dHand) > 0.02f && std::fabs(dFoot) > 0.02f);
    CHECK(dHand * dFoot < 0.f);
}

void testZombie() {
    using namespace fuhglgraphics::procedural;
    ZombieParams zp;
    zp.decay = 0.8f;
    zp.seed = 4u;
    // creatures
    Ecology eco;
    eco.bodyMassKg = 60.f;
    eco.diet = Diet::Herbivore;
    eco.biome = CreatureBiome::Savanna;
    const Blueprint bp = deriveBlueprint(eco, 9u);
    const Skeleton s0 = buildBlueprintSkeleton(bp);
    Skeleton s1 = s0;
    zombifySkeleton(s1, zp);
    Skeleton s2 = s0;
    zombifySkeleton(s2, zp);
    // original nodes kept in order; large wounds (+ exposed bone) are appended
    CHECK(s1.finalized() && s1.nodes.size() > s0.nodes.size());
    CHECK(s1.nodes.size() == s2.nodes.size() && s1.prims().size() == s2.prims().size()); // deterministic
    for (std::size_t i = 0; i < s1.nodes.size(); ++i)
        CHECK(fuhgl::math::length(s1.nodes[i].offset - s2.nodes[i].offset) < 1e-7f);
    for (std::size_t i = 0; i < s0.nodes.size(); ++i) {
        CHECK(s1.nodes[i].name == s0.nodes[i].name);
        if (s0.nodes[i].part == BodyPart::LegUpper) CHECK(s1.nodes[i].radius < s0.nodes[i].radius);
    }
    const int head = nodeIndex(s0, "head");
    CHECK(s1.worldPos(head).y < s0.worldPos(head).y); // head hangs low
    const Anatomy a0 = deriveAnatomy(bp);
    const Anatomy a1 = zombifyAnatomy(a0, s1, zp);
    CHECK(a1.woundDepth > 0.f && a0.woundDepth == 0.f);
    CHECK(!extractSurface(s1, a1, 36).mesh.indices.empty());
    bool carved = false;
    Vec3 mn, mx;
    s1.bounds(mn, mx);
    for (int k = 0; k < 400 && !carved; ++k) {
        const Vec3 p = mn + Vec3{(mx.x - mn.x) * ((k * 37) % 100) / 100.f, (mx.y - mn.y) * ((k * 53) % 100) / 100.f,
                                 (mx.z - mn.z) * ((k * 71) % 100) / 100.f};
        Anatomy healthy = a1;
        healthy.woundDepth = 0.f;
        carved = anatomySdf(s1, a1, p) > anatomySdf(s1, healthy, p) + 1e-5f;
    }
    CHECK(carved); // wounds really cut into the flesh
    const Palette p0 = derivePalette(eco);
    const Palette p1 = zombifyPalette(p0, zp);
    CHECK(satOf(p1.dorsal) < satOf(p0.dorsal) + 0.1f);
    CHECK(p1.rot > 0.5f && p1.blood > 0.5f && p0.rot == 0.f);
    CHECK(lum(p1.accent) > lum(p0.accent)); // milky eyes
    Ecology zEco = eco;
    const Pattern pt = derivePattern(zEco, 2u);
    Pattern ptFast = pt;
    ptFast.iterations = 100;
    const BakedMaps mz = bakeMaterial(s1, a1, p1, ptFast, 48);
    CHECK(mz.size == 48);
    const Gait g0 = deriveGait(bp);
    const Gait g1 = zombifyGait(g0, zp);
    CHECK(g1.cycleHz < g0.cycleHz && g1.liftHeight < g0.liftHeight);
    CHECK(g1.breathAmp == 0.f && g1.limp > 0.f);
    const auto pose = creatureGaitPose(s1, g1, 0.4f, {});
    CHECK(pose.size() == s1.nodes.size());

    // humans
    HumanTraits t;
    t.sex = Sex::Male;
    t.ageYears = 40.f;
    const HumanBlueprint hb = deriveHumanBlueprint(t, 3u);
    const Skeleton h0 = buildHumanSkeleton(hb);
    Skeleton h1 = h0;
    zombifySkeleton(h1, zp);
    const int handL = nodeIndex(h0, "handL"), handR = nodeIndex(h0, "handR");
    // outstretched arms: hands far in front of the body and raised
    CHECK(h1.worldPos(handL).z > h0.worldPos(handL).z + 0.2f || h1.worldPos(handR).z > h0.worldPos(handR).z + 0.2f);
    CHECK(h1.worldPos(handL).y > h0.worldPos(handL).y && h1.worldPos(handR).y > h0.worldPos(handR).y);
    ZombieParams down = zp;
    down.armRaise = 0.f;
    Skeleton h2 = h0;
    zombifySkeleton(h2, down);
    CHECK(std::fabs(h2.worldPos(nodeIndex(h0, "elbowL")).z - h0.worldPos(nodeIndex(h0, "elbowL")).z) < 0.05f);
    const HumanLook l0 = deriveHumanLook(t, 3u);
    const HumanLook l1 = zombifyLook(l0, zp);
    CHECK(satOf(l1.skin) < satOf(l0.skin));
    CHECK(hueDist(hueOf(l1.skin), 95.f) < hueDist(hueOf(l0.skin), 95.f));
    CHECK(l1.torn > 0.f && l1.blood > 0.f && l1.dirt > 0.f);
    CHECK(lum(l1.iris) > lum(l0.iris));
    const Anatomy ha = zombifyAnatomy(deriveHumanAnatomy(hb), h1, zp);
    SurfaceMasks hs = extractSurface(h1, ha, 56);
    CHECK(!hs.mesh.indices.empty());
    paintHuman(hs, h1, hb, l1, ha);
    // no decay -> colors unchanged
    ZombieParams none = zp;
    none.decay = 0.f;
    const Palette pn = zombifyPalette(p0, none);
    CHECK(fuhgl::math::length(pn.dorsal - p0.dorsal) < 1e-3f);
}


/// @brief Regression coverage for individual facial geometry and layered zombie decay.
void testHumanIdentityAndDecay() {
    using namespace fuhglgraphics::procedural;
    HumanTraits traits;
    traits.sex = Sex::Male;
    const HumanBlueprint bp = deriveHumanBlueprint(traits, 13u);
    const Skeleton healthy = buildHumanSkeleton(bp);
    const Skeleton repeat = buildHumanSkeleton(deriveHumanBlueprint(traits, 13u));
    const Skeleton different = buildHumanSkeleton(deriveHumanBlueprint(traits, 42u));
    const int eye = nodeIndex(healthy, "eyeL"), nose = nodeIndex(healthy, "nose");
    CHECK_NEAR(healthy.worldPos(eye).x, repeat.worldPos(eye).x, 1e-7f);
    CHECK_NEAR(healthy.nodes[nose].radius, repeat.nodes[nose].radius, 1e-7f);
    // Compare normalized geometry, so different stature alone cannot pass this test.
    const float otherHeight = deriveHumanBlueprint(traits, 42u).headHeight;
    CHECK(std::fabs(healthy.worldPos(eye).x / bp.headHeight -
                    different.worldPos(nodeIndex(different, "eyeL")).x / otherHeight) > 1e-4f);
    CHECK(std::fabs(healthy.nodes[nose].radius / bp.headHeight -
                    different.nodes[nodeIndex(different, "nose")].radius / otherHeight) > 1e-4f);

    ZombieParams params;
    params.decay = 1.f;
    params.missingParts = false;
    params.bigWounds = 0;
    Skeleton decayed = healthy;
    zombifySkeleton(decayed, params);
    CHECK(healthy.loft && decayed.loft && healthy.loft != decayed.loft);
    CHECK_NEAR(decayed.loft->tubes.front().r[4], 0.82f * healthy.loft->tubes.front().r[4], 1e-6f);
    CHECK_NEAR(decayed.loft->trunk[4].halfWidth, 0.92f * healthy.loft->trunk[4].halfWidth, 1e-6f);
    CHECK_NEAR(healthy.loft->tubes.front().r[4], repeat.loft->tubes.front().r[4], 1e-7f);
    for (std::size_t i = 0; i < healthy.nodes.size(); ++i) {
        const auto layer = healthy.nodes[i].layer;
        if (layer == TissueLayer::Skeletal || layer == TissueLayer::DeepBone)
            CHECK_NEAR(decayed.nodes[i].radius, healthy.nodes[i].radius, 1e-7f);
        if (layer == TissueLayer::Muscle)
            CHECK_NEAR(decayed.nodes[i].radius, 0.78f * healthy.nodes[i].radius, 1e-6f);
    }
    const int shoulder = nodeIndex(healthy, "shoulderL"), elbow = nodeIndex(healthy, "elbowL");
    CHECK_NEAR(fuhgl::math::length(decayed.worldPos(elbow) - decayed.worldPos(shoulder)),
               fuhgl::math::length(healthy.worldPos(elbow) - healthy.worldPos(shoulder)), 1e-5f);
    CHECK(std::fabs(decayed.nodes[elbow].offset.x) < 0.3f * std::fabs(healthy.nodes[elbow].offset.x));

    const Gait gait = deriveHumanGait(bp);
    const int kneeL = nodeIndex(healthy, "kneeL"), kneeR = nodeIndex(healthy, "kneeR");
    bool seenLeft = false, seenRight = false;
    params.armRaise = 0.f;
    for (unsigned seed = 1u; seed <= 12u; ++seed) {
        params.seed = seed;
        Skeleton pose = healthy;
        zombifySkeleton(pose, params);
        const Gait slow = zombifyGait(gait, params);
        const bool left = slow.limpLeft;
        const int affected = left ? kneeL : kneeR, unaffected = left ? kneeR : kneeL;
        CHECK(std::fabs(pose.nodes[affected].offset.x - healthy.nodes[affected].offset.x) > 1e-4f);
        CHECK_NEAR(pose.nodes[unaffected].offset.x, healthy.nodes[unaffected].offset.x, 1e-7f);
        seenLeft |= left;
        seenRight |= !left;
    }
    CHECK(seenLeft && seenRight);

    // A very fresh zombie should not receive fully developed automatic wounds.
    params.decay = 0.05f;
    params.bigWounds = -1;
    Skeleton early = healthy;
    zombifySkeleton(early, params);
    CHECK(early.nodes.size() == healthy.nodes.size());
    CHECK(early.jointCount() == healthy.jointCount());

    params.decay = 0.f;
    const HumanLook look = deriveHumanLook(traits, 13u);
    const HumanLook fresh = zombifyLook(look, params);
    CHECK_NEAR(fuhgl::math::length(fresh.iris - look.iris), 0.f, 1e-7f);
    CHECK_NEAR(fresh.dirt, look.dirt, 1e-7f);
    CHECK(fresh.clothing == look.clothing);
    const Anatomy an = deriveHumanAnatomy(bp);
    const Anatomy freshAn = zombifyAnatomy(an, healthy, params);
    CHECK(freshAn.seed == an.seed);
    CHECK_NEAR(freshAn.woundCoverage, an.woundCoverage, 1e-7f);
    const Palette palette = derivePalette(Ecology{});
    CHECK_NEAR(fuhgl::math::length(zombifyPalette(palette, params).accent - palette.accent), 0.f, 1e-7f);
}


/// @brief Individual dental geometry and lower jaw hierarchy.
void testDentalAnatomy() {
    using namespace fuhglgraphics::procedural;
    using namespace fuhglgraphics::procedural::detail;
    HumanTraits traits;
    traits.ageYears = 32.f;
    const auto bp = deriveHumanBlueprint(traits, 51u);
    const auto rest = buildHumanSkeleton(bp);
    const int jaw = nodeIndex(rest, "jawHinge"), head = nodeIndex(rest, "head");
    const int upper = nodeIndex(rest, "teethUpperR0"), lower = nodeIndex(rest, "teethLowerR0");
    const int lip = nodeIndex(rest, "lipLower"), chin = nodeIndex(rest, "chin");
    CHECK(jaw >= 0 && head >= 0 && upper >= 0 && lower >= 0 && lip >= 0 && chin >= 0);
    if (jaw < 0 || head < 0 || upper < 0 || lower < 0 || lip < 0 || chin < 0) return;
    CHECK(rest.nodes[jaw].parent == head && rest.nodes[jaw].noGeometry);
    CHECK(rest.nodes[upper].parent == head && rest.nodes[lower].parent == jaw);
    CHECK(rest.nodes[lower].skinJoint == jaw);
    int upperCount = 0, lowerCount = 0;
    for (const auto& pr : rest.prims()) {
        const auto& name = rest.nodes[pr.node].name;
        if (name.rfind("teethUpper", 0) == 0) ++upperCount;
        else if (name.rfind("teethLower", 0) == 0) ++lowerCount;
        else continue;
        CHECK(!pr.capsule && anatomicalBone(pr));
        CHECK(pr.blend < 0.1f);
    }
    CHECK(upperCount == 16 && lowerCount == 16);
    const auto open = poseHumanJaw(rest, 0.35f);
    const auto closed = poseHumanJaw(rest, 0.f);
    CHECK(open.jointCount() == rest.jointCount());
    CHECK_NEAR(fuhgl::math::length(open.worldPos(upper) - rest.worldPos(upper)), 0.f, 1e-6f);
    CHECK_NEAR(fuhgl::math::length(closed.worldPos(lower) - rest.worldPos(lower)), 0.f, 1e-6f);
    CHECK(open.worldPos(lower).y < rest.worldPos(lower).y - 0.005f);
    CHECK(open.worldPos(lip).y < rest.worldPos(lip).y);
    CHECK(open.worldPos(chin).y < rest.worldPos(chin).y);
    CHECK_NEAR(fuhgl::math::length(open.worldPos(lower) - open.worldPos(jaw)),
               fuhgl::math::length(rest.worldPos(lower) - rest.worldPos(jaw)), 1e-6f);
    const Anatomy an = deriveHumanAnatomy(bp);
    WoundShader shader;
    shader.init(open, an);
    CHECK(shader.any());
    const AnatomyField field(open, an), healed(shader.healed, an);
    const int slit = nodeIndex(open, "mouthSlit");
    bool actualOpening = false;
    const Vec3 center = open.worldPos(slit);
    const float r = open.nodes[slit].radius;
    for (int x = -4; x <= 4; ++x)
        for (int y = -4; y <= 4; ++y)
            for (int z = -4; z <= 4; ++z) {
                const Vec3 point = center + Vec3{float(x), float(y), float(z)} * (r / 4.f);
                if (healed(point) < -0.001f && field(point) > 0.001f) actualOpening = true;
            }
    CHECK(actualOpening);
    ZombieParams zp;
    zp.decay = 1.f;
    zp.bigWounds = 0;
    zp.missingParts = false;
    Skeleton zombie = rest;
    zombifySkeleton(zombie, zp);
    const Vec3 rootDelta = zombie.worldPos(head) - rest.worldPos(head);
    CHECK_NEAR(fuhgl::math::length(zombie.worldPos(upper) - rest.worldPos(upper) - rootDelta), 0.f, 1e-6f);
    CHECK(zombie.worldPos(lower).y < rest.worldPos(lower).y + rootDelta.y);
}

/// @brief Human facial decay must not change the rig or the original skull.
void testZombieFaceDecay() {
    using namespace fuhglgraphics::procedural;
    using namespace fuhglgraphics::procedural::detail;
    HumanTraits traits;
    traits.sex = Sex::Male;
    traits.ageYears = 40.f;
    const auto bp = deriveHumanBlueprint(traits, 51u);
    const auto living = buildHumanSkeleton(bp);
    const int left = nodeIndex(living, "cheekL"), right = nodeIndex(living, "cheekR");
    const int slit = nodeIndex(living, "mouthSlit"), teeth = nodeIndex(living, "teethUpperR0");
    CHECK(left >= 0 && right >= 0 && slit >= 0 && teeth >= 0);
    if (left < 0 || right < 0 || slit < 0 || teeth < 0) return;
    bool seenLeft = false, seenRight = false;
    for (unsigned seed = 1u; seed <= 12u; ++seed) {
        ZombieParams params;
        params.seed = seed;
        params.bigWounds = 0;
        params.missingParts = false;
        params.armRaise = 0.f;
        params.decay = 0.05f;
        Skeleton early = living, late = living, repeat = living;
        zombifySkeleton(early, params);
        params.decay = 1.f;
        zombifySkeleton(late, params);
        zombifySkeleton(repeat, params);
        CHECK(late.nodes.size() == living.nodes.size());
        CHECK(late.jointCount() == living.jointCount());
        CHECK(late.nodes[slit].lateCarve && !early.nodes[slit].lateCarve);
        CHECK(!late.nodes[slit].wound); // not part of the large-wound budget
        CHECK(late.nodes[slit].ellipsoid.y > early.nodes[slit].ellipsoid.y);
        CHECK(late.nodes[left].radius < early.nodes[left].radius);
        CHECK(late.nodes[right].radius < early.nodes[right].radius);
        CHECK_NEAR(late.nodes[left].radius, repeat.nodes[left].radius, 1e-7f);
        CHECK_NEAR(late.nodes[teeth].radius, living.nodes[teeth].radius, 1e-7f);
        CHECK_NEAR(fuhgl::math::length(late.nodes[teeth].offset - living.nodes[teeth].offset), 0.f, 1e-7f);
        const float leftRatio = late.nodes[left].radius / living.nodes[left].radius;
        const float rightRatio = late.nodes[right].radius / living.nodes[right].radius;
        CHECK(std::fabs(leftRatio - rightRatio) > 0.1f);
        seenLeft |= leftRatio < rightRatio;
        seenRight |= rightRatio < leftRatio;
    }
    CHECK(seenLeft && seenRight);
    // Actual CSG: the remodeled slit reaches the dental arch and the
    // original teeth stay solid, independently of the large wound budget.
    ZombieParams params;
    params.seed = 51u;
    params.decay = 1.f;
    params.bigWounds = 0;
    params.missingParts = false;
    Skeleton decayed = living;
    zombifySkeleton(decayed, params);
    const Anatomy an = zombifyAnatomy(deriveHumanAnatomy(bp), decayed, params);
    WoundShader shader;
    shader.init(decayed, an);
    CHECK(shader.any());
    const AnatomyField field(decayed, an), healed(shader.healed, an);
    bool opening = false;
    const Vec3 center = decayed.worldPos(slit);
    const float r = decayed.nodes[slit].radius;
    for (int x = -4; x <= 4; ++x)
        for (int y = -4; y <= 4; ++y)
            for (int z = -6; z <= 6; ++z) {
                const Vec3 point = center + Vec3{float(x), float(y), float(z)} * (r / 4.f);
                if (healed(point) < -0.001f && field(point) > 0.001f) opening = true;
            }
    CHECK(opening);
    CHECK(field(decayed.worldPos(teeth)) < 0.f);
}

void testHumanModes() {
    using namespace fuhglgraphics::procedural;
    HumanTraits t;
    t.sex = Sex::Male;
    t.ageYears = 32.f;
    t.bodyFat = 0.3f;
    const HumanBlueprint hb = deriveHumanBlueprint(t, 11u);
    const Skeleton base = buildHumanSkeleton(hb);
    const Anatomy baseAn = deriveHumanAnatomy(hb);
    const HumanLook baseLook = deriveHumanLook(t, 11u);
    const Gait baseGait = deriveHumanGait(hb);
    const auto params = [](HumanMode m) {
        HumanModeParams mp;
        mp.mode = m;
        mp.strength = 0.8f;
        mp.seed = 5u;
        return mp;
    };
    const HumanMode modes[4] = {HumanMode::Robot, HumanMode::Warrior, HumanMode::Vampire, HumanMode::Demon};

    // strength 0 -> plain human: all four transforms are no-ops
    for (HumanMode m : modes) {
        HumanModeParams off = params(m);
        off.strength = 0.f;
        Skeleton s = base;
        modeSkeleton(s, off);
        CHECK(s.nodes.size() == base.nodes.size());
        for (std::size_t i = 0; i < s.nodes.size(); ++i)
            CHECK_NEAR(fuhgl::math::length(s.nodes[i].offset - base.nodes[i].offset), 0.f, 1e-6f);
        CHECK(modeLook(baseLook, off).plating == baseLook.plating);
        CHECK(modeLook(baseLook, off).scar == 0.f && modeLook(baseLook, off).vein == 0.f);
        CHECK(modeAnatomy(baseAn, off).skinBlendK == baseAn.skinBlendK);
        CHECK(modeGait(baseGait, off).cycleHz == baseGait.cycleHz);
    }

    // --- robot: no hair, flat actuator housings at the joints, armor shell, stiff gait
    const HumanModeParams rob = params(HumanMode::Robot);
    Skeleton rs = base;
    modeSkeleton(rs, rob);
    CHECK(rs.finalized() && rs.nodes.size() == base.nodes.size());
    const int hair = nodeIndex(rs, "hair"), kneeR = nodeIndex(rs, "kneeL");
    CHECK(hair >= 0 && rs.nodes[hair].radius < 0.2f * base.nodes[hair].radius);
    CHECK(rs.nodes[kneeR].radius > base.nodes[kneeR].radius);
    CHECK(rs.nodes[kneeR].ellipsoid.y < base.nodes[kneeR].ellipsoid.y); // flattened ring
    CHECK(rs.nodes[kneeR].ellipsoid.x > base.nodes[kneeR].ellipsoid.x);
    const HumanLook rl = modeLook(baseLook, rob);
    CHECK(rl.plating > 0.5f && rl.hairDensity == 0.f && rl.facialHair == 0.f);
    const Anatomy ra = modeAnatomy(baseAn, rob);
    CHECK(ra.skinBlendK < baseAn.skinBlendK && ra.fatThickness < baseAn.fatThickness);
    CHECK(ra.detailAmp < baseAn.detailAmp);
    CHECK(modeGait(baseGait, rob).cycleHz > baseGait.cycleHz); // brisk, machine-like
    CHECK(modeGait(baseGait, rob).breathAmp < baseGait.breathAmp);
    // black plating is much darker than skin (and the category is replaced, not just tinted)
    SurfaceMasks rsurf = extractSurface(rs, ra, 48);
    CHECK(!rsurf.mesh.indices.empty());
    SurfaceMasks rsurf2 = rsurf;
    paintHuman(rsurf, rs, hb, rl, ra);
    paintHuman(rsurf2, rs, hb, rl, ra);
    CHECK(rsurf.mesh.vertices == rsurf2.mesh.vertices); // deterministic
    double sum = 0.0;
    for (unsigned i = 0; i < rsurf.mesh.vertexCount(); ++i)
        sum += 0.2126 * rsurf.mesh.vertices[i * 11 + 6] + 0.7152 * rsurf.mesh.vertices[i * 11 + 7] +
               0.0722 * rsurf.mesh.vertices[i * 11 + 8];
    CHECK(sum / static_cast<double>(rsurf.mesh.vertexCount()) < 0.2);

    // --- warrior: bone plates, denser musculature, bare scarred skin, heavy stride
    const HumanModeParams war = params(HumanMode::Warrior);
    Skeleton ws = base;
    modeSkeleton(ws, war);
    CHECK(ws.nodes.size() == base.nodes.size() + 6); // shoulder/forearm/shin plate per side
    const int plate = nodeIndex(ws, "shoulderPlateL");
    CHECK(plate >= 0 && ws.nodes[plate].part == BodyPart::Bone);
    CHECK(nodeIndex(ws, "forearmPlateR") >= 0 && nodeIndex(ws, "shinPlateR") >= 0);
    CHECK(std::fabs(lowestBottom(ws)) < 1e-3f);
    const int hipL = nodeIndex(ws, "hipL"), baseHip = nodeIndex(base, "hipL");
    CHECK(ws.nodes[hipL].radius > base.nodes[baseHip].radius); // thicker muscle bodies
    const int shoulderL = nodeIndex(ws, "shoulderL"), baseShoulder = nodeIndex(base, "shoulderL");
    CHECK(std::fabs(ws.nodes[shoulderL].offset.x) > std::fabs(base.nodes[baseShoulder].offset.x));
    HumanModeParams noArmor = war;
    noArmor.boneArmor = false;
    Skeleton bare = base;
    modeSkeleton(bare, noArmor);
    CHECK(bare.nodes.size() == base.nodes.size());
    const HumanLook wl = modeLook(baseLook, war);
    CHECK(wl.clothing == Clothing::None && wl.scar > 0.5f);
    CHECK(lum(wl.skin) < lum(baseLook.skin)); // weather-beaten
    const Anatomy wa = modeAnatomy(baseAn, war);
    CHECK(wa.detailAmp > baseAn.detailAmp && wa.muscleBlendK < baseAn.muscleBlendK);
    CHECK(modeGait(baseGait, war).strideLength > baseGait.strideLength);
    CHECK(modeGait(baseGait, war).cycleHz < baseGait.cycleHz);
    // the plates really widen the silhouette: same figure without them is narrower
    SurfaceMasks wsurf = extractSurface(ws, wa, 48);
    CHECK(!wsurf.mesh.indices.empty());
    paintHuman(wsurf, ws, hb, wl, wa);
    SurfaceMasks bsurf = extractSurface(bare, wa, 48);
    paintHuman(bsurf, bare, hb, wl, wa);
    // (at shoulder height and above: in the A-pose bind the hands reach further out)
    const float yShoulderPlates = ws.worldPos(nodeIndex(ws, "shoulderL")).y;
    const auto maxAbsX = [&](const SurfaceMasks& s) {
        float m = 0.f;
        for (unsigned i = 0; i < s.mesh.vertexCount(); ++i)
            if (s.mesh.vertices[i * 11 + 1] >= yShoulderPlates) m = std::fmax(m, std::fabs(s.mesh.vertices[i * 11]));
        return m;
    };
    CHECK(maxAbsX(wsurf) > maxAbsX(bsurf) + 0.005f);

    // --- vampire: elongated but still standing on the floor, fangs, alabaster skin
    const HumanModeParams vam = params(HumanMode::Vampire);
    Skeleton vs = base;
    modeSkeleton(vs, vam);
    Vec3 mnB, mxB, mnV, mxV;
    base.bounds(mnB, mxB);
    vs.bounds(mnV, mxV);
    CHECK(mxV.y > mxB.y); // longer limbs + neck -> taller figure
    CHECK(std::fabs(lowestBottom(vs)) < 1e-3f);
    const int fang = nodeIndex(vs, "fangL");
    CHECK(fang >= 0 && vs.nodes[fang].part == BodyPart::Bone && nodeIndex(vs, "fangR") >= 0);
    CHECK(vs.nodes[nodeIndex(vs, "neck")].offset.y > base.nodes[nodeIndex(base, "neck")].offset.y);
    const int vHip = nodeIndex(vs, "hipL");
    CHECK(vs.nodes[vHip].radius < base.nodes[baseHip].radius); // lean, sinewy
    const HumanLook vl = modeLook(baseLook, vam);
    CHECK(vl.clothing == Clothing::None && vl.vein > 0.5f);
    CHECK(satOf(vl.skin) < satOf(baseLook.skin) && lum(vl.skin) > lum(baseLook.skin));
    CHECK(lum(vl.lips) < lum(baseLook.lips)); // dark lips
    const Anatomy va = modeAnatomy(baseAn, vam);
    CHECK(va.fatThickness < baseAn.fatThickness);
    CHECK(modeGait(baseGait, vam).liftHeight < baseGait.liftHeight); // gliding
    SurfaceMasks vsurf = extractSurface(vs, va, 48);
    CHECK(!vsurf.mesh.indices.empty());
    paintHuman(vsurf, vs, hb, vl, va);

    // every mode really changes the painted surface (not just the parameters)
    SurfaceMasks plain = extractSurface(base, baseAn, 48);
    paintHuman(plain, base, hb, baseLook, baseAn);
    const auto avgLum = [](const SurfaceMasks& s) {
        double sum = 0.0;
        for (unsigned i = 0; i < s.mesh.vertexCount(); ++i)
            sum += lum(Vec3{s.mesh.vertices[i * 11 + 6], s.mesh.vertices[i * 11 + 7],
                             s.mesh.vertices[i * 11 + 8]});
        return sum / static_cast<double>(s.mesh.vertexCount());
    };
    CHECK(avgLum(rsurf) < 0.75 * avgLum(plain)); // dark armor shell
    CHECK(std::fabs(avgLum(wsurf) - avgLum(plain)) > 0.01);
    CHECK(std::fabs(avgLum(vsurf) - avgLum(plain)) > 0.01);

    // --- demon (monster reference): tail + wing joints are rig joints, horns, spines,
    // hooves, membranes only with wings; red skin, slit pupils, ragged shorts
    HumanModeParams dem = params(HumanMode::Demon);
    dem.strength = 1.f;
    Skeleton ds = base;
    modeSkeleton(ds, dem);
    CHECK(ds.finalized() && ds.membranes.empty());
    for (const char* nm : {"tail0", "tail7", "hornL4", "hornR0", "dspine3", "tailSpade0", "hoofL1", "earPointR1", "pantsL0"})
        CHECK(nodeIndex(ds, nm) >= 0);
    CHECK(nodeIndex(ds, "wingRootL") < 0);
    CHECK(nodeIndex(ds, "tail5") >= 0 && nodeIndex(ds, "tail5") < ds.jointCount()); // animatable
    CHECK(ds.nodes[nodeIndex(ds, "tail3")].part == BodyPart::Tail);
    CHECK(ds.nodes[nodeIndex(ds, "hornL2")].part == BodyPart::Bone);
    CHECK(std::fabs(lowestBottom(ds)) < 1e-3f);
    Vec3 mnD, mxD;
    ds.bounds(mnD, mxD);
    CHECK(mxD.y > mxB.y + 0.02f); // horns over the head
    CHECK(mnD.z < mnB.z - 0.05f); // tail behind the body
    HumanModeParams winged = dem;
    winged.wings = true;
    Skeleton dw = base;
    modeSkeleton(dw, winged);
    CHECK(dw.membranes.size() == 2);
    for (const Skeleton::Membrane& m : dw.membranes) {
        CHECK(m.ring.size() == 6);
        for (int j : m.ring) CHECK(j >= 0 && j < dw.jointCount()); // the membrane bends with rig joints
    }
    const HumanLook dl = modeLook(baseLook, dem);
    CHECK(dl.clothing == Clothing::Pants && dl.belt && dl.slitPupil && dl.demon > 0.5f);
    CHECK(dl.skin.x > 4.f * dl.skin.y); // red
    const Anatomy da = modeAnatomy(baseAn, dem);
    CHECK(da.fatThickness < baseAn.fatThickness);
    CHECK(modeGait(baseGait, dem).strideLength > baseGait.strideLength);
    SurfaceMasks dsurf = extractSurface(ds, da, 64);
    CHECK(!dsurf.mesh.indices.empty());
    paintHuman(dsurf, ds, hb, dl, da);
    SurfaceMasks dwsurf = extractSurface(dw, da, 64);
    CHECK(!dwsurf.mesh.indices.empty());
    // the wings really span out beside the head (above the shoulders the arms are not there)
    const float yAbove = dw.worldPos(nodeIndex(dw, "neck")).y + 0.02f;
    const auto spanAbove = [&](const SurfaceMasks& sm) {
        float m = 0.f;
        for (unsigned i = 0; i < sm.mesh.vertexCount(); ++i)
            if (sm.mesh.vertices[i * 11 + 1] >= yAbove) m = std::fmax(m, std::fabs(sm.mesh.vertices[i * 11]));
        return m;
    };
    CHECK(spanAbove(dwsurf) > spanAbove(dsurf) + 0.2f);
    double red = 0.0, green = 0.0;
    for (unsigned i = 0; i < dsurf.mesh.vertexCount(); ++i) {
        red += dsurf.mesh.vertices[i * 11 + 6];
        green += dsurf.mesh.vertices[i * 11 + 7];
    }
    CHECK(red > 2.0 * green);
}

void testRig() {
    using namespace fuhglgraphics::procedural;
    HumanTraits t;
    t.sex = Sex::Male;
    t.ageYears = 35.f;
    const HumanBlueprint hb = deriveHumanBlueprint(t, 5u);
    const Skeleton s = buildHumanSkeleton(hb);
    const CreatureRig rig = buildRig(s);
    const int nj = static_cast<int>(rig.jointCount());
    CHECK(nj == s.jointCount() && nj < static_cast<int>(s.nodes.size())); // tissue nodes are no joints
    CHECK(rig.primaryChild[nodeIndex(s, "hipL")] == nodeIndex(s, "kneeL"));
    CHECK(rig.primaryChild[nodeIndex(s, "kneeL")] == nodeIndex(s, "ankleL"));
    CHECK(rig.primaryChild[nodeIndex(s, "ankleL")] == nodeIndex(s, "toeL"));
    CHECK(rig.primaryChild[nodeIndex(s, "shoulderR")] == nodeIndex(s, "elbowR"));
    CHECK(rig.primaryChild[nodeIndex(s, "neck")] == nodeIndex(s, "head"));
    CHECK(rig.primaryChild[nodeIndex(s, "head")] == -1);
    CHECK(rig.primaryChild[0] == -1);
    // rest pose -> identity palette
    const auto restPal = rigPalette(rig, solveRigPose(rig, {}));
    for (const auto& m : restPal)
        for (int k = 0; k < 16; ++k) CHECK_NEAR(m.m[k], (k % 5 == 0) ? 1.f : 0.f, 1e-5f);
    // posed bones map exactly onto their posed child joints (leg/arm chains keep their lengths)
    const Gait g = deriveHumanGait(hb);
    const auto jp = creatureGaitPose(s, g, 0.37f, {});
    const RigPose rp = solveRigPose(rig, jp);
    for (const char* nm : {"hipL", "kneeR", "shoulderL", "elbowR"}) {
        const int i = nodeIndex(s, nm), c = rig.primaryChild[i];
        CHECK(fuhgl::math::length(rp.pos[i] + rp.rot[i] * (rig.restPos[c] - rig.restPos[i]) - rp.pos[c]) < 2e-3f);
    }
    // skin weights: normalized, foot vertices bound to the foot joints
    const Anatomy an = deriveHumanAnatomy(hb);
    const SurfaceMasks surf = extractSurface(s, an, 64);
    const fuhglgraphics::anim::SkinWeights sw = computeSkinWeights(surf.mesh, s, 0.35f * an.skinBlendK);
    const std::size_t vc = surf.mesh.vertexCount();
    CHECK(sw.joints.size() == vc * 4 && sw.weights.size() == vc * 4);
    bool normalized = true;
    for (std::size_t v = 0; v < vc; ++v) {
        float sum = 0.f;
        for (int k = 0; k < 4; ++k) sum += sw.weights[v * 4 + k];
        if (std::fabs(sum - 1.f) > 1e-4f) normalized = false;
    }
    CHECK(normalized);
    // linear blend skinning follows the pose: vertices bound to the left ankle move with it
    fuhgl::render::MeshData skinned;
    fuhglgraphics::anim::skinMeshCpu(surf.mesh, sw, rigPalette(rig, rp), skinned);
    const int ankle = nodeIndex(s, "ankleL");
    const int toe = nodeIndex(s, "toeL"), heel = nodeIndex(s, "heelL");
    Vec3 moved{0.f, 0.f, 0.f};
    int cnt = 0;
    for (std::size_t v = 0; v < vc; ++v) {
        float footW = 0.f; // weight on the rigid foot group (ankle + toe + heel)
        for (int k = 0; k < 4; ++k) {
            const int j = sw.joints[v * 4 + k];
            if (j == ankle || j == toe || j == heel) footW += sw.weights[v * 4 + k];
        }
        if (footW > 0.97f) {
            moved += Vec3{skinned.vertices[v * 11] - surf.mesh.vertices[v * 11],
                          skinned.vertices[v * 11 + 1] - surf.mesh.vertices[v * 11 + 1],
                          skinned.vertices[v * 11 + 2] - surf.mesh.vertices[v * 11 + 2]};
            ++cnt;
        }
    }
    CHECK(cnt > 5);
    if (cnt > 0) CHECK(fuhgl::math::length(moved / static_cast<float>(cnt) - (rp.pos[ankle] - rig.restPos[ankle])) < 0.03f);
    // baked clip == direct pose at the keys, loops seamlessly
    const fuhglgraphics::anim::AnimationClip clip = bakeGaitClip(s, rig, g, 20);
    CHECK(static_cast<int>(clip.channels.size()) == nj);
    CHECK_NEAR(clip.duration, 1.f / g.cycleHz, 1e-5f);
    const float tk = clip.duration * 7.f / 20.f;
    const RigPose fromClip = sampleClipPose(rig, clip, tk);
    const RigPose direct = solveRigPose(rig, creatureGaitPose(s, g, tk, {}));
    float maxErr = 0.f;
    for (int i = 0; i < nj; ++i) maxErr = std::fmax(maxErr, fuhgl::math::length(fromClip.pos[i] - direct.pos[i]));
    CHECK(maxErr < 1e-3f);
    CHECK(fuhgl::math::length(clip.channels[3].translations.front() - clip.channels[3].translations.back()) < 1e-5f);
    // zombie creature rig works the same way
    Ecology eco;
    eco.bodyMassKg = 40.f;
    Skeleton zs = buildBlueprintSkeleton(deriveBlueprint(eco, 2u));
    ZombieParams zp;
    zombifySkeleton(zs, zp);
    const CreatureRig zr = buildRig(zs);
    CHECK(zr.primaryChild[nodeIndex(zs, "kneeL")] == nodeIndex(zs, "footHL"));
    // glTF round trip: skin + joints + weights + animation
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "fgg-rig-test";
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "human.glb").string();
    std::string err;
    CHECK(exportRiggedGlb(path, surf.mesh, sw, rig, {clip}, {}, &err));
    fuhglgraphics::io::GltfAsset asset;
    CHECK(fuhglgraphics::io::loadGltf(path, asset, &err));
    CHECK(asset.skins.size() == 1);
    if (!asset.skins.empty()) {
        CHECK(static_cast<int>(asset.skins[0].joints.size()) == nj);
        CHECK(static_cast<int>(asset.skins[0].inverseBindMatrices.size()) == nj);
    }
    CHECK(asset.meshes.size() == 1);
    if (!asset.meshes.empty()) {
        CHECK(asset.meshes[0].primitives.size() == 1);
        CHECK(!asset.meshes[0].primitiveJoints.empty() && asset.meshes[0].primitiveJoints[0].size() == vc * 4);
        CHECK(asset.meshes[0].skin == 0 || asset.nodes[0].skin == 0);
    }
    CHECK(asset.animations.size() == 1);
    if (!asset.animations.empty()) CHECK(asset.animations[0].channels.size() == static_cast<std::size_t>(2 * nj));
    std::filesystem::remove_all(dir);
}


// The shared cutters and tendon profile must be identical for meshing and
// shading, including arbitrary posed muscle axes.
void testAnatomicalWoundProfiles() {
    using namespace fuhglgraphics::procedural;
    using namespace fuhglgraphics::procedural::detail;
    Skeleton::Prim cutter{};
    cutter.a = {0.1f, 0.3f, -0.2f};
    cutter.ra = 0.08f;
    cutter.ell = {1.f, 1.4f, 0.8f};
    const Noise noise(123u);
    bool serrated = false;
    for (int i = 0; i < 24; ++i) {
        const float angle = kTwoPi * static_cast<float>(i) / 24.f;
        const Vec3 point = cutter.a + Vec3{std::cos(angle), 1.4f * std::sin(angle), 0.f} * cutter.ra;
        const auto early = anatomicalWoundCuts(cutter, point, noise, 0.1f);
        const auto late = anatomicalWoundCuts(cutter, point, noise, 1.f);
        const auto repeat = anatomicalWoundCuts(cutter, point, noise, 1.f);
        CHECK_NEAR(early.skin, late.skin, 1e-7f);
        CHECK_NEAR(late.skin, repeat.skin, 1e-7f);
        CHECK(late.muscle < early.muscle && late.fat < early.fat);
        CHECK(late.tendon > late.muscle);
        CHECK(late.fat > late.muscle);
        if (std::fabs(late.skin - openWoundDistance(cutter, point, noise)) > 1e-4f) serrated = true;
    }
    CHECK(serrated);
    // A curled sheet connects at the wound rim, projects into the cut, and
    // terminates before the centre. It does not create external geometry.
    constexpr float reach = 0.02f;
    CHECK(woundFlapDistance(-0.002f, 0.f, reach) < 0.f);
    CHECK(woundFlapDistance(-0.006f, -0.01f, reach - 0.01f) < 0.f);
    CHECK(woundFlapDistance(-0.006f, -0.025f, reach - 0.025f) > 0.f);
    CHECK(woundFlapDistance(0.001f, -0.01f, reach - 0.01f) > 0.f);
    CHECK(woundFlapDistance(-0.04f, -0.01f, reach - 0.01f) > 0.f);
    CHECK(woundFlapDistance(-0.002f, -0.01f, -0.01f) > 1e8f);
    bool longFlap = false, bareRim = false;
    for (int i = 0; i < 80; ++i) {
        const float angle = kTwoPi * static_cast<float>(i) / 80.f;
        const Vec3 point = cutter.a + Vec3{std::cos(angle), 1.4f * std::sin(angle), 0.f} * cutter.ra;
        const auto early = anatomicalWoundCuts(cutter, point, noise, 0.1f);
        const auto late = anatomicalWoundCuts(cutter, point, noise, 1.f);
        CHECK(late.flap >= late.skin);
        CHECK(late.flap - late.skin + 1e-7f >= early.flap - early.skin);
        longFlap |= late.flap - late.skin > 0.15f * cutter.ra;
        bareRim |= late.flap - late.skin < 0.01f * cutter.ra;
    }
    CHECK(longFlap && bareRim);
    Skeleton::Prim muscle{};
    muscle.layer = TissueLayer::Muscle;
    muscle.capsule = true;
    muscle.a = {-0.03f, 0.12f, 0.05f};
    muscle.b = {0.11f, 0.25f, 0.23f};
    muscle.ra = muscle.rb = 0.03f;
    muscle.tendon = 0.25f;
    const Vec3 attachment = muscle.a + (muscle.b - muscle.a) * 0.04f;
    const Vec3 belly = (muscle.a + muscle.b) * 0.5f;
    CHECK(muscleTendonWeight(muscle, attachment) > 0.5f);
    CHECK_NEAR(muscleTendonWeight(muscle, belly), 0.f, 1e-6f);
    CHECK(muscleTendonDistance(muscle, attachment, tissueDistance(muscle, attachment)) < 0.f);
    CHECK(muscleTendonDistance(muscle, belly, tissueDistance(muscle, belly)) > 0.f);
    // Fraying can retain narrow projections, but never outside the actual
    // muscle or in the centre of a deep cut. Verify reproducibility and decay.
    bool hasFray = false;
    for (int i = 0; i < 30; ++i) {
        const Vec3 point = belly + Vec3{0.001f * i, -0.002f, 0.004f};
        const float original = tissueDistance(muscle, point);
        const float base = std::fmax(original, 0.001f);
        const float early = frayedMuscleDistance(muscle, point, original, -0.001f, 0.f, noise);
        const float late = frayedMuscleDistance(muscle, point, original, -0.001f, 1.f, noise);
        CHECK_NEAR(base, early, 1e-7f);
        CHECK(late >= original && late <= early);
        CHECK_NEAR(late, frayedMuscleDistance(muscle, point, original, -0.001f, 1.f, noise), 1e-7f);
        CHECK(frayedMuscleDistance(muscle, point, 0.002f, -0.001f, 1.f, noise) >= 0.002f);
        hasFray |= late < early - 1e-5f;
    }
    CHECK(hasFray);
    muscle.tendon = 1.f; // uniform capsules must never become tendons
    CHECK_NEAR(muscleTendonWeight(muscle, attachment), 0.f, 1e-6f);
    CHECK(muscleTendonDistance(muscle, attachment, tissueDistance(muscle, attachment)) > 1e8f);
}

void testHairAndBigWounds() {
    using namespace fuhglgraphics::procedural;
    const auto make = [](Sex sx, float age, unsigned seed, HairStyle hs) {
        HumanTraits t;
        t.sex = sx;
        t.ageYears = age;
        t.hair = hs;
        return std::make_pair(t, deriveHumanBlueprint(t, seed));
    };
    // Mouth identity changes width/fullness without adding or removing rig nodes.
    HumanTraits faceTraits;
    faceTraits.ageYears = 30.f;
    faceTraits.hair = HairStyle::Short;
    const Skeleton face1 = buildHumanSkeleton(deriveHumanBlueprint(faceTraits, 11u));
    const Skeleton face2 = buildHumanSkeleton(deriveHumanBlueprint(faceTraits, 37u));
    const int corner1 = nodeIndex(face1, "lipUpperBR"), corner2 = nodeIndex(face2, "lipUpperBR");
    CHECK(corner1 >= 0 && corner2 >= 0);
    CHECK(face1.nodes.size() == face2.nodes.size());
    if (corner1 >= 0 && corner2 >= 0)
        CHECK(std::fabs(face1.worldPos(corner1).x - face2.worldPos(corner2).x) > 1e-5f);
    // long hair: hangs below the head, strands stay outside the body, deterministic
    auto [tw, bw] = make(Sex::Female, 30.f, 4u, HairStyle::Long);
    bw.strandHair = true;
    const Skeleton sw = buildHumanSkeleton(bw);
    const Anatomy aw = deriveHumanAnatomy(bw);
    const HumanLook lw = deriveHumanLook(tw, 4u);
    HairParams hp;
    hp.strands = 900;
    const auto hairW = generateHair(sw, bw, lw, aw, hp, 4u);
    CHECK(hairW.vertexCount() > 1000 && hairW.indices.size() % 3 == 0);
    CHECK(generateHair(sw, bw, lw, aw, hp, 4u).vertices == hairW.vertices);
    // Zero budgets and hairless modes produce no stray ribbons. The maximum
    // scalp budget includes hairline wisps, not just the large locks.
    HairParams tiny = hp;
    tiny.beard = false;
    tiny.strands = 0;
    CHECK(generateHair(sw, bw, lw, aw, tiny, 4u).indices.empty());
    tiny.strands = 19;
    tiny.strandsPerClump = 0;
    const auto sparse = generateHair(sw, bw, lw, aw, tiny, 4u);
    CHECK(sparse.vertexCount() <= static_cast<std::size_t>(19 * 2 * 17));
    HumanLook hairless = lw;
    hairless.hairDensity = 0.f;
    CHECK(generateHair(sw, bw, hairless, aw, hp, 4u).vertices.empty());
    // Each ribbon plane has finite unit normals (even at nearly vertical roots).
    bool validNormals = true;
    for (std::size_t i = 0; i < hairW.vertexCount(); ++i) {
        const float* vertex = &hairW.vertices[i * 11];
        const Vec3 normal{vertex[3], vertex[4], vertex[5]};
        const float len = fuhgl::math::length(normal);
        validNormals = validNormals && std::isfinite(len) && std::fabs(len - 1.f) < 1e-4f;
    }
    CHECK(validNormals);

    const Vec3 hc = sw.worldPos(nodeIndex(sw, "head"));
    float minY = 1e9f;
    int inside = 0;
    const std::size_t vc = hairW.vertexCount();
    for (std::size_t v = 0; v < vc; v += 7) {
        const Vec3 p{hairW.vertices[v * 11], hairW.vertices[v * 11 + 1], hairW.vertices[v * 11 + 2]};
        minY = std::fmin(minY, p.y);
        if (anatomySdf(sw, aw, p) < -0.004f) ++inside;
    }
    CHECK(minY < hc.y - 0.6f * bw.headHeight);
    CHECK(inside < static_cast<int>(vc / 7 / 50) + 1); // < 2 % of the samples inside the body
    // face stays free: no strand points right in front of the eyes
    int overFace = 0;
    for (std::size_t v = 0; v < vc; ++v) {
        const Vec3 q = (Vec3{hairW.vertices[v * 11], hairW.vertices[v * 11 + 1], hairW.vertices[v * 11 + 2]} - hc) / bw.headHeight;
        if (q.z > 0.3f && std::fabs(q.x) < 0.2f && q.y > -0.2f && q.y < 0.1f) ++overFace;
    }
    CHECK(overFace == 0);
    // short hair stays close to the scalp; bald heads get at most a thin fringe
    auto [tm, bm] = make(Sex::Male, 35.f, 6u, HairStyle::Short);
    bm.strandHair = true;
    const Skeleton sm = buildHumanSkeleton(bm);
    const auto hairM = generateHair(sm, bm, deriveHumanLook(tm, 6u), deriveHumanAnatomy(bm), hp, 6u);
    CHECK(hairM.vertexCount() > 500);
    const Vec3 hm = sm.worldPos(nodeIndex(sm, "head"));
    float maxR = 0.f;
    for (std::size_t v = 0; v < hairM.vertexCount(); ++v)
        maxR = std::fmax(maxR, fuhgl::math::length(Vec3{hairM.vertices[v * 11], hairM.vertices[v * 11 + 1], hairM.vertices[v * 11 + 2]} - hm));
    CHECK(maxR < 0.85f * bm.headHeight);
    auto [tb, bb] = make(Sex::Male, 80.f, 6u, HairStyle::Bald);
    const auto hairB = generateHair(buildHumanSkeleton(bb), bb, deriveHumanLook(tb, 6u), deriveHumanAnatomy(bb), hp, 6u);
    CHECK(hairB.vertexCount() < hairM.vertexCount() / 2);
    // zombie: thinner, patchy hair
    ZombieParams zp;
    zp.decay = 0.9f;
    const auto hairZ = generateHair(sw, bw, zombifyLook(lw, zp), aw, hp, 4u);
    CHECK(hairZ.vertexCount() < hairW.vertexCount());
    // appendMesh keeps indices valid
    fuhgl::render::MeshData m = hairM;
    appendMesh(m, hairB);
    bool idxOk = true;
    for (unsigned int i : m.indices) idxOk = idxOk && i < m.vertexCount();
    CHECK(idxOk && m.vertexCount() == hairM.vertexCount() + hairB.vertexCount());

    // face shape sliders: exact with faceVariation 0, seeded individuals otherwise, geometry follows
    {
        const auto traitsOf = [](auto&& edit) {
            HumanTraits t;
            t.sex = Sex::Female;
            t.ageYears = 30.f;
            t.faceVariation = 0.f;
            edit(t);
            return t;
        };
        const auto none = [](HumanTraits&) {};
        const HumanBlueprint flat = deriveHumanBlueprint(traitsOf(none), 3u);
        CHECK(flat.face.width == 0.f && flat.face.noseLength == 0.f && flat.face.eyeSpacing == 0.f);
        const HumanBlueprint wide = deriveHumanBlueprint(traitsOf([](HumanTraits& t) { t.face.width = 1.f; }), 3u);
        CHECK_NEAR(wide.face.width, 1.f, 1e-5f);
        CHECK(deriveHumanBlueprint(traitsOf([](HumanTraits& t) { t.face.width = 5.f; }), 3u).face.width == 1.f); // clamped
        // seeded variation: different seeds differ, faceVariation 0 makes them equal
        HumanTraits tv;
        tv.ageYears = 30.f;
        const HumanBlueprint v1 = deriveHumanBlueprint(tv, 1u), v2 = deriveHumanBlueprint(tv, 2u);
        CHECK(v1.face.width != v2.face.width || v1.face.noseLength != v2.face.noseLength);
        CHECK(std::fabs(v1.face.chin) <= 1.5f && std::fabs(v2.face.eyeSize) <= 1.5f);
        CHECK(deriveHumanBlueprint(traitsOf(none), 1u).face.chin == deriveHumanBlueprint(traitsOf(none), 2u).face.chin);
        CHECK(std::fabs(deriveHumanBlueprint(tv, 1u).face.width) < 1.5f);
        // children: the variation is weaker
        HumanTraits kid = tv;
        kid.ageYears = 2.f;
        float spreadKid = 0.f, spreadAdult = 0.f;
        for (unsigned sd = 1; sd <= 12; ++sd) {
            spreadKid += std::fabs(deriveHumanBlueprint(kid, sd).face.noseLength);
            spreadAdult += std::fabs(deriveHumanBlueprint(tv, sd).face.noseLength);
        }
        CHECK(spreadKid < spreadAdult);
        // geometry: every slider moves its feature in the right direction
        const auto posOf = [](const Skeleton& sk, const char* nm) {
            for (int i = 0; i < static_cast<int>(sk.nodes.size()); ++i)
                if (sk.nodes[static_cast<std::size_t>(i)].name == nm) return sk.worldPos(i);
            return Vec3{};
        };
        const auto skOf = [&](auto&& edit) {
            return buildHumanSkeleton(deriveHumanBlueprint(traitsOf(edit), 3u));
        };
        const Skeleton lo = skOf([](HumanTraits& t) { t.face.eyeSpacing = -1.f; t.face.length = -1.f; t.face.noseLength = -1.f;
                                                       t.face.earSize = -1.f; t.face.cheekbones = -1.f; t.face.chin = -1.f; });
        const Skeleton hi = skOf([](HumanTraits& t) { t.face.eyeSpacing = 1.f; t.face.length = 1.f; t.face.noseLength = 1.f;
                                                       t.face.earSize = 1.f; t.face.cheekbones = 1.f; t.face.chin = 1.f; });
        CHECK(std::fabs(posOf(hi, "eyeR").x - posOf(hi, "eyeL").x) > std::fabs(posOf(lo, "eyeR").x - posOf(lo, "eyeL").x) + 0.003f);
        CHECK(posOf(hi, "chin").y < posOf(lo, "chin").y - 0.005f);                 // longer face: chin lower
        const Skeleton chinLo = skOf([](HumanTraits& t) { t.face.chin = -1.f; });
        const Skeleton chinHi = skOf([](HumanTraits& t) { t.face.chin = 1.f; });
        CHECK(posOf(chinHi, "chin").z > posOf(chinLo, "chin").z + 0.01f);          // more prominent chin
        CHECK(posOf(hi, "nose").z > posOf(lo, "nose").z + 0.002f);                 // projecting nose
        CHECK(std::fabs(posOf(hi, "zygoR").x - posOf(hi, "zygoL").x) > std::fabs(posOf(lo, "zygoR").x - posOf(lo, "zygoL").x));
        // all extremes still build a valid skeleton
        CHECK(hi.finalized() && lo.finalized());
    }

    // hair length / curl traits: clamped per style, longer hair hangs lower, curl changes the
    // strands, the back closes over the nape (no gap between the two halves), deterministic
    {
        const auto hairOf = [&](HairStyle st, float len, float curl) {
            HumanTraits t;
            t.sex = Sex::Female;
            t.ageYears = 30.f;
            t.hair = st;
            t.hairLength = len;
            t.hairCurl = curl;
            HumanBlueprint b = deriveHumanBlueprint(t, 4u);
            b.strandHair = true;
            const Skeleton sk = buildHumanSkeleton(b);
            return std::make_tuple(generateHair(sk, b, deriveHumanLook(t, 4u), deriveHumanAnatomy(b), hp, 4u), b,
                                   sk.worldPos(nodeIndex(sk, "head")));
        };
        CHECK(std::get<1>(hairOf(HairStyle::Short, 5.f, -1.f)).hairLength == 0.14f);
        CHECK(std::get<1>(hairOf(HairStyle::Long, 0.001f, -1.f)).hairLength == 0.08f);
        CHECK(std::get<1>(hairOf(HairStyle::Long, -1.f, -1.f)).hairLength < 0.f);
        CHECK(std::get<1>(hairOf(HairStyle::Long, 0.3f, 2.f)).hairCurl == 1.f);
        const auto lowest = [](const std::tuple<fuhgl::render::MeshData, HumanBlueprint, Vec3>& r) {
            float y = 1e9f;
            const auto& md = std::get<0>(r);
            for (std::size_t v = 0; v < md.vertexCount(); ++v) y = std::fmin(y, md.vertices[v * 11 + 1]);
            return y;
        };
        const auto bob = hairOf(HairStyle::Long, 0.12f, 0.f), longest = hairOf(HairStyle::Long, 0.55f, 0.f);
        CHECK(std::get<0>(bob).vertexCount() > 500);
        CHECK(lowest(longest) < lowest(bob) - 0.2f);
        const auto straight = hairOf(HairStyle::Long, 0.3f, 0.f), ringlets = hairOf(HairStyle::Long, 0.3f, 1.f);
        CHECK(std::get<0>(straight).vertices != std::get<0>(ringlets).vertices);
        CHECK(std::get<0>(hairOf(HairStyle::Long, 0.3f, 1.f)).vertices == std::get<0>(ringlets).vertices);
        // centre back, from the crown down to the shoulders: strands everywhere, no vertical gap
        const auto& lg = longest;
        const Vec3 hcl = std::get<2>(lg);
        const float hhl = std::get<1>(lg).headHeight;
        int bands[6] = {0, 0, 0, 0, 0, 0};
        const auto& md = std::get<0>(lg);
        for (std::size_t v = 0; v < md.vertexCount(); ++v) {
            const Vec3 q = (Vec3{md.vertices[v * 11], md.vertices[v * 11 + 1], md.vertices[v * 11 + 2]} - hcl) / hhl;
            if (std::fabs(q.x) < 0.1f && q.z < -0.2f && q.y < 0.3f && q.y > -1.8f)
                ++bands[std::min(5, static_cast<int>((0.3f - q.y) / 0.35f))];
        }
        for (int b : bands) CHECK(b > 20);
    }

    // A one-region budget must not always start on the chest. The first
    // selected region is reproducible and is retained as decay/budget grow.
    bool seenChest = false, seenOther = false, seenDifferentOther = false;
    std::string firstOther;
    for (unsigned seed = 1u; seed <= 16u; ++seed) {
        ZombieParams one = zp;
        one.seed = seed;
        one.bigWounds = 1;
        one.decay = 0.25f;
        one.missingParts = false;
        Skeleton shallow = sm, repeated = sm, deep = sm, expanded = sm;
        zombifySkeleton(shallow, one);
        zombifySkeleton(repeated, one);
        one.decay = 1.f;
        zombifySkeleton(deep, one);
        one.bigWounds = 5;
        zombifySkeleton(expanded, one);
        std::vector<const SkeletonNode*> shallowWounds, deepWounds, repeatedWounds, expandedWounds;
        const auto collect = [](const Skeleton& skeleton, auto& wounds) {
            for (const auto& node : skeleton.nodes)
                if (node.wound) wounds.push_back(&node);
        };
        collect(shallow, shallowWounds);
        collect(repeated, repeatedWounds);
        collect(deep, deepWounds);
        collect(expanded, expandedWounds);
        CHECK(!shallowWounds.empty());
        CHECK(shallowWounds.size() == repeatedWounds.size());
        CHECK(shallowWounds.size() == deepWounds.size());
        CHECK(expandedWounds.size() >= shallowWounds.size());
        for (std::size_t i = 0; i < shallowWounds.size() &&
             i < repeatedWounds.size() && i < deepWounds.size() && i < expandedWounds.size(); ++i) {
            const auto& wound = *shallowWounds[i];
            CHECK(wound.name == repeatedWounds[i]->name);
            CHECK(wound.name == deepWounds[i]->name);
            CHECK(wound.name == expandedWounds[i]->name);
            CHECK_NEAR(wound.radius, repeatedWounds[i]->radius, 1e-7f);
            CHECK_NEAR(fuhgl::math::length(wound.offset - repeatedWounds[i]->offset), 0.f, 1e-7f);
            CHECK(deepWounds[i]->radius > wound.radius);
        }
        if (!shallowWounds.empty()) {
            const auto& name = shallowWounds.front()->name;
            if (name == "woundChest") seenChest = true;
            else {
                seenOther = true;
                if (firstOther.empty()) firstOther = name;
                else if (name != firstOther) seenDifferentOther = true;
            }
        }
    }
    CHECK(seenChest && seenOther && seenDifferentOther);

    // All five regions: verify the original ribs actually survive the chest cut.
    Skeleton zs = sm;
    zp.seed = 3u;
    zp.bigWounds = 5;
    zombifySkeleton(zs, zp);
    int woundNodes = 0, boneNodes = 0, chest = -1;
    for (int i = 0; i < static_cast<int>(zs.nodes.size()); ++i) {
        if (zs.nodes[i].wound) ++woundNodes;
        if (zs.nodes[i].part == BodyPart::Bone) ++boneNodes;
        if (zs.nodes[i].name == "woundChest") chest = i;
    }
    CHECK(woundNodes >= 4 && boneNodes == 0 && chest >= 0);
    if (chest >= 0) {
        Skeleton healed = zs;
        for (SkeletonNode& nd : healed.nodes)
            if (nd.wound) nd.noGeometry = true;
        healed.finalize();
        const Anatomy za = zombifyAnatomy(deriveHumanAnatomy(bm), zs, zp);
        const AnatomyField woundedField(zs, za), healedField(healed, za);
        const Vec3 wc = zs.worldPos(chest);
        const float radius = zs.nodes[chest].radius;
        bool opened = false, preserved = false;
        // sample the crater volume: at least one piece of previously solid skin
        // is removed while original rib samples remain solid inside the wound.
        for (int x = -4; x <= 4; ++x)
            for (int y = -4; y <= 4; ++y)
                for (int z = -4; z <= 4; ++z) {
                    const Vec3 p = wc + Vec3{float(x), float(y), float(z)} * (radius / 4.f);
                    if (healedField(p) < -0.003f && woundedField(p) > 0.003f) opened = true;
                }
        for (const auto& pr : zs.prims()) {
            if (pr.layer != TissueLayer::DeepBone || zs.nodes[pr.node].name.rfind("rib", 0) != 0) continue;
            const Vec3 midpoint = pr.capsule ? (pr.a + pr.b) * 0.5f : pr.a;
            if (fuhgl::math::length(midpoint - wc) < radius && healedField(midpoint) < -0.003f) {
                CHECK(woundedField(midpoint) < 0.f);
                preserved = true;
            }
        }
        CHECK(opened);
        CHECK(preserved);
        // Anatomical views do not depend on wound nodes.
        Anatomy boneView = za;
        boneView.view = AnatomyView::Skeleton;
        CHECK_NEAR(anatomySdf(zs, boneView, wc), anatomySdf(healed, boneView, wc), 1e-6f);
    }
    ZombieParams none = zp;
    none.bigWounds = 0;
    Skeleton zn = sm;
    zombifySkeleton(zn, none);
    bool anyWound = false;
    for (const SkeletonNode& nd : zn.nodes) anyWound = anyWound || nd.wound;
    CHECK(!anyWound);
    // creatures get flank/neck/limb wounds too, and the rig still skins them
    Ecology eco;
    eco.bodyMassKg = 60.f;
    Skeleton cs = buildBlueprintSkeleton(deriveBlueprint(eco, 8u));
    zombifySkeleton(cs, zp);
    int cw = 0;
    for (const SkeletonNode& nd : cs.nodes) cw += nd.wound ? 1 : 0;
    CHECK(cw >= 2);
    const Anatomy ca = deriveAnatomy(deriveBlueprint(eco, 8u));
    const SurfaceMasks csurf = extractSurface(cs, ca, 48);
    const auto csw = computeSkinWeights(csurf.mesh, cs, 0.35f * ca.skinBlendK);
    bool norm = true;
    for (std::size_t v = 0; v < csurf.mesh.vertexCount(); ++v) {
        float sum = 0.f;
        for (int k = 0; k < 4; ++k) sum += csw.weights[v * 4 + k];
        norm = norm && std::fabs(sum - 1.f) < 1e-4f;
    }
    CHECK(norm);
}

} // namespace

void runProceduralCreaturegenTests() {
    testAllometry();
    testSymmetry();
    testAnatomySdf();
    testExtractSurface();
    testReactionDiffusion();
    testBakeMaterial();
    testBiomeAndPalette();
    testDerivePattern();
    testBakeModes();
    testIk();
    testGaitPose();
    testCreatureFixes();
    testGaitFixes();
    testHumans();
    testZombie();
    testHumanIdentityAndDecay();
    testDentalAnatomy();
    testZombieFaceDecay();
    testHumanModes();
    testRig();
    testAnatomicalWoundProfiles();
    testHairAndBigWounds();
}
