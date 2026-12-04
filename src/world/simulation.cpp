#include "fuhglgraphics/world/simulation.hpp"

#include "fuhglgraphics/io/binary.hpp"
#include "fuhglgraphics/procedural/worldgen.hpp"
#include "fuhglgraphics/render/fire.hpp"
#include "fuhglgraphics/scene/effects.hpp"
#include "fuhglgraphics/weather/weather.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>

#include <fuhglgraphics/math/deterministic.hpp>

namespace dmath = fuhglgraphics::math::dmath; // P3: libm-free transcendentals

namespace fuhglgraphics::world {

namespace {

constexpr int kDx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
constexpr int kDz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
constexpr float kDiag = 0.70710678f;

float clamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }

/// splitmix-style hash of (seed, step, cell, salt) -> [0, 1)
float hash01(std::uint32_t seed, std::uint64_t step, std::uint32_t cell, std::uint32_t salt) {
    std::uint64_t z = (static_cast<std::uint64_t>(seed) << 32) ^ (step * 0x9E3779B97F4A7C15ull) ^
                      (static_cast<std::uint64_t>(cell) * 0xBF58476D1CE4E5B9ull) ^ (static_cast<std::uint64_t>(salt) << 17);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    return static_cast<float>(z >> 40) * (1.f / 16777216.f);
}

/// bilinear sample of a gridW x gridH world map (terrain centred at the origin)
float sampleMap(const std::vector<float>& m, int gw, int gh, float sx, float sz, float x, float z) {
    if (m.empty() || gw < 2 || gh < 2) return 0.f;
    const float fx = clamp01(x / sx + 0.5f) * static_cast<float>(gw - 1);
    const float fz = clamp01(z / sz + 0.5f) * static_cast<float>(gh - 1);
    const int x0 = static_cast<int>(fx), z0 = static_cast<int>(fz);
    const int x1 = std::min(gw - 1, x0 + 1), z1 = std::min(gh - 1, z0 + 1);
    const float tx = fx - static_cast<float>(x0), tz = fz - static_cast<float>(z0);
    auto at = [&](int a, int b) { return m[static_cast<std::size_t>(a) + static_cast<std::size_t>(gw) * b]; };
    return (at(x0, z0) * (1.f - tx) + at(x1, z0) * tx) * (1.f - tz) + (at(x0, z1) * (1.f - tx) + at(x1, z1) * tx) * tz;
}

/// vegetation carrying capacity per Whittaker biome
float biomeCapacity(int biome) {
    using B = procedural::Biome;
    switch (static_cast<B>(biome)) {
        case B::Ocean: return 0.f;
        case B::Shore: return 0.15f;
        case B::Desert: return 0.12f;
        case B::Grassland: return 0.5f;
        case B::Forest: return 0.9f;
        case B::Jungle: return 1.f;
        case B::Taiga: return 0.75f;
        case B::Tundra: return 0.25f;
        case B::Rock: return 0.05f;
        case B::Snow: return 0.f;
    }
    return 0.4f;
}

} // namespace

SimInputs SimInputs::fromWeather(const weather::WeatherSystem& w) {
    SimInputs in;
    const weather::WeatherParams& p = w.params();
    in.rain = clamp01(p.rainIntensity);
    in.windSpeed = std::max(0.f, p.windSpeed);
    in.windDirection = p.windDirection;
    // sunIntensity() is 3 at a clear noon; night/clouds -> 0
    in.sun = clamp01(w.sunIntensity() / 3.f);
    in.airTemperature = clamp01(0.5f + 0.15f * (in.sun - 0.5f) - 0.1f * w.nightFactor());
    in.lightningFlash = w.lightningFlash();
    return in;
}

