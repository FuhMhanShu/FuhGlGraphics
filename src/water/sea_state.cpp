#include "fuhglgraphics/water/sea_state.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fuhglgraphics::water {

namespace {

constexpr float kPi = fuhgl::math::kPi;

// small deterministic RNG (splitmix-like), independent of std:: distributions so the
// generated sea is identical on every platform
struct Rng {
    std::uint32_t s;
    explicit Rng(unsigned seed) : s(seed * 2654435761u + 0x9e3779b9u) {}
    float next() {
        s += 0x6D2B79F5u;
        std::uint32_t t = s;
        t = (t ^ (t >> 15)) * (t | 1u);
        t ^= t + (t ^ (t >> 7)) * (t | 61u);
        return static_cast<float>((t ^ (t >> 14)) & 0xFFFFFFu) / 16777216.f;
    }
};

fuhgl::math::Vec2 safeDir(const fuhgl::math::Vec2& d) {
    const float l = std::sqrt(d.x * d.x + d.y * d.y);
    return l > 1e-6f ? fuhgl::math::Vec2{d.x / l, d.y / l} : fuhgl::math::Vec2{1.f, 0.f};
}

// draws an angle offset from the cos^2s(theta/2) spreading function (rejection sampling)
float sampleSpread(Rng& rng, float s) {
    s = std::max(s, 0.5f);
    for (int i = 0; i < 64; ++i) {
        const float th = (rng.next() * 2.f - 1.f) * kPi;
        const float p = std::pow(std::cos(th * 0.5f), 2.f * s);
        if (rng.next() <= p) return th;
    }
    return 0.f;
}

} // namespace

float beaufortToWindSpeed(float beaufort) {
    const float b = std::clamp(beaufort, 0.f, 17.f);
    return 0.836f * std::pow(b, 1.5f);
}

float windSpeedToBeaufort(float windSpeed) {
    return std::pow(std::max(windSpeed, 0.f) / 0.836f, 2.f / 3.f);
}

float dispersionWavenumber(float omega, float depth) {
    const float kDeep = omega * omega / kGravity;
    if (depth <= 0.f || omega <= 0.f) return kDeep;
    // Newton on f(k) = g k tanh(k h) - w^2, start from the larger of deep/shallow guesses
    float k = std::max(kDeep, omega / std::sqrt(kGravity * depth));
    for (int i = 0; i < 20; ++i) {
        const float th = std::tanh(k * depth);
        const float f = kGravity * k * th - omega * omega;
        const float df = kGravity * (th + k * depth * (1.f - th * th));
        const float dk = f / std::max(df, 1e-9f);
        k -= dk;
        if (k <= 0.f) k = kDeep * 0.5f;
        if (std::fabs(dk) < 1e-7f * k) break;
    }
    return k;
}

float jonswap(float omega, float peakOmega, float alpha, float gamma) {
    if (omega <= 0.f || peakOmega <= 0.f) return 0.f;
    const float sigma = omega <= peakOmega ? 0.07f : 0.09f;
    const float x = (omega - peakOmega) / (sigma * peakOmega);
    const float r = std::exp(-0.5f * x * x);
    const float ratio = peakOmega / omega;
    const float pm = alpha * kGravity * kGravity / std::pow(omega, 5.f) *
                     std::exp(-1.25f * ratio * ratio * ratio * ratio);
    return pm * std::pow(std::max(gamma, 1.f), r);
}

float whitecapCoverage(float windSpeed) {
    if (windSpeed <= 3.f) return 0.f; // no breaking below ~Beaufort 2
    return std::clamp(3.84e-6f * std::pow(windSpeed, 3.41f), 0.f, 1.f);
}

int douglasSeaState(float hs) {
    if (hs <= 0.f) return 0;
    if (hs < 0.1f) return 1;
    if (hs < 0.5f) return 2;
    if (hs < 1.25f) return 3;
    if (hs < 2.5f) return 4;
    if (hs < 4.f) return 5;
    if (hs < 6.f) return 6;
    if (hs < 9.f) return 7;
    if (hs < 14.f) return 8;
    return 9;
}

const char* douglasName(int code) {
    static const char* kNames[10] = {"calm (glassy)", "calm (rippled)", "smooth", "slight", "moderate",
                                     "rough", "very rough", "high", "very high", "phenomenal"};
    return kNames[std::clamp(code, 0, 9)];
}

