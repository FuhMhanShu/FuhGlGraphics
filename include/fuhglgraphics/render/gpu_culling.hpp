#pragma once

/// @file gpu_culling.hpp
/// @brief P5 GPU culling with indirect draw: GpuInstanceCuller + Hi-Z occlusion pyramid.
///
/// - GpuInstanceCuller: one compute dispatch per instance batch level tests every instance's
///   world bounding sphere against the camera frustum, a camera distance band (LOD / impostor
///   bands) and — optionally — the Hi-Z pyramid of the occluders drawn so far, compacts the
///   visible model matrices into an SSBO (also the divisor-1 instance attribute buffer,
///   locations 4..7) and writes the instance count of a glDraw*Indirect command. Same frustum +
///   band semantics as FuhGLCore's GpuCuller (F34/F49), implemented here so FuhGlGraphics does
///   not depend on a newer FuhGLCore.
/// - HiZPyramid: R32F mip chain of the G-buffer depth; level i holds the MAX (farthest) depth
///   of the texels it covers (odd sizes: the last texel also covers the extra row/column).
///   An instance is occluded when the nearest depth of its sphere's screen box is behind the
///   farthest occluder depth of the <= 2x2 texels covering that box (Effect::OcclusionCulling).
/// - CPU twins of both tests (hizBuildCpu / hizSphereVisible) are the unit-test references.
///
/// GL >= 4.3 (compute + image load/store). Depth convention: standard GL (window depth 0..1,
/// NDC z -1..1, larger = farther).

#include <fuhgl/gl/buffer.hpp>
#include <fuhgl/gl/program.hpp>
#include <fuhgl/gl/texture.hpp>
#include <fuhgl/gl/vao.hpp>
#include <fuhgl/math.hpp>

#include <vector>

namespace fuhgl::render {
class Mesh;
}
namespace fuhglgraphics::shader {
class ShaderLibrary;
}

namespace fuhglgraphics::render {

/// @brief Hi-Z max-depth pyramid built from a depth texture with compute (GL >= 4.3).
class HiZPyramid {
public:
    /// @brief (Re)creates the pyramid for a w x h depth buffer (no-op when the size matches).
    bool create(int width, int height, shader::ShaderLibrary* library = nullptr);
    /// @brief Builds all levels from `depth` (a DEPTH_COMPONENT or R32F texture of the created
    /// size). Leaves the compute program bound.
    void build(const fuhgl::Texture& depth);
    bool ready() const { return ready_; }
    int width() const { return width_; }
    int height() const { return height_; }
    int levels() const { return levels_; }
    const fuhgl::Texture& texture() const { return tex_; }
    /// @brief Reads one level back (tests).
    std::vector<float> readLevel(int level) const;

    /// @brief Mip count of a w x h pyramid (halving with floor, down to 1x1).
    static int levelCount(int width, int height);

private:
    fuhgl::Program prog_;
    fuhgl::Texture tex_;
    int width_ = 0, height_ = 0, levels_ = 0;
    bool ready_ = false, progReady_ = false;
};

/// @brief CPU reference pyramid: levels[i] row-major, sizes in w[i] x h[i].
struct HiZCpu {
    std::vector<std::vector<float>> levels;
    std::vector<int> w, h;
};
/// @brief CPU twin of HiZPyramid::build (window depth in, row-major, y up like GL).
HiZCpu hizBuildCpu(const float* depth, int width, int height);
/// @brief CPU twin of the GPU occlusion test: false when the world sphere (xyz, radius w) is
/// certainly hidden behind the pyramid's occluders for `viewProj`.
bool hizSphereVisible(const fuhgl::math::Vec4& worldSphere, const fuhgl::math::Mat4& viewProj, const HiZCpu& hiz);

/// @brief Frustum + distance band + optional Hi-Z culling of one mesh's instances, drawn with
/// one indirect instanced draw (PIMPL-free; movable).
class GpuInstanceCuller {
public:
    GpuInstanceCuller() = default;
    GpuInstanceCuller(const GpuInstanceCuller&) = delete;
    GpuInstanceCuller& operator=(const GpuInstanceCuller&) = delete;
    GpuInstanceCuller(GpuInstanceCuller&&) noexcept = default;
    GpuInstanceCuller& operator=(GpuInstanceCuller&&) noexcept = default;

    /// @brief GL objects + compute program; false below GL 4.3.
    bool create(int maxInstances, shader::ShaderLibrary* library = nullptr);
    bool isReady() const { return ready_; }
    /// @brief Mesh drawn per visible instance (standard layout, indexed or not).
    void setMesh(const fuhgl::render::Mesh& mesh);
    /// @brief Object-space sphere used for every instance (set before setInstances()).
    void setBoundingSphere(const fuhgl::math::Vec4& sphere) { sphere_ = sphere; }
    void setInstances(const fuhgl::math::Mat4* models, int count);
    void setDistanceRange(float minDist, float maxDist) {
        minDist_ = minDist;
        maxDist_ = maxDist;
    }
    /// @brief Culls for `viewProj`; `hiz` (ready, built for the same viewProj) adds occlusion.
    void cull(const fuhgl::math::Mat4& viewProj, const fuhgl::math::Vec3& cameraPos, const HiZPyramid* hiz = nullptr);
    void draw() const;
    /// @brief Visible instances of the last cull() (reads back — synchronizes).
    int lastVisibleCount();
    /// @brief Instances rejected by the Hi-Z test in the last cull() (reads back).
    int lastOccludedCount();

private:
    fuhgl::Program prog_;
    fuhgl::Buffer items_;
    fuhgl::Buffer models_;
    fuhgl::Buffer cmd_;
    fuhgl::VertexArray vao_;
    fuhgl::math::Vec4 sphere_{0.f, 0.f, 0.f, 1.f};
    float minDist_ = 0.f, maxDist_ = 3.0e38f;
    int max_ = 0, count_ = 0;
    int vertexCount_ = 0, indexCount_ = 0;
    unsigned indexType_ = 0;
    bool ready_ = false;
};

} // namespace fuhglgraphics::render