bool WorldSimulation::init(const procedural::GeneratedWorld& world, const SimParams& params) {
    if (world.heightmap.empty() || world.gridW < 2 || world.gridH < 2 || world.sizeX <= 0.f || world.sizeZ <= 0.f)
        return false;
    p_ = params;
    const int res = std::max(4, p_.resolution);
    cell_ = std::max(world.sizeX, world.sizeZ) / static_cast<float>(res);
    w_ = std::max(1, static_cast<int>(std::ceil(world.sizeX / cell_ - 1e-3f)));
    h_ = std::max(1, static_cast<int>(std::ceil(world.sizeZ / cell_ - 1e-3f)));
    originX_ = -0.5f * static_cast<float>(w_) * cell_;
    originZ_ = -0.5f * static_cast<float>(h_) * cell_;
    const std::size_t n = static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_);
    height_.assign(n, 0.f);
    temp_.assign(n, 0.5f);
    capacity_.assign(n, 0.4f);
    channel_.assign(n, 0.f);
    water_.assign(n, 0);
    moist_.assign(n, 0.3f);
    veg_.assign(n, 0.3f);
    std::vector<float> pond(world.pondMask.begin(), world.pondMask.end());
    std::vector<float> biome(world.biome.begin(), world.biome.end());
    const int gw = world.gridW, gh = world.gridH;
    for (int z = 0; z < h_; ++z)
        for (int x = 0; x < w_; ++x) {
            const std::size_t i = static_cast<std::size_t>(x) + static_cast<std::size_t>(w_) * z;
            const float wx = originX_ + (static_cast<float>(x) + 0.5f) * cell_;
            const float wz = originZ_ + (static_cast<float>(z) + 0.5f) * cell_;
            height_[i] = world.heightAt(wx, wz);
            if (!world.temperature.empty()) temp_[i] = clamp01(sampleMap(world.temperature, gw, gh, world.sizeX, world.sizeZ, wx, wz));
            const float hum = world.humidity.empty() ? 0.5f
                                                     : clamp01(sampleMap(world.humidity, gw, gh, world.sizeX, world.sizeZ, wx, wz));
            channel_[i] = clamp01(sampleMap(world.flowmap, gw, gh, world.sizeX, world.sizeZ, wx, wz));
            if (!biome.empty()) {
                // nearest-cell biome (categorical)
                const int bx = std::clamp(static_cast<int>(std::lround((wx / world.sizeX + 0.5f) * (gw - 1))), 0, gw - 1);
                const int bz = std::clamp(static_cast<int>(std::lround((wz / world.sizeZ + 0.5f) * (gh - 1))), 0, gh - 1);
                capacity_[i] = biomeCapacity(world.biome[static_cast<std::size_t>(bx) + static_cast<std::size_t>(gw) * bz]);
            }
            const bool lake = world.waterLevelWorld > 0.f && height_[i] < world.waterLevelWorld;
            const bool pondCell = !pond.empty() && sampleMap(pond, gw, gh, world.sizeX, world.sizeZ, wx, wz) >= 0.5f;
            water_[i] = (lake || pondCell) ? 1 : 0;
            moist_[i] = std::max(0.7f * hum, p_.channelMoisture * channel_[i]);
            veg_[i] = capacity_[i] * (0.6f + 0.4f * hum);
        }
    surf_.assign(n, 0.f);
    fire_.assign(n, 0.f);
    char_.assign(n, 0.f);
    finishInit();
    return true;
}

void WorldSimulation::initUniform(int w, int h, float cellSize, float moisture, float vegetation, float temperature,
                                  const SimParams& params) {
    p_ = params;
    w_ = std::max(1, w);
    h_ = std::max(1, h);
    cell_ = cellSize > 0.f ? cellSize : 1.f;
    originX_ = -0.5f * static_cast<float>(w_) * cell_;
    originZ_ = -0.5f * static_cast<float>(h_) * cell_;
    const std::size_t n = static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_);
    height_.assign(n, 0.f);
    temp_.assign(n, clamp01(temperature));
    capacity_.assign(n, 1.f);
    channel_.assign(n, 0.f);
    water_.assign(n, 0);
    moist_.assign(n, clamp01(moisture));
    veg_.assign(n, clamp01(vegetation));
    surf_.assign(n, 0.f);
    fire_.assign(n, 0.f);
    char_.assign(n, 0.f);
    finishInit();
}

