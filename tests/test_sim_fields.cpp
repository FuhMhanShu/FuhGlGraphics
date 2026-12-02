// Unit tests for the 12d live simulation field atlas pure parts (label "unit"):
// the half-float packing (round-to-nearest-even, clamping, NaN -> 0) and the
// field interleaving of `packSimFields` (channel mapping, grid geometry,
// determinism, live content after steps). The GL upload path is covered by
// tests/gl_smoke_sim_fields.cpp.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/gpu/sim_fields.hpp>
#include <fuhglgraphics/world/simulation.hpp>

#include <cmath>
#include <limits>
#include <cstdint>
#include <vector>

namespace {

using fuhglgraphics::gpu::packHalfFloat;
using fuhglgraphics::gpu::packSimFields;
using fuhglgraphics::world::SimInputs;
using fuhglgraphics::world::SimParams;
using fuhglgraphics::world::WorldSimulation;

/// Unpacks a half-float bit pattern back to float (for the roundtrip checks).
float unpackHalf(std::uint16_t h) {
    const int sign = (h & 0x8000u) ? -1 : 1;
    const int exp = (h >> 10) & 0x1F;
    const int mant = h & 0x3FF;
    if (exp == 0) return sign * std::ldexp(static_cast<float>(mant), -24);
    return sign * std::ldexp(static_cast<float>(mant) + 1024.f, exp - 25);
}

SimInputs calm() {
    SimInputs in;
    in.sun = 0.f;
    in.windSpeed = 0.f;
    return in;
}

} // namespace

void runSimFieldsTests() {
    // --- packHalfFloat: exact halves, rounding, clamping, NaN ---
    CHECK(packHalfFloat(0.f) == 0x0000u);
    CHECK(packHalfFloat(-0.f) == 0x8000u);
    CHECK(packHalfFloat(1.f) == 0x3C00u);
    CHECK(packHalfFloat(0.5f) == 0x3800u);
    CHECK(unpackHalf(packHalfFloat(0.25f)) == 0.25f);
    // values not representable exactly: the error stays within half precision
    CHECK(std::fabs(unpackHalf(packHalfFloat(0.7f)) - 0.7f) < 0.0006f);
    // overflow clamps to the largest finite half, NaN becomes 0
    CHECK(packHalfFloat(1e30f) == 0x7BFFu);
    CHECK(packHalfFloat(-1e30f) == 0xFBFFu);
    const float nan = std::numeric_limits<float>::quiet_NaN(); // no compile-time 0/0 (MSVC C2124)
    CHECK(packHalfFloat(nan) == 0x0000u);
    // subnormal underflow: tiny values round to 0, 2^-14 stays exact
    CHECK(packHalfFloat(1e-8f) == 0x0000u);
    CHECK(packHalfFloat(6.1035156e-5f) == 0x0400u); // 2^-14

    // --- packSimFields: channel mapping + grid geometry ---
    WorldSimulation s;
    CHECK(packSimFields(s).empty()); // uninitialized -> empty
    s.initUniform(4, 3, 2.f, 0.6f, 0.8f);
    std::vector<std::uint16_t> packed = packSimFields(s);
    CHECK(packed.size() == static_cast<std::size_t>(4) * 3 * 4);
    const std::size_t cell = 2u + 4u * 1u; // x=2, z=1
    CHECK_NEAR(unpackHalf(packed[cell * 4 + 0]), 0.6f, 0.001f); // R = moisture
    CHECK_NEAR(unpackHalf(packed[cell * 4 + 2]), 0.8f, 0.001f); // B = vegetation
    CHECK(unpackHalf(packed[cell * 4 + 3]) == 0.f); // A = char (nothing burnt)
    CHECK(unpackHalf(packed[0 * 4 + 1]) == 0.f);    // G = surfaceWet starts dry

    // live content: a dry world (moisture 0.1 catches), ignite, step until it chars —
    // the atlas follows the fields
    WorldSimulation fire;
    fire.initUniform(4, 3, 2.f, 0.1f, 0.8f);
    CHECK(fire.ignite(0.f, 0.f));
    const SimInputs in = calm();
    for (int i = 0; i < 60; ++i) fire.step(in, 1.f);
    packed = packSimFields(fire);
    const float charAtCell = fire.charMap()[cell];
    CHECK(charAtCell > 0.f);
    CHECK_NEAR(unpackHalf(packed[cell * 4 + 3]), charAtCell, 0.001f);
    CHECK(unpackHalf(packed[cell * 4 + 0]) < 0.1f); // the fire dried the soil

    // determinism: same state -> same bytes (the atlas is deterministic like the fields)
    CHECK(packSimFields(fire) == packed);

    // the accessors the GPU upload trigger relies on
    CHECK(fire.stepCount() == 120u); // 60 s at fixedDt 0.5
    CHECK(fire.cellSize() == 2.f);
    CHECK(fire.originX() == -0.5f * 4.f * 2.f && fire.originZ() == -0.5f * 3.f * 2.f);
}
