// G39c ambient life runtime: LifeZones -> running G39b sims (one shared wind, fixed-step
// accumulator) -> per-frame vertex-colored geometry (birds with beating wings, fish with
// wiggling tails, butterflies, firefly sparks, tumbling leaves / snow / pollen / sand).

#include <fuhglgraphics/procedural/ambient_life.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <fuhglgraphics/math/deterministic.hpp>

namespace dmath = fuhglgraphics::math::dmath; // P3: libm-free transcendentals

namespace fuhglgraphics::procedural {

namespace {

using fuhgl::math::Vec3;
using fuhgl::math::cross;
using fuhgl::math::dot;
using fuhgl::math::normalize;

float len(const Vec3& v) { return std::sqrt(dot(v, v)); }

Vec3 safeNormalize(const Vec3& v, const Vec3& fallback) {
    const float l = len(v);
    return l > 1e-5f ? v * (1.f / l) : fallback;
}

float smooth01(float x) {
    x = std::clamp(x, 0.f, 1.f);
    return x * x * (3.f - 2.f * x);
}

std::uint32_t hash32(std::uint32_t x) {
    x ^= x >> 16; x *= 0x7FEB352Du;
    x ^= x >> 15; x *= 0x846CA68Bu;
    return x ^ (x >> 16);
}

/// @brief Geometry sink: double-sided triangles (front + back winding with flipped normal),
/// so thin wings / leaves light correctly from both sides with back-face culling on.
struct Emitter {
    fuhgl::render::MeshData& md;
    void vert(const Vec3& p, const Vec3& n, const Vec3& c) {
        const float v[11] = {p.x, p.y, p.z, n.x, n.y, n.z, c.x, c.y, c.z, 0.f, 0.f};
        md.vertices.insert(md.vertices.end(), v, v + 11);
    }
    void tri(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& col) {
        const Vec3 n = safeNormalize(cross(b - a, c - a), {0.f, 1.f, 0.f});
        const std::uint32_t base = static_cast<std::uint32_t>(md.vertexCount());
        vert(a, n, col); vert(b, n, col); vert(c, n, col);
        const Vec3 m = n * -1.f;
        vert(a, m, col); vert(c, m, col); vert(b, m, col);
        const std::uint32_t idx[6] = {base, base + 1, base + 2, base + 3, base + 4, base + 5};
        md.indices.insert(md.indices.end(), idx, idx + 6);
    }
    void quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Vec3& col) {
        tri(a, b, c, col);
        tri(a, c, d, col);
    }
};

Vec3 mix(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }

// --- critters --------------------------------------------------------------------------

void emitBird(Emitter& e, const Vec3& p, const Vec3& v, const Vec3& flockVel, float phase, float s,
              bool gull) {
    const Vec3 up0{0.f, 1.f, 0.f};
    const Vec3 f = safeNormalize(v, {1.f, 0.f, 0.f});
    Vec3 r = safeNormalize(cross(f, up0), {0.f, 0.f, 1.f});
    // bank into the turn: lateral deviation from the flock heading
    const float sp = std::max(len(v), 1e-3f);
    const float bank = std::clamp(dot(flockVel - v, r) / sp * 1.8f, -0.75f, 0.75f);
    Vec3 u = safeNormalize(cross(r, f), up0);
    const Vec3 rb = r * dmath::cos(bank) + u * dmath::sin(bank);
    u = safeNormalize(cross(rb, f), up0);
    r = rb;
    // wing beat: flap while climbing, hold wings out (slight dihedral) while gliding
    const float climb = std::clamp(v.y / sp, -1.f, 1.f);
    const float flapAmt = std::clamp(0.45f + climb * 1.5f, 0.15f, 1.f);
    const float a = dmath::sin(phase) * 0.75f * flapAmt + 0.12f;
    const float aTip = dmath::sin(phase - 0.6f) * 0.95f * flapAmt + 0.1f; // tip lags the elbow
    const Vec3 body = gull ? Vec3{0.88f, 0.89f, 0.9f} : Vec3{0.16f, 0.15f, 0.17f};
    const Vec3 wing = gull ? Vec3{0.62f, 0.65f, 0.7f} : Vec3{0.12f, 0.11f, 0.13f};
    const Vec3 tip = gull ? Vec3{0.08f, 0.08f, 0.09f} : Vec3{0.06f, 0.06f, 0.07f};
    // body: spindle (nose, tail, 4 ring points)
    const Vec3 nose = p + f * (0.26f * s), tail = p - f * (0.2f * s);
    const Vec3 rt = p + r * (0.045f * s), lt = p - r * (0.045f * s);
    const Vec3 tp = p + u * (0.04f * s), bt = p - u * (0.045f * s);
    e.tri(nose, rt, tp, body); e.tri(nose, tp, lt, body);
    e.tri(nose, bt, rt, body); e.tri(nose, lt, bt, body);
    e.tri(tail, tp, rt, body); e.tri(tail, lt, tp, body);
    e.tri(tail, rt, bt, body); e.tri(tail, bt, lt, body);
    // forked tail fan
    const Vec3 tf = tail - f * (0.12f * s);
    e.tri(tail, tf + r * (0.07f * s), tf - r * (0.07f * s), wing);
    // wings: inner panel to the elbow + outer panel to the tip, both sides
    for (int side = -1; side <= 1; side += 2) {
        const Vec3 rs = r * static_cast<float>(side);
        const Vec3 dirE = rs * dmath::cos(a) + u * dmath::sin(a);
        const Vec3 dirT = rs * dmath::cos(aTip) + u * dmath::sin(aTip);
        const Vec3 rootF = p + f * (0.09f * s), rootB = p - f * (0.07f * s);
        const Vec3 elbF = rootF + dirE * (0.24f * s) + f * (0.02f * s);
        const Vec3 elbB = rootB + dirE * (0.24f * s) - f * (0.02f * s);
        const Vec3 tipP = elbF + dirT * (0.3f * s) - f * (0.1f * s);
        e.quad(rootF, elbF, elbB, rootB, wing);
        e.tri(elbF, tipP, elbB, tip);
    }
}

void emitFish(Emitter& e, const Vec3& p, const Vec3& v, float phase, float L) {
    const Vec3 up0{0.f, 1.f, 0.f};
    const Vec3 f = safeNormalize(Vec3{v.x, v.y * 0.5f, v.z}, {1.f, 0.f, 0.f});
    const Vec3 r = safeNormalize(cross(f, up0), {0.f, 0.f, 1.f});
    const Vec3 u = safeNormalize(cross(r, f), up0);
    const float wig = dmath::sin(phase * 1.6f);
    const Vec3 back{0.22f, 0.28f, 0.3f}, belly{0.74f, 0.77f, 0.78f}, fin{0.3f, 0.34f, 0.36f};
    const Vec3 nose = p + f * (0.5f * L) + r * (0.03f * L * wig);
    const Vec3 tailRoot = p - f * (0.35f * L) - r * (0.06f * L * wig);
    const Vec3 tp = p + u * (0.13f * L), bt = p - u * (0.11f * L);
    const Vec3 rt = p + r * (0.07f * L), lt = p - r * (0.07f * L);
    e.tri(nose, rt, tp, back); e.tri(nose, tp, lt, back);
    e.tri(nose, bt, rt, belly); e.tri(nose, lt, bt, belly);
    e.tri(tailRoot, tp, rt, back); e.tri(tailRoot, lt, tp, back);
    e.tri(tailRoot, rt, bt, belly); e.tri(tailRoot, bt, lt, belly);
    // tail fin swings opposite to the nose
    const float w = -wig * 0.55f;
    const Vec3 td = f * -dmath::cos(w) + r * dmath::sin(w);
    const Vec3 fe = tailRoot + td * (0.22f * L);
    e.tri(tailRoot, fe + u * (0.16f * L), fe - u * (0.16f * L), fin);
    // dorsal fin
    e.tri(p + u * (0.12f * L), p + u * (0.22f * L) - f * (0.1f * L), p + u * (0.11f * L) - f * (0.18f * L), fin);
}

const Vec3 kButterflyColors[] = {
    {0.96f, 0.84f, 0.18f}, // brimstone yellow
    {0.95f, 0.95f, 0.9f},  // cabbage white
    {0.95f, 0.48f, 0.08f}, // orange tip
    {0.32f, 0.52f, 0.96f}, // common blue
    {0.72f, 0.16f, 0.1f},  // red admiral
};

void emitButterfly(Emitter& e, const Vec3& p, const Vec3& v, float phase, float s, const Vec3& col) {
    const Vec3 up0{0.f, 1.f, 0.f};
    const Vec3 f = safeNormalize(Vec3{v.x, 0.f, v.z}, {1.f, 0.f, 0.f});
    const Vec3 r = safeNormalize(cross(f, up0), {0.f, 0.f, 1.f});
    const float a = 0.15f + 1.05f * (0.5f + 0.5f * dmath::sin(phase)); // 0.15..1.2 rad
    const Vec3 dark = col * 0.35f;
    e.tri(p + f * (0.35f * s), p - f * (0.45f * s), p + up0 * (0.06f * s), Vec3{0.08f, 0.07f, 0.06f});
    for (int side = -1; side <= 1; side += 2) {
        const Vec3 d = r * (static_cast<float>(side) * dmath::cos(a)) + up0 * dmath::sin(a);
        // forewing (bigger, swept forward) + hindwing (smaller, behind)
        e.tri(p + f * (0.15f * s), p + d * (1.0f * s) + f * (0.55f * s), p + d * (0.95f * s) - f * (0.1f * s), col);
        e.tri(p - f * (0.05f * s), p + d * (0.75f * s) - f * (0.25f * s), p + d * (0.35f * s) - f * (0.55f * s),
              mix(col, dark, 0.35f));
    }
}

void emitSpark(Emitter& e, const Vec3& p, float s, const Vec3& col) {
    const Vec3 x{s, 0.f, 0.f}, y{0.f, s, 0.f}, z{0.f, 0.f, s};
    e.tri(p + y, p + x, p + z, col); e.tri(p + y, p + z, p - x, col);
    e.tri(p + y, p - x, p - z, col); e.tri(p + y, p - z, p + x, col);
    e.tri(p - y, p + z, p + x, col); e.tri(p - y, p - x, p + z, col);
    e.tri(p - y, p - z, p - x, col); e.tri(p - y, p + x, p - z, col);
}

// --- particles -------------------------------------------------------------------------

struct ParticleLook {
    float size;     ///< world size of the rendered quad (slightly exaggerated for legibility)
    bool tumble;    ///< oriented, spinning quad (leaf/seed) vs camera-facing billboard
    Vec3 colA, colB; ///< color range (variation lerp)
};

ParticleLook lookFor(AmbientKind k) {
    switch (k) {
        case AmbientKind::Leaf: return {0.13f, true, {0.78f, 0.42f, 0.09f}, {0.48f, 0.55f, 0.14f}};
        case AmbientKind::Seed: return {0.07f, true, {0.96f, 0.95f, 0.9f}, {0.85f, 0.82f, 0.72f}};
        case AmbientKind::Pollen: return {0.045f, false, {0.98f, 0.92f, 0.5f}, {0.9f, 0.85f, 0.35f}};
        case AmbientKind::Sand: return {0.04f, false, {0.82f, 0.7f, 0.47f}, {0.7f, 0.58f, 0.38f}};
        case AmbientKind::Snow: return {0.06f, false, {0.97f, 0.98f, 1.f}, {0.88f, 0.92f, 0.98f}};
        case AmbientKind::Spray: return {0.05f, false, {0.88f, 0.94f, 0.97f}, {0.78f, 0.86f, 0.92f}};
    }
    return {0.05f, false, {1.f, 1.f, 1.f}, {1.f, 1.f, 1.f}};
}

} // namespace

