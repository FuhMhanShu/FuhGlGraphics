// G37 ecophysiological vegetation generator — see include/fuhglgraphics/procedural/
// vegetation.hpp and docs/VEGETATION_GENERATION.md. Pipeline (all pure CPU, deterministic
// per seed): EcoEnvironment -> deriveGrowthForm() (climate-to-geometry rules) ->
// spaceColonization() (light attractors, kill distance, wind vector, self-pruning) ->
// applyPipeModel() (Da Vinci rule R^n = sum r_i^n) -> branch cylinders + leaf kites/needles/
// thorns with baked tints (leaf age + autumn ramp, bark cracks via stretched simplex, moss on
// the wet side) and per-vertex growth attributes in uv.x/uv.y for the shader side.

#include <fuhglgraphics/procedural/vegetation.hpp>

#include <fuhglgraphics/procedural/noise.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <fuhglgraphics/math/deterministic.hpp>

namespace dmath = fuhglgraphics::math::dmath; // P3: libm-free transcendentals

namespace fuhglgraphics::procedural {

namespace {

using fuhgl::math::Vec3;

/// @brief Deterministic splitmix32 RNG (same stream as plant.cpp/worldgen.cpp).
struct Rng {
    std::uint32_t state;
    explicit Rng(std::uint32_t seed) : state(seed) {}
    std::uint32_t next() {
        state += 0x9E3779B9u;
        std::uint32_t z = state;
        z = (z ^ (z >> 16)) * 0x21F0AAADu;
        z = (z ^ (z >> 15)) * 0x735A2D97u;
        return z ^ (z >> 15);
    }
    float nextf() { return static_cast<float>(next() * (1.0 / 4294967296.0)); }
    float range(float a, float b) { return a + (b - a) * nextf(); }
};

float clamp01(float x) { return std::min(1.f, std::max(0.f, x)); }
float lerp(float a, float b, float t) { return a + (b - a) * t; }
float smoothstep01(float e0, float e1, float x) {
    const float t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3.f - 2.f * t);
}

/// @brief Rodrigues rotation of `v` around unit `axis` by `angle` radians.
Vec3 rotateAroundAxis(Vec3 v, const Vec3& axis, float angle) {
    const float c = dmath::cos(angle), s = dmath::sin(angle);
    return v * c + fuhgl::math::cross(axis, v) * s + axis * (fuhgl::math::dot(axis, v) * (1.f - c));
}

void pushVertex(fuhgl::render::MeshData& md, const Vec3& p, const Vec3& n, const Vec3& c, float u,
                float v) {
    md.vertices.push_back(p.x); md.vertices.push_back(p.y); md.vertices.push_back(p.z);
    md.vertices.push_back(n.x); md.vertices.push_back(n.y); md.vertices.push_back(n.z);
    md.vertices.push_back(c.x); md.vertices.push_back(c.y); md.vertices.push_back(c.z);
    md.vertices.push_back(u); md.vertices.push_back(v);
}

/// @brief Tapered cylinder p0 (radius r0) -> p1 (radius r1). Per-vertex: uv.x = `u` (bark age),
/// uv.y = wet-side factor, color = `color` blended to `moss` by the moss mask on the wet side.
void addCylinder(fuhgl::render::MeshData& md, const Vec3& p0, const Vec3& p1, float r0, float r1,
                 int sides, const Vec3& color, const Vec3& moss, float mossCoverage, float u,
                 const Vec3& windDir) {
    const Vec3 d = p1 - p0;
    const float len = fuhgl::math::length(d);
    if (len < 1e-6f || r0 <= 1e-7f) return;
    const Vec3 axis = d / len;
    const Vec3 h = std::fabs(axis.y) < 0.9f ? Vec3{0.f, 1.f, 0.f} : Vec3{1.f, 0.f, 0.f};
    const Vec3 uu = fuhgl::math::normalize(fuhgl::math::cross(axis, h));
    const Vec3 vv = fuhgl::math::cross(axis, uu);
    const std::uint32_t base = static_cast<std::uint32_t>(md.vertexCount());
    for (int i = 0; i < sides; ++i) {
        const float a = 2.f * fuhgl::math::kPi * i / sides;
        const Vec3 n = uu * dmath::cos(a) + vv * dmath::sin(a);
        const float wet = wetSideFactor(n, windDir);
        const float mossMask = clamp01(mossCoverage * wet - 0.15f);
        const Vec3 c = fuhgl::math::lerp(color, moss, mossMask);
        pushVertex(md, p0 + n * r0, n, c, u, wet);
        pushVertex(md, p1 + n * r1, n, c, u, wet);
    }
    for (int i = 0; i < sides; ++i) {
        const std::uint32_t a = base + 2 * i, b = base + 2 * ((i + 1) % sides);
        md.indices.push_back(a); md.indices.push_back(a + 1); md.indices.push_back(b);
        md.indices.push_back(b); md.indices.push_back(a + 1); md.indices.push_back(b + 1);
    }
}

/// @brief One leaf-shaped kite quad: narrow base at `pos`, two side corners along `axisB`
/// (half-width `width`), pointed tip along `axisA` elongated by `tipElong` and drooping by
/// `tipDroop` (tropical drip tip). uv = (age, wetSide).
void addLeafKite(fuhgl::render::MeshData& md, const Vec3& pos, const Vec3& axisA,
                 const Vec3& axisB, float size, float width, float tipElong, float tipDroop,
                 const Vec3& color, float u, float wet) {
    const Vec3 v0 = pos - axisA * (0.25f * size);
    const Vec3 v1 = pos + axisB * (width * size) - axisA * (0.15f * size);
    const Vec3 v2 = pos + axisA * ((1.35f + tipElong) * size) - Vec3{0.f, tipDroop * size, 0.f};
    const Vec3 v3 = pos - axisB * (width * size) - axisA * (0.15f * size);
    const Vec3 n = fuhgl::math::normalize(fuhgl::math::cross(v2 - v0, v1 - v0));
    // double-sided: the renderer culls back faces, a single-sided leaf would vanish from behind
    // (half of every crown missing); the back copy has the flipped normal + winding
    for (int side = 0; side < 2; ++side) {
        const Vec3 nn = side == 0 ? n : -n;
        pushVertex(md, v0, nn, color, u, wet);
        pushVertex(md, v1, nn, color, u, wet);
        pushVertex(md, v2, nn, color, u, wet);
        pushVertex(md, v3, nn, color, u, wet);
        const std::uint32_t b0 = static_cast<std::uint32_t>(md.vertexCount()) - 4;
        if (side == 0) {
            md.indices.push_back(b0); md.indices.push_back(b0 + 1); md.indices.push_back(b0 + 2);
            md.indices.push_back(b0); md.indices.push_back(b0 + 2); md.indices.push_back(b0 + 3);
        } else {
            md.indices.push_back(b0); md.indices.push_back(b0 + 2); md.indices.push_back(b0 + 1);
            md.indices.push_back(b0); md.indices.push_back(b0 + 3); md.indices.push_back(b0 + 2);
        }
    }
}

/// @brief One thorn: a small spike triangle along `dir`.
void addThorn(fuhgl::render::MeshData& md, const Vec3& pos, const Vec3& dir, const Vec3& perp,
              float size, const Vec3& color, float u, float wet) {
    const Vec3 b0 = pos - perp * (0.09f * size);
    const Vec3 b1 = pos + perp * (0.09f * size);
    const Vec3 tip = pos + dir * (0.55f * size);
    const Vec3 n = fuhgl::math::normalize(fuhgl::math::cross(tip - b0, b1 - b0));
    for (int side = 0; side < 2; ++side) { // double-sided (see addLeafKite)
        const Vec3 nn = side == 0 ? n : -n;
        pushVertex(md, b0, nn, color, u, wet);
        pushVertex(md, b1, nn, color, u, wet);
        pushVertex(md, tip, nn, color, u, wet);
        const std::uint32_t b = static_cast<std::uint32_t>(md.vertexCount()) - 3;
        md.indices.push_back(b);
        md.indices.push_back(side == 0 ? b + 1 : b + 2);
        md.indices.push_back(side == 0 ? b + 2 : b + 1);
    }
}

} // namespace

