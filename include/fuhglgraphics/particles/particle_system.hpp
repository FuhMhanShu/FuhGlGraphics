#pragma once

/// @file particle_system.hpp
/// @brief G5 — GPU particle system on FuhGLCore's compute pattern (like GpuCuller, F34):
/// emitter + integrate compute shaders over an SSBO of particle structs, rendered as
/// instanced camera-facing billboards (the SSBO is simultaneously the divisor-1 instance
/// attribute buffer). GL >= 4.3 uses the compute path (gpu() == true); on GL 3.3–4.2 the
/// same simulation runs on the CPU (CpuSim) and is uploaded as instance data — F39-style
/// graceful fallback, toggleable via render::Effect::Particles.
///
/// Integration into the G3 renderer: Scene::fillFrame() collects ParticleEmitterComponent
/// systems into FrameData::particleSystems; DeferredRenderer::render(..., &particleSystems)
/// draws them in a "particles" post pass (additive or alpha blend, depth-tested against the
/// G-buffer depth, soft particle fade) between the lighting and the TAA pass.
/// Forward clients can instead call drawForwardParticles() into their existing
/// color/depth target after opaque rendering (no sampled depth texture needed).
///
/// Conventions like the rest of the repo: PIMPL, movable, no exceptions (bool + log),
/// namespace fuhglgraphics::particles.

#include <fuhgl/cam/camera.hpp>
#include <fuhgl/math.hpp>

#include <array>
#include <cmath>
#include <initializer_list>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace fuhgl { class Texture; }

namespace fuhglgraphics::particles {

/// @brief Blend mode of the billboard pass.
enum class BlendMode {
    Additive = 0, ///< glBlendFunc(ONE, ONE) — sparks, fire, glow
    Alpha = 1,    ///< glBlendFunc(SRC_ALPHA, ONE_MINUS_SRC_ALPHA) — smoke, fog
};

/// One normalized particle-age key, from birth (0) to death (1).
struct ParticleCurveKey {
    float progress = 0.f;
    float factor = 1.f;
};

/// @brief Bounded, validated piecewise-linear multiplier over individual particle age.
/// Empty means a constant factor of 1. No allocations or per-particle storage.
/// Invalid replacements leave the previous curve unchanged.
class ParticleLifetimeCurve {
public:
    static constexpr std::size_t maxKeys = 16;

    bool setKeys(const ParticleCurveKey* keys, std::size_t count) noexcept {
        if (count == 0) { count_ = 0; return true; }
        if (!keys || count < 2 || count > maxKeys ||
            keys[0].progress != 0.f || keys[count - 1].progress != 1.f) return false;
        for (std::size_t i = 0; i < count; ++i) {
            const auto& key = keys[i];
            if (!std::isfinite(key.progress) || !std::isfinite(key.factor) ||
                key.progress < 0.f || key.progress > 1.f ||
                key.factor < 0.f || key.factor > 1.f ||
                (i > 0 && key.progress <= keys[i - 1].progress)) return false;
        }
        // Copy only after validating every key, including when input aliases this curve.
        for (std::size_t i = 0; i < count; ++i) keys_[i] = keys[i];
        count_ = count;
        return true;
    }
    bool setKeys(std::initializer_list<ParticleCurveKey> keys) noexcept {
        return setKeys(keys.begin(), keys.size());
    }

    std::size_t size() const noexcept { return count_; }
    const std::array<ParticleCurveKey, maxKeys>& keys() const noexcept { return keys_; }

    /// CPU reference for the shared billboard shader. Clamp finite age to [0,1];
    /// non-finite age (not a valid live particle) returns the neutral factor.
    float sample(float progress) const noexcept {
        if (count_ == 0 || !std::isfinite(progress)) return 1.f;
        if (progress <= 0.f) return keys_[0].factor;
        if (progress >= 1.f) return keys_[count_ - 1].factor;
        for (std::size_t i = 1; i < count_; ++i) {
            const auto& next = keys_[i];
            if (progress <= next.progress) {
                const auto& previous = keys_[i - 1];
                const float weight = (progress - previous.progress) / (next.progress - previous.progress);
                return previous.factor + (next.factor - previous.factor) * weight;
            }
        }
        return keys_[count_ - 1].factor;
    }

private:
    std::array<ParticleCurveKey, maxKeys> keys_{};
    std::size_t count_ = 0;
};

/// One RGB multiplier at a normalized particle age. Channels are linear factors,
/// not replacement colors or alpha values.
struct ParticleColorCurveKey {
    float progress = 0.f;
    fuhgl::math::Vec3 factor{1.f};
};

/// @brief Bounded piecewise-linear RGB envelope, independent of size and opacity.
/// The neutral empty curve is white (1,1,1). A black factor does not remove alpha.
/// Like ParticleLifetimeCurve, validation is atomic and storage is allocation-free.
class ParticleColorCurve {
public:
    static constexpr std::size_t maxKeys = ParticleLifetimeCurve::maxKeys;

