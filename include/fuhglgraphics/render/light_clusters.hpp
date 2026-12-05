#pragma once

/// @file light_clusters.hpp
/// @brief Clustered light culling (rendering 2.0, P4). CPU-side, GL-free and deterministic:
/// the view frustum is cut into screen tiles x exponential depth slices; every bounded
/// light (point/spot with range > 0) is binned into the clusters its bounding sphere
/// touches. Unbounded lights (directional, range 0) form a "global" list applied to every
/// cluster. The result is packed into float texels the lighting pass fetches with
/// texelFetch (GL 3.3, no compute): this lifts the 64-light UBO limit (up to
/// `LightClusterConfig::maxLights`) and replaces "every pixel loops all lights" by
/// "every pixel loops the lights of its cluster".
///
/// Texel layouts (all RGBA32F, indices are exact floats < 2^24):
/// - lights: width 5, height = light count; texel k of row i = LightBlock vec4 k of light i
///   (posIntensity, color, dirType, params0, params1 - same packing as packLightBlock);
/// - table:  width = nx*ny, height = nz; texel (x + y*nx, z) = (offset, count, 0, 0) into the
///   index list;
/// - indices: width kIndexTexelsPerRow, 4 light indices per texel; entries [0, globalCount)
///   are the global lights (read for every pixel), per-cluster entries follow.

#include <fuhgl/math.hpp>
#include <fuhgl/render/light.hpp>

#include <cstdint>
#include <vector>

namespace fuhglgraphics::render {

struct LightClusterConfig {
    int tilePx = 64;      ///< tile edge in pixels (internal resolution)
    int slices = 16;      ///< exponential depth slices between zNear and zFar
    int maxLights = 1024; ///< lights beyond this (in input order) are ignored
};

class LightClusters {
public:
    static constexpr int kTexelsPerLight = 5;
    static constexpr int kIndexTexelsPerRow = 1024;

    struct Stats {
        int lights = 0;        ///< lights taken (<= maxLights)
        int globalLights = 0;  ///< unbounded lights applied everywhere
        int clusters = 0;      ///< nx*ny*nz
        int entries = 0;       ///< total per-cluster list entries
        int maxPerCluster = 0; ///< longest per-cluster list (without globals)
        float avgPerCluster = 0.f;
    };

    /// @brief Bins `lights` for a camera. `view`/`proj` are the camera matrices (OpenGL
    /// clip space, camera looks down -Z in view space); width/height = lighting target size.
    void build(const std::vector<fuhgl::render::Light>& lights, const fuhgl::math::Mat4& view,
               const fuhgl::math::Mat4& proj, float zNear, float zFar, int width, int height,
               const LightClusterConfig& cfg = {});

    int nx() const { return nx_; }
    int ny() const { return ny_; }
    int nz() const { return nz_; }
    int tilePx() const { return tilePx_; }
    float zNear() const { return zNear_; }
    float zFar() const { return zFar_; }
    int lightCount() const { return stats_.lights; }
    int globalCount() const { return stats_.globalLights; }
    const Stats& stats() const { return stats_; }

    /// @brief Depth slice of a view-space distance (positive, along the view direction).
    int sliceOf(float viewDepth) const;
    /// @brief Cluster id of a pixel (x, y in target pixels) at a view depth.
    int clusterAt(float px, float py, float viewDepth) const;
    /// @brief Per-cluster light indices (without the globals), ascending.
    std::vector<int> lightsOf(int x, int y, int z) const;
    /// @brief Global light indices (ascending).
    const std::vector<int>& globals() const { return globals_; }

    // GPU-ready packed arrays (see file comment)
    const std::vector<float>& lightTexels() const { return lightTexels_; }
    const std::vector<float>& tableTexels() const { return tableTexels_; }
    const std::vector<float>& indexTexels() const { return indexTexels_; }
    int indexRows() const { return indexRows_; }

private:
    int nx_ = 0, ny_ = 0, nz_ = 0, tilePx_ = 64;
    float zNear_ = 0.1f, zFar_ = 100.f;
    Stats stats_;
    std::vector<int> globals_;
    std::vector<std::uint32_t> offsets_, counts_;
    std::vector<int> entries_; ///< globals first, then per-cluster lists
    std::vector<float> lightTexels_, tableTexels_, indexTexels_;
    int indexRows_ = 1;
};

} // namespace fuhglgraphics::render