void WorldSimulation::finishInit() {
    const std::size_t n = moist_.size();
    accum_ = 0.f;
    prevFlash_ = 0.f;
    steps_ = 0;
    strikes_ = ignitions_ = 0;
    for (std::size_t i = 0; i < n; ++i)
        if (water_[i]) {
            moist_[i] = surf_[i] = 1.f;
            veg_[i] = 0.f;
        }
    // D8 steepest descent + inverse (CSR) for the pull-style runoff
    downhill_.assign(n, -1);
    for (int z = 0; z < h_; ++z)
        for (int x = 0; x < w_; ++x) {
            const int i = x + w_ * z;
            float best = 0.f;
            for (int k = 0; k < 8; ++k) {
                const int nx = x + kDx[k], nz = z + kDz[k];
                if (nx < 0 || nz < 0 || nx >= w_ || nz >= h_) continue;
                const int j = nx + w_ * nz;
                const float drop = (height_[static_cast<std::size_t>(i)] - height_[static_cast<std::size_t>(j)]) *
                                   (k < 4 ? 1.f : kDiag);
                if (drop > best) { best = drop; downhill_[static_cast<std::size_t>(i)] = j; }
            }
        }
    inflowStart_.assign(n + 1, 0);
    for (std::size_t i = 0; i < n; ++i)
        if (downhill_[i] >= 0) ++inflowStart_[static_cast<std::size_t>(downhill_[i]) + 1];
    for (std::size_t i = 0; i < n; ++i) inflowStart_[i + 1] += inflowStart_[i];
    inflow_.assign(static_cast<std::size_t>(inflowStart_[n]), 0);
    std::vector<int> fill(inflowStart_.begin(), inflowStart_.end() - 1);
    for (std::size_t i = 0; i < n; ++i) // ascending i -> deterministic order
        if (downhill_[i] >= 0) inflow_[static_cast<std::size_t>(fill[static_cast<std::size_t>(downhill_[i])]++)] = static_cast<int>(i);
    veg0_ = veg_;
    moistN_ = moist_;
    surfN_ = surf_;
    vegN_ = veg_;
    fireN_ = fire_;
    charN_ = char_;
}

int WorldSimulation::cellAt(float x, float z) const {
    if (w_ <= 0 || h_ <= 0) return -1;
    const int cx = std::clamp(static_cast<int>(std::floor((x - originX_) / cell_)), 0, w_ - 1);
    const int cz = std::clamp(static_cast<int>(std::floor((z - originZ_) / cell_)), 0, h_ - 1);
    return cx + w_ * cz;
}

float WorldSimulation::sample(const std::vector<float>& f, float x, float z) const {
    if (f.empty()) return 0.f;
    const float fx = std::clamp((x - originX_) / cell_ - 0.5f, 0.f, static_cast<float>(w_ - 1));
    const float fz = std::clamp((z - originZ_) / cell_ - 0.5f, 0.f, static_cast<float>(h_ - 1));
    const int x0 = static_cast<int>(fx), z0 = static_cast<int>(fz);
    const int x1 = std::min(w_ - 1, x0 + 1), z1 = std::min(h_ - 1, z0 + 1);
    const float tx = fx - static_cast<float>(x0), tz = fz - static_cast<float>(z0);
    auto at = [&](int a, int b) { return f[static_cast<std::size_t>(a) + static_cast<std::size_t>(w_) * b]; };
    return (at(x0, z0) * (1.f - tx) + at(x1, z0) * tx) * (1.f - tz) + (at(x0, z1) * (1.f - tx) + at(x1, z1) * tx) * tz;
}

float WorldSimulation::moistureAt(float x, float z) const { return sample(moist_, x, z); }
float WorldSimulation::surfaceWetAt(float x, float z) const { return sample(surf_, x, z); }
float WorldSimulation::vegetationAt(float x, float z) const { return sample(veg_, x, z); }
float WorldSimulation::fireAt(float x, float z) const { return sample(fire_, x, z); }
float WorldSimulation::charAt(float x, float z) const { return sample(char_, x, z); }
bool WorldSimulation::isWater(float x, float z) const {
    const int i = cellAt(x, z);
    return i >= 0 && water_[static_cast<std::size_t>(i)] != 0;
}