    bool setKeys(const ParticleColorCurveKey* keys, std::size_t count) noexcept {
        if (count == 0) { count_ = 0; return true; }
        if (!keys || count < 2 || count > maxKeys ||
            keys[0].progress != 0.f || keys[count - 1].progress != 1.f) return false;
        const auto normalized = [](float value) {
            return std::isfinite(value) && value >= 0.f && value <= 1.f;
        };
        for (std::size_t i = 0; i < count; ++i) {
            const auto& key = keys[i];
            if (!normalized(key.progress) || !normalized(key.factor.x) ||
                !normalized(key.factor.y) || !normalized(key.factor.z) ||
                (i > 0 && key.progress <= keys[i - 1].progress)) return false;
        }
        // Validate every key before modifying the previous curve.
        for (std::size_t i = 0; i < count; ++i) keys_[i] = keys[i];
        count_ = count;
        return true;
    }
    bool setKeys(std::initializer_list<ParticleColorCurveKey> keys) noexcept {
        return setKeys(keys.begin(), keys.size());
    }

    std::size_t size() const noexcept { return count_; }
    const std::array<ParticleColorCurveKey, maxKeys>& keys() const noexcept { return keys_; }

    /// CPU reference matching the billboard's channel-wise linear interpolation.
    fuhgl::math::Vec3 sample(float progress) const noexcept {
        if (count_ == 0 || !std::isfinite(progress)) return fuhgl::math::Vec3(1.f);
        if (progress <= 0.f) return keys_[0].factor;
        if (progress >= 1.f) return keys_[count_ - 1].factor;
        for (std::size_t i = 1; i < count_; ++i) {
            const auto& next = keys_[i];
            if (progress <= next.progress) {
                const auto& previous = keys_[i - 1];
                const float weight = (progress - previous.progress) / (next.progress - previous.progress);
                return previous.factor + (next.factor - previous.factor) * weight;
            }
        }
        return keys_[count_ - 1].factor;
    }

private:
    std::array<ParticleColorCurveKey, maxKeys> keys_{};
    std::size_t count_ = 0;
};

/// @brief Emitter parameters (all in world units / seconds).
struct EmitterConfig {
    fuhgl::math::Vec3 position{0.f, 1.f, 0.f};   ///< emitter origin
    fuhgl::math::Vec3 spawnBox{0.f, 0.f, 0.f};   ///< G38: half extents of a box around `position`
                                                 ///< particles spawn uniformly in (0 = point emitter);
                                                 ///< e.g. a rain volume around the camera
    fuhgl::math::Vec3 direction{0.f, 1.f, 0.f};  ///< emission cone axis (normalized on use)
    float speed = 2.f;        ///< initial speed along the cone
    float spread = 0.4f;      ///< random velocity offset (cone width factor)
    float rate = 80.f;        ///< emitted particles per second
    float lifetime = 2.f;     ///< seconds (each particle gets lifetime * [0.5, 1.5])
    float size = 0.12f;       ///< billboard world size at birth
    float grow = 0.25f;       ///< size growth per second of age (smoke expands)
    fuhgl::math::Vec3 color{1.f, 0.75f, 0.35f};
    float alpha = 0.7f;
    float gravity = -0.5f;    ///< y acceleration applied in integrate
    fuhgl::math::Vec3 wind{0.f, 0.f, 0.f}; ///< constant acceleration
    float drag = 0.5f;        ///< exponential velocity damping (1/s)
    unsigned seed = 7u;       ///< deterministic per-particle randomness
    BlendMode blend = BlendMode::Additive;
    bool flame = false;       ///< G35: render billboards as animated teardrop flames
                              ///< (fbm-flicker + white->orange->red heat ramp in the FS)
                              ///< instead of round soft sprites; the VS stretches them
                              ///< vertically. Embers/sparks stay plain additive sprites.
    float temperature = 0.f;  ///< G44: > 0 = physically colored by blackbody radiation (K):
                              ///< embers/sparks cool from `temperature` to ~45 % of it over
                              ///< their life (color + brightness from render::blackbodyRgb /
                              ///< blackbodyLuminance, `color` becomes a gain); flame sprites map
                              ///< their heat ramp onto ambient..temperature instead of a fixed palette
    float streak = 0.f;       ///< G38: > 0 renders velocity-aligned streaks of length
                              ///< |velocity| * streak (a camera exposure time in seconds,
                              ///< e.g. 0.02 for rain); `size` is then the streak width.
    float volume = 0.f;       ///< > 0 = every billboard is a small cloud instead of a flat sprite: noise is
                              ///< marched through a sphere of this density (about 3 thin .. 9 thick), lit by
                              ///< setCloudLight() and shaded by itself. For explosions, smoke, dust; blend Alpha.
    float heat = 0.f;         ///< with `volume`: glows like fire at birth (1 = nearly white) and cools to smoke
    ParticleLifetimeCurve sizeOverLife{}; ///< optional factor on current billboard size (including grow).
                                          ///< Evaluated at each particle's normalized age in the
                                          ///< shared vertex shader. 0 hides it, not kills it.
                                          ///< Streak exposure length still follows velocity.
    ParticleLifetimeCurve alphaOverLife{}; ///< optional factor on each particle's stored birth alpha.
                                           ///< Applies on top of existing life/depth/distance fades
                                           ///< in additive and alpha passes, including flames and clouds.
                                           ///< Empty is 1; zero hides without changing simulation.
    ParticleColorCurve colorOverLife{}; ///< optional RGB multiplier after legacy billboard shading
                                        ///< (including thermal and cloud light), before blending.
                                        ///< Empty is white, independent of birth color and alpha.
};

/// Maximum supported slots per system (64 MiB of particle attributes).
inline constexpr int maxParticleCapacity = 1'048'576;

/// @brief Pure CPU simulation core — the same math as the integrate/emit compute shaders,
/// without any GL dependency (unit-testable headless). Used as the GL < 4.3 fallback.
struct CpuSim {
    struct Particle {
        fuhgl::math::Vec3 pos{0.f}, vel{0.f};
        float life = 0.f, maxLife = 1.f, size = 0.f;
        fuhgl::math::Vec3 color{1.f};
        float alpha = 1.f;
        float seed = 0.f; ///< G35: per-particle random seed, uploaded as aMaxLife.y (flame flicker)
    };
    std::vector<Particle> particles; ///< alive particles (life > 0), compacted on integrate
    float emitAcc = 0.f;             ///< fractional emission accumulator
    unsigned rng = 0;