// --- climate-to-geometry rules --------------------------------------------------------------

GrowthForm deriveGrowthForm(const EcoEnvironment& eco) { return deriveGrowthForm(eco, PlantHabit::Tree); }

GrowthForm deriveGrowthForm(const EcoEnvironment& eco, PlantHabit habit) {
    GrowthForm f;
    f.habit = habit;
    const float t = clamp01(eco.temperature);
    const float h = clamp01(eco.humidity);
    const float w = clamp01(eco.windExposure);
    const float d = clamp01(eco.standDensity);

    // base size: warm grows taller; wind reduces the max height (Windflüchter / Bodendecker)
    f.maxHeight = lerp(3.0f, 9.0f, t) * (1.f - 0.55f * w);
    f.crownRadius = lerp(1.7f, 3.1f, t);

    // temperature & snow: cold -> needles, conical crown, drooping branches (snow slides off);
    // warm frost-free -> broad leaves on wide horizontal branches
    if (t < 0.32f) {
        f.leaf = LeafMorphology::Needle;
        f.crownRadius *= 0.8f;       // kegelförmige Krone (the cone envelope narrows it upwards)
        f.branchAngleDeg = 115.f;    // Äste hängen nach unten
        f.droop = 0.55f;
        f.leafSize = 0.34f;
    } else if (h > 0.72f) {
        // very wet (tropics): huge thin leaves with drip tips (rain runs off, no mold)
        f.leaf = LeafMorphology::DripTip;
        f.leafSize = 0.95f;
        f.leafThickness = 0.12f;
        f.dripTip = 1.f;
        f.branchAngleDeg = 72.f;
    } else if (h < 0.28f) {
        // dry (steppe/mediterranean): small thick waxy leaves, thorns, or succulent
        if (h < 0.12f && t > 0.45f) {
            f.leaf = LeafMorphology::None; // sukkulenter Stamm, keine Blätter
            f.succulent = true;
            f.succulence = 1.f;
        } else if (h < 0.18f) {
            f.leaf = LeafMorphology::Thorn;
            f.leafSize = 0.30f;
        } else {
            f.leaf = LeafMorphology::Broad;
            f.leafSize = 0.30f;
            f.leafThickness = 1.f; // dick, wachsig -> wenig Verdunstung
        }
        f.branchAngleDeg = 80.f;
    } else {
        f.leaf = LeafMorphology::Broad;
        f.leafSize = 0.55f;
        f.leafThickness = 0.5f;
        f.branchAngleDeg = 70.f;
    }
    // wetter -> bigger leaves (all morphologies)
    f.leafSize *= lerp(0.6f, 1.25f, h);

    // wind: constant wind vector added to the growth direction + reduced height; at high
    // exposure the tree becomes crooked/stocky or a flat ground cover
    const Vec3 windDir = fuhgl::math::normalize(eco.windDir);
    f.windLean = windDir * (w * 0.22f * f.maxHeight);
    if (w > 0.75f) {
        f.maxHeight *= 0.55f;
        f.crownRadius *= 1.6f;
        f.droop += 0.6f;
    }

    // --- life form + species family (crown architecture). The seed picks among the species
    //     that fit the climate, so a forest is a mix, not a field of clones.
    Rng sp(eco.seed ^ 0x5EC1E5u);
    const float roll = sp.nextf();
    const float water = clamp01(eco.waterProximity);
    const float shade = clamp01(eco.shade);
    // species tint: every species has its own green (birch light, oak dark, olive grey-green)
    f.leafHue = {sp.range(0.82f, 1.12f), sp.range(0.9f, 1.1f), sp.range(0.78f, 1.08f)};
    f.leavesPerTwig = 2 + static_cast<int>(std::lround(3.f * h)); // dry 2 .. lush 5
    f.foliageReach = lerp(0.25f, 0.45f, h);
    if (habit == PlantHabit::Tree && t > 0.6f && h > 0.66f && water > 0.35f && roll < 0.6f)
        habit = PlantHabit::Palm; // coconut-palm shore in the wet tropics
    f.habit = habit;
    if (habit == PlantHabit::Palm) {
        f.crown = CrownShape::Emergent;
        f.maxHeight = lerp(5.5f, 10.f, sp.nextf()) * (1.f - 0.3f * w);
        f.leaf = LeafMorphology::DripTip;
        f.leafSize = 0.55f;
        f.leafThickness = 0.3f;
        f.selfPrune = false;
        f.windLean = fuhgl::math::normalize(eco.windDir) * (0.10f + 0.25f * w) * f.maxHeight;
        return f;
    }
    if (habit == PlantHabit::Shrub) {
        // multi-stemmed bush: dome from the ground; dwarf conifer (cold), thorn scrub (dry),
        // lush broadleaf (wet); shade makes it lanky and open (understory)
        f.crown = CrownShape::Dome;
        f.stems = 3 + static_cast<int>(sp.nextf() * 4.f);
        f.maxHeight = lerp(0.6f, 2.4f, clamp01(0.35f * t + 0.65f * h)) * (1.f - 0.45f * w) * (1.f + 0.35f * shade);
        f.crownRadius = f.maxHeight * lerp(0.75f, 0.5f, shade);
        f.crownBase = 0.f;
        f.branchAngleDeg = 45.f;
        f.droop = std::min(f.droop, 0.2f);
        f.leafSize *= 0.7f;
        f.leavesPerTwig += 1 - static_cast<int>(shade * 2.f);
        f.selfPrune = false;
        f.pruneBelow = 0.f;
        f.windLean = f.windLean * 0.3f;
        return f;
    }
    if (f.leaf == LeafMorphology::Needle) {
        f.crown = roll < 0.7f ? CrownShape::Conical : CrownShape::Columnar; // spruce/fir vs pine
        f.leavesPerTwig = 4;
    } else if (h > 0.72f && t > 0.6f) {
        f.crown = roll < 0.45f ? CrownShape::Emergent : (roll < 0.75f ? CrownShape::Round : CrownShape::Oval);
    } else if (h < 0.35f && t > 0.55f) {
        f.crown = roll < 0.6f ? CrownShape::Umbrella : CrownShape::Round; // acacia / olive
    } else if (water > 0.45f && h > 0.45f && roll < 0.45f) {
        f.crown = CrownShape::Weeping; // willow at the water
    } else {
        f.crown = roll < 0.4f ? CrownShape::Round : (roll < 0.75f ? CrownShape::Oval : CrownShape::Columnar);
    }
    switch (f.crown) {
        case CrownShape::Round: f.crownRadius *= 1.1f; break;
        case CrownShape::Oval: f.crownRadius *= 0.8f; f.maxHeight *= 1.1f; break;
        case CrownShape::Columnar:
            f.crownRadius *= 0.6f; f.maxHeight *= 1.15f; f.branchAngleDeg = 32.f; break;
        case CrownShape::Umbrella:
            f.crownRadius *= 1.45f; f.maxHeight *= 0.8f; f.branchAngleDeg = 80.f; break;
        case CrownShape::Weeping:
            f.droop = std::max(f.droop, 0.95f); f.crownRadius *= 1.2f; f.branchAngleDeg = 55.f; break;
        case CrownShape::Emergent:
            f.maxHeight *= 1.45f; f.crownRadius *= 0.9f; break;
        default: break;
    }

    // stand density (light competition): crown starts high, lower branches self-prune
    f.selfPrune = d > 0.45f;
    const float baseFrac = f.crown == CrownShape::Umbrella ? 0.62f
                         : f.crown == CrownShape::Emergent ? 0.66f
                         : f.crown == CrownShape::Conical ? 0.12f
                         : f.crown == CrownShape::Columnar ? 0.18f : 0.3f;
    f.crownBase = lerp(f.maxHeight * baseFrac, f.maxHeight * std::max(baseFrac, 0.45f), d);
    f.pruneBelow = f.selfPrune ? d * f.maxHeight * 0.55f : 0.f;
    return f;
}

