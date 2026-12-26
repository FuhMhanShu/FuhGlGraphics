#pragma once

/// @file gpu_profiler.hpp
/// @brief Frame profiler (Milestone A / phase 5): nested named scopes with CPU time and —
/// when the context supports timer queries — GPU time, plus per-frame render counters.
///
/// - GPU times come from GL_TIMESTAMP query pairs (glQueryCounter, core since GL 3.3), so
///   scopes may nest. Results are read back without stalling: each frame owns one slot of a
///   small ring (`framesInFlight`, default 3) and is resolved when its slot comes round
///   again. `latest()` therefore lags the current frame by up to framesInFlight-1 frames.
/// - Every scope also opens a KHR_debug group (glPushDebugGroup), so RenderDoc / Nsight
///   captures show the same tree. No-op when the driver lacks KHR_debug.
/// - Without a GL context (create(false) or no timer queries) the profiler still records
///   the CPU times — that is what the unit tests use.
/// - Disabled (setEnabled(false)) every call is a cheap early-out.
///
/// The profiler is Qt-free; the editor/HUD/MCP read `latest()` / `averages()`.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::render {

/// @brief Per-frame render counters (filled by the renderer, reset in beginFrame()).
struct FrameCounters {
    std::uint32_t drawCalls = 0;      ///< geometry draw calls (G-buffer, reflection, shadows excluded)
    std::uint64_t triangles = 0;      ///< triangles submitted by those draw calls (x instances)
    std::uint32_t instances = 0;      ///< instances submitted (1 per non-instanced draw)
    std::uint32_t passesRun = 0;      ///< post-graph passes executed
    std::uint32_t passesSkipped = 0;  ///< post-graph passes disabled this frame
    std::uint32_t materialSlots = 0;  ///< B2: distinct material blocks uploaded (incl. default)
    std::uint32_t instanceBatches = 0; ///< C1: culled instance batches drawn
    std::uint32_t shadowBatchInstances = 0; ///< P5: batch instances submitted to the shadow pass
    std::uint32_t shadowItems = 0; ///< draws of all cascades together (Effect::ShadowCulling)
};

/// @brief One resolved scope of a frame (pre-order: parents before their children).
struct ProfileScope {
    std::string name;
    int depth = 0;        ///< nesting depth (0 = top level)
    int parent = -1;      ///< index of the parent scope in FrameProfile::scopes, -1 = none
    double cpuMs = 0.0;   ///< CPU wall time between push() and pop()
    double gpuMs = -1.0;  ///< GPU time between the two timestamps; -1 = unavailable
};

/// @brief A complete frame: total times, scopes and counters.
struct FrameProfile {
    std::uint64_t frame = 0;  ///< frame number (beginFrame() count, starting at 1)
    double cpuMs = 0.0;       ///< beginFrame() .. endFrame()
    double gpuMs = -1.0;      ///< first .. last GPU timestamp of the frame; -1 = unavailable
    std::vector<ProfileScope> scopes;
    FrameCounters counters;
    bool valid() const { return frame != 0; }
    /// @brief First scope named `name`, nullptr when absent.
    const ProfileScope* find(const std::string& name) const;
};

/// @brief Windowed statistics of one scope name over the last `window` resolved frames.
struct ScopeAverage {
    std::string name;
    int depth = 0;
    double cpuMs = 0.0;     ///< mean CPU time over the window
    double gpuMs = -1.0;    ///< mean GPU time over the window's available samples, -1 = none
    double cpuMaxMs = 0.0;  ///< worst CPU time in the window
    double gpuMaxMs = -1.0; ///< worst GPU time in the window
    std::uint32_t samples = 0; ///< total samples seen (not capped by the window)
};

