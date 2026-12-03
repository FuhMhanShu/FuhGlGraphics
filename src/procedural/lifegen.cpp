// G39b ambient life: shared 3D wind field (base + traveling gust fronts + fbm turbulence),
// boids flocks (separation/alignment/cohesion, wind-advected, sphere-bounded), curl-noise
// insect swarms (divergence-free tumbling paths), biome-driven ambient particles (leaves,
// pollen, seeds, sand, snow, spray). All pure CPU, fixed-step, deterministic per seed.

#include <fuhglgraphics/procedural/lifegen.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <fuhglgraphics/math/deterministic.hpp>

namespace dmath = fuhglgraphics::math::dmath; // P3: libm-free transcendentals

namespace fuhglgraphics::procedural {

namespace {

struct Rng {
    std::uint32_t state;
    explicit Rng(std::uint32_t seed) : state(seed ? seed : 1u) {}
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

using fuhgl::math::dot;

/// @brief Vector potential field from three offset simplex3 octaves.
fuhgl::math::Vec3 vecNoise3(const Noise& n, float x, float y, float z) {
    return {n.simplex3(x, y, z),
            n.simplex3(x + 31.4f, y + 47.2f, z + 11.8f),
            n.simplex3(x + 83.1f, y + 13.7f, z + 59.3f)};
}

} // namespace

fuhgl::math::Vec3 curlNoise3(const Noise& n, float x, float y, float z) {
    // curl = nabla x F with F = vecNoise3 (vector potential), via central differences —
    // divergence-free by construction, so advected particles never collide head-on
    const float e = 0.1f, inv = 1.f / (2.f * e);
    const fuhgl::math::Vec3 dxp = vecNoise3(n, x + e, y, z), dxm = vecNoise3(n, x - e, y, z);
    const fuhgl::math::Vec3 dyp = vecNoise3(n, x, y + e, z), dym = vecNoise3(n, x, y - e, z);
    const fuhgl::math::Vec3 dzp = vecNoise3(n, x, y, z + e), dzm = vecNoise3(n, x, y, z - e);
    return {(dyp.z - dym.z - dzp.y + dzm.y) * inv,  // dFz/dy - dFy/dz
            (dzp.x - dzm.x - dxp.z + dxm.z) * inv,  // dFx/dz - dFz/dx
            (dxp.y - dxm.y - dyp.x + dym.x) * inv}; // dFy/dx - dFx/dy
}

// --- wind field ------------------------------------------------------------------------

fuhgl::math::Vec3 WindField::sample(float x, float y, float z, float t) const {
    // traveling gust front along the base direction: sin(dot(pos,dir)/lambda*2pi - t*w)
    const float phase = (x * dir_.x + z * dir_.z) / p_.gustWavelength * 2.f * fuhgl::math::kPi -
                        t * p_.gustSpeed / p_.gustWavelength * 2.f * fuhgl::math::kPi;
    const float gust = 0.5f + 0.5f * dmath::sin(phase); // 0..1
    fuhgl::math::Vec3 w = dir_ * (p_.baseSpeed + p_.gustAmp * gust);
    // turbulence: fbm in a moving frame + slight vertical shear
    const float turb = noise_.fbm3(x * p_.turbulenceScale + t * 0.7f,
                                   y * p_.turbulenceScale,
                                   z * p_.turbulenceScale + t * 0.5f, 3, Noise::Base::Simplex);
    w.x += turb * p_.turbulenceAmp;
    w.z += noise_.fbm3(z * p_.turbulenceScale * 1.3f - t * 0.4f, y * p_.turbulenceScale,
                       x * p_.turbulenceScale, 2, Noise::Base::Simplex) * p_.turbulenceAmp;
    w.y += 0.15f * p_.turbulenceAmp * dmath::sin(t * 0.9f + x * 0.1f);
    return w;
}

// --- boids -----------------------------------------------------------------------------

BoidsSim::BoidsSim(const BoidsParams& p)
    : p_(p), noise_(p.seed * 0x9E37u + 0xB01Du), rng_(p.seed ? p.seed : 1u) {
    Rng r(rng_);
    pos_.reserve(p_.count);
    vel_.reserve(p_.count);
    phase_.reserve(p_.count);
    // start as one loose group heading the same way (a flock, not a random cloud)
    const float heading = r.range(0.f, 6.283f);
    for (int i = 0; i < p_.count; ++i) {
        const float a = r.range(0.f, 6.283f), b = r.range(-1.f, 1.f);
        const float rr = r.range(0.f, p_.radius * 0.35f);
        const float s = std::sqrt(1.f - b * b);
        fuhgl::math::Vec3 q = p_.center + fuhgl::math::Vec3{dmath::cos(a) * s * rr, b * rr * 0.3f,
                                                            dmath::sin(a) * s * rr};
        if (p_.ground) q.y = std::max(q.y, p_.ground(q.x, q.z) + p_.minAltitude);
        q.y = std::min(q.y, p_.maxY);
        pos_.push_back(q);
        const float va = heading + r.range(-0.4f, 0.4f);
        vel_.push_back({dmath::cos(va) * p_.speed, r.range(-0.1f, 0.1f) * p_.speed,
                        dmath::sin(va) * p_.speed});
        phase_.push_back(r.range(0.f, 6.283f));
    }
    rng_ = r.state;
}

void BoidsSim::step(float dt, const WindField& wind, float t) {
    const int n = static_cast<int>(pos_.size());
    if (n == 0 || dt <= 0.f) return;
    std::vector<fuhgl::math::Vec3> newPos(n), newVel(n);
    const float nd2 = p_.neighborDist * p_.neighborDist;
    const float sepDist = p_.neighborDist * 0.45f;
    for (int i = 0; i < n; ++i) {
        fuhgl::math::Vec3 sep{0.f, 0.f, 0.f}, ali{0.f, 0.f, 0.f}, coh{0.f, 0.f, 0.f};
        int neighbors = 0;
        for (int j = 0; j < n; ++j) {
            if (j == i) continue;
            const fuhgl::math::Vec3 d = pos_[j] - pos_[i];
            const float dist2 = dot(d, d);
            if (dist2 > nd2) continue;
            ++neighbors;
            const float dist = std::sqrt(std::max(dist2, 1e-4f));
            if (dist < sepDist) // separation: inverse-distance push, only at close range
                sep = sep - d * ((sepDist - dist) / (sepDist * dist));
            ali = ali + vel_[j]; // alignment: average velocity
            coh = coh + pos_[j]; // cohesion: toward the local centroid
        }
        fuhgl::math::Vec3 force{0.f, 0.f, 0.f};
        if (neighbors > 0) {
            ali = ali * (1.f / neighbors) - vel_[i];
            coh = coh * (1.f / neighbors) - pos_[i];
            force = force + sep * (p_.separationWeight * p_.speed * 2.f) + ali * p_.alignmentWeight +
                    coh * (p_.cohesionWeight * 0.25f);
        }
        // wander: a slowly drifting noise direction per boid -> organic, non-circular paths
        const float ti = t * 0.25f + static_cast<float>(i) * 7.31f;
        const fuhgl::math::Vec3 wander{noise_.simplex3(ti, 0.f, 1.7f), 0.35f * noise_.simplex3(0.f, ti, 5.3f),
                                       noise_.simplex3(3.1f, ti, 0.f)};
        force = force + wander * (p_.wanderWeight * p_.speed);
        // shared wind advects the flock (sampled where the boid is: gust fronts sweep through)
        force = force + wind.sample(pos_[i].x, pos_[i].y, pos_[i].z, t) * p_.windWeight;
        // soft bounding sphere (horizontal stronger than vertical: flocks are flat discs)
        const fuhgl::math::Vec3 fromC = pos_[i] - p_.center;
        const float dc = std::sqrt(dot(fromC, fromC));
        if (dc > p_.radius * 0.8f)
            force = force - fromC * ((dc - p_.radius * 0.8f) / std::max(dc, 1e-4f) * 2.5f);
        // altitude band: soft floor above the terrain / riverbed, soft ceiling (water surface)
        float floorY = -1e9f;
        if (p_.ground) {
            // look ahead along the velocity so the flock pulls up before a hill, not inside it
            const fuhgl::math::Vec3 ahead = pos_[i] + vel_[i] * 0.8f;
            floorY = std::max(p_.ground(pos_[i].x, pos_[i].z), p_.ground(ahead.x, ahead.z)) + p_.minAltitude;
        }
        if (pos_[i].y < floorY + 1.f) force.y += (floorY + 1.f - pos_[i].y) * 6.f;
        if (pos_[i].y > p_.maxY - 0.5f) force.y -= (pos_[i].y - (p_.maxY - 0.5f)) * 6.f;
        const float fl = std::sqrt(dot(force, force));
        if (fl > p_.maxForce) force = force * (p_.maxForce / fl);
        fuhgl::math::Vec3 v = vel_[i] + force * dt;
        // level flight: limit the climb/dive angle
        const float hv = std::sqrt(v.x * v.x + v.z * v.z);
        const float vyMax = p_.maxClimb * std::max(hv, 0.3f * p_.speed);
        v.y = std::clamp(v.y, -vyMax, vyMax);
        // cruise speed band: ease toward a slowly varying per-boid target (no hard snapping)
        const float vl = std::sqrt(dot(v, v));
        const float target = p_.speed * (0.85f + 0.3f * (0.5f + 0.5f * dmath::sin(t * 0.37f + i * 1.3f)));
        if (vl > 1e-4f) {
            const float k = std::min(1.f, dt * 2.5f);
            v = v * ((vl + (target - vl) * k) / vl);
        }
        newVel[i] = v;
        fuhgl::math::Vec3 q = pos_[i] + v * dt;
        if (p_.ground) q.y = std::max(q.y, p_.ground(q.x, q.z) + 0.15f); // never inside the terrain
        q.y = std::min(q.y, p_.maxY);
        newPos[i] = q;
        // wing beat: faster when climbing / accelerating, glide phases when diving
        const float climb = v.y / std::max(vl, 1e-3f);
        const float rate = 6.f + 10.f * std::clamp(climb * 2.f + 0.35f, 0.f, 1.f);
        phase_[i] += dt * rate;
    }
    pos_ = std::move(newPos);
    vel_ = std::move(newVel);
}

// --- insects ---------------------------------------------------------------------------

InsectSwarm::InsectSwarm(const InsectSwarmParams& p) : p_(p), noise_(p.seed ^ 0x1BEEu), rng_(p.seed ? p.seed : 1u) {
    Rng r(rng_);
    pos_.reserve(p_.count);
    vel_.assign(static_cast<std::size_t>(std::max(0, p_.count)), {0.f, 0.f, 0.f});
    for (int i = 0; i < p_.count; ++i) {
        const float a = r.range(0.f, 6.283f);
        const float rr = std::sqrt(r.nextf()) * p_.radius;
        const float x = p_.center.x + dmath::cos(a) * rr, z = p_.center.z + dmath::sin(a) * rr;
        const float g = p_.ground ? p_.ground(x, z) : p_.center.y - 1.5f;
        pos_.push_back({x, g + r.range(p_.minHover + 0.2f, std::max(p_.minHover + 0.3f, p_.maxHover * 0.8f)), z});
    }
    rng_ = r.state;
}

void InsectSwarm::step(float dt, const WindField& wind, float t) {
    if (dt <= 0.f) return;
    const float drift = t * 0.15f; // the curl field slowly evolves -> paths never repeat
    for (std::size_t i = 0; i < pos_.size(); ++i) {
        fuhgl::math::Vec3& p = pos_[i];
        // curl noise: swirling, non-colliding tumble + shared wind advection (insects near the
        // ground feel less wind: the boundary layer)
        const fuhgl::math::Vec3 c = curlNoise3(noise_, p.x * p_.noiseScale + drift, p.y * p_.noiseScale,
                                               p.z * p_.noiseScale);
        const float g = p_.ground ? p_.ground(p.x, p.z) : p_.center.y - 1.5f;
        const float hover = p.y - g;
        const float shelter = std::clamp(hover / std::max(p_.maxHover, 0.1f), 0.2f, 1.f);
        const fuhgl::math::Vec3 w = wind.sample(p.x, p.y, p.z, t);
        fuhgl::math::Vec3 v = c * p_.speed + w * (p_.windWeight * shelter);
        // home range: a pull toward the zone center that fades in from 0.5 r and grows past r
        // (smooth, no teleport) — strong enough that wind cannot pile the swarm up at the rim
        const float dx = p.x - p_.center.x, dz = p.z - p_.center.z;
        const float dc = std::sqrt(dx * dx + dz * dz);
        if (dc > p_.radius * 0.5f) {
            const float u = std::clamp((dc - p_.radius * 0.5f) / (p_.radius * 0.5f), 0.f, 1.f);
            const float pull = p_.speed * 1.5f * u * u * (3.f - 2.f * u) + std::max(0.f, dc - p_.radius) * 1.5f +
                               std::sqrt(w.x * w.x + w.z * w.z) * p_.windWeight * shelter * u;
            v.x -= dx / dc * pull;
            v.z -= dz / dc * pull;
        }
        // hover band above the ground
        if (hover < p_.minHover + 0.2f) v.y += (p_.minHover + 0.2f - hover) * 3.f;
        if (hover > p_.maxHover) v.y -= (hover - p_.maxHover) * 2.f;
        // smooth velocity (insects have inertia, the curl field is the steering)
        vel_[i] = vel_[i] + (v - vel_[i]) * std::min(1.f, dt * 6.f);
        p = p + vel_[i] * dt;
        const float g2 = p_.ground ? p_.ground(p.x, p.z) : p_.center.y - 1.5f;
        p.y = std::clamp(p.y, std::max(g2 + 0.08f, 0.2f), std::max(g2 + p_.maxHover + 0.5f, 0.2f));
    }
}

float fireflyGlow(unsigned seed, int i, float t) {
    Rng r(seed * 0x2545F491u + static_cast<std::uint32_t>(i) * 0x9E3779B9u + 1u);
    const float period = r.range(2.4f, 5.5f);
    const float phase = r.range(0.f, period);
    const float ph = std::fmod(t + phase, period);   // [0, period)
    const float pulse = 0.4f;                         // flash length
    if (ph > pulse) return 0.f;
    const float x = ph / pulse;                       // 0..1 inside the flash
    return dmath::sin(x * fuhgl::math::kPi) * dmath::sin(x * fuhgl::math::kPi); // smooth on/off
}

// --- ambient particles -----------------------------------------------------------------

AmbientKind ambientKindFor(int biome, float humidity) {
    // worldgen Biome cast: 2 Desert, 3 Grassland, 4 Forest, 5 Jungle, 6 Taiga, 7 Tundra,
    // 8 Rock, 9 Snow, 0 Ocean, 1 Shore
    switch (biome) {
        case 2: return AmbientKind::Sand;   // desert: blowing sand
        case 9: return AmbientKind::Snow;   // snow peaks: snow dust
        case 0: case 1: return humidity > 0.6f ? AmbientKind::Spray : AmbientKind::Sand; // coast
        case 4: case 5: return humidity > 0.65f ? AmbientKind::Seed : AmbientKind::Leaf; // forest/jungle
        case 6: return AmbientKind::Snow;   // taiga: drifting snow
        case 8: return AmbientKind::Sand;   // rock: wind-blown dust
        default: return humidity > 0.55f ? AmbientKind::Pollen : AmbientKind::Leaf; // grassland
    }
}

AmbientParticleSim::AmbientParticleSim(const AmbientParticleParams& p)
    : p_(p), rng_(p.seed ? p.seed : 1u) {
    const std::size_t n = static_cast<std::size_t>(std::max(0, p_.count));
    pos_.resize(n);
    vel_.assign(n, {0.f, 0.f, 0.f});
    age_.resize(n);
    phase_.resize(n);
    freq_.resize(n);
    spin_.resize(n);
    var_.resize(n);
    for (int i = 0; i < p_.count; ++i) spawn(i, true);
}

float AmbientParticleSim::floorAt(float x, float z) const {
    return p_.ground ? p_.ground(x, z) : p_.center.y;
}

void AmbientParticleSim::spawn(int i, bool initial) {
    Rng r(rng_);
    const float x = p_.center.x + r.range(-p_.halfExtent.x, p_.halfExtent.x);
    const float z = p_.center.z + r.range(-p_.halfExtent.z, p_.halfExtent.z);
    const float f = floorAt(x, z);
    float y;
    const bool falling = p_.kind == AmbientKind::Leaf || p_.kind == AmbientKind::Snow;
    const bool low = p_.kind == AmbientKind::Sand || p_.kind == AmbientKind::Spray;
    if (initial) y = f + r.range(0.05f, p_.halfExtent.y);                // fill the whole volume
    else if (falling) y = f + p_.halfExtent.y * r.range(0.7f, 1.f);      // enter from the top
    else if (low) y = f + r.range(0.02f, std::min(1.5f, p_.halfExtent.y)); // whipped up off the ground
    else y = f + r.range(0.1f, p_.halfExtent.y * 0.6f);                   // pollen/seeds lift off
    pos_[i] = {x, y, z};
    vel_[i] = {0.f, 0.f, 0.f};
    age_[i] = initial ? r.range(0.f, p_.maxAge) : 0.f;
    phase_[i] = r.range(0.f, 6.283f);
    freq_[i] = r.range(0.7f, 1.9f);
    spin_[i] = r.range(0.f, 6.283f);
    var_[i] = r.nextf();
    rng_ = r.state;
}

int AmbientParticleSim::alive() const { return static_cast<int>(pos_.size()); }

void AmbientParticleSim::step(float dt, const WindField& wind, float t) {
    if (dt <= 0.f) return;
    const int n = static_cast<int>(pos_.size());
    // per-kind vertical drift + flutter + tumble: leaves/snow sink, pollen/seeds hover and
    // rise in updrafts, sand/spray skim low over the ground
    float fall = p_.fallSpeed, flutter = p_.flutterAmp, spinRate = 1.f, windMul = 1.f;
    switch (p_.kind) {
        case AmbientKind::Leaf: fall = p_.fallSpeed; flutter = p_.flutterAmp * 1.4f; spinRate = 2.2f; break;
        case AmbientKind::Snow: fall = std::max(0.3f, p_.fallSpeed); flutter = p_.flutterAmp * 0.6f; spinRate = 0.5f; break;
        case AmbientKind::Pollen: fall = -0.04f; flutter = p_.flutterAmp * 0.5f; spinRate = 0.3f; windMul = 0.8f; break;
        case AmbientKind::Seed: fall = 0.05f; flutter = p_.flutterAmp * 0.7f; spinRate = 1.2f; windMul = 1.1f; break;
        case AmbientKind::Sand: fall = 0.25f; flutter = p_.flutterAmp * 0.3f; spinRate = 3.f; windMul = 1.4f; break;
        case AmbientKind::Spray: fall = 0.4f; flutter = p_.flutterAmp * 0.4f; spinRate = 2.f; windMul = 1.2f; break;
    }
    for (int i = 0; i < n; ++i) {
        fuhgl::math::Vec3& q = pos_[i];
        const fuhgl::math::Vec3 w = wind.sample(q.x, q.y, q.z, t);
        const float f = floorAt(q.x, q.z);
        // ground boundary layer: less wind right above the ground
        const float shelter = std::clamp((q.y - f) / 2.f, 0.25f, 1.f);
        const float ph = t * freq_[i] * 2.f + phase_[i];
        // flutter: two incommensurate sines -> pendulum-like sway (leaves), never jittery
        const fuhgl::math::Vec3 flut{dmath::sin(ph) * flutter, 0.35f * flutter * dmath::sin(ph * 1.7f + 1.3f),
                                     dmath::cos(ph * 0.83f) * flutter * 0.7f};
        // sand/spray hop: gusts lift them briefly
        float lift = 0.f;
        if (p_.kind == AmbientKind::Sand || p_.kind == AmbientKind::Spray)
            lift = std::max(0.f, std::sqrt(w.x * w.x + w.z * w.z) - 3.f) * 0.35f;
        const fuhgl::math::Vec3 target = w * (p_.windWeight * windMul * shelter) + flut +
                                         fuhgl::math::Vec3{0.f, lift - fall, 0.f};
        // inertia: particles accelerate toward the local air velocity (drag), no instant snaps
        vel_[i] = vel_[i] + (target - vel_[i]) * std::min(1.f, dt * 3.f);
        q = q + vel_[i] * dt;
        age_[i] += dt;
        spin_[i] += dt * spinRate * (0.6f + 0.8f * var_[i]) * (1.f + 0.3f * std::sqrt(dot(vel_[i], vel_[i])));
        // horizontal: toroidal wrap inside the box (box may follow the camera)
        const auto wrap = [](float v, float c, float h) {
            if (h <= 0.f || std::fabs(v - c) <= h) return v;
            const float e = 2.f * h;
            return c - h + (v - (c - h) - e * std::floor((v - (c - h)) / e));
        };
        q.x = wrap(q.x, p_.center.x, p_.halfExtent.x);
        q.z = wrap(q.z, p_.center.z, p_.halfExtent.z);
        // vertical: landed on the ground, blown out of the top, or too old -> respawn
        const float f2 = floorAt(q.x, q.z);
        const bool dead = q.y < f2 + 0.01f || q.y > f2 + p_.halfExtent.y * 1.25f || age_[i] > p_.maxAge;
        if (dead) {
            if (p_.respawn) spawn(i, false);
            else q.y = std::max(q.y, f2 + 0.01f);
        }
    }
}

} // namespace fuhglgraphics::procedural