    explicit CpuSim(unsigned seed = 1u) : rng(seed ? seed : 1u) {}
    /// @brief Clears live particles, fractional emission and RNG; retains vector storage.
    void reset(unsigned seed);
    /// @brief Emits rate*dt (fractionally accumulated), dropping requests above the
    /// available capacity. Excess whole particles never become a future backlog.
    void emit(const EmitterConfig& cfg, float dt, int capacity = maxParticleCapacity);
    /// @brief Adds a one-shot integer birth request to the normal rate for this
    /// step. Nonpositive counts are ignored; capacity clamps the combined
    /// births. No burst is queued, including on an invalid time or lifetime.
    void emit(const EmitterConfig& cfg, float dt, int capacity, int burstCount);
    /// @brief Advances all particles by dt (gravity, wind, drag, aging) and compacts dead ones.
    void integrate(const EmitterConfig& cfg, float dt);
    int alive() const;

private:
    float nextRand(); ///< deterministic LCG in [0, 1)
};

/// @brief One GPU/CPU particle system (PIMPL, movable). create() needs a current GL
/// context: on GL >= 4.3 it builds the SSBO + compute shaders + instanced-billboard
/// program (gpu() == true); otherwise it falls back to the CPU sim + a dynamic instance
/// VBO (gpu() == false). update(dt) emits + integrates; the DeferredRenderer's
/// "particles" pass calls beginPass()/drawPass().
class ParticleSystem {
public:
    ParticleSystem();
    ~ParticleSystem();

    ParticleSystem(const ParticleSystem&) = delete;
    ParticleSystem& operator=(const ParticleSystem&) = delete;
    ParticleSystem(ParticleSystem&&) noexcept;
    ParticleSystem& operator=(ParticleSystem&&) noexcept;

    /// @brief Creates the system for 1..maxParticleCapacity slots (SSBO/VBO + shaders).
    /// Requires the owning current GL context, including for recreation/destruction.
    bool create(int maxParticles, const EmitterConfig& cfg);
    /// @brief Reuses all GL resources in the same current context, with unchanged
    /// capacity and backend. Clears all slots/counters, time and random state, and
    /// installs cfg. False on an unready system or GL failure; never draw stale data
    /// after a failed clear. Unlike setEmitter(), this starts a new simulation.
    bool reset(const EmitterConfig& cfg);
    bool isReady() const { return impl_ && ready_; }
    bool gpu() const { return isReady() && gpu_; } ///< true: compute path (GL >= 4.3)
    int maxParticles() const { return isReady() ? maxParticles_ : 0; }

