#pragma once

/// @file looks.hpp
/// @brief Effect "looks": named presets of the renderer effects (Comic, Cinematic, Rainy, Horror ...).
/// A look is a ready-made combination of effect switches and parameter values. Applying a look first resets
/// everything that any look can touch (the *look set*: the switches and parameters named in the table in
/// looks.cpp) to its neutral state and then sets the look's own values, so applying looks one after the other
/// never piles up. Everything outside the look set (shadow quality, TAA, water, particles ...) stays as it is.

#include "effects.hpp"

#include <string>
#include <utility>
#include <vector>

namespace fuhglgraphics::scene {

/// @brief One look preset.
struct Look {
    std::string name;        ///< stable id for tools and files, lower case (`comic`)
    std::string title;       ///< short label for menus (`Comic`)
    std::string description; ///< one sentence in plain words
    std::vector<render::Effect> effects;                  ///< switched on (everything else of the look set is off)
    std::vector<std::pair<std::string, double>> params;   ///< EffectParams values (rest of the look set: default)
};

/// @brief All looks, in menu order (the first one, `clean`, is the neutral starting point).
const std::vector<Look>& looks();

/// @brief The look with this name (case-insensitive), or nullptr.
const Look* findLook(const std::string& name);

/// @brief Applies `look` to `fx`: resets the look set, then sets the look's switches and parameters.
/// False + `err` when a parameter of the table is refused (cannot happen with the shipped table; tested).
bool applyLook(Effects& fx, const Look& look, std::string* err = nullptr);

/// @brief The effects and parameter names that applying a look may change (union over all looks).
const std::vector<render::Effect>& lookEffectSet();
const std::vector<std::string>& lookParamSet();

} // namespace fuhglgraphics::scene