/// @brief Folds resolved frames into per-name moving averages over a fixed window (pure CPU,
/// deterministic — unit-testable). A window (not an exponential average) lets one-off
/// spikes such as first-use shader compilation drop out after `window` frames.
class ProfileAccumulator {
public:
    explicit ProfileAccumulator(std::size_t window = 32) : window_(window ? window : 1) {}
    void add(const FrameProfile& frame);
    void clear() { scopes_.clear(); history_.clear(); frameStats_ = ScopeAverage{}; frameHistory_ = Samples{}; frames_ = 0; }
    const std::vector<ScopeAverage>& scopes() const { return scopes_; }
    const ScopeAverage* find(const std::string& name) const;
    double frameCpuMs() const { return frameStats_.cpuMs; }
    double frameGpuMs() const { return frameStats_.gpuMs; }
    std::uint32_t frames() const { return frames_; }
    std::size_t window() const { return window_; }

private:
    struct Samples { std::vector<double> cpu, gpu; std::size_t next = 0; };
    void update(ScopeAverage& out, Samples& h, double cpu, double gpu);
    std::size_t window_;
    std::vector<ScopeAverage> scopes_; ///< first-seen order
    std::vector<Samples> history_;     ///< parallel to scopes_
    ScopeAverage frameStats_;
    Samples frameHistory_;
    std::uint32_t frames_ = 0;
};

/// @brief Frame profiler (PIMPL; GL objects live in the Impl). Non-copyable, movable.
class GpuProfiler {
public:
    GpuProfiler();
    ~GpuProfiler();
    GpuProfiler(const GpuProfiler&) = delete;
    GpuProfiler& operator=(const GpuProfiler&) = delete;
    GpuProfiler(GpuProfiler&&) noexcept;
    GpuProfiler& operator=(GpuProfiler&&) noexcept;

    /// @brief Prepares the frame ring. `useGl` = true needs a current GL context and turns on
    /// GPU timing when the loader has timer queries; false = CPU timing only (no GL calls).
    void create(bool useGl, int framesInFlight = 3);
    /// @brief Releases the GL queries (call with the context current). Safe to call twice.
    void destroy();

    void setEnabled(bool on) { enabled_ = on; }
    bool enabled() const { return enabled_; }
    /// @brief True when GPU times are measured (timer queries available + created with GL).
    bool gpuTimingAvailable() const;
    /// @brief Also emit KHR_debug groups per scope (default on; harmless without KHR_debug).
    void setDebugGroups(bool on) { debugGroups_ = on; }

    void beginFrame();
    void endFrame();
    /// @brief Opens a nested scope (CPU + GPU timestamp + debug group). `name` is copied.
    void push(const char* name);
    void pop();

    /// @brief Counters of the frame being recorded (renderer increments these).
    FrameCounters& counters() { return current_; }

    /// @brief Most recent fully resolved frame (invalid until one is available).
    const FrameProfile& latest() const { return latest_; }
    /// @brief Rolling averages over all resolved frames.
    const ProfileAccumulator& averages() const { return averages_; }
    /// @brief Blocks until all in-flight frames are resolved (tests / screenshots).
    void flush();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    bool enabled_ = true;
    bool debugGroups_ = true;
    FrameCounters current_;
    FrameProfile latest_;
    ProfileAccumulator averages_;
};

/// @brief RAII scope: push() in the constructor, pop() in the destructor. A null profiler
/// is allowed (no-op), so call sites need no branch.
class ProfileScopeGuard {
public:
    ProfileScopeGuard(GpuProfiler* p, const char* name) : p_(p) { if (p_) p_->push(name); }
    ~ProfileScopeGuard() { if (p_) p_->pop(); }
    ProfileScopeGuard(const ProfileScopeGuard&) = delete;
    ProfileScopeGuard& operator=(const ProfileScopeGuard&) = delete;

private:
    GpuProfiler* p_;
};

/// @brief Human-readable tree ("Frame 12  cpu 3.10 ms  gpu 2.40 ms\n  gbuffer ...").
std::string formatFrameProfile(const FrameProfile& frame);
/// @brief Compact JSON object (frame, cpuMs, gpuMs, counters, scopes[]) — for MCP/editor.
std::string frameProfileToJson(const FrameProfile& frame);

} // namespace fuhglgraphics::render