bool WorldSimulation::ignite(float x, float z) {
    const int i = cellAt(x, z);
    if (i < 0) return false;
    const std::size_t c = static_cast<std::size_t>(i);
    if (water_[c] || veg_[c] < p_.minFuel || moist_[c] >= p_.ignitionMoisture || surf_[c] >= 0.5f) return false;
    if (fire_[c] <= 0.f) ++ignitions_;
    fire_[c] = std::max(fire_[c], 0.5f);
    return true;
}

void WorldSimulation::setWater(float x, float z, bool water) {
    const int i = cellAt(x, z);
    if (i < 0) return;
    const std::size_t c = static_cast<std::size_t>(i);
    water_[c] = water ? 1 : 0;
    if (water) {
        moist_[c] = surf_[c] = 1.f;
        veg_[c] = fire_[c] = 0.f;
    }
}

void WorldSimulation::step(const SimInputs& in, float dt) {
    if (w_ <= 0 || h_ <= 0) return;
    if (paused_) return; // 13d: MCP/editor control (state untouched)
    // lightning: one strike per rising edge of the flash envelope, at a seeded cell
    if (in.lightningFlash > 0.5f && prevFlash_ <= 0.5f) {
        ++strikes_;
        const std::size_t n = moist_.size();
        const std::size_t c = static_cast<std::size_t>(hash01(p_.seed, static_cast<std::uint64_t>(strikes_), 0x5717u, 1u) *
                                                       static_cast<float>(n)) % n;
        const int cx = static_cast<int>(c) % w_, cz = static_cast<int>(c) / w_;
        ignite(originX_ + (static_cast<float>(cx) + 0.5f) * cell_, originZ_ + (static_cast<float>(cz) + 0.5f) * cell_);
    }
    prevFlash_ = in.lightningFlash;
    accum_ += std::max(0.f, dt);
    const float fdt = std::max(1e-3f, p_.fixedDt);
    while (accum_ >= fdt) {
        accum_ -= fdt;
        substep(in);
    }
}