// --- space colonization ----------------------------------------------------------------------

ScaTree spaceColonization(const GrowthForm& form, const EcoEnvironment& eco, const ScaParams& p,
                          unsigned seed) {
    Rng rng(seed);
    ScaTree tree;
    const float dens = clamp01(eco.standDensity);

    // crown envelope: density shrinks the crown radius (narrow top crown in a dense forest)
    // (the crown narrows in a dense stand, but a living crown always keeps ~1 m of width)
    const float crownR = std::max(std::min(1.f, form.crownRadius), form.crownRadius * (1.f - 0.5f * dens));
    const float crownBase = std::min(form.crownBase, form.maxHeight * 0.9f);
    const float crownTop = form.maxHeight;

    // light attractors: disc samples in the crown volume; with rising density the y exponent
    // drops below 1 -> attractors concentrate near the top (light only from above); the wind
    // lean shifts them so the crown grows into the wind
    // crown envelope per crown shape: the radius available at relative height y01 in the crown
    const auto envelope = [&](float y01) {
        switch (form.crown) {
            case CrownShape::Conical: return 1.f - 0.92f * y01;                               // cone
            case CrownShape::Columnar: return 0.55f + 0.45f * dmath::sin(y01 * fuhgl::math::kPi); // narrow column
            case CrownShape::Umbrella: return y01 < 0.55f ? 0.25f + 1.3f * y01 : 1.f - 0.9f * (y01 - 0.55f); // flat top
            case CrownShape::Dome: return std::sqrt(std::max(0.f, 1.f - y01 * y01));        // hemisphere
            case CrownShape::Weeping:
            case CrownShape::Round:
            case CrownShape::Oval:
            case CrownShape::Emergent:
            default: return std::sqrt(std::max(0.f, 1.f - (2.f * y01 - 1.f) * (2.f * y01 - 1.f))); // ellipsoid
        }
    };
    std::vector<Vec3> attractors;
    attractors.reserve(static_cast<std::size_t>(p.attractors));
    for (int i = 0; i < p.attractors; ++i) {
        const float a = 2.f * fuhgl::math::kPi * rng.nextf();
        const float y01 = dmath::pow(rng.nextf(), 1.f - 0.8f * dens);
        const float r = crownR * std::max(0.05f, envelope(y01)) * std::sqrt(rng.nextf());
        const float y = crownBase + (crownTop - crownBase) * y01;
        attractors.push_back({r * dmath::cos(a) + form.windLean.x * y, y,
                              r * dmath::sin(a) + form.windLean.z * y});
    }

    // skeleton: root + initial trunk tip
    ScaNode root;
    tree.nodes.push_back(root);
    std::vector<int> tips;
    const int stems = std::max(1, form.stems);
    for (int s2 = 0; s2 < stems; ++s2) {
        // a shrub sprouts several stems from the root stock, tilted outwards
        ScaNode tip;
        const float a = 2.f * fuhgl::math::kPi * (s2 + rng.nextf() * 0.5f) / stems;
        const float tilt = stems > 1 ? 0.55f : 0.f;
        tip.pos = {form.windLean.x * p.step + dmath::cos(a) * tilt * p.step, p.step,
                   form.windLean.z * p.step + dmath::sin(a) * tilt * p.step};
        tip.parent = 0;
        tip.depth = 1;
        tree.nodes.push_back(tip);
        tips.push_back(static_cast<int>(tree.nodes.size()) - 1);
    }
    std::vector<int> grace(tree.nodes.size(), 0);     // per-node: iterations without light capture
    std::vector<char> captured(tree.nodes.size(), 0); // per-node: captured an attractor this iteration
    std::vector<int> children(tree.nodes.size(), 0);  // per-node: number of child nodes

    auto addNode = [&](const Vec3& pos, int parent, int depth) -> int {
        ScaNode nd;
        nd.pos = pos;
        nd.parent = parent;
        nd.depth = depth;
        tree.nodes.push_back(nd);
        grace.push_back(0);
        captured.push_back(0);
        children.push_back(0);
        if (parent >= 0) ++children[static_cast<std::size_t>(parent)];
        return static_cast<int>(tree.nodes.size()) - 1;
    };

    // classic space colonization (Runions et al.): every attractor picks its NEAREST node within
    // the influence radius; every node that is picked by >= 1 attractor grows one new node in
    // the mean direction of its attractors (+ wind lean, density apical bias, droop); attractors
    // closer than the kill distance to any node are consumed. Branching therefore emerges where
    // light is (the crown fills up), not by dice. While no node sees light yet (bare trunk below
    // the crown), the leader — the highest node — climbs towards the nearest attractor. A small
    // random side-shoot rate (branchProbability * 0.25) adds irregularity.
    (void)tips;
    const float infl = std::max(p.killDistance * 3.5f, p.step * 4.f);
    const float infl2 = infl * infl, kill2 = p.killDistance * p.killDistance;
    std::vector<Vec3> pull;
    std::vector<int> pullCount;
    int iter = 0;
    while (iter < p.maxIterations && !attractors.empty() &&
           static_cast<int>(tree.nodes.size()) < p.maxNodes) {
        ++iter;
        const std::size_t n0 = tree.nodes.size();
        pull.assign(n0, Vec3{0.f, 0.f, 0.f});
        pullCount.assign(n0, 0);
        for (std::size_t ai = 0; ai < attractors.size();) {
            int best = -1;
            float bestD = 1e30f;
            for (std::size_t ni = 0; ni < n0; ++ni) {
                if (!tree.nodes[ni].alive) continue;
                const float d = fuhgl::math::lengthSq(attractors[ai] - tree.nodes[ni].pos);
                if (d < bestD) { bestD = d; best = static_cast<int>(ni); }
            }
            if (best >= 0 && bestD < kill2) { // consumed: a branch reached this light
                attractors[ai] = attractors.back();
                attractors.pop_back();
                continue;
            }
            if (best >= 0 && bestD < infl2) {
                pull[static_cast<std::size_t>(best)] =
                    pull[static_cast<std::size_t>(best)] + (attractors[ai] - tree.nodes[static_cast<std::size_t>(best)].pos) /
                                                               std::sqrt(std::max(bestD, 1e-8f));
                ++pullCount[static_cast<std::size_t>(best)];
            }
            ++ai;
        }
        bool grew = false;
        auto grow = [&](std::size_t ni, Vec3 dir) {
            if (static_cast<int>(tree.nodes.size()) >= p.maxNodes) return;
            const ScaNode tn = tree.nodes[ni]; // copy: addNode may reallocate
            const float relH = std::min(1.f, tn.pos.y / std::max(1e-3f, form.maxHeight));
            dir = fuhgl::math::normalize(dir + form.windLean * (0.45f * relH / std::max(1e-3f, form.maxHeight)) +
                                         Vec3{0.f, dens * 0.30f, 0.f});
            if (form.droop > 0.f && tn.depth > 1)
                dir = fuhgl::math::normalize(dir + Vec3{0.f, -form.droop * 0.35f, 0.f});
            const Vec3 np = tn.pos + dir * p.step;
            if (np.y > form.maxHeight * 1.05f) return;
            const int ci = addNode(np, static_cast<int>(ni), tn.depth + 1);
            grew = true;
            if (rng.nextf() < p.branchProbability * 0.25f) { // irregular side shoot
                Vec3 axis = fuhgl::math::cross(dir, {rng.nextf() - 0.5f, rng.nextf() - 0.5f, rng.nextf() - 0.5f});
                if (fuhgl::math::lengthSq(axis) < 1e-6f) axis = fuhgl::math::cross(dir, {1.f, 0.f, 0.f});
                axis = fuhgl::math::normalize(axis);
                const float ang = fuhgl::math::radians(form.branchAngleDeg) * rng.range(0.8f, 1.2f);
                const Vec3 sdir = fuhgl::math::normalize(rotateAroundAxis(dir, axis, ang));
                if (static_cast<int>(tree.nodes.size()) < p.maxNodes)
                    addNode(np + sdir * p.step * 0.8f, ci, tn.depth + 2);
            }
        };
        for (std::size_t ni = 0; ni < n0; ++ni)
            if (pullCount[ni] > 0 && fuhgl::math::lengthSq(pull[ni]) > 1e-8f) grow(ni, fuhgl::math::normalize(pull[ni]));
        if (!grew) {
            // no node sees light yet: the leader climbs towards the nearest attractor (trunk);
            // shrubs: every stem tip climbs (multi-stem root stock)
            std::vector<std::size_t> climbers;
            if (form.stems > 1) {
                for (std::size_t ni = 1; ni < n0; ++ni)
                    if (tree.nodes[ni].alive && children[ni] == 0) climbers.push_back(ni);
            }
            if (climbers.empty()) {
                std::size_t top = 0;
                for (std::size_t ni = 0; ni < n0; ++ni)
                    if (tree.nodes[ni].alive && tree.nodes[ni].pos.y > tree.nodes[top].pos.y) top = ni;
                climbers.push_back(top);
            }
            for (const std::size_t ni : climbers) {
                int best = -1;
                float bestD = 1e30f;
                for (std::size_t ai = 0; ai < attractors.size(); ++ai) {
                    const float d = fuhgl::math::lengthSq(attractors[ai] - tree.nodes[ni].pos);
                    if (d < bestD) { bestD = d; best = static_cast<int>(ai); }
                }
                if (best >= 0) grow(ni, fuhgl::math::normalize(attractors[static_cast<std::size_t>(best)] - tree.nodes[ni].pos));
            }
            if (!grew) break;
        }
    }

    // dense stand: lower branches below the crown base die off (self-pruning). The trunk —
    // the chain from the highest node down to the root — is protected; parents are created
    // before children, so one pass propagates death to whole subtrees
    std::vector<char> trunk(tree.nodes.size(), 0);
    int top = 0;
    for (std::size_t i = 0; i < tree.nodes.size(); ++i)
        if (tree.nodes[i].pos.y > tree.nodes[top].pos.y) top = static_cast<int>(i);
    for (int c = top; c >= 0; c = tree.nodes[c].parent) trunk[c] = 1;
    for (std::size_t i = 0; i < tree.nodes.size(); ++i) {
        ScaNode& nd = tree.nodes[i];
        if (nd.parent >= 0 && !tree.nodes[nd.parent].alive) nd.alive = false;
        if (nd.alive && !trunk[i] && nd.pos.y < form.pruneBelow) nd.alive = false;
    }

    // age = normalized creation order (0 root .. 1 youngest tip) for the leaf tint
    const float inv = tree.nodes.size() > 1 ? 1.f / static_cast<float>(tree.nodes.size() - 1) : 0.f;
    float maxY = 0.f;
    for (std::size_t i = 0; i < tree.nodes.size(); ++i) {
        tree.nodes[i].age = static_cast<float>(i) * inv;
        if (tree.nodes[i].alive) maxY = std::max(maxY, tree.nodes[i].pos.y);
    }
    tree.height = maxY;
    tree.attractorsLeft = static_cast<int>(attractors.size());
    return tree;
}