// --- system ------------------------------------------------------------------------------

AmbientLifeSystem::AmbientLifeSystem(const std::vector<LifeZone>& zones, const WindFieldParams& wind,
                                     GroundHeightFn ground, float waterLevel, const AmbientLifeParams& p)
    : p_(p), wind_(wind), ground_(std::move(ground)), waterLevel_(waterLevel) {
    unsigned k = 0;
    const auto seedFor = [&](unsigned salt) { return hash32(p_.seed * 0x9E3779B9u + salt + 131u * (++k)); };
    for (const LifeZone& z : zones) {
        switch (z.kind) {
            case LifeZone::Kind::BirdFlock: {
                if (!p_.birds) break;
                BoidsParams bp;
                bp.seed = seedFor(0xB1u);
                bp.count = z.count;
                bp.center = z.center;
                bp.radius = z.radius;
                bp.speed = 5.5f;
                bp.neighborDist = 5.f;
                bp.windWeight = 0.25f;
                bp.ground = ground_;
                bp.minAltitude = 4.f;
                birds_.emplace_back(bp);
                break;
            }
            case LifeZone::Kind::FishSchool: {
                if (!p_.fish) break;
                BoidsParams bp;
                bp.seed = seedFor(0xF1u);
                bp.count = z.count;
                bp.center = z.center;
                bp.radius = z.radius;
                bp.speed = 1.3f;
                bp.neighborDist = 1.8f;
                bp.separationWeight = 2.f;
                bp.cohesionWeight = 1.2f;
                bp.windWeight = 0.f;
                bp.wanderWeight = 0.8f;
                bp.maxClimb = 0.2f;
                bp.ground = ground_;
                bp.minAltitude = 0.15f;
                bp.maxY = waterLevel_ - 0.2f;
                fish_.emplace_back(bp);
                break;
            }
            case LifeZone::Kind::InsectSwarm: {
                if (!p_.insects) break;
                InsectSwarmParams ip;
                ip.seed = seedFor(0x15u);
                ip.count = z.count;
                ip.center = z.center;
                ip.radius = z.radius;
                ip.speed = 1.1f;
                ip.noiseScale = 0.3f;
                ip.windWeight = 0.2f;
                ip.ground = ground_;
                ip.minHover = 0.8f;  // above the grass tufts
                ip.maxHover = 2.4f;
                insects_.emplace_back(ip);
                break;
            }
            case LifeZone::Kind::Fireflies: {
                if (!p_.fireflies) break;
                InsectSwarmParams ip;
                ip.seed = seedFor(0xFFu);
                ip.count = z.count;
                ip.center = z.center;
                ip.radius = z.radius;
                ip.speed = 0.45f;
                ip.noiseScale = 0.22f;
                ip.windWeight = 0.08f;
                ip.ground = ground_;
                ip.minHover = 0.35f;
                ip.maxHover = 2.4f;
                fireflies_.emplace_back(ip);
                fireflySeeds_.push_back(ip.seed);
                break;
            }
            case LifeZone::Kind::AmbientParticles: {
                if (!p_.particles) break;
                AmbientParticleParams ap;
                ap.seed = seedFor(0xA7u);
                ap.count = std::max(1, static_cast<int>(static_cast<float>(z.count) * p_.particleDensity));
                ap.center = z.center;
                const float r = p_.particlesFollowViewer ? p_.particleRadius : std::max(4.f, z.radius);
                ap.halfExtent = {r, p_.particleHeight, r};
                ap.kind = z.ambientKind >= 0 ? static_cast<AmbientKind>(z.ambientKind) : AmbientKind::Pollen;
                ap.fallSpeed = ap.kind == AmbientKind::Leaf ? 0.45f : 0.35f;
                ap.flutterAmp = 0.5f;
                ap.ground = ground_;
                ap.maxAge = 25.f;
                particles_.emplace_back(ap);
                break;
            }
        }
    }
    // warmup: flocks form, particles spread out, swarms leave their spawn layout
    const int warm = static_cast<int>(std::max(0.f, p_.warmup) / std::max(p_.fixedDt, 1e-4f));
    for (int i = 0; i < warm; ++i) stepOnce();
}