void WorldSimulation::substep(const SimInputs& in) {
    const float dt = std::max(1e-3f, p_.fixedDt);
    const float rain = clamp01(in.rain), sun = clamp01(in.sun);
    const float wx = dmath::sin(in.windDirection), wz = dmath::cos(in.windDirection);
    const float windSpeed = std::max(0.f, in.windSpeed);
    const float runK = std::min(1.f, p_.runoffRate * dt);
    auto excess = [&](int j) {
        const std::size_t c = static_cast<std::size_t>(j);
        return (water_[c] || downhill_[c] < 0) ? 0.f : std::max(0.f, moist_[c] - p_.fieldCapacity) * runK;
    };
    const std::uint64_t step = steps_;
    int newIgnitions = 0;
    for (int z = 0; z < h_; ++z)
        for (int x = 0; x < w_; ++x) {
            const int ii = x + w_ * z;
            const std::size_t i = static_cast<std::size_t>(ii);
            if (water_[i]) {
                moistN_[i] = surfN_[i] = 1.f;
                vegN_[i] = fireN_[i] = 0.f;
                charN_[i] = char_[i];
                continue;
            }
            float m = moist_[i], sw = surf_[i], v = veg_[i], f = fire_[i], c = char_[i];
            const float heat = clamp01(temp_[i] + (in.airTemperature - 0.5f));
            const float dry = sun * (0.4f + 0.6f * heat) * (1.f + 0.05f * windSpeed);
            // radiant heat of burning neighbours + fire spread (pull)
            float nbFire = 0.f, noIgnite = 1.f;
            const float fuel = (v >= p_.minFuel && m < p_.ignitionMoisture && sw < 0.5f)
                                   ? v * (1.f - m / p_.ignitionMoisture)
                                   : 0.f;
            for (int k = 0; k < 8; ++k) {
                const int nx = x + kDx[k], nz = z + kDz[k];
                if (nx < 0 || nz < 0 || nx >= w_ || nz >= h_) continue;
                const float fj = fire_[static_cast<std::size_t>(nx) + static_cast<std::size_t>(w_) * nz];
                if (fj <= 0.f) continue;
                const float wgt = k < 4 ? 1.f : kDiag;
                nbFire += fj * wgt;
                if (f <= 0.f && fuel > 0.f) {
                    // direction from the burning neighbour to this cell vs the wind
                    const float along = (-static_cast<float>(kDx[k]) * wx - static_cast<float>(kDz[k]) * wz) * wgt;
                    const float windF = dmath::exp(p_.windSpread * windSpeed * along);
                    const float p = std::min(1.f, p_.spreadRate * dt * fj * wgt * windF * fuel);
                    noIgnite *= 1.f - p;
                }
            }
            // --- water ---
            const float shade = 1.f - p_.canopyShade * v;
            float inflow = 0.f;
            for (int k = inflowStart_[i]; k < inflowStart_[i + 1]; ++k) inflow += excess(inflow_[static_cast<std::size_t>(k)]);
            m += p_.rainSoak * rain * (1.f - m) * dt;
            m -= p_.evaporation * dry * shade * dt;
            m -= p_.heatDrying * (nbFire + 2.f * f) * dt;
            m += inflow - excess(ii);
            m = std::max(clamp01(m), p_.channelMoisture * channel_[i]);
            const float target = std::min(1.f, 2.f * rain);
            if (target > sw) sw += (target - sw) * std::min(1.f, p_.surfaceWetRate * dt);
            else sw -= sw * std::min(1.f, p_.surfaceDryRate * (0.25f + dry + 4.f * f) * (1.f - 0.7f * channel_[i]) * dt);
            sw = clamp01(sw);
            // --- vegetation ---
            const float suit = clamp01(1.f - std::fabs(heat - 0.55f) * 1.5f);
            const float wf = clamp01((m - p_.wiltMoisture) / (0.5f - p_.wiltMoisture));
            const float cap = capacity_[i];
            v += p_.growthRate * suit * wf * (v + 0.05f) * (cap - v) * dt;
            if (m < p_.wiltMoisture) v -= p_.wiltRate * (1.f - m / p_.wiltMoisture) * v * dt;
            c -= c * 0.0002f * wf * dt; // scars fade as the ground regrows
            // --- fire ---
            if (f > 0.f) {
                const float burnt = std::min(v, p_.burnRate * f * dt);
                v -= burnt;
                c = std::min(1.f, c + 2.f * burnt);
                const bool out = v < p_.minFuel || m >= p_.ignitionMoisture || sw >= 0.5f;
                if (out) f -= f * std::min(1.f, (0.5f + 2.f * rain) * dt);
                else f += (clamp01(v / 0.3f) - f) * std::min(1.f, 0.5f * dt);
                if (f < 0.02f) f = 0.f;
            } else if (fuel > 0.f && noIgnite < 1.f &&
                       hash01(p_.seed, step, static_cast<std::uint32_t>(ii), 7u) < 1.f - noIgnite) {
                f = 0.3f;
                ++newIgnitions;
            }
            moistN_[i] = m;
            surfN_[i] = sw;
            vegN_[i] = clamp01(v);
            fireN_[i] = clamp01(f);
            charN_[i] = clamp01(c);
        }
    moist_.swap(moistN_);
    surf_.swap(surfN_);
    veg_.swap(vegN_);
    fire_.swap(fireN_);
    char_.swap(charN_);
    ignitions_ += newIgnitions;
    ++steps_;
}