SeaStateStats seaStateStats(const SeaState& s) {
    SeaStateStats st;
    const float u = std::max(s.windSpeed, 0.f);
    if (u < 0.05f) {
        st.douglas = douglasSeaState(s.swellHeight);
        st.significantHeight = s.swellHeight;
        st.peakPeriod = s.swellHeight > 0.f ? s.swellPeriod : 0.f;
        if (st.peakPeriod > 0.f) {
            st.peakOmega = 2.f * kPi / st.peakPeriod;
            st.peakWavelength = 2.f * kPi / dispersionWavenumber(st.peakOmega, s.depth);
        }
        return st;
    }
    // CEM fetch-limited growth, capped at the fully developed sea (X = 2.2e4)
    const float fetch = std::max(s.fetchKm, 0.01f) * 1000.f;
    float x = kGravity * fetch / (u * u);
    st.fullyDeveloped = x >= 2.2e4f;
    x = std::min(x, 2.2e4f);
    float hs = 0.0016f * std::sqrt(x) * u * u / kGravity;
    const float tp = 0.286f * std::cbrt(x) * u / kGravity;
    // depth limit: waves break when H exceeds ~0.78 h (shallow water)
    if (s.depth > 0.f) hs = std::min(hs, 0.6f * s.depth);
    st.significantHeight = std::sqrt(hs * hs + s.swellHeight * s.swellHeight);
    st.peakPeriod = tp;
    st.peakOmega = 2.f * kPi / std::max(tp, 1e-3f);
    st.peakWavelength = 2.f * kPi / dispersionWavenumber(st.peakOmega, s.depth);
    st.whitecapCoverage = whitecapCoverage(u);
    st.douglas = douglasSeaState(st.significantHeight);
    return st;
}

std::vector<GerstnerWave> generateSeaWaves(const SeaState& s, int count) {
    std::vector<GerstnerWave> out;
    count = std::clamp(count, 1, WaterSurface::kMaxWaves);
    const SeaStateStats st = seaStateStats(s);
    Rng rng(s.seed);
    const fuhgl::math::Vec2 wind = safeDir(s.windDirection);
    const float windAngle = std::atan2(wind.y, wind.x);
    const bool hasSwell = s.swellHeight > 0.f;
    const int windCount = hasSwell ? std::max(count - 2, 1) : count;

    // choppiness = trochoid factor Q of every component (1 = true Gerstner/trochoidal wave):
    // light air gives rounder waves, a rising wind sharper, pinched crests
    const float beaufort = windSpeedToBeaufort(s.windSpeed);
    const float chop = s.choppiness >= 0.f ? std::clamp(s.choppiness, 0.f, 1.f)
                                           : std::clamp(0.55f + 0.05f * beaufort, 0.55f, 1.f);

    const float u = std::max(s.windSpeed, 0.f);
    if (u >= 0.05f) {
        // wind-sea Hs (without swell) and m0 = Hs^2 / 16
        const float fetch = std::max(s.fetchKm, 0.01f) * 1000.f;
        const float x = std::min(kGravity * fetch / (u * u), 2.2e4f);
        float hsWind = 0.0016f * std::sqrt(x) * u * u / kGravity;
        if (s.depth > 0.f) hsWind = std::min(hsWind, 0.6f * s.depth);
        const float m0 = hsWind * hsWind / 16.f;
        const float wp = st.peakOmega;
        // log-spaced frequency bands from 0.7 wp to the shortest resolvable wave: in the
        // saturation range (S ~ w^-5) every log band carries about the same slope k*a, so the
        // short, steep wind waves that shape the look of a rough sea are represented
        float w1 = 6.f * wp;
        if (s.minWavelength > 0.f) { // cut the tail the mesh cannot resolve
            const float kMax = 2.f * kPi / s.minWavelength;
            const float wMax = std::sqrt(kGravity * kMax * (s.depth > 0.f ? std::tanh(kMax * s.depth) : 1.f));
            w1 = std::max(std::min(w1, wMax), 1.5f * wp);
        }
        const float w0 = 0.7f * wp;
        const float lr = std::log(w1 / w0) / static_cast<float>(windCount);
        std::vector<float> amps(static_cast<std::size_t>(windCount));
        float e = 0.f;
        for (int i = 0; i < windCount; ++i) {
            const float wa = w0 * std::exp(lr * static_cast<float>(i));
            const float wb = w0 * std::exp(lr * static_cast<float>(i + 1));
            // integrate S over the band (8 sub-samples), a = sqrt(2 S dw)
            float band = 0.f;
            for (int k = 0; k < 8; ++k) {
                const float w = wa + (wb - wa) * (static_cast<float>(k) + 0.5f) / 8.f;
                band += jonswap(w, wp, 1.f, s.gamma) * (wb - wa) / 8.f;
            }
            amps[static_cast<std::size_t>(i)] = band;
            e += band;
        }
        for (int i = 0; i < windCount; ++i) {
            // rescale so the discrete energy sum a^2/2 equals m0 = Hs^2 / 16
            const float amp = std::sqrt(2.f * m0 * amps[static_cast<std::size_t>(i)] / std::max(e, 1e-12f));
            const float omega = w0 * std::exp(lr * (static_cast<float>(i) + 0.5f + 0.3f * (rng.next() - 0.5f)));
            const float k = dispersionWavenumber(omega, s.depth);
            // Mitsuyasu: spreading is narrowest at the peak and widens away from it
            const float ratio = omega / wp;
            const float sw = ratio <= 1.f ? s.spreading * std::pow(ratio, 5.f)
                                          : s.spreading * std::pow(ratio, -2.5f);
            const float ang = windAngle + sampleSpread(rng, sw);
            GerstnerWave g;
            g.direction = {std::cos(ang), std::sin(ang)};
            g.amplitude = amp;
            g.wavelength = 2.f * kPi / k;
            g.speed = omega / k; // phase speed from the dispersion relation
            g.steepness = chop;  // per-wave trochoid factor, converted below
            g.phase = rng.next() * 2.f * kPi;
            out.push_back(g);
        }
    }
    if (hasSwell) {
        // swell: two narrow-banded long-period components from a distant storm
        const fuhgl::math::Vec2 sd = safeDir(s.swellDirection);
        const float baseAng = std::atan2(sd.y, sd.x);
        const float a = s.swellHeight / (2.f * std::sqrt(2.f)); // Hs = 4 sqrt(m0), m0 = 2 * a^2 / 2
        for (int i = 0; i < 2 && static_cast<int>(out.size()) < count; ++i) {
            const float omega = 2.f * kPi / std::max(s.swellPeriod, 1.f) * (i == 0 ? 1.f : 1.08f);
            const float k = dispersionWavenumber(omega, s.depth);
            GerstnerWave g;
            const float ang = baseAng + (i == 0 ? 0.f : 0.12f);
            g.direction = {std::cos(ang), std::sin(ang)};
            g.amplitude = a;
            g.wavelength = 2.f * kPi / k;
            g.speed = omega / k;
            g.steepness = 0.8f; // long, low swell: trochoidal but gentle (small k*a)
            g.phase = rng.next() * 2.f * kPi;
            out.push_back(g);
        }
    }
    if (out.empty()) out.push_back(GerstnerWave{{1.f, 0.f}, 0.f, 10.f, 1.f, 0.f, 0.f}); // glassy calm
    // physical trochoids: horizontal displacement factor Q_i = chop (Q = 1 is a true
    // Gerstner/trochoidal wave). The surface evaluates q = steepness / (k a N), so store
    // steepness = Q k a N (can exceed 1; folding crests become the Jacobian whitecaps)
    const float n = static_cast<float>(out.size());
    for (GerstnerWave& g : out) {
        const float k = 2.f * kPi / std::max(g.wavelength, 1e-3f);
        g.steepness = g.steepness * k * g.amplitude * n;
    }
    return out;
}

