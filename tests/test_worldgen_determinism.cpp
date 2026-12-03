// P3 — deterministic worldgen: the same seed + parameters must produce the same world
// on every machine (the docs' "Determinismus" rule).

#include "test_framework.hpp"

#include <fuhglgraphics/math/deterministic.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

void testDeterministicHeightmap() {
    WorldGenParams params = worldgen::defaultParams();
    params.seed = 42;
    params.sizeX = params.sizeY = 256;
    params.heightScale = 60.f;
    GeneratedWorld w1 = procedural::generateWorld(params);
    GeneratedWorld w2 = procedural::generateWorld(params);
    CHECK(w1.heightmap.size() == w2.heightmap.size());
    for (std::size_t i = 0; i < w1.heightmap.size(); ++i)
        CHECK(std::fabs(w1.heightmap[i] - w2.heightmap[i]) <= 1e-6f);
}

void testDeterministicSplatmap() {
    WorldGenParams params = worldgen::defaultParams();
    params.seed = 42;
    params.sizeX = params.sizeY = 256;
    params.heightScale = 60.f;
    GeneratedWorld w1 = procedural::generateWorld(params);
    GeneratedWorld w2 = procedural::generateWorld(params);
    CHECK(w1.splatmap.size() == w2.splatmap.size());
    for (std::size_t i = 0; i < w1.splatmap.size(); ++i)
        CHECK(w1.splatmap[i] == w2.splatmap[i]);
}

} // namespace