std::vector<render::FireSource> WorldSimulation::fireSources(int maxCount, int block) const {
    std::vector<render::FireSource> out;
    if (maxCount <= 0 || w_ <= 0) return out;
    block = std::max(1, block);
    struct Acc { float sum = 0.f, x = 0.f, z = 0.f, y = 0.f; int n = 0; int id = 0; };
    std::vector<Acc> acc;
    for (int bz = 0; bz < h_; bz += block)
        for (int bx = 0; bx < w_; bx += block) {
            Acc a;
            a.id = bx / block + (w_ / block + 1) * (bz / block);
            for (int z = bz; z < std::min(h_, bz + block); ++z)
                for (int x = bx; x < std::min(w_, bx + block); ++x) {
                    const std::size_t i = static_cast<std::size_t>(x) + static_cast<std::size_t>(w_) * z;
                    const float f = fire_[i];
                    if (f <= 0.f) continue;
                    a.sum += f;
                    a.x += f * (originX_ + (static_cast<float>(x) + 0.5f) * cell_);
                    a.z += f * (originZ_ + (static_cast<float>(z) + 0.5f) * cell_);
                    a.y += f * height_[i];
                    ++a.n;
                }
            if (a.n > 0) acc.push_back(a);
        }
    std::stable_sort(acc.begin(), acc.end(), [](const Acc& a, const Acc& b) { return a.sum > b.sum; });
    for (const Acc& a : acc) {
        if (static_cast<int>(out.size()) >= maxCount) break;
        const float mean = a.sum / static_cast<float>(a.n);
        render::FireSource fs;
        fs.position = {a.x / a.sum, a.y / a.sum, a.z / a.sum};
        fs.radius = 0.5f * cell_ * std::sqrt(static_cast<float>(a.n));
        fs.height = 1.f + 2.f * mean;
        fs.temperature = 1200.f + 400.f * mean;
        fs.intensity = mean;
        fs.plumeHeight = 3.f * fs.height;
        fs.seed = static_cast<unsigned>(a.id) + 1u;
        out.push_back(fs);
    }
    return out;
}

float WorldSimulation::vegetationHealth(float x, float z) const {
    if (w_ <= 0) return 1.f;
    const float v0 = sample(veg0_, x, z);
    if (v0 < 0.02f) return 1.f;
    return clamp01(sample(veg_, x, z) / v0);
}

bool WorldSimulation::survives(float x, float z, std::uint32_t id) const {
    const float h = vegetationHealth(x, z);
    const float keep = clamp01((h - 0.15f) / 0.6f);
    return hash01(p_.seed, 0xC0FFEEull, id, 3u) < keep || keep >= 1.f;
}

fuhgl::math::Vec3 WorldSimulation::surfaceTint(const fuhgl::math::Vec3& albedo, float x, float z) const {
    if (w_ <= 0) return albedo;
    fuhgl::math::Vec3 c = albedo;
    // drought: green ground fades to straw
    const float greenness = clamp01((albedo.y - std::max(albedo.x, albedo.z)) * 6.f);
    const float dryness = clamp01((0.25f - moistureAt(x, z)) / 0.2f) * greenness;
    if (dryness > 0.f) {
        const float l = 0.3f * albedo.x + 0.59f * albedo.y + 0.11f * albedo.z;
        const fuhgl::math::Vec3 straw = fuhgl::math::Vec3{1.25f, 1.0f, 0.5f} * l;
        c = c * (1.f - 0.75f * dryness) + straw * (0.75f * dryness);
    }
    // burn scar: ash / charcoal
    const float ch = clamp01(charAt(x, z));
    if (ch > 0.f) {
        const fuhgl::math::Vec3 ash{0.045f, 0.040f, 0.036f};
        const float k = 0.9f * ch;
        c = c * (1.f - k) + ash * k;
    }
    return c;
}

void WorldSimulation::applyTo(scene::EffectParams& params, const fuhgl::math::Vec3& cameraPos) const {
    if (w_ <= 0) return;
    params.wetnessAmount = clamp01(surfaceWetAt(cameraPos.x, cameraPos.z));
}

SimStats WorldSimulation::stats() const {
    SimStats s;
    s.steps = steps_;
    s.cells = static_cast<int>(moist_.size());
    s.strikes = strikes_;
    s.ignitions = ignitions_;
    double m = 0.0, sw = 0.0, v = 0.0;
    int land = 0;
    for (std::size_t i = 0; i < moist_.size(); ++i) {
        if (water_[i]) { ++s.waterCells; continue; }
        ++land;
        m += moist_[i];
        sw += surf_[i];
        v += veg_[i];
        if (fire_[i] > 0.f) ++s.burningCells;
        if (char_[i] > 0.5f) ++s.burntCells;
    }
    if (land > 0) {
        s.meanMoisture = static_cast<float>(m / land);
        s.meanSurfaceWet = static_cast<float>(sw / land);
        s.meanVegetation = static_cast<float>(v / land);
    }
    return s;
}

