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
    // curtains store the sideways position in the normal's length: |n| = 1 + edge
    const fuhgl::math::Vec3 n{f[3], f[4], f[5]};
    const float nl = fuhgl::math::length(n);
    v.normal = nl > 1e-6f ? n / nl : n;
    v.edge = std::clamp(nl - 1.f, 0.f, 1.f);
    v.velocity = {f[6], f[7], f[8]};
    v.foam = f[9];
    v.depth = f[10];
    return v;
}

namespace {
float sstep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
} // namespace

float curtainFallTime(const fuhgl::math::Vec3& velocity) { return std::max(-velocity.y / kFlowGravity, 0.f); }

void animateCurtain(FlowWaterAnimation& anim, float t, float startTime, float stopTime) {
    const float r = std::max(anim.frontRagged, 1e-3f);
    // before the start nothing falls; the front then drops with the water (fall time = age)
    anim.curtainFront = t >= startTime ? t - startTime : -2.f * r;
    anim.curtainTail = (stopTime >= 0.f && t > stopTime) ? t - stopTime : 0.f;
}

float curtainCoverage(const FlowWaterAnimation& anim, float fallTime) {
    // must match flow_water.frag (without the ragged noise term)
    const float r = std::max(anim.frontRagged, 1e-3f);
    const float front = 1.f - sstep(anim.curtainFront - r, anim.curtainFront, fallTime);
    const float tail = anim.curtainTail > 0.f ? sstep(anim.curtainTail, anim.curtainTail + r, fallTime) : 1.f;
    return front * tail;
}

float flowDisplacement(const FlowWaterAnimation& anim, const fuhgl::math::Vec3& p,
                       const fuhgl::math::Vec3& vel, float foam, float time) {
    // must match flow_water.vert
    const float rate = std::clamp(anim.flowRate, 0.f, 2.f);
    if (!anim.curtain) {
        const float sw = std::sin(p.x * 1.7f + 1.3f * std::sin(p.z * 0.6f)) *
                         std::sin(p.z * 1.9f + 1.1f * std::sin(p.x * 0.5f)) *
                         (0.75f + 0.25f * std::sin(time * 2.3f + p.x * 0.4f + p.z * 0.3f));
        return anim.standingWaves * std::clamp(foam, 0.f, 1.f) * rate * sw;
    }
    const float tf = curtainFallTime(vel);
    const float hl = std::sqrt(vel.x * vel.x + vel.z * vel.z);
    const float s = hl > 1e-4f ? (-p.x * vel.z + p.z * vel.x) / hl : p.x; // across the sheet
    const float e = time - tf; // when this water left the lip: disturbances fall with it
    const float w = 0.6f * std::sin(e * 5.3f + s * 0.9f) + 0.4f * std::sin(e * 2.1f - s * 1.7f + 1.3f);
    return anim.curtainWobble * std::min(rate, 1.5f) * std::min(tf * 2.f, 1.f) * (1.f + tf) * w;
}

} // namespace fuhglgraphics::water
