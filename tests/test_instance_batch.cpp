// Unit test for the Milestone C1 CPU frustum test of instance batches (pure, no GL).

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/render/instance_batch.hpp>

#include <fuhgl/math.hpp>

#include <vector>

using namespace fuhglgraphics::render;
namespace m = fuhgl::math;

void runInstanceBatchTests() {
    const m::Mat4 vp = m::perspective(m::radians(60.f), 1.f, 0.1f, 100.f) *
                       m::lookAt({0.f, 0.f, 0.f}, {0.f, 0.f, -1.f}, {0.f, 1.f, 0.f});
    std::vector<m::Mat4> world = {
        m::translate({0.f, 0.f, -10.f}),   // 0: in front -> visible
        m::translate({0.f, 0.f, 10.f}),    // 1: behind -> culled
        m::translate({50.f, 0.f, -10.f}),  // 2: far right -> culled
        m::translate({0.f, 0.f, -200.f}),  // 3: beyond far plane -> culled
        m::translate({6.2f, 0.f, -10.f}),  // 4: just outside the edge, but the sphere overlaps -> visible
        m::translate({0.f, 0.f, -10.f}) * m::scale({0.01f, 0.01f, 0.01f}), // 5: tiny, inside -> visible
    };
    std::vector<int> vis;
    InstanceBatch::cullSpheres(vp, world.data(), static_cast<int>(world.size()), {0.f, 0.f, 0.f, 1.f}, vis);
    CHECK((vis == std::vector<int>{0, 4, 5}));
    InstanceBatch::cullSpheres(vp, world.data(), 0, {0.f, 0.f, 0.f, 1.f}, vis);
    CHECK(vis.empty());
    // a batch without GL is inert
    InstanceBatch b;
    CHECK(b.path() == InstanceBatch::Path::None && b.instanceCount() == 0);
    b.setTransforms(world.data(), 3);
    CHECK(b.instanceCount() == 0);
}
