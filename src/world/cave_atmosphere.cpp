#include <fuhglgraphics/world/cave_atmosphere.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::world {

using fuhgl::math::Vec3;

namespace {
float clampf(float v, float lo, float hi) { return std::min(hi, std::max(lo, v)); }
int particlesFor(float rate, float lifetime) {
    return std::max(8, static_cast<int>(std::ceil(rate * lifetime * 1.6f)) + 4);
}
} // namespace

const char* caveEffectKindName(CaveEffectKind kind) {
    switch (kind) {
    case CaveEffectKind::Drip: return "drip";
    case CaveEffectKind::Splash: return "splash";
    case CaveEffectKind::Fog: return "fog";
    case CaveEffectKind::Dust: return "dust";
    case CaveEffectKind::Spores: return "spores";
    case CaveEffectKind::ShaftHaze: return "shaft_haze";
    }
    return "?";
}

CaveAtmosphere caveAtmosphere(const procedural::CaveLevel& cave, const CaveAtmosphereOptions& options) {
    CaveAtmosphere out;
    const float k = clampf(options.intensity, 0.f, 2.f);
    if (k <= 0.f) return out;
    unsigned seed = 101u;
    auto add = [&](CaveEffectKind kind, particles::EmitterConfig cfg) {
        cfg.seed = seed++;
        CaveEmitter e;
        e.kind = kind;
        e.config = cfg;
        e.maxParticles = particlesFor(cfg.rate, cfg.lifetime);
        out.emitters.push_back(e);
    };

    // Drip spots: a falling drop from the ceiling, plus a small splash where it lands.
    if (options.drips && options.maxDrips > 0 && !cave.drips.empty()) {
        const std::size_t total = cave.drips.size();
        const std::size_t want = std::min<std::size_t>(total, static_cast<std::size_t>(options.maxDrips));
        for (std::size_t n = 0; n < want; ++n) {
            const auto& dp = cave.drips[n * total / want];
            const float h = std::max(.3f, dp.source.y - dp.impact.y);
            const float fall = std::sqrt(2.f * h / 9.81f);
            particles::EmitterConfig drop;
            drop.position = dp.source;
            drop.direction = {0, -1, 0};
            drop.speed = 0.f;
            drop.spread = 0.f;
            drop.rate = k / std::max(.3f, dp.interval);
            drop.lifetime = fall / 1.5f;            // every particle lives lifetime * [.5, 1.5]
            drop.size = .028f;
            drop.grow = 0.f;
            drop.color = {.75f, .88f, 1.f};
            drop.alpha = .55f;
            drop.gravity = -9.81f;
            drop.drag = 0.f;
            drop.blend = particles::BlendMode::Additive;
            drop.streak = .02f;
            add(CaveEffectKind::Drip, drop);

            particles::EmitterConfig splash;
            splash.position = dp.impact + Vec3{0, .02f, 0};
            splash.direction = {0, 1, 0};
            splash.speed = dp.intoWater ? .9f : .6f;
            splash.spread = .6f;
            splash.rate = 6.f * k / std::max(.3f, dp.interval);
            splash.lifetime = .3f;
            splash.size = .02f;
            splash.grow = .05f;
            splash.color = dp.intoWater ? Vec3{.7f, .85f, 1.f} : Vec3{.55f, .6f, .65f};
            splash.alpha = .45f;
            splash.gravity = -4.f;
            splash.drag = 1.f;
            splash.blend = particles::BlendMode::Additive;
            add(CaveEffectKind::Splash, splash);
        }
    }

    // Fog banks: slow, large, soft sprites over the water. Largest banks first.
    if (options.fog && options.maxFog > 0 && !cave.fog.empty()) {
        std::vector<std::size_t> order(cave.fog.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return cave.fog[a].radius > cave.fog[b].radius; });
        order.resize(std::min<std::size_t>(order.size(), static_cast<std::size_t>(options.maxFog)));
        for (std::size_t i : order) {
            const auto& fg = cave.fog[i];
            particles::EmitterConfig e;
            e.position = fg.center + Vec3{0, fg.height * .5f, 0};
            e.spawnBox = {fg.radius * .7f, fg.height * .35f, fg.radius * .7f};
            e.direction = {1, 0, 0};
            e.speed = .06f;
            e.spread = 1.f;
            e.rate = clampf(fg.radius * fg.radius * fg.density * 2.5f, .5f, 14.f) * k;
            e.lifetime = 9.f;
            e.size = std::max(.8f, fg.radius * .55f);
            e.grow = .04f;
            e.color = {.58f, .64f, .7f};
            e.alpha = clampf(.05f + .22f * fg.density, .04f, .25f);
            e.gravity = 0.f;
            e.drag = 1.f;
            e.blend = particles::BlendMode::Alpha;
            add(CaveEffectKind::Fog, e);
        }
    }

    // Dust and spores: tiny glowing motes drifting in a box.
    if (options.dust && options.maxDust > 0) {
        int used = 0;
        for (const auto& du : cave.dust) {
            if (used++ >= options.maxDust) break;
            particles::EmitterConfig e;
            e.position = du.center + Vec3{0, du.height * .5f, 0};
            e.spawnBox = {du.radius, du.height * .5f, du.radius};
            e.direction = {0, 1, 0};
            e.speed = .04f;
            e.spread = 1.f;
            e.rate = clampf(du.density * du.radius * du.radius * du.height * 3.f, 1.f, 40.f) * k;
            e.lifetime = 7.f;
            e.size = du.spores ? .05f : .03f;
            e.grow = 0.f;
            e.color = du.spores ? Vec3{.3f, .95f, .8f} : Vec3{.85f, .82f, .72f};
            e.alpha = du.spores ? .6f : .35f;
            e.gravity = du.spores ? .01f : -.01f;
            e.wind = {.015f, 0, .01f};
            e.drag = .8f;
            e.blend = particles::BlendMode::Additive;
            add(du.spores ? CaveEffectKind::Spores : CaveEffectKind::Dust, e);
        }
    }

    // Haze inside each light shaft, so the beam is visible even without a volumetric pass.
    if (options.shafts) {
        for (const auto& sh : cave.shafts) {
            const float h = std::max(1.f, sh.ceilingY - sh.foot.y);
            particles::EmitterConfig e;
            e.position = sh.foot + Vec3{0, h * .5f, 0};
            e.spawnBox = {sh.radius * .8f, h * .5f, sh.radius * .8f};
            e.direction = {0, 1, 0};
            e.speed = .02f;
            e.spread = 1.f;
            e.rate = 5.f * k;
            e.lifetime = 5.f;
            e.size = sh.radius * .9f;
            e.grow = .02f;
            e.color = {.72f, .82f, 1.f};
            e.alpha = .05f * sh.intensity;
            e.gravity = 0.f;
            e.drag = 1.f;
            e.blend = particles::BlendMode::Additive;
            add(CaveEffectKind::ShaftHaze, e);
        }
    }

    // Look: a little denser and more forward-scattering when there are beams.
    out.look.fogDensity = .006f + (cave.fog.empty() ? 0.f : .003f);
    out.look.volumetricDensity = .012f + (cave.fog.empty() ? 0.f : .006f);
    if (!cave.shafts.empty()) {
        out.look.volumetricAnisotropy = .6f;
        out.look.volumetricStrength = .8f;
    }
    return out;
}

} // namespace fuhglgraphics::world
