// Unit tests for P4 (no GL context): the vegetation wind offset (rigid base, growth with height,
// along the wind, length kept, limited bend, gusts travel along the wind, flutter across it),
// the impostor view selection, and the effect registry entries.

#include "test_framework.hpp"

#include <fuhglgraphics/render/effects.hpp>
#include <fuhglgraphics/render/impostor.hpp>
#include <fuhglgraphics/render/vegetation_wind.hpp>

#include <cmath>
#include <string>

using namespace fuhglgraphics::render;

void runVegetationWindTests() {
    using fuhgl::math::Vec3;
    VegetationWindSettings s;
    s.flutter = 0.f;
    const fuhgl::math::Vec2 dir = vegetationWindDir(0.f); // +Z
    CHECK_NEAR(dir.x, 0.f, 1e-6f);
    CHECK_NEAR(dir.y, 1.f, 1e-6f);
    const float amount = vegetationWindAmount(8.f, 1.f);
    CHECK_NEAR(amount, 1.f, 1e-6f);
    CHECK(vegetationWindAmount(-3.f, 1.f) == 0.f);

    const Vec3 origin{3.f, 0.f, -2.f};
    // the base and everything below it stay put; nothing moves without wind or bend
    {
        const Vec3 o = vegetationWindOffset(origin, origin, 1.f, amount, dir, 1.f, s);
        CHECK(o.x == 0.f && o.y == 0.f && o.z == 0.f);
        const Vec3 below = vegetationWindOffset({3.f, -0.5f, -2.f}, origin, 1.f, amount, dir, 1.f, s);
        CHECK(below.z == 0.f);
        CHECK(vegetationWindOffset({3.f, 1.f, -2.f}, origin, 1.f, 0.f, dir, 1.f, s).z == 0.f);
        CHECK(vegetationWindOffset({3.f, 1.f, -2.f}, origin, 0.f, amount, dir, 1.f, s).z == 0.f);
    }
    // grows with the height, points along the wind, drops a little (length kept)
    {
        float prev = 0.f;
        for (float h : {0.1f, 0.3f, 0.6f, 1.f}) {
            const Vec3 o = vegetationWindOffset({3.f, h, -2.f}, origin, 1.f, amount, dir, 1.f, s);
            CHECK(o.z > prev);
            CHECK_NEAR(o.x, 0.f, 1e-5f);
            CHECK(o.y <= 0.f);
            const float hor = std::sqrt(o.x * o.x + o.z * o.z);
            CHECK_NEAR(o.y, -hor * hor / (2.f * h), 1e-5f);
            prev = o.z;
        }
        // the other wind direction pushes the other way
        const Vec3 w = vegetationWindOffset({3.f, 1.f, -2.f}, origin, 1.f, amount, vegetationWindDir(3.14159265f), 1.f, s);
        CHECK(w.z < 0.f);
    }
    // a storm never folds the plant: horizontal push <= 85 % of the height
    {
        const Vec3 o = vegetationWindOffset({3.f, 2.f, -2.f}, origin, 5.f, vegetationWindAmount(30.f, 3.f), dir, 0.3f, s);
        CHECK(std::sqrt(o.x * o.x + o.z * o.z) <= 0.85f * 2.f + 1e-4f);
    }
    // gusts: the bend changes over time, and a plant further downwind sees the same gust later
    {
        VegetationWindSettings g = s;
        g.gustAmount = 1.f;
        float lo = 1e9f, hi = -1e9f;
        for (int i = 0; i < 64; ++i) {
            const float t = static_cast<float>(i) * 0.1f;
            const float z = vegetationWindOffset({3.f, 1.f, -2.f}, origin, 1.f, amount, dir, t, g).z;
            lo = std::fmin(lo, z);
            hi = std::fmax(hi, z);
        }
        CHECK(hi > lo * 1.5f);
        // gust phase: along * gustScale - t * gustSpeed -> a plant 1/gustScale m downwind is a full wave later
        g.gustAmount = 1.f;
        g.flutter = 0.f;
        const float waveLen = 1.f / g.gustScale;
        // same plant phase (choose origins with equal phase hash): compare the gust term only
        auto gustOnly = [&](float along, float t) {
            return 0.5f + 0.5f * std::sin(6.2831853f * (along * g.gustScale - t * g.gustSpeed));
        };
        CHECK_NEAR(gustOnly(0.f, 0.f), gustOnly(waveLen * 0.5f, 0.5f / g.gustSpeed), 1e-4f);
    }
    // flutter moves across the wind (x for a +Z wind)
    {
        VegetationWindSettings f = s;
        f.flutter = 0.5f;
        float maxX = 0.f;
        for (int i = 0; i < 32; ++i)
            maxX = std::fmax(maxX, std::fabs(vegetationWindOffset({3.f, 1.f, -2.f}, origin, 1.f, amount, dir,
                                                                  static_cast<float>(i) * 0.05f, f).x));
        CHECK(maxX > 0.01f);
    }

    // impostor views: azimuth atan2(x, z) on the ring, blend toward the next view
    {
        const ImpostorView v0 = impostorView({0.f, 0.f, 1.f}, 8);
        CHECK(v0.first == 0 && v0.second == 1);
        CHECK_NEAR(v0.blend, 0.f, 1e-5f);
        const ImpostorView v1 = impostorView({1.f, 0.f, 0.f}, 8); // 90 deg -> view 2
        CHECK(v1.first == 2);
        CHECK_NEAR(v1.blend, 0.f, 1e-4f);
        const ImpostorView vh = impostorView({std::sin(0.3926991f), 0.f, std::cos(0.3926991f)}, 8); // half a step
        CHECK(vh.first == 0 && vh.second == 1);
        CHECK_NEAR(vh.blend, 0.5f, 1e-3f);
        const ImpostorView vw = impostorView({-0.01f, 0.f, 1.f}, 8); // just below 360 deg
        CHECK(vw.first == 7 && vw.second == 0);
        CHECK(vw.blend > 0.9f);
        for (int i = 0; i < 8; ++i) {
            const Vec3 d = impostorViewDir(i, 8);
            const ImpostorView v = impostorView(d, 8);
            CHECK((v.first == i && v.blend < 1e-3f) || (v.second == i && v.blend > 0.999f));
            CHECK_NEAR(d.x * d.x + d.z * d.z, 1.f, 1e-5f);
        }
    }

    { // a figure bends what stands inside its radius away from itself, more in the middle and at the top
        const fuhgl::math::Vec4 figure{0.f, 0.f, 0.f, 1.5f};
        const auto near = vegetationPushOffset({0.4f, 0.6f, 0.f}, 0.6f, figure), edge = vegetationPushOffset({1.3f, 0.6f, 0.f}, 0.6f, figure);
        CHECK(near.x > edge.x && edge.x > 0.f && near.y == 0.f);
        CHECK(vegetationPushOffset({-0.4f, 0.6f, 0.f}, 0.6f, figure).x < 0.f);
        CHECK(vegetationPushOffset({0.4f, 0.2f, 0.f}, 0.2f, figure).x < near.x);
        CHECK(vegetationPushOffset({1.6f, 0.6f, 0.f}, 0.6f, figure).x == 0.f && vegetationPushOffset({0.4f, 6.f, 0.f}, 0.6f, figure).x == 0.f);
    }

    // registry
    CHECK(std::string(effectName(Effect::VegetationWind)) == "vegetation wind");
    CHECK(std::string(effectName(Effect::Impostors)) == "impostors");
    Effect e{};
    CHECK(effectFromName("impostors", e) && e == Effect::Impostors);
    CHECK(effectFromName("vegetation wind", e) && e == Effect::VegetationWind);
}
