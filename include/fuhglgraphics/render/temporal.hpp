#pragma once

/// @file temporal.hpp
/// @brief Shared temporal state of the deferred renderer (rendering 2.0, temporal framework).
/// One place owns everything frame-to-frame effects need: the frame counter (jitter / noise
/// rotation sequence), the previous (jittered) view-projection matrix for reprojection and
/// motion vectors, the "history is valid" flag, and the reasons history was dropped. TAA
/// uses it today; any effect with a feedback resource (render graph `feedback = true`) can
/// query `valid()` / `prevViewProj()` instead of keeping its own bookkeeping. Pure CPU, no GL.
///
/// Camera cuts are detected automatically (`observeCamera`): a teleport or a violent turn
/// between two frames makes the old image meaningless and would ghost into the new one for a
/// second, so the history is dropped (the next frame starts at frame 0 = alpha 1).

#include <fuhgl/math.hpp>

namespace fuhglgraphics::render {

enum class TemporalReset : int {
    None = 0,
    Manual,    ///< resetTemporalHistory() (time-of-day jump, scene swap, ...)
    Resize,    ///< targets recreated (resize, render scale, post-pass / reflection scale change)
    CameraCut, ///< automatic: position / view-direction jump between two frames
    Disabled,  ///< the temporal effect was switched off
    Count
};

struct TemporalConfig {
    bool detectCuts = true;      ///< drop the history on a detected camera cut
    float cutDistance = 100.f;   ///< world units the eye may move in one frame
    float cutAngleDeg = 75.f;    ///< degrees the view direction may turn in one frame
};

class TemporalHistory {
public:
    /// @brief Frames accumulated since the last reset (TAA jitter index); 0 = no history.
    unsigned frameIndex() const { return frameIndex_; }
    /// @brief True when there is a previous frame to blend with / reproject from.
    bool valid() const { return frameIndex_ > 0; }
    /// @brief View-projection (incl. jitter) of the previous frame; identity after a reset.
    const fuhgl::math::Mat4& prevViewProj() const { return prevViewProj_; }

    void setPrevViewProj(const fuhgl::math::Mat4& vp) { prevViewProj_ = vp; }
    /// @brief One more frame accumulated (call once per rendered frame with a temporal effect).
    void advance() { ++frameIndex_; }

    /// @brief Drops the history. Counts the reason; a reset of an already empty history
    /// (frame 0, identity matrix) is a no-op and is not counted.
    void reset(TemporalReset why);
    /// @brief Compares this frame's camera with the previous observation; returns true (and
    /// resets with CameraCut) when it jumped. `forward` need not be normalized.
    bool observeCamera(const fuhgl::math::Vec3& eye, const fuhgl::math::Vec3& forward, const TemporalConfig& cfg);

    TemporalReset lastReset() const { return last_; }
    /// @brief How many times the history was dropped for `why` (telemetry / tests).
    unsigned resetCount(TemporalReset why) const { return counts_[static_cast<int>(why)]; }

private:
    unsigned frameIndex_ = 0;
    fuhgl::math::Mat4 prevViewProj_{};
    fuhgl::math::Vec3 lastEye_{0.f}, lastForward_{0.f, 0.f, -1.f};
    bool haveCamera_ = false;
    TemporalReset last_ = TemporalReset::None;
    unsigned counts_[static_cast<int>(TemporalReset::Count)] = {};
};

} // namespace fuhglgraphics::render