// --- Da Vinci rule / pipe model ---------------------------------------------------------------

void applyPipeModel(ScaTree& tree, float tipRadius, float exponent) {
    const float n = std::max(0.5f, exponent);
    const int count = static_cast<int>(tree.nodes.size());
    std::vector<float> sumR(static_cast<std::size_t>(count), 0.f); // sum of children radii^n
    std::vector<int> childCount(static_cast<std::size_t>(count), 0);
    // nodes are created children-after-parent -> reverse order processes children first
    for (int i = count - 1; i >= 0; --i) {
        ScaNode& nd = tree.nodes[i];
        float r = 0.f;
        if (nd.alive) r = childCount[i] == 0 ? tipRadius : dmath::pow(sumR[i], 1.f / n);
        nd.radius = r;
        if (nd.parent >= 0 && nd.alive) {
            sumR[nd.parent] += dmath::pow(r, n);
            ++childCount[nd.parent];
        }
    }
}

// --- shader/material contract ------------------------------------------------------------------

Vec3 autumnRampColor(const VegetationMaterial& m, float t) {
    const float x = clamp01(t);
    // green(0) -> yellow(0.45) -> orange(0.75) -> red-brown(1); below 0.45 green->yellow blend
    if (x < 0.45f) return fuhgl::math::lerp(m.leafOld, m.autumnLow, smoothstep01(0.08f, 0.45f, x));
    if (x < 0.75f) return fuhgl::math::lerp(m.autumnLow, m.autumnMid, smoothstep01(0.45f, 0.75f, x));
    return fuhgl::math::lerp(m.autumnMid, m.autumnHigh, smoothstep01(0.75f, 1.f, x));
}