SeaStateStats applySeaState(WaterSurface& surface, const SeaState& s, int count) {
    const SeaStateStats st = seaStateStats(s);
    SeaState limited = s;
    if (limited.minWavelength <= 0.f && surface.gridSpacing() > 0.f)
        limited.minWavelength = 4.f * surface.gridSpacing();
    surface.waves = generateSeaWaves(limited, count);
    surface.whitecapCoverage = st.whitecapCoverage;
    // whitecaps: the foam threshold of the folding Jacobian rises with the breaking fraction
    surface.foamJacobianStart = 0.5f + 0.5f * std::sqrt(std::min(st.whitecapCoverage / 0.1f, 1.f));
    surface.foamStrength = std::clamp(0.15f + 6.f * st.whitecapCoverage, 0.15f, 0.95f);
    // crest foam by height only for really steep seas (streaks of spray on the crests)
    surface.foamCrestStart = st.whitecapCoverage > 0.02f ? 0.55f : 0.95f;
    // ripple detail and crest translucency grow with the wind
    const float b = windSpeedToBeaufort(s.windSpeed);
    surface.detailNormalScale = std::clamp(1.2f + 0.25f * b, 1.f, 4.f);
    surface.sssStrength = std::clamp(0.3f + 0.08f * b, 0.3f, 1.2f);
    if (surface.bottomlessDepth <= 0.f) surface.bottomlessDepth = s.depth > 0.f ? s.depth : 1000.f; // open sea
    surface.detailFadeDistance = 12.f + 10.f * surface.detailNormalScale; // no moire far out
    return st;
}

} // namespace fuhglgraphics::water
