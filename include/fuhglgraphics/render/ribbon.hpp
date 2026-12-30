#pragma once

/// @file ribbon.hpp
/// @brief Bounded world-space ribbon/beam geometry and an unlit transparent pass.
/// The caller supplies the path (two points for a beam), lifetime and draw order.

#include <fuhgl/math.hpp>

#include <array>
#include <cstddef>
#include <memory>

namespace fuhgl { class Camera; class Texture; }

namespace fuhglgraphics::render {

inline constexpr std::size_t maxRibbonPoints = 128;

struct RibbonPoint {
    fuhgl::math::Vec3 position{};
    float width = 0.1f;                         ///< full world-space width, including zero
    fuhgl::math::Vec4 color{1.f, 1.f, 1.f, 1.f}; ///< straight RGBA, each channel in [0,1]
};

struct RibbonVertex {
    fuhgl::math::Vec3 position;
    fuhgl::math::Vec4 color;
    fuhgl::math::Vec2 uv; ///< u = normalized arc length, v = across width
};

/// @brief GL-free triangle strip, two shared vertices per distinct path point.
/// Consecutive points closer than 1e-5 world units are skipped (first wins).
/// Position components must be in [-1e6,1e6], width in [0,1e4].
/// viewDirection is the camera's world-space backward axis (nonzero, finite).
/// Joins use the averaged unit tangent, without unbounded miter extension;
/// tight reversals may overlap. The side is kept continuous across joins.
/// Every call clears the active vertex count, including invalid input.
/// Valid but empty/degenerate paths return true with vertexCount == 0.
struct RibbonGeometry {
    std::array<RibbonVertex, 2 * maxRibbonPoints> vertices{};
    std::size_t vertexCount = 0;
    bool build(const RibbonPoint* points, std::size_t count,
               const fuhgl::math::Vec3& viewDirection);
};

enum class RibbonBlend { Alpha, Additive };

/// Borrowed draw description; the point array and optional texture must outlive the draw/frame.
struct RibbonDraw {
    const RibbonPoint* points = nullptr;
    std::size_t count = 0;
    RibbonBlend blend = RibbonBlend::Alpha;
    const fuhgl::Texture* texture = nullptr; ///< complete RGBA8 Tex2D in the same context
};

/// Deferred frames draw at most this many descriptions, in supplied order.
inline constexpr std::size_t maxFrameRibbons = 64;

/// @brief One context-owned shader/VAO/VBO for arbitrarily many sequential ribbons.
/// Create once on the render thread; destroy before the owning GL context.
/// Draw into a caller-bound color + depth target after opaque rendering (LDR
/// forward or lit HDR target), or sample unattached scene depth in a color-only
/// pass. No framebuffer ownership, history or automatic sorting/simulation.
/// A soft transverse edge is built in. Optional straight-RGBA textures modulate
/// the existing normalized arc-length/across-width UVs. No texture ownership.
class RibbonRenderer {
public:
    RibbonRenderer();
    ~RibbonRenderer();
    RibbonRenderer(const RibbonRenderer&) = delete;
    RibbonRenderer& operator=(const RibbonRenderer&) = delete;
    RibbonRenderer(RibbonRenderer&&) noexcept;
    RibbonRenderer& operator=(RibbonRenderer&&) noexcept;

    /// @brief Idempotent in the same context. No global shader/buffer cache.
    bool create();
    bool isReady() const { return bool(impl_); }

    /// @brief Draw one strip; false for unready, invalid or empty geometry.
    /// Draws with depth test, no depth writes, and restores modified GL state.
    /// The caller orders transparent paths; intersecting paths are not sorted here.
    /// A non-null texture must be complete RGBA8 Tex2D, belong to the same
    /// context and not alias an active framebuffer attachment. Invalid textures
    /// return false without drawing; null retains the sampler-free variant.
    bool draw(const fuhgl::Camera& camera, float aspect,
              const RibbonPoint* points, std::size_t count,
              RibbonBlend blend = RibbonBlend::Alpha, const fuhgl::Texture* texture = nullptr);

    /// @brief Draw into a color-only target with scene depth already bound on unit 1.
    /// The depth texture must have the viewport's pixel dimensions, origin (0,0),
    /// normal non-reversed window depth and no comparison mode or FBO attachment.
    /// Use the exact NDC jitter of the opaque pass. Color texture bindings and active unit are restored; depth unit 1 is untouched.
    bool drawDepthSampled(const fuhgl::Camera& camera, float aspect,
                          const fuhgl::math::Vec2& jitterNdc,
                          const RibbonPoint* points, std::size_t count,
                          RibbonBlend blend = RibbonBlend::Alpha, const fuhgl::Texture* texture = nullptr);

private:
    bool drawInternal(const fuhgl::Camera& camera, float aspect,
                      const fuhgl::math::Vec2& jitterNdc,
                      const RibbonPoint* points, std::size_t count,
                      RibbonBlend blend, bool sampledDepth, const fuhgl::Texture* texture);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fuhglgraphics::render