Vec3 leafTint(const VegetationMaterial& m, float age, float autumn) {
    const Vec3 green = fuhgl::math::lerp(m.leafOld, m.leafYoung, clamp01(age));
    return fuhgl::math::lerp(green, autumnRampColor(m, autumn), clamp01(autumn));
}

float wetSideFactor(const Vec3& normal, const Vec3& windDir) {
    // the wet weather side faces the incoming wind: normal . (-windDir)
    return clamp01(-fuhgl::math::dot(normal, windDir));
}

// --- generator ----------------------------------------------------------------------------------

VegetationParams VegetationGenerator::randomParams(const EcoEnvironment& eco, unsigned seed, PlantHabit habit) {
    VegetationParams p = randomParams(eco, seed);
    p.habit = habit;
    if (habit == PlantHabit::Shrub) {
        Rng rng(seed ^ 0x5B5Bu);
        p.scale = rng.range(0.75f, 1.25f);
        p.sca.attractors = 420 + static_cast<int>(rng.nextf() * 260.f);
        p.sca.step = 0.16f;            // fine twigs
        p.sca.killDistance = 0.18f;
        p.sca.branchProbability = rng.range(0.25f, 0.4f);
        p.sca.maxIterations = 36;
        p.sca.maxNodes = 900;
    }
    return p;
}