AmbientLifeSystem AmbientLifeSystem::fromWorld(const GeneratedWorld& world, const AmbientLifeParams& p) {
    const GeneratedWorld* w = &world;
    GroundHeightFn g;
    if (!world.heightmap.empty()) g = [w](float x, float z) { return w->heightAt(x, z); };
    const float water = world.waterLevelWorld > 0.f ? world.waterLevelWorld : -1e9f;
    AmbientLifeParams pp = p;
    if (pp.seed == 1u) pp.seed = world.seed ^ 0xA11Fu;
    return AmbientLifeSystem(world.lifeZones, world.windParams, std::move(g), water, pp);
}

void AmbientLifeSystem::stepOnce() {
    const float dt = p_.fixedDt;
    for (auto& b : birds_) b.step(dt, wind_, t_);
    for (auto& f : fish_) f.step(dt, wind_, t_);
    for (auto& s : insects_) s.step(dt, wind_, t_);
    for (auto& s : fireflies_) s.step(dt, wind_, t_);
    for (auto& s : particles_) s.step(dt, wind_, t_);
    t_ += dt;
}

void AmbientLifeSystem::update(float frameDt) {
    if (!(frameDt > 0.f)) return;
    acc_ += frameDt;
    int n = 0;
    while (acc_ >= p_.fixedDt && n < p_.maxSubsteps) {
        stepOnce();
        acc_ -= p_.fixedDt;
        ++n;
    }
    if (n == p_.maxSubsteps) acc_ = std::min(acc_, p_.fixedDt); // hitch: drop the backlog
}

