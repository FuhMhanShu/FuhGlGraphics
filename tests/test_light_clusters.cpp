// Unit tests for render::LightClusters (clustered light culling, CPU only): exactness against
// a brute-force reference (every light whose sphere reaches a sampled point must be in the
// list of the cluster containing that point), globals, >64 lights, determinism, packing.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/render/light_clusters.hpp>

#include <algorithm>
#include <cmath>

using namespace fuhglgraphics;
using fuhgl::math::Vec3;
using fuhgl::math::Vec4;
using fuhgl::render::Light;

namespace {

struct Rng {
    std::uint32_t s = 12345u;
    float next() {
        s = s * 1664525u + 1013904223u;
        return static_cast<float>((s >> 8) & 0xFFFFFF) / 16777216.f;
    }
    float range(float a, float b) { return a + (b - a) * next(); }
};

} // namespace

void runLightClustersTests() {
    const int W = 1280, H = 720;
    const float zn = 0.1f, zf = 200.f;
    const fuhgl::math::Mat4 proj = fuhgl::math::perspective(1.0f, static_cast<float>(W) / static_cast<float>(H), zn, zf);
    const fuhgl::math::Mat4 view = fuhgl::math::lookAt({0.f, 3.f, 10.f}, {2.f, 1.f, -20.f}, {0.f, 1.f, 0.f});

    // 300 random point lights (> 64: the UBO limit), a spot, a directional, an unbounded point
    Rng rng;
    std::vector<Light> lights;
    for (int i = 0; i < 300; ++i)
        lights.push_back(Light::point({rng.range(-40.f, 40.f), rng.range(0.f, 8.f), rng.range(-80.f, 15.f)},
                                      {1.f, 0.9f, 0.8f}, 20.f, rng.range(2.f, 9.f)));
    lights.push_back(Light::spot({0.f, 6.f, 0.f}, {0.f, -1.f, -0.2f}, {1.f, 1.f, 1.f}, 40.f, 0.3f, 0.6f));
    lights.back().range = 12.f;
    lights.push_back(Light::directional({0.f, -1.f, -0.3f}, {1.f, 1.f, 0.9f}, 3.f));
    lights.push_back(Light::point({1.f, 1.f, 1.f}, {1.f, 0.f, 0.f}, 5.f, 0.f)); // range 0 = unbounded

    fuhglgraphics::render::LightClusters cl;
    fuhglgraphics::render::LightClusterConfig cfg;
    cl.build(lights, view, proj, zn, zf, W, H, cfg);
    CHECK(cl.lightCount() == 303);
    CHECK(cl.globalCount() == 2); // directional + unbounded point
    CHECK(cl.globals().size() == 2 && cl.globals()[0] == 301 && cl.globals()[1] == 302);
    CHECK(cl.nx() == 20 && cl.ny() == 12 && cl.nz() == 16);
    CHECK(cl.stats().clusters == 20 * 12 * 16);
    CHECK(cl.stats().entries > 0 && cl.stats().maxPerCluster < 303);

    // exactness: sample view-space points, find their cluster, compare with brute force
    // (a light whose sphere contains the point must be listed)
    const fuhgl::math::Mat4 invView = view.inverse();
    Rng rs;
    rs.s = 777u;
    int samples = 0, misses = 0, listed = 0;
    for (int it = 0; it < 4000; ++it) {
        const float depth = std::exp(rs.range(std::log(zn * 2.f), std::log(zf * 0.9f)));
        const float px = rs.range(0.f, static_cast<float>(W - 1)), py = rs.range(0.f, static_cast<float>(H - 1));
        const float ndcX = px / static_cast<float>(W) * 2.f - 1.f, ndcY = py / static_cast<float>(H) * 2.f - 1.f;
        const Vec4 pn = proj.inverse() * Vec4(ndcX, ndcY, -1.f, 1.f);
        const float s = depth / std::max(1e-9f, -pn.z / pn.w);
        const Vec4 pv(pn.x / pn.w * s, pn.y / pn.w * s, -depth, 1.f);
        const Vec4 pw = invView * pv;
        const int cid = cl.clusterAt(px, py, depth);
        const int cx = cid % cl.nx(), cy = (cid / cl.nx()) % cl.ny(), cz = cid / (cl.nx() * cl.ny());
        const std::vector<int> got = cl.lightsOf(cx, cy, cz);
        for (int i = 0; i < 301; ++i) {
            const Light& l = lights[static_cast<std::size_t>(i)];
            if (l.range <= 0.f) continue;
            const Vec3 d{pw.x - l.position.x, pw.y - l.position.y, pw.z - l.position.z};
            const bool reaches = d.x * d.x + d.y * d.y + d.z * d.z <= l.range * l.range;
            const bool in = std::binary_search(got.begin(), got.end(), i);
            if (reaches) {
                ++samples;
                if (!in) ++misses;
            }
            if (in) ++listed;
        }
    }
    CHECK(samples > 500);   // the test actually exercises lit points
    CHECK(misses == 0);     // conservative: never drops a light that reaches the point
    CHECK(listed > samples); // and culls: lists are supersets, not "all lights"
    CHECK(static_cast<float>(listed) / 4000.f < 40.f); // far below 301 lights per pixel

    // determinism: same input -> identical packed arrays
    fuhglgraphics::render::LightClusters cl2;
    cl2.build(lights, view, proj, zn, zf, W, H, cfg);
    CHECK(cl.lightTexels() == cl2.lightTexels() && cl.tableTexels() == cl2.tableTexels() &&
          cl.indexTexels() == cl2.indexTexels());

    // packing: light texels mirror the LightBlock layout; table offsets point into the list
    CHECK(cl.lightTexels().size() == 303u * 5u * 4u);
    CHECK_NEAR(cl.lightTexels()[0], lights[0].position.x, 1e-6f);
    CHECK_NEAR(cl.lightTexels()[3], lights[0].intensity, 1e-6f);
    CHECK_NEAR(cl.lightTexels()[4 * 3 + 3], lights[0].range, 1e-6f); // params0.w
    const std::size_t sp = 300u * 5u * 4u;                           // the spot
    CHECK_NEAR(cl.lightTexels()[sp + 4 * 4 + 0], std::cos(0.3f), 1e-6f);
    CHECK(cl.tableTexels().size() == static_cast<std::size_t>(cl.stats().clusters) * 4u);
    CHECK(cl.indexTexels()[0] == 301.f && cl.indexTexels()[1] == 302.f); // globals first
    long long sumCounts = 0;
    for (std::size_t c = 0; c < static_cast<std::size_t>(cl.stats().clusters); ++c) sumCounts += static_cast<long long>(cl.tableTexels()[c * 4 + 1]);
    CHECK(sumCounts == cl.stats().entries);

    // depth slices: monotonic, clamped, cover [zNear, zFar]
    CHECK(cl.sliceOf(0.01f) == 0 && cl.sliceOf(zn) == 0 && cl.sliceOf(zf) == 15 && cl.sliceOf(1e6f) == 15);
    int prev = 0;
    for (float z = zn; z < zf; z *= 1.07f) {
        const int sl = cl.sliceOf(z);
        CHECK(sl >= prev);
        prev = sl;
    }

    // maxLights caps in input order; an empty light list is valid
    fuhglgraphics::render::LightClusterConfig small;
    small.maxLights = 10;
    cl2.build(lights, view, proj, zn, zf, W, H, small);
    CHECK(cl2.lightCount() == 10 && cl2.globalCount() == 0);
    cl2.build({}, view, proj, zn, zf, W, H, cfg);
    CHECK(cl2.lightCount() == 0 && cl2.stats().entries == 0 && cl2.lightsOf(0, 0, 0).empty());

    // a light behind the camera / far away reaches no cluster
    std::vector<Light> far = {Light::point({0.f, 3.f, 500.f}, {1.f, 1.f, 1.f}, 10.f, 5.f)};
    cl2.build(far, view, proj, zn, zf, W, H, cfg);
    CHECK(cl2.stats().entries == 0);
}