VegetationParams VegetationGenerator::randomParams(const EcoEnvironment& eco, unsigned seed) {
    Rng rng(seed);
    VegetationParams p;
    p.eco = eco;
    p.eco.seed = seed;
    p.scale = rng.range(0.7f, 1.4f);
    // classic SCA needs a dense light field for a closed crown: many attractors, kill distance
    // ~1.1 x step (a branch must get close to a light before it is consumed)
    p.sca.attractors = 900 + static_cast<int>(rng.nextf() * 500.f);
    p.sca.killDistance = 0.42f;
    p.sca.branchProbability = rng.range(0.14f, 0.24f); // light competition does the rest
    return p;
}

namespace {
/// @brief Palm: no space colonization — an unbranched, slightly curved trunk (leaning with the
/// wind, ring scars in the bark color) carrying a crown of 9..14 arching fronds; every frond is
/// a spine curve with pairs of long leaflets (double-sided). Coconut-palm shores in the wet
/// tropics ("paradise" sites).
VegetationMesh generatePalm(const GrowthForm& form0, const VegetationParams& p) {
    GrowthForm form = form0;
    form.maxHeight *= p.scale;
    VegetationMesh out;
    out.form = form;
    VegetationMaterial mat;
    mat.leafYoung = {0.50f, 0.72f, 0.24f};
    mat.leafOld = {0.16f, 0.40f, 0.12f};
    mat.barkYoung = {0.56f, 0.50f, 0.40f};
    mat.barkOld = {0.42f, 0.36f, 0.28f};
    mat.sss = 0.55f;
    out.material = mat;
    Rng rng(p.eco.seed ^ 0xFA1Au);
    const Vec3 windDir = fuhgl::math::normalize(p.eco.windDir);
    const float H = form.maxHeight;
    // trunk: quadratic curve base -> top, leaning with the wind (+ seeded extra lean)
    const float la = rng.nextf() * 2.f * fuhgl::math::kPi;
    const Vec3 lean = windDir * (0.12f * H) + Vec3{dmath::cos(la), 0.f, dmath::sin(la)} * (0.06f * H);
    const int segs = 14;
    const float r0 = 0.18f * p.scale + 0.012f * H, r1 = 0.11f * p.scale + 0.006f * H;
    Vec3 prev{0.f, 0.f, 0.f};
    for (int i = 1; i <= segs; ++i) {
        const float t = static_cast<float>(i) / segs;
        const Vec3 pt = lean * (t * t) + Vec3{0.f, H * t, 0.f};
        const float rA = lerp(r0, r1, static_cast<float>(i - 1) / segs), rB = lerp(r0, r1, t);
        const float ring = (i % 2) ? 0.86f : 1.f; // leaf-scar rings
        addCylinder(out.branches, prev, pt, rA * (i == 1 ? 1.25f : 1.f), rB, 8,
                    fuhgl::math::lerp(mat.barkOld, mat.barkYoung, t) * ring, mat.moss, 0.f, t, windDir);
        prev = pt;
    }
    const Vec3 top = prev;
    // fronds
    const int fronds = 9 + static_cast<int>(rng.nextf() * 6.f);
    const float frondLen = (0.32f + 0.08f * rng.nextf()) * H;
    for (int f = 0; f < fronds; ++f) {
        const float a = 2.f * fuhgl::math::kPi * (f + rng.range(-0.25f, 0.25f)) / fronds;
        const Vec3 out2{dmath::cos(a), 0.f, dmath::sin(a)};
        const float rise = rng.range(0.15f, 0.65f); // young fronds stand up, old ones hang
        const float age = 1.f - rise;               // 0 = young (light), 1 = old (dark)
        Vec3 sp = top;
        const int n = 12;
        for (int k = 1; k <= n; ++k) {
            const float u = static_cast<float>(k) / n;
            // arching spine: up first, then drooping with length (gravity)
            const Vec3 np = top + out2 * (frondLen * u) +
                            Vec3{0.f, frondLen * (rise * u - (0.45f + 0.5f * age) * u * u), 0.f};
            const Vec3 dir = fuhgl::math::normalize(np - sp);
            Vec3 side = fuhgl::math::cross(dir, Vec3{0.f, 1.f, 0.f});
            if (fuhgl::math::lengthSq(side) < 1e-6f) side = {1.f, 0.f, 0.f};
            side = fuhgl::math::normalize(side);
            addCylinder(out.branches, sp, np, 0.03f * p.scale * (1.f - 0.7f * u) + 0.01f, 0.03f * p.scale * (1.f - 0.7f * (u + 1.f / n)) + 0.008f,
                        4, Vec3{0.45f, 0.42f, 0.22f}, mat.moss, 0.f, 1.f, windDir);
            // leaflet pair, long + narrow, hanging slightly
            const float ll = frondLen * 0.32f * (1.f - 0.6f * std::fabs(u - 0.35f));
            const Vec3 col = leafTint(mat, 1.f - age * 0.8f, 0.f) * (0.92f + 0.12f * rng.nextf());
            for (int s2 = -1; s2 <= 1; s2 += 2) {
                const Vec3 ldir = fuhgl::math::normalize(side * static_cast<float>(s2) + dir * 0.35f + Vec3{0.f, -0.35f, 0.f});
                const Vec3 lw = fuhgl::math::normalize(fuhgl::math::cross(ldir, dir));
                addLeafKite(out.leaves, (sp + np) * 0.5f, ldir, lw, ll, 0.09f, 0.2f, 0.12f, col, 1.f - age, 0.f);
            }
            sp = np;
        }
    }
    out.height = H;
    return out;
}
} // namespace

