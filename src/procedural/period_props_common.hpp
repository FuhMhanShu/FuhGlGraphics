#pragma once
// Internal: kind tables shared by the antique and modern prop generators.
#include "prop_builder_internal.hpp"

#include <cstring>

namespace fuhglgraphics::procedural::propgen {

struct KindEntry { const char* name; PropFamily family; };

inline const char* kindName(const KindEntry* table, int count, int i) {
    return i >= 0 && i < count ? table[i].name : nullptr;
}
inline bool kindFromName(const KindEntry* table, int count, const char* name, int& out) {
    if (!name) return false;
    for (int i = 0; i < count; ++i)
        if (std::strcmp(table[i].name, name) == 0) { out = i; return true; }
    return false;
}
inline PropFamily kindFamily(const KindEntry* table, int count, int i) {
    return i >= 0 && i < count ? table[i].family : PropFamily::Furniture;
}

/// Electric light hint (no flicker, warm white).
inline void electricLight(Builder& b, fuhgl::math::Vec3 pos, float intensity, float radius) {
    const auto n = b.lights.size();
    b.light(pos, intensity, radius);
    if (b.lights.size() > n) { b.lights.back().flicker = false; b.lights.back().color = {1.f, .88f, .72f}; }
}

} // namespace fuhglgraphics::procedural::propgen