void AmbientLifeSystem::setViewer(const fuhgl::math::Vec3& pos) {
    if (!p_.particlesFollowViewer) return;
    for (auto& s : particles_) {
        const float g = ground_ ? ground_(pos.x, pos.z) : s.params().center.y;
        s.setCenter({pos.x, g, pos.z});
    }
}

int AmbientLifeSystem::entityCount() const {
    std::size_t n = 0;
    for (const auto& b : birds_) n += b.positions().size();
    for (const auto& f : fish_) n += f.positions().size();
    for (const auto& s : insects_) n += s.positions().size();
    for (const auto& s : fireflies_) n += s.positions().size();
    for (const auto& s : particles_) n += s.positions().size();
    return static_cast<int>(n);
}

void AmbientLifeSystem::buildMesh(fuhgl::render::MeshData& body, fuhgl::render::MeshData& glow,
                                  const fuhgl::math::Vec3& viewer) const {
    body.vertices.clear();
    body.indices.clear();
    glow.vertices.clear();
    glow.indices.clear();
    Emitter eb{body}, eg{glow};
    const float maxD2 = p_.maxDrawDistance * p_.maxDrawDistance;
    const auto visible = [&](const Vec3& q) {
        const Vec3 d = q - viewer;
        const float d2 = dot(d, d);
        return d2 <= maxD2 && d2 >= p_.nearCullDistance * p_.nearCullDistance;
    };
    // birds: gulls over open water (zone biome 0 / any flock whose floor is water), dark
    // swallow-like birds elsewhere
    for (const auto& flock : birds_) {
        const auto& ps = flock.positions();
        const auto& vs = flock.velocities();
        Vec3 mean{0.f, 0.f, 0.f};
        for (const auto& v : vs) mean = mean + v;
        if (!vs.empty()) mean = mean * (1.f / static_cast<float>(vs.size()));
        const Vec3 c = flock.params().center;
        const bool gull = waterLevel_ > -1e8f && ground_ && ground_(c.x, c.z) < waterLevel_;
        for (std::size_t i = 0; i < ps.size(); ++i) {
            if (!visible(ps[i])) continue;
            const float s = 0.95f * p_.birdScale * (0.85f + 0.3f * static_cast<float>(hash32(static_cast<std::uint32_t>(i)) & 255u) / 255.f);
            emitBird(eb, ps[i], vs[i], mean, flock.flapPhases()[i], s, gull);
        }
    }
    for (const auto& school : fish_) {
        const auto& ps = school.positions();
        for (std::size_t i = 0; i < ps.size(); ++i) {
            if (!visible(ps[i])) continue;
            const float L = 0.38f * p_.fishScale * (0.8f + 0.4f * static_cast<float>(hash32(static_cast<std::uint32_t>(i) + 77u) & 255u) / 255.f);
            emitFish(eb, ps[i], school.velocities()[i], school.flapPhases()[i], L);
        }
    }
    for (std::size_t si = 0; si < insects_.size(); ++si) {
        const auto& sw = insects_[si];
        const auto& ps = sw.positions();
        for (std::size_t i = 0; i < ps.size(); ++i) {
            if (!visible(ps[i])) continue;
            const std::uint32_t h = hash32(static_cast<std::uint32_t>(i) * 31u + static_cast<std::uint32_t>(si) * 977u);
            const Vec3 col = kButterflyColors[h % 5u];
            const float phase = t_ * (11.f + static_cast<float>(h >> 8 & 7u)) + static_cast<float>(h & 63u);
            emitButterfly(eb, ps[i], sw.velocities()[i], phase, 0.12f * p_.insectScale, col);
        }
    }
    for (std::size_t si = 0; si < fireflies_.size(); ++si) {
        const auto& sw = fireflies_[si];
        const auto& ps = sw.positions();
        for (std::size_t i = 0; i < ps.size(); ++i) {
            if (!visible(ps[i])) continue;
            const float g = fireflyGlow(fireflySeeds_[si], static_cast<int>(i), t_);
            if (g < 0.04f) continue;
            emitSpark(eg, ps[i], 0.035f * p_.insectScale * (0.4f + 0.6f * g), Vec3{1.f, 0.92f, 0.45f} * g);
        }
    }
    // particles: billboards face the viewer, leaves/seeds tumble around their own axis
    for (const auto& sim : particles_) {
        const ParticleLook look = lookFor(sim.params().kind);
        const auto& ps = sim.positions();
        const float maxAge = sim.params().maxAge;
        const float r2 = 2.25f * sim.params().halfExtent.x * sim.params().halfExtent.x;
        for (std::size_t i = 0; i < ps.size(); ++i) {
            const Vec3 d = ps[i] - viewer;
            if (dot(d, d) > r2 || dot(d, d) < 0.25f) continue;
            const float age = sim.ages()[i];
            const float var = sim.variations()[i];
            const float fade = smooth01(age / 1.2f) * smooth01((maxAge - age) / 2.f);
            const float s = look.size * p_.particleScale * (0.7f + 0.6f * var) * fade;
            if (s < 1e-4f) continue;
            const Vec3 col = mix(look.colA, look.colB, var);
            Vec3 a, b;
            if (look.tumble) {
                const float sp = sim.spins()[i], ax = var * 6.283f;
                const Vec3 n = normalize(Vec3{dmath::sin(sp) * dmath::cos(ax), dmath::cos(sp) + 0.2f,
                                              dmath::sin(sp) * dmath::sin(ax)});
                a = safeNormalize(cross(n, Vec3{dmath::cos(ax + sp * 0.5f), 0.f, dmath::sin(ax + sp * 0.5f)}),
                                  {1.f, 0.f, 0.f});
                b = cross(n, a);
                a = a * s;
                b = b * (s * 0.55f); // leaf: elongated diamond
            } else {
                const Vec3 fwd = safeNormalize(d, {0.f, 0.f, 1.f});
                a = safeNormalize(cross(fwd, Vec3{0.f, 1.f, 0.f}), {1.f, 0.f, 0.f});
                b = cross(a, fwd);
                const float rot = sim.spins()[i];
                const Vec3 ra = a * dmath::cos(rot) + b * dmath::sin(rot);
                const Vec3 rb = b * dmath::cos(rot) - a * dmath::sin(rot);
                a = ra * (s * 0.5f);
                b = rb * (s * 0.5f);
            }
            const Vec3& q = ps[i];
            eb.quad(q + a, q + b, q - a, q - b, col);
        }
    }
}

} // namespace fuhglgraphics::procedural
