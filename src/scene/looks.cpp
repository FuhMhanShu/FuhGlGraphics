#include "fuhglgraphics/scene/looks.hpp"

#include "fuhglgraphics/io/json.hpp"
#include "fuhglgraphics/scene/serialize.hpp"

#include <algorithm>
#include <cctype>

namespace fuhglgraphics::scene {

namespace {

using render::Effect;

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Ranges and defaults of the parameters are those of scene/effects.hpp. Add a look here and it shows up in the MCP
// tools and in the editor without further changes.
std::vector<Look> makeLooks() {
    return {
        {"clean", "Clean", "Neutral picture: only colors and soft contact shadows, nothing else.",
         {Effect::Tonemap, Effect::Ssao},
         {}},
        {"cinematic", "Cinematic", "Film look: soft glow, dark corners, a little grain and color fringing.",
         {Effect::Tonemap, Effect::Bloom, Effect::Vignette, Effect::FilmGrain, Effect::ChromaticAberration, Effect::Ssao},
         {{"bloomStrength", 0.5}, {"vignette", 0.45}, {"filmGrain", 0.04}}},
        {"comic", "Comic", "Flat colors with black ink lines, like a cartoon.",
         {Effect::Tonemap, Effect::ComicLook},
         {{"comicLevels", 5}, {"comicEdgeStrength", 1.6}, {"comicSaturation", 1.4}}},
        {"dreamy", "Dreamy", "Bright, hazy and glowing, like a fairy tale.",
         {Effect::Tonemap, Effect::Bloom, Effect::Vignette, Effect::LensFlare, Effect::Atmosphere},
         {{"bloomThreshold", 0.6}, {"bloomStrength", 1.2}, {"bloomRadius", 2.0}, {"vignette", 0.3}, {"atmosphereHaze", 2.0}}},
        {"rainy", "Rainy day", "Wet ground with puddles and reflections, grey fog, a bit darker.",
         {Effect::Tonemap, Effect::Wetness, Effect::Ssr, Effect::VolumetricFog, Effect::Vignette, Effect::Ssao},
         {{"exposure", 0.85}, {"wetnessAmount", 0.9}, {"ssrStrength", 0.9}, {"volumetricDensity", 0.03},
          {"volumetricCloudiness", 0.8}, {"vignette", 0.4}}},
        {"foggy", "Foggy morning", "Thick drifting fog and soft light.",
         {Effect::Tonemap, Effect::VolumetricFog, Effect::Atmosphere, Effect::Bloom, Effect::Ssao},
         {{"volumetricDensity", 0.06}, {"volumetricCloudiness", 0.3}, {"volumetricStrength", 1.5},
          {"atmosphereHaze", 3.0}, {"bloomStrength", 0.8}}},
        {"sunset", "Golden hour", "Warm low sun, glow and a lens flare.",
         {Effect::Tonemap, Effect::Atmosphere, Effect::Bloom, Effect::LensFlare, Effect::Vignette, Effect::Ssao},
         {{"exposure", 1.1}, {"atmosphereHaze", 2.5}, {"atmosphereSunIntensity", 4.0}, {"bloomStrength", 0.8},
          {"vignette", 0.35}}},
        {"horror", "Horror night", "Dark, grainy, heavy fog and strong shadows in the corners.",
         {Effect::Tonemap, Effect::Vignette, Effect::FilmGrain, Effect::VolumetricFog, Effect::ChromaticAberration,
          Effect::Ssao},
         {{"exposure", 0.6}, {"vignette", 0.8}, {"filmGrain", 0.1}, {"volumetricDensity", 0.05}, {"ssaoRadius", 2.0},
          {"ssaoIntensity", 2.5}}},
        {"retro", "Retro", "Few colors and grainy dark corners, like an old game or film.",
         {Effect::Tonemap, Effect::ComicLook, Effect::FilmGrain, Effect::Vignette},
         {{"comicLevels", 4}, {"comicEdgeStrength", 0.0}, {"comicSaturation", 0.7}, {"filmGrain", 0.12},
          {"vignette", 0.6}}},
    };
}

struct Sets {
    std::vector<Effect> effects;
    std::vector<std::string> params;
};
const Sets& sets() {
    static const Sets s = [] {
        Sets r;
        for (const Look& l : looks()) {
            for (Effect e : l.effects)
                if (std::find(r.effects.begin(), r.effects.end(), e) == r.effects.end()) r.effects.push_back(e);
            for (const auto& p : l.params)
                if (std::find(r.params.begin(), r.params.end(), p.first) == r.params.end()) r.params.push_back(p.first);
        }
        return r;
    }();
    return s;
}

} // namespace

const std::vector<Look>& looks() {
    static const std::vector<Look> t = makeLooks();
    return t;
}

const Look* findLook(const std::string& name) {
    const std::string key = lower(name);
    for (const Look& l : looks())
        if (l.name == key) return &l;
    return nullptr;
}

const std::vector<render::Effect>& lookEffectSet() { return sets().effects; }
const std::vector<std::string>& lookParamSet() { return sets().params; }

bool applyLook(Effects& fx, const Look& look, std::string* err) {
    Effects next = fx; // all or nothing: `fx` is only changed when every value was accepted
    const EffectParams defaults;
    for (Effect e : lookEffectSet()) next.disable(e);
    for (const std::string& name : lookParamSet()) {
        if (!setEffectParam(next.params, name, effectParamToJson(defaults, name), err)) return false;
    }
    for (Effect e : look.effects) next.enable(e);
    for (const auto& p : look.params) {
        io::Json v;
        v.type = io::Json::Type::Number;
        v.number = p.second;
        if (!setEffectParam(next.params, p.first, v, err)) return false;
    }
    fx = std::move(next);
    return true;
}

} // namespace fuhglgraphics::scene
