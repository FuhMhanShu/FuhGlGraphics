#include <fuhglgraphics/render/temporal.hpp>

#include <cmath>

namespace fuhglgraphics::render {

void TemporalHistory::reset(TemporalReset why) {
    const bool wasEmpty = frameIndex_ == 0;
    frameIndex_ = 0;
    prevViewProj_ = fuhgl::math::Mat4{};
    haveCamera_ = false; // the next observation starts a new baseline
    if (wasEmpty && why != TemporalReset::Manual) return; // nothing to drop
    last_ = why;
    ++counts_[static_cast<int>(why)];
}

bool TemporalHistory::observeCamera(const fuhgl::math::Vec3& eye, const fuhgl::math::Vec3& forward, const TemporalConfig& cfg) {
    const float fl = std::sqrt(forward.x * forward.x + forward.y * forward.y + forward.z * forward.z);
    const fuhgl::math::Vec3 f = fl > 1e-12f ? fuhgl::math::Vec3{forward.x / fl, forward.y / fl, forward.z / fl} : lastForward_;
    bool cut = false;
    if (cfg.detectCuts && haveCamera_ && valid()) {
        const float dx = eye.x - lastEye_.x, dy = eye.y - lastEye_.y, dz = eye.z - lastEye_.z;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float cosA = f.x * lastForward_.x + f.y * lastForward_.y + f.z * lastForward_.z;
        const float cosLimit = std::cos(cfg.cutAngleDeg * 3.14159265358979f / 180.f);
        cut = dist > cfg.cutDistance || cosA < cosLimit;
    }
    lastEye_ = eye;
    lastForward_ = f;
    if (cut) {
        reset(TemporalReset::CameraCut);
        haveCamera_ = true; // keep tracking from the new pose
        lastEye_ = eye;
        lastForward_ = f;
    } else {
        haveCamera_ = true;
    }
    return cut;
}

} // namespace fuhglgraphics::render