VegetationMesh VegetationGenerator::generate(const VegetationParams& p) const {
    // 1. climate-to-geometry rules (life form + species), scaled into world units
    GrowthForm form = deriveGrowthForm(p.eco, p.habit);
    if (form.habit == PlantHabit::Palm) return generatePalm(form, p);
    form.maxHeight *= p.scale;
    form.crownBase *= p.scale;
    form.crownRadius *= p.scale;
    form.leafSize *= p.scale;
    form.pruneBelow *= p.scale;
    form.windLean = form.windLean * p.scale;
    ScaParams sca = p.sca;
    // conifers branch in whorls along the whole trunk: much higher branching rate
    if (form.crown == CrownShape::Conical || form.crown == CrownShape::Columnar)
        sca.branchProbability = std::min(0.75f, sca.branchProbability * 2.6f);
    sca.step *= p.scale;
    sca.killDistance = std::max(0.05f, sca.killDistance * p.scale);

    // 2. space colonization + 3. pipe model
    ScaTree tree = spaceColonization(form, p.eco, sca, p.eco.seed);
    const float tipRadius = 0.030f * p.scale;
    applyPipeModel(tree, tipRadius, 2.f);
    if (form.succulent) // thick water-storing trunk, fattest at the base
        for (ScaNode& nd : tree.nodes)
            if (nd.alive) nd.radius *= 1.f + form.succulence * 2.2f * (1.f - nd.age);

    // 4. material from the environment (shader contract + baked vertex tints)
    VegetationMaterial mat;
    const float hum = clamp01(p.eco.humidity);
    mat.autumn = std::max(clamp01(p.eco.season), smoothstep01(0.30f, 0.05f, hum) * 0.85f);
    mat.mossCoverage = clamp01(hum * 0.9f);
    mat.sss = lerp(0.85f, 0.15f, form.leafThickness); // thin leaves glow more
    if (form.leaf == LeafMorphology::Needle) {
        mat.leafYoung = {0.38f, 0.58f, 0.22f};
        mat.leafOld = {0.06f, 0.22f, 0.09f};
    } else if (form.leaf == LeafMorphology::Thorn || form.leaf == LeafMorphology::None) {
        mat.leafYoung = {0.50f, 0.44f, 0.24f};
        mat.leafOld = {0.30f, 0.26f, 0.15f};
    }

    VegetationMesh out;
    out.material = mat;
    out.form = form;
    out.height = tree.height;
    out.attractorsLeft = tree.attractorsLeft;

    const Vec3 windDir = fuhgl::math::normalize(p.eco.windDir);
    const Noise crackNoise(p.eco.seed ^ 0xBAA5u);
    float rootRadius = 1e-6f;
    for (const ScaNode& nd : tree.nodes) rootRadius = std::max(rootRadius, nd.radius);

    // branches: bark tint = age (radius) + vertically stretched simplex cracks + moss on the
    // wet side; uv.x = radius/rootRadius, uv.y = wet-side factor
    for (std::size_t i = 1; i < tree.nodes.size(); ++i) {
        const ScaNode& nd = tree.nodes[i];
        if (!nd.alive || nd.parent < 0) continue;
        const ScaNode& par = tree.nodes[nd.parent];
        const float radiusFactor = clamp01(nd.radius / rootRadius);
        Vec3 col = fuhgl::math::lerp(mat.barkYoung, mat.barkOld, radiusFactor);
        const float crack = crackNoise.simplex3(nd.pos.x * mat.barkCrackScale,
                                                 nd.pos.y * mat.barkCrackScale / mat.barkCrackStretch,
                                                 nd.pos.z * mat.barkCrackScale);
        const float darken = smoothstep01(0.45f, 0.85f, crack) * (0.25f + 0.75f * radiusFactor);
        col = col * (1.f - 0.55f * darken);
        addCylinder(out.branches, par.pos, nd.pos, par.radius, nd.radius, 6, col, mat.moss,
                    mat.mossCoverage, radiusFactor, windDir);
    }

    // leaves on the living tips and young twigs: morphology from the growth form
    Rng rng(p.eco.seed ^ 0x1EAFu);
    int leafBudget = 2600; // per plant (double-sided quads: ~8 verts each)
    for (std::size_t i = 1; i < tree.nodes.size(); ++i) {
        const ScaNode& nd = tree.nodes[i];
        if (!nd.alive || nd.parent < 0) continue;
        bool hasLivingChild = false;
        for (std::size_t c = i + 1; c < tree.nodes.size(); ++c)
            if (tree.nodes[c].parent == static_cast<int>(i) && tree.nodes[c].alive) {
                hasLivingChild = true;
                break;
            }
        // foliage on every young twig (not only the very tips): the youngest `foliageReach`
        // of the growth (by creation order) carries leaf clusters -> full, closed crowns
        if (hasLivingChild && nd.age < 1.f - form.foliageReach) continue;
        if (form.leaf == LeafMorphology::None) continue;
        if (leafBudget <= 0) break;
        const Vec3 dir = fuhgl::math::normalize(nd.pos - tree.nodes[nd.parent].pos);
        const Vec3 tint0 = leafTint(mat, nd.age, mat.autumn);
        const Vec3 col{tint0.x * form.leafHue.x, tint0.y * form.leafHue.y, tint0.z * form.leafHue.z};
        const int cluster = hasLivingChild ? std::max(1, form.leavesPerTwig - 1) : form.leavesPerTwig;
        for (int lk = 0; lk < cluster && leafBudget > 0; ++lk, --leafBudget) {
        const float size = form.leafSize * rng.range(0.85f, 1.15f);
        const Vec3 lpos = nd.pos + Vec3{rng.nextf() - 0.5f, rng.nextf() - 0.5f, rng.nextf() - 0.5f} * (form.leafSize * 0.6f);
        Vec3 perp = fuhgl::math::cross(dir, {rng.nextf() - 0.5f, rng.nextf() - 0.5f, rng.nextf() - 0.5f});
        if (fuhgl::math::lengthSq(perp) < 1e-6f) perp = fuhgl::math::cross(dir, {0.f, 1.f, 0.f});
        perp = fuhgl::math::normalize(perp);
        const float wet = wetSideFactor(fuhgl::math::normalize(dir + Vec3{0.f, 0.4f, 0.f}), windDir);
        switch (form.leaf) {
            case LeafMorphology::Broad: {
                // two crossed horizontal-ish kites
                const Vec3 outDir = fuhgl::math::normalize(perp + dir * 0.35f);
                const Vec3 side = fuhgl::math::normalize(fuhgl::math::cross(outDir, {0.f, 1.f, 0.f}));
                addLeafKite(out.leaves, lpos, outDir, side, size, 0.55f, 0.f, 0.15f, col, nd.age, wet);
                addLeafKite(out.leaves, lpos, side, outDir, size, 0.55f, 0.f, 0.15f, col, nd.age, wet);
                break;
            }
            case LeafMorphology::DripTip: {
                // huge thin leaf with a long drooping drip tip (rain runs off)
                const Vec3 outDir = fuhgl::math::normalize(perp + dir * 0.2f);
                const Vec3 side = fuhgl::math::normalize(fuhgl::math::cross(outDir, {0.f, 1.f, 0.f}));
                addLeafKite(out.leaves, lpos, outDir, side, size, 0.62f, form.dripTip * 1.8f,
                            form.dripTip * 0.9f, col, nd.age, wet);
                addLeafKite(out.leaves, lpos, side, outDir, size * 0.8f, 0.5f, form.dripTip * 1.4f,
                            form.dripTip * 0.7f, col, nd.age, wet);
                break;
            }
            case LeafMorphology::Needle: {
                // 3 thin crossed needle quads along the branch direction
                for (int k = 0; k < 3; ++k) {
                    const Vec3 p2 = rotateAroundAxis(perp, dir, 2.f * fuhgl::math::kPi * k / 3.f);
                    addLeafKite(out.leaves, lpos, dir, p2, size, 0.10f, 0.9f, 0.f, col, nd.age, wet);
                }
                break;
            }
            case LeafMorphology::Thorn:
                addThorn(out.leaves, lpos, dir, perp, size, col, nd.age, wet);
                break;
            case LeafMorphology::None:
                break;
        }
        }
    }
    return out;
}

} // namespace fuhglgraphics::procedural