std::uint64_t WorldSimulation::hash() const {
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&](std::uint64_t v) {
        for (int b = 0; b < 8; ++b) {
            h ^= (v >> (8 * b)) & 0xffu;
            h *= 1099511628211ull;
        }
    };
    mix(steps_);
    mix(static_cast<std::uint64_t>(w_));
    mix(static_cast<std::uint64_t>(h_));
    for (const std::vector<float>* f : {&moist_, &surf_, &veg_, &fire_, &char_})
        for (float v : *f) mix(static_cast<std::uint64_t>(static_cast<std::int64_t>(std::lround(v * 1e4f))));
    for (unsigned char wv : water_) mix(wv);
    return h;
}

// --- 12c serialization -------------------------------------------------------------------

void WorldSimulation::serialize(std::vector<unsigned char>& out) const {
    io::BlobWriter w(&out);
    w.write(std::uint32_t{0x4D495346u}); // "FGSIM"
    w.write(std::uint32_t{1});           // format version
    // params (fixed field order — never dump the struct memory: padding/compiler layout)
    w.write(p_.resolution);
    w.write(p_.fixedDt);
    w.write(p_.seed);
    w.write(p_.rainSoak);
    w.write(p_.surfaceWetRate);
    w.write(p_.surfaceDryRate);
    w.write(p_.evaporation);
    w.write(p_.fieldCapacity);
    w.write(p_.runoffRate);
    w.write(p_.channelMoisture);
    w.write(p_.canopyShade);
    w.write(p_.growthRate);
    w.write(p_.wiltMoisture);
    w.write(p_.wiltRate);
    w.write(p_.ignitionMoisture);
    w.write(p_.spreadRate);
    w.write(p_.windSpread);
    w.write(p_.burnRate);
    w.write(p_.heatDrying);
    w.write(p_.minFuel);
    // grid geometry + bookkeeping
    w.write(w_);
    w.write(h_);
    w.write(cell_);
    w.write(originX_);
    w.write(originZ_);
    w.write(accum_);
    w.write(prevFlash_);
    w.write(steps_);
    w.write(strikes_);
    w.write(ignitions_);
    // static fields (re-derivable from the world, stored anyway: load must not need the world)
    w.writeF32Array(height_);
    w.writeF32Array(temp_);
    w.writeF32Array(capacity_);
    w.writeF32Array(channel_);
    w.writeF32Array(veg0_);
    w.writeU8Array(water_);
    w.writeI32Array(downhill_);
    w.writeI32Array(inflowStart_);
    w.writeI32Array(inflow_);
    // dynamic state
    w.writeF32Array(moist_);
    w.writeF32Array(surf_);
    w.writeF32Array(veg_);
    w.writeF32Array(fire_);
    w.writeF32Array(char_);
    // trailing integrity checksum over every byte written so far
    w.write(io::fnv1a(w.bytes().data(), w.bytes().size()));
}

