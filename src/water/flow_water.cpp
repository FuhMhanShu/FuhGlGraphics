#include <fuhglgraphics/water/flow_water.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::water {

FlowPhase flowPhase(float t, float cycle) {
    FlowPhase ph;
    const float c = std::max(cycle, 1e-3f);
    const float f0 = t / c - std::floor(t / c);    // 0..1
    const float f1 = f0 + 0.5f - std::floor(f0 + 0.5f); // half a cycle later
    ph.offset0 = f0 * c;
    ph.offset1 = f1 * c;
    // triangle weights: a phase is invisible (weight 0) exactly when it wraps around
    ph.weight0 = 1.f - std::fabs(2.f * f0 - 1.f);
    ph.weight1 = 1.f - ph.weight0;
    return ph;
}

FlowVertex flowVertex(const fuhgl::render::MeshData& mesh, std::size_t index) {
    FlowVertex v;
    const std::size_t o = index * fuhgl::render::MeshData::kFloatsPerVertex;
    if (o + 10 >= mesh.vertices.size()) return v;
    const float* f = mesh.vertices.data() + o;
    v.pos = {f[0], f[1], f[2]};
    v.normal = {f[3], f[4], f[5]};
    v.velocity = {f[6], f[7], f[8]};
    v.foam = f[9];
    v.depth = f[10];
    return v;
}

} // namespace fuhglgraphics::water