    /// @brief Light on clouds (EmitterConfig::volume): direction toward it, its colour, and what comes from all sides.
    /// `glow` scales the fire of EmitterConfig::heat, e.g. down when the picture is exposed for the night.
    void setCloudLight(const fuhgl::math::Vec3& toLight, const fuhgl::math::Vec3& color, const fuhgl::math::Vec3& ambient, float glow = 1.f) {
        cloudToLight_ = toLight; cloudLight_ = color; cloudAmbient_ = ambient; cloudGlow_ = glow;
    }
    /// Updates the emitter without restarting its live simulation. Visual lifetime
    /// curves apply to all its current particles, as well as future births.
    void setEmitter(const EmitterConfig& cfg);
    const EmitterConfig& emitter() const { return emitter_; }

    /// Optional borrowed, complete RGBA8 2D color texture in the same GL context.
    /// Multiplies the existing billboard RGB and opacity using normalized UVs.
    /// The caller owns the texture, keeps it alive and never samples an attached
    /// draw-target image. Set nullptr to return to the sampler-free legacy sprite.
    /// First non-null call lazily builds both textured variants; failure leaves the
    /// previous selection unchanged. No simulation reset, ownership or upload.
    /// Call between passes (never between begin*Pass and drawPass).
    /// create/reset clear the selection so a recycled system cannot inherit it.
    bool setSpriteTexture(const fuhgl::Texture* texture);
    const fuhgl::Texture* spriteTexture() const;

    /// @brief Emits + integrates one step (GPU: compute dispatch; CPU: CpuSim).
    void update(float dt);
    /// @brief Emits the rate plus burstCount births, then integrates the step.
    /// The count applies only to this call with finite positive dt and a valid
    /// emitter lifetime. Negative counts are treated as zero. The normal rate
    /// accumulator is unchanged by the burst itself. The combined count is
    /// bounded: CPU drops births above free slots; GPU may recycle live slots.
    /// No deferred burst, resource reset or emitter configuration change.
    void update(float dt, int burstCount);
    /// @brief Accumulated simulation time in seconds (drives the flame flicker uniform).
    float time() const { return isReady() ? time_ : 0.f; }
    /// @brief Alive particle count (exact on CPU; GPU reads the atomic counter back).
    int aliveCount();

    /// @brief Binds the billboard program and sets the per-pass uniforms (call once per
    /// frame inside the renderer's particles pass, before drawPass()).
    void beginPass(const fuhgl::Camera& camera, float aspect, int viewportW, int viewportH,
                   int depthTexUnit) const;
    /// @brief Binds the forward billboard variant. It does not declare or sample
    /// a scene-depth texture; hardware depth testing against the bound target
    /// provides occlusion. Prefer drawForwardParticles() to set rendering state.
    void beginForwardPass(const fuhgl::Camera& camera, float aspect) const;
    /// @brief Draws all particles as instanced billboards (blend func set by the caller
    /// according to blendMode()).
    void drawPass() const;

private:
    /// Shared simulation/visual parameters; only the deferred program uses
    /// viewport and sampled scene depth.
    void setBillboardUniforms(const fuhgl::Camera& camera, float aspect, bool forward) const;
    struct Impl;
    std::unique_ptr<Impl> impl_;
    EmitterConfig emitter_;
    int maxParticles_ = 0;
    bool ready_ = false;
    bool gpu_ = false;
    fuhgl::math::Vec3 cloudToLight_{0.35f, 0.85f, 0.4f}, cloudLight_{0.75f, 0.72f, 0.66f}, cloudAmbient_{0.34f, 0.36f, 0.42f};
    float cloudGlow_ = 1.f;
    float time_ = 0.f; ///< G35: total simulated seconds, forwarded as uTime to the billboard FS
};

/// Draw ready systems in caller-provided order into the currently bound
/// framebuffer, after opaque rendering and before overlays. A conventional
/// depth attachment and the caller's viewport are required. Uses LEQUAL,
/// no depth writes, additive/alpha blending and no culling. Restores the
/// program, VAO, depth, blend and cull state it changes. Does not bind a target,
/// clear, simulate or run a post-processing chain. Alpha systems are not sorted;
/// supply back-to-front order where needed. Returns number of drawn systems.
/// Empty input or invalid aspect returns 0 without touching GL.
std::size_t drawForwardParticles(const fuhgl::Camera& camera, float aspect,
                                 const std::vector<const ParticleSystem*>& systems);

} // namespace fuhglgraphics::particles
