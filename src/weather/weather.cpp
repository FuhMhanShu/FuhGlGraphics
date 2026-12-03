// G38 weather core implementation — see include/fuhglgraphics/weather/weather.hpp.
// Pure CPU: deterministic per seed (splitmix32), no GL, no allocation in update().

#include <fuhglgraphics/weather/weather.hpp>

#include <fuhgl/render/scene.hpp>
#include <fuhglgraphics/io/binary.hpp>
#include <fuhglgraphics/procedural/lsystem.hpp>
#include <fuhglgraphics/scene/effects.hpp>

#include <fuhglgraphics/math/deterministic.hpp>

#include <cmath>
#include <cstring>

namespace dmath = fuhglgraphics::math::dmath; // P3: libm-free transcendentals

namespace fuhglgraphics::weather {

using fuhgl::math::Vec3;
using fuhgl::math::clamp;
using fuhgl::math::lerp;
using fuhgl::math::radians;
using fuhgl::math::smoothstep;

namespace {
constexpr float kTwoPi = 2.f * fuhgl::math::kPi;

float lerpField(float a, float b, float t) { return a + (b - a) * t; }

WeatherParams lerpParams(const WeatherParams& a, const WeatherParams& b, float t) {
    WeatherParams r;
    r.cloudCoverage = lerpField(a.cloudCoverage, b.cloudCoverage, t);
    r.cloudDensity = lerpField(a.cloudDensity, b.cloudDensity, t);
    r.fogDensity = lerpField(a.fogDensity, b.fogDensity, t);
    r.rainIntensity = lerpField(a.rainIntensity, b.rainIntensity, t);
    r.stormIntensity = lerpField(a.stormIntensity, b.stormIntensity, t);
    r.windSpeed = lerpField(a.windSpeed, b.windSpeed, t);
    // shortest arc: blending 350 deg -> 10 deg turns 20 deg, not 340 deg the long way round
    float dw = std::fmod(b.windDirection - a.windDirection, kTwoPi);
    if (dw > fuhgl::math::kPi) dw -= kTwoPi;
    if (dw < -fuhgl::math::kPi) dw += kTwoPi;
    r.windDirection = a.windDirection + dw * t;
    r.sunVisibility = lerpField(a.sunVisibility, b.sunVisibility, t);
    r.wetness = lerpField(a.wetness, b.wetness, t);
    return r;
}
} // namespace

const char* weatherTypeName(WeatherType t) {
    switch (t) {
        case WeatherType::Clear: return "clear";
        case WeatherType::PartlyCloudy: return "partly_cloudy";
        case WeatherType::Overcast: return "overcast";
        case WeatherType::Rain: return "rain";
        case WeatherType::Thunderstorm: return "thunderstorm";
        default: return "unknown";
    }
}

bool weatherTypeFromName(const char* name, WeatherType& out) {
    for (int i = 0; i < static_cast<int>(WeatherType::Count); ++i) {
        const WeatherType t = static_cast<WeatherType>(i);
        if (std::strcmp(name, weatherTypeName(t)) == 0) {
            out = t;
            return true;
        }
    }
    return false;
}

WeatherParams presetFor(WeatherType type) {
    WeatherParams p;
    switch (type) {
        case WeatherType::Clear:
            p.cloudCoverage = 0.05f; p.cloudDensity = 0.30f; p.fogDensity = 0.0015f;
            p.windSpeed = 2.f; p.sunVisibility = 1.f;
            break;
        case WeatherType::PartlyCloudy:
            p.cloudCoverage = 0.40f; p.cloudDensity = 0.45f; p.fogDensity = 0.003f;
            p.windSpeed = 3.5f; p.sunVisibility = 0.85f;
            break;
        case WeatherType::Overcast:
            p.cloudCoverage = 0.90f; p.cloudDensity = 0.75f; p.fogDensity = 0.005f;
            p.windSpeed = 5.f; p.sunVisibility = 0.35f;
            break;
        case WeatherType::Rain:
            p.cloudCoverage = 1.00f; p.cloudDensity = 0.85f; p.fogDensity = 0.010f;
            p.rainIntensity = 0.70f; p.stormIntensity = 0.10f;
            p.windSpeed = 7.f; p.sunVisibility = 0.15f;
            break;
        case WeatherType::Thunderstorm:
            p.cloudCoverage = 1.00f; p.cloudDensity = 1.00f; p.fogDensity = 0.014f;
            p.rainIntensity = 1.00f; p.stormIntensity = 1.00f;
            p.windSpeed = 12.f; p.sunVisibility = 0.08f;
            break;
        default: break;
    }
    return p;
}

WeatherSystem::WeatherSystem(std::uint32_t seed) : rng_(seed ? seed : 1u), seed_(seed ? seed : 1u) {
    targetParams_ = params_ = presetFor(targetType_);
    scheduleNextFlash();
}

float WeatherSystem::rand() {
    // splitmix32 — same stream as procedural::Noise's seeded permutation
    rng_ += 0x9E3779B9u;
    std::uint32_t z = rng_;
    z = (z ^ (z >> 16)) * 0x21F0AAADu;
    z = (z ^ (z >> 15)) * 0x735A2D97u;
    z ^= z >> 15;
    return static_cast<float>(z >> 8) * (1.f / 16777216.f); // [0,1)
}

void WeatherSystem::setTarget(WeatherType type, float transitionSeconds) {
    targetType_ = type;
    targetParams_ = presetFor(type);
    // keep the *current* wetness as blend start; everything else restarts from params_
    from_ = params_;
    targetParams_.wetness = params_.wetness;
    blendDur_ = transitionSeconds > 0.f ? transitionSeconds : 1e-4f;
    blendT_ = transitionSeconds <= 0.f ? 1.f : 0.f;
    if (blendT_ >= 1.f) params_ = targetParams_;
}

void WeatherSystem::setParams(const WeatherParams& p) {
    params_ = p;
    targetParams_ = p;
    blendT_ = 1.f;
}

void WeatherSystem::setTimeOfDay(float hours) {
    timeOfDay_ = std::fmod(hours, 24.f);
    if (timeOfDay_ < 0.f) timeOfDay_ += 24.f;
}

void WeatherSystem::setDayLengthSeconds(float seconds) { dayLength_ = seconds > 0.f ? seconds : 600.f; }

void WeatherSystem::setLatitudeDeg(float latitudeDeg) { latitude_ = clamp(latitudeDeg, -89.f, 89.f); }

void WeatherSystem::setDayOfYear(int day) { dayOfYear_ = ((day - 1) % 365 + 365) % 365 + 1; }

void WeatherSystem::setMoonPhase(float phase) {
    moonPhase_ = phase - std::floor(phase);
}

void WeatherSystem::setAutoAdvance(bool on, float minSeconds, float maxSeconds, float transitionSeconds) {
    auto_ = on;
    autoMin_ = minSeconds;
    autoMax_ = maxSeconds > minSeconds ? maxSeconds : minSeconds + 1.f;
    autoTransition_ = transitionSeconds;
    autoTimer_ = 0.f;
    autoNext_ = lerpField(autoMin_, autoMax_, rand());
}

void WeatherSystem::pickNextAutoTarget() {
    const int count = static_cast<int>(WeatherType::Count);
    int next = static_cast<int>(targetType_);
    while (next == static_cast<int>(targetType_))
        next = static_cast<int>(rand() * count) % count;
    setTarget(static_cast<WeatherType>(next), autoTransition_);
    autoTimer_ = 0.f;
    autoNext_ = lerpField(autoMin_, autoMax_, rand());
}

void WeatherSystem::scheduleNextFlash() {
    const float storm = params_.stormIntensity;
    // stormy: a strike every ~2.5..10 s scaled by activity; calm: none
    nextFlashIn_ = storm > 0.05f ? lerpField(10.f, 2.5f, storm) * (0.5f + rand()) : 1e9f;
}

void WeatherSystem::update(float dtSeconds) {
    if (dtSeconds <= 0.f) return;
    const float dt = dtSeconds;

    // time-based smoothstep transition of all params (wetness handled separately below)
    if (blendT_ < 1.f) {
        blendT_ = blendT_ + dt / blendDur_;
        if (blendT_ >= 1.f) {
            blendT_ = 1.f;
            params_ = targetParams_;
        } else {
            params_ = lerpParams(from_, targetParams_, smoothstep(0.f, 1.f, blendT_));
        }
    }

    // time of day advances with game time
    timeOfDay_ = std::fmod(timeOfDay_ + dt / dayLength_ * 24.f, 24.f);

    // wetness lags the rain: wets fast (~3 s), dries slowly (~45 s)
    {
        const float target = params_.rainIntensity;
        const float tau = target > params_.wetness ? 3.f : 45.f;
        params_.wetness += (target - params_.wetness) * (1.f - dmath::exp(-dt / tau));
        params_.wetness = clamp(params_.wetness, 0.f, 1.f);
    }

    // seeded auto-progression to a new weather state
    if (auto_ && blendT_ >= 1.f) {
        autoTimer_ += dt;
        if (autoTimer_ >= autoNext_) pickNextAutoTarget();
    }

    // lightning schedule (only while stormy); flash envelope = fast attack, two pulses
    if (params_.stormIntensity > 0.05f) {
        if (nextFlashIn_ >= 1e8f) scheduleNextFlash(); // became stormy: arm the schedule
        nextFlashIn_ -= dt;
        if (nextFlashIn_ <= 0.f) {
            flashT_ = 0.f;
            flashEnergy_ = lerpField(0.6f, 1.f, rand());
            // bolt direction: random azimuth, steep downward tilt
            const float az = rand() * kTwoPi;
            const float tilt = radians(lerpField(70.f, 88.f, rand()));
            flashDir_ = Vec3{dmath::sin(az) * dmath::cos(tilt), -dmath::sin(tilt), dmath::cos(az) * dmath::cos(tilt)};
            scheduleNextFlash();
        }
    } else {
        nextFlashIn_ = 1e9f;
    }
    if (flashT_ < 1e9f) {
        flashT_ += dt;
        const float pulse = dmath::exp(-flashT_ * 9.f) + 0.6f * dmath::exp(-std::fabs(flashT_ - 0.09f) * 30.f);
        flash_ = clamp(flashEnergy_ * pulse, 0.f, 1.f);
        if (flashT_ > 0.6f) {
            flash_ = 0.f;
            flashT_ = 1e9f;
        }
    }
}

namespace {
/// direction TO a body on the celestial sphere for an hour angle (0 = meridian / noon),
/// declination and observer latitude (standard alt-az conversion; az 0 = +Z = south for the
/// northern hemisphere, +X = west)
Vec3 celestialDirection(float hourAngle, float declination, float latitude) {
    const float sinEl = dmath::sin(latitude) * dmath::sin(declination) +
                        dmath::cos(latitude) * dmath::cos(declination) * dmath::cos(hourAngle);
    const float el = dmath::asin(clamp(sinEl, -1.f, 1.f));
    const float az = dmath::atan2(dmath::sin(hourAngle) * dmath::cos(declination),
                                  dmath::cos(hourAngle) * dmath::sin(latitude) * dmath::cos(declination) -
                                      dmath::sin(declination) * dmath::cos(latitude));
    return Vec3{dmath::cos(el) * dmath::sin(az), dmath::sin(el), dmath::cos(el) * dmath::cos(az)};
}
float solarDeclination(int dayOfYear) {
    return radians(23.44f) * dmath::sin(kTwoPi * (284.f + static_cast<float>(dayOfYear)) / 365.f);
}
} // namespace

Vec3 WeatherSystem::sunDirection() const {
    // hour angle: 0 at noon, +pi at midnight; the day of the year sets the declination
    // (seasons), the latitude tilts the path
    const float hourAngle = (timeOfDay_ - 12.f) / 12.f * fuhgl::math::kPi;
    return celestialDirection(hourAngle, solarDeclination(dayOfYear_), radians(latitude_));
}

Vec3 WeatherSystem::moonDirection() const {
    // the moon trails the sun by phase * 24 h (full moon: opposite the sun, rises at
    // sunset); its declination swings with the phase (simplified, no orbital inclination)
    const float hourAngle = (timeOfDay_ - 12.f - moonPhase_ * 24.f) / 12.f * fuhgl::math::kPi;
    const float decl = -solarDeclination(dayOfYear_) * dmath::cos(kTwoPi * moonPhase_);
    return celestialDirection(hourAngle, decl, radians(latitude_));
}

float WeatherSystem::moonIllumination() const {
    return 0.5f * (1.f - dmath::cos(kTwoPi * moonPhase_));
}

float WeatherSystem::nightFactor() const {
    return 1.f - smoothstep(-0.12f, 0.04f, sunDirection().y); // civil twilight to sunset
}

float WeatherSystem::moonIntensity() const {
    const float up = smoothstep(-0.02f, 0.2f, moonDirection().y);
    const float clouds = (1.f - 0.85f * params_.cloudCoverage * params_.cloudDensity);
    return 0.12f * moonIllumination() * up * nightFactor() * clouds;
}

Vec3 WeatherSystem::moonColor() const { return Vec3{0.62f, 0.72f, 0.98f}; }

float WeatherSystem::starVisibility() const {
    return nightFactor() * clamp(1.f - 1.3f * params_.cloudCoverage, 0.f, 1.f) *
           (1.f - 0.6f * moonIllumination() * smoothstep(0.f, 0.3f, moonDirection().y));
}

float WeatherSystem::godRayStrength() const {
    const float el = sunDirection().y;
    if (el <= -0.02f) return 0.f;
    // low sun = long shafts; broken clouds (coverage ~0.3-0.7) give the most visible beams
    const float low = 1.f - smoothstep(0.15f, 0.75f, el);
    const float broken = 1.f - std::fabs(params_.cloudCoverage - 0.45f) * 1.4f;
    return clamp((0.35f + 0.65f * low) * (0.55f + 0.45f * clamp(broken, 0.f, 1.f)) * params_.sunVisibility *
                     smoothstep(-0.02f, 0.06f, el),
                 0.f, 1.2f);
}

fuhgl::render::Light WeatherSystem::keyLight() const {
    if (sunIntensity() >= moonIntensity())
        return sunLight();
    return fuhgl::render::Light::directional(-moonDirection(), moonColor(), moonIntensity());
}

Vec3 WeatherSystem::sunColor() const {
    const float sinEl = sunDirection().y;
    // white at noon, orange-red at the horizon, dark blue at night
    const float day = smoothstep(-0.05f, 0.15f, sinEl);
    const Vec3 warm{1.f, 0.45f, 0.20f};
    const Vec3 noon{1.f, 0.96f, 0.90f};
    const Vec3 night{0.02f, 0.03f, 0.07f};
    return lerp(lerp(night, warm, clamp(sinEl / 0.25f + 0.5f, 0.f, 1.f)), noon, clamp(sinEl / 0.35f, 0.f, 1.f)) * day +
           night * (1.f - day);
}

float WeatherSystem::sunIntensity() const {
    const float day = smoothstep(-0.05f, 0.15f, sunDirection().y);
    return 3.f * day * params_.sunVisibility; // directional irradiance scale
}

Vec3 WeatherSystem::ambientColor() const {
    const float day = smoothstep(-0.05f, 0.15f, sunDirection().y);
    const Vec3 daySky{0.25f, 0.28f, 0.35f};
    // moonlit night: the moon brightens the night sky ambient (blue, scotopic)
    const Vec3 nightSky = Vec3{0.012f, 0.018f, 0.040f} + Vec3{0.03f, 0.04f, 0.07f} * (moonIntensity() / 0.12f);
    const float shade = (1.f - 0.70f * params_.cloudCoverage) * (1.f - 0.45f * params_.stormIntensity);
    return lerp(nightSky, daySky, day) * shade;
}

Vec3 WeatherSystem::fogColor() const {
    const float day = smoothstep(-0.05f, 0.15f, sunDirection().y);
    const Vec3 dayHorizon{0.60f, 0.70f, 0.85f};
    const Vec3 nightHorizon{0.02f, 0.025f, 0.05f};
    const float shade = 1.f - 0.80f * params_.cloudCoverage * params_.cloudDensity;
    return lerp(nightHorizon, dayHorizon, day) * shade;
}

fuhgl::render::Light WeatherSystem::sunLight() const {
    // Light::directional takes the travel direction (opposite of "toward the sun")
    return fuhgl::render::Light::directional(-sunDirection(), sunColor(), sunIntensity());
}

void WeatherSystem::applyTo(fuhgl::render::SceneView& view) const {
    view.sunDirection = sunDirection();
    const float inten = sunIntensity();
    // HDR brightness of the sun disk (bloom/god rays pick it up); 0 at night
    view.sunColor = inten > 0.f ? sunColor() * (inten * 2.f) : Vec3{0.f, 0.f, 0.f};
    view.ambient = ambientColor();
    view.fogColor = fogColor();
    view.fogDensity = params_.fogDensity;
    // exactly one directional key light: the sun by day, the moon by night (shadows + shading
    // keep working at night, in cool moonlight)
    const fuhgl::render::Light key = keyLight();
    bool found = false;
    for (auto& light : view.lights) {
        if (light.type == fuhgl::render::LightType::Directional) {
            light.direction = key.direction;
            light.color = key.color;
            light.intensity = key.intensity;
            found = true;
        }
    }
    if (!found && key.intensity > 0.f) view.lights.push_back(key);
}

float WeatherSystem::exposureScale() const {
    // storms darken the frame slightly; at night the eye adapts (scotopic vision): the
    // exposure rises so a moonlit scene stays readable instead of going black
    const float base = 1.f - 0.08f * params_.cloudCoverage - 0.12f * params_.stormIntensity;
    // eye adaptation to the clear-sky illuminance: a high noon sun closes the "aperture"
    // (no blown-out meadows), a low sun opens it (cloud cover still darkens the frame — the
    // adaptation follows the geometric sun, not the visible one)
    const float illum = 3.f * std::max(sunDirection().y, 0.f);
    const float adapt = 1.15f / (1.f + 0.25f * illum);
    return base * adapt * (1.f + 0.4f * nightFactor());
}

float WeatherSystem::environmentLightScale() const {
    const float day = smoothstep(-0.08f, 0.15f, sunDirection().y);
    const float shade = (1.f - 0.6f * params_.cloudCoverage * params_.cloudDensity) * (1.f - 0.4f * params_.stormIntensity);
    const float night = 0.03f + 0.12f * moonIntensity() / 0.12f;
    return (night + (1.f - night) * day) * shade;
}

void WeatherSystem::applyVolumetricParams(float& density, float& cloudiness, float& strength) const {
    const WeatherParams& w = params_;
    // G21 volumetric fog/clouds: coverage drives cloudiness, density*coverage drives density
    // a clear day is clear: only a light aerial haze (visibility of kilometres); the volume
    // thickens with the cloud deck and the weather fog (rain, storm). (The old base density
    // 0.004 + 0.012 meant ~300 m visibility on a clear day — the whole frame washed out white.)
    cloudiness = w.cloudCoverage;
    density = 0.0004f + 0.004f * w.cloudDensity * w.cloudCoverage + 0.25f * w.fogDensity;
    strength = 0.55f + 0.45f * w.cloudCoverage;
}

void WeatherSystem::applyTo(fuhglgraphics::scene::EffectParams& p) const {
    const WeatherParams& w = params_;
    applyVolumetricParams(p.volumetricDensity, p.volumetricCloudiness, p.volumetricStrength);
    // G22 wetness follows the lagged ground wetness
    p.wetnessAmount = w.wetness;
    p.wetnessPuddle = clamp(0.4f + 0.6f * w.rainIntensity, 0.f, 1.f);
    // exposure: NOT written here — the renderer applies exposureScale() itself when the
    // weather is passed to render() (writing it here as well applied it twice: x10 at night)
    // sun-driven optics follow the sky: god rays strongest at a low sun with broken clouds,
    // lens flare + anamorphic streaks only while the sun disc is visible
    // (scales the app's chosen strengths — the weather decides WHEN, the app HOW STRONG)
    p.godRayStrength *= godRayStrength();
    const float sunVis = params_.sunVisibility * smoothstep(-0.02f, 0.08f, sunDirection().y);
    p.lensFlareStrength *= sunVis;
    p.anamorphicStrength *= sunVis;
}

particles::EmitterConfig rainEmitterConfig(const WeatherParams& w) {
    particles::EmitterConfig cfg;
    // rain shaft above/around the scene center: streaks fall along -Y and drift apart with
    // the spread cone + wind, so the camera looks through a diffuse field of streaks
    cfg.position = {0.f, 20.f, -2.f};
    cfg.direction = {0.f, -1.f, 0.f};
    cfg.speed = 22.f;                 // fast fall
    cfg.spread = 0.28f;               // cone width -> lateral drift while falling
    cfg.rate = 40.f + 1400.f * clamp(w.rainIntensity, 0.f, 1.f); // spawn proportional to rain
    cfg.lifetime = 1.1f;
    cfg.size = 0.06f;                 // thin streak billboard (visible at screenshot distance)
    cfg.grow = 0.02f;
    cfg.color = {0.66f, 0.74f, 0.86f};
    cfg.alpha = 0.25f + 0.40f * clamp(w.rainIntensity, 0.f, 1.f);
    cfg.gravity = -6.f;               // accelerating drizzle
    const float wd = w.windDirection; // radians in the XZ plane, 0 = +Z
    cfg.wind = {dmath::sin(wd) * w.windSpeed * 0.6f, 0.f, dmath::cos(wd) * w.windSpeed * 0.6f};
    cfg.drag = 0.15f;
    cfg.blend = particles::BlendMode::Alpha;
    cfg.flame = false;
    return cfg;
}

particles::EmitterConfig rainVolumeConfig(const WeatherParams& w, const Vec3& center, float radius) {
    particles::EmitterConfig cfg = rainEmitterConfig(w);
    const float r = std::max(radius, 1.f);
    cfg.position = center + Vec3{0.f, 14.f, 0.f};
    cfg.spawnBox = {r, 6.f, r};
    cfg.direction = {0.f, -1.f, 0.f};
    cfg.speed = 9.f;      // terminal velocity of a ~2 mm drop
    cfg.spread = 0.04f;
    cfg.gravity = 0.f;    // already at terminal speed
    cfg.drag = 0.f;
    cfg.lifetime = 2.4f;  // 14 m (+-6 m) at 9 m/s
    const float i = clamp(w.rainIntensity, 0.f, 1.f);
    cfg.rate = (r * r / 324.f) * (300.f + 5200.f * i); // per area of the default 18 m box
    cfg.size = 0.012f;    // streak width
    cfg.streak = 0.045f;  // ~1/22 s exposure -> 0.4 m streaks
    cfg.color = {0.72f, 0.78f, 0.88f};
    cfg.alpha = 0.18f + 0.30f * i;
    return cfg;
}

fuhgl::render::MeshData makeLightningBolt(std::uint32_t seed, const fuhgl::math::Vec3& dir,
                                          float length) {
    // G26 L-system grown along +Y with unit step, then normalized so the bolt spans exactly
    // `length` along its main axis and rotated onto `dir` (bolt from cloud toward ground);
    // the seed picks the rule variant + angle jitter, so each strike looks different
    procedural::LSystem ls;
    ls.axiom = "F";
    static const char* kVariants[3] = {"FF+[+\\&F][-&/F]F", "F[+&F][-\\F]&F", "FF[&+F][\\-F]-F"};
    ls.rules = {{'F', kVariants[seed % 3]}};
    ls.iterations = 3;
    ls.angleDeg = 18.f + static_cast<float>(seed % 5u); // 18..22 deg jitter
    ls.step = 1.f;
    ls.radius0 = 0.03f + 0.006f * static_cast<float>(seed % 3u);
    ls.radiusTaper = 0.62f;
    ls.sides = 5;
    ls.leaves = false;
    fuhgl::render::MeshData md = ls.generate({0.75f, 0.82f, 1.0f}); // pale blue-white bolt

    // normalize the growth axis: root (min y) -> origin, tip -> length along +Y
    float minY = 1e9f, maxY = -1e9f;
    for (std::size_t i = 0; i + 10 < md.vertices.size(); i += 11) {
        minY = std::min(minY, md.vertices[i + 1]);
        maxY = std::max(maxY, md.vertices[i + 1]);
    }
    const float span = std::max(maxY - minY, 1e-3f);
    const float s = std::max(length, 1.f) / span;
    for (std::size_t i = 0; i + 10 < md.vertices.size(); i += 11) {
        float* v = md.vertices.data() + i;
        v[0] = v[0] * s;
        v[1] = (v[1] - minY) * s;
        v[2] = v[2] * s;
    }

    // rotate +Y onto `dir` (shortest arc) and move the bolt root to the origin
    const fuhgl::math::Vec3 up{0.f, 1.f, 0.f};
    const fuhgl::math::Vec3 d = fuhgl::math::normalize(dir);
    const float c = clamp(up.x * d.x + up.y * d.y + up.z * d.z, -1.f, 1.f);
    fuhgl::math::Quat q;
    if (c < -0.9999f) {
        q = fuhgl::math::fromAxisAngle(fuhgl::math::kPi, {1.f, 0.f, 0.f}); // 180 deg
    } else {
        const fuhgl::math::Vec3 axis = fuhgl::math::normalize(fuhgl::math::cross(up, d));
        q = fuhgl::math::fromAxisAngle(dmath::acos(c), axis);
    }
    for (std::size_t i = 0; i + 10 < md.vertices.size(); i += 11) {
        float* v = md.vertices.data() + i;
        const fuhgl::math::Vec3 p{v[0], v[1], v[2]};
        const fuhgl::math::Vec3 n{v[3], v[4], v[5]};
        const fuhgl::math::Vec3 pr = q * p;
        const fuhgl::math::Vec3 nr = fuhgl::math::normalize(q * n);
        v[0] = pr.x; v[1] = pr.y; v[2] = pr.z;
        v[3] = nr.x; v[4] = nr.y; v[5] = nr.z;
    }
    return md;
}

// --- 12c serialization -------------------------------------------------------------------

void WeatherSystem::serialize(std::vector<unsigned char>& out) const {
    io::BlobWriter w(&out);
    const std::uint32_t magic = 0x58574746u; // "FGWX"
    w.write(magic);
    w.write(std::uint32_t{1});
    w.write(params_.cloudCoverage);
    w.write(params_.cloudDensity);
    w.write(params_.fogDensity);
    w.write(params_.rainIntensity);
    w.write(params_.stormIntensity);
    w.write(params_.windSpeed);
    w.write(params_.windDirection);
    w.write(params_.sunVisibility);
    w.write(params_.wetness);
    w.write(from_.cloudCoverage);
    w.write(from_.cloudDensity);
    w.write(from_.fogDensity);
    w.write(from_.rainIntensity);
    w.write(from_.stormIntensity);
    w.write(from_.windSpeed);
    w.write(from_.windDirection);
    w.write(from_.sunVisibility);
    w.write(from_.wetness);
    w.write(targetParams_.cloudCoverage);
    w.write(targetParams_.cloudDensity);
    w.write(targetParams_.fogDensity);
    w.write(targetParams_.rainIntensity);
    w.write(targetParams_.stormIntensity);
    w.write(targetParams_.windSpeed);
    w.write(targetParams_.windDirection);
    w.write(targetParams_.sunVisibility);
    w.write(targetParams_.wetness);
    w.write(static_cast<std::uint32_t>(targetType_));
    w.write(blendT_);
    w.write(blendDur_);
    w.write(timeOfDay_);
    w.write(dayOfYear_);
    w.write(moonPhase_);
    w.write(dayLength_);
    w.write(latitude_);
    w.write(static_cast<std::uint8_t>(auto_ ? 1 : 0));
    w.write(autoMin_);
    w.write(autoMax_);
    w.write(autoTransition_);
    w.write(autoTimer_);
    w.write(autoNext_);
    w.write(rng_);            // splitmix state: the restored RNG continues identically
    w.write(nextFlashIn_);
    w.write(flashT_);
    w.write(flash_);
    w.write(flashEnergy_);
    w.write(flashDir_.x);
    w.write(flashDir_.y);
    w.write(flashDir_.z);
    w.write(seed_);
    // trailing integrity checksum over every byte written so far
    w.write(io::fnv1a(w.bytes().data(), w.bytes().size()));
}

bool WeatherSystem::deserialize(const std::vector<unsigned char>& bytes, std::string* err) {
    io::BlobReader r(bytes);
    if (r.read<std::uint32_t>() != 0x58574746u || r.read<std::uint32_t>() != 1u) {
        if (err) *err = "bad weather-state magic/version";
        return false;
    }
    WeatherSystem restored(seed_); // scratch: on error the current state is kept
    auto readParams = [&](WeatherParams& p) {
        p.cloudCoverage = r.read<float>();
        p.cloudDensity = r.read<float>();
        p.fogDensity = r.read<float>();
        p.rainIntensity = r.read<float>();
        p.stormIntensity = r.read<float>();
        p.windSpeed = r.read<float>();
        p.windDirection = r.read<float>();
        p.sunVisibility = r.read<float>();
        p.wetness = r.read<float>();
    };
    readParams(restored.params_);
    readParams(restored.from_);
    readParams(restored.targetParams_);
    restored.targetType_ = static_cast<WeatherType>(r.read<std::uint32_t>());
    restored.blendT_ = r.read<float>();
    restored.blendDur_ = r.read<float>();
    restored.timeOfDay_ = r.read<float>();
    restored.dayOfYear_ = r.read<int>();
    restored.moonPhase_ = r.read<float>();
    restored.dayLength_ = r.read<float>();
    restored.latitude_ = r.read<float>();
    restored.auto_ = r.read<std::uint8_t>() != 0;
    restored.autoMin_ = r.read<float>();
    restored.autoMax_ = r.read<float>();
    restored.autoTransition_ = r.read<float>();
    restored.autoTimer_ = r.read<float>();
    restored.autoNext_ = r.read<float>();
    restored.rng_ = r.read<std::uint32_t>();
    restored.nextFlashIn_ = r.read<float>();
    restored.flashT_ = r.read<float>();
    restored.flash_ = r.read<float>();
    restored.flashEnergy_ = r.read<float>();
    restored.flashDir_.x = r.read<float>();
    restored.flashDir_.y = r.read<float>();
    restored.flashDir_.z = r.read<float>();
    const std::uint32_t storedSeed = r.read<std::uint32_t>();
    const std::size_t payloadEnd = r.pos(); // everything before the trailing checksum
    const std::uint64_t storedChecksum = r.read<std::uint64_t>();
    if (!r.ok() || r.remaining() != 0 ||
        storedChecksum != io::fnv1a(bytes.data(), payloadEnd)) {
        if (err) *err = "truncated/corrupt weather state (checksum mismatch)";
        return false;
    }
    restored.seed_ = storedSeed; // keep the persisted construction seed
    *this = std::move(restored);
    return true;
}

} // namespace fuhglgraphics::weather