bool WorldSimulation::deserialize(const std::vector<unsigned char>& bytes, std::string* err) {
    io::BlobReader r(bytes);
    if (r.read<std::uint32_t>() != 0x4D495346u || r.read<std::uint32_t>() != 1u) {
        if (err) *err = "bad simulation-state magic/version";
        return false;
    }
    WorldSimulation restored; // scratch: on error the current state is kept
    SimParams& p = restored.p_;
    p.resolution = r.read<int>();
    p.fixedDt = r.read<float>();
    p.seed = r.read<std::uint32_t>();
    p.rainSoak = r.read<float>();
    p.surfaceWetRate = r.read<float>();
    p.surfaceDryRate = r.read<float>();
    p.evaporation = r.read<float>();
    p.fieldCapacity = r.read<float>();
    p.runoffRate = r.read<float>();
    p.channelMoisture = r.read<float>();
    p.canopyShade = r.read<float>();
    p.growthRate = r.read<float>();
    p.wiltMoisture = r.read<float>();
    p.wiltRate = r.read<float>();
    p.ignitionMoisture = r.read<float>();
    p.spreadRate = r.read<float>();
    p.windSpread = r.read<float>();
    p.burnRate = r.read<float>();
    p.heatDrying = r.read<float>();
    p.minFuel = r.read<float>();
    restored.w_ = r.read<int>();
    restored.h_ = r.read<int>();
    restored.cell_ = r.read<float>();
    restored.originX_ = r.read<float>();
    restored.originZ_ = r.read<float>();
    restored.accum_ = r.read<float>();
    restored.prevFlash_ = r.read<float>();
    restored.steps_ = r.read<std::uint64_t>();
    restored.strikes_ = r.read<int>();
    restored.ignitions_ = r.read<int>();
    r.readArray(restored.height_);
    r.readArray(restored.temp_);
    r.readArray(restored.capacity_);
    r.readArray(restored.channel_);
    r.readArray(restored.veg0_);
    r.readArray(restored.water_);
    r.readArray(restored.downhill_);
    r.readArray(restored.inflowStart_);
    r.readArray(restored.inflow_);
    r.readArray(restored.moist_);
    r.readArray(restored.surf_);
    r.readArray(restored.veg_);
    r.readArray(restored.fire_);
    r.readArray(restored.char_);
    const std::size_t payloadEnd = r.pos(); // everything before the trailing checksum
    const std::uint64_t storedChecksum = r.read<std::uint64_t>();
    if (!r.ok() || r.remaining() != 0 ||
        storedChecksum != io::fnv1a(bytes.data(), payloadEnd)) {
        if (err) *err = "truncated/corrupt simulation state (checksum mismatch)";
        return false;
    }
    const std::size_t n = restored.moist_.size();
    if (restored.height_.size() != n || restored.water_.size() != n || restored.w_ <= 0) {
        if (err) *err = "inconsistent field sizes";
        return false;
    }
    // fresh back buffers: substep() writes every cell before reading them
    restored.moistN_ = restored.moist_;
    restored.surfN_ = restored.surf_;
    restored.vegN_ = restored.veg_;
    restored.fireN_ = restored.fire_;
    restored.charN_ = restored.char_;
    *this = std::move(restored);
    return true;
}

// --- 12c world-state file (sim + weather in one reproducible container) -------------------

bool saveWorldState(const std::string& path, const WorldSimulation& sim,
                    const weather::WeatherSystem& weather, std::string* err) {
    std::vector<unsigned char> simBlob, weatherBlob;
    sim.serialize(simBlob);
    weather.serialize(weatherBlob);
    io::BlobWriter w;
    w.write(std::uint32_t{0x53574746u}); // "FGWS"
    w.write(std::uint32_t{1});           // container version
    w.writeBlob(simBlob);
    w.writeBlob(weatherBlob);
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        if (err) *err = "cannot write " + path;
        return false;
    }
    out.write(reinterpret_cast<const char*>(w.bytes().data()),
              static_cast<std::streamsize>(w.bytes().size()));
    return out.good();
}

bool loadWorldState(const std::string& path, WorldSimulation& sim,
                    weather::WeatherSystem& weather, std::string* err) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (err) *err = "cannot read " + path;
        return false;
    }
    const std::vector<unsigned char> fileBytes((std::istreambuf_iterator<char>(in)),
                                               std::istreambuf_iterator<char>());
    io::BlobReader r(fileBytes);
    if (r.read<std::uint32_t>() != 0x53574746u || r.read<std::uint32_t>() != 1u) {
        if (err) *err = "bad world-state magic/version";
        return false;
    }
    std::vector<unsigned char> simBlob, weatherBlob;
    r.readBlob(simBlob);
    r.readBlob(weatherBlob);
    if (!r.ok()) {
        if (err) *err = "truncated world-state file";
        return false;
    }
    WorldSimulation restoredSim;
    weather::WeatherSystem restoredWeather(weather.seed());
    if (!restoredSim.deserialize(simBlob, err)) return false;
    if (!restoredWeather.deserialize(weatherBlob, err)) return false;
    sim = std::move(restoredSim);
    weather = std::move(restoredWeather);
    return true;
}

} // namespace fuhglgraphics::world
