#pragma once

/// @file voxel_gi.hpp
/// @brief P7 dynamic global illumination: voxel cone tracing (Effect::VoxelGi).
///
/// Every frame, around the camera:
/// 1. **Voxelize:** the draw items are rasterized three times (along x, y and z, no depth test)
///    into a `resolution`^3 grid that spans `extent` metres. Each fragment stores albedo,
///    normal and emissive in its voxel (image load/store).
/// 2. **Inject light:** a compute pass lights every filled voxel:
///    - direct light from the scene lights (the shadowed directional light uses the cascaded
///      shadow map);
///    - emissive;
///    - the scene ambient, weighted by how open the voxel is;
///    - `bounce` x the indirect light of the previous frame, so light bounces many times over
///      a few frames.
///    The result is the outgoing radiance (premultiplied by coverage) in an RGBA16F volume;
///    its mip chain gives the cone footprints.
/// 3. **Cone trace** (lighting pass): 6 diffuse cones around the normal (60 degrees, weights
///    sum to pi) give the bounce light and the occlusion. Occlusion darkens the ambient /
///    sky light in enclosed spaces (rooms, under roofs, between houses). An optional glossy
///    cone along the reflection vector adds indirect reflections.
///
/// The grid snaps to whole voxels as the camera moves (stable, no swimming). It fades out
/// toward its edges. Outside it, the frame shades as without the effect. GL >= 4.3 (compute,
/// image load/store). Instance batches (vegetation) and skinned items are not voxelized.
///
/// The CPU twins below (grid placement, cone set, compositing, edge fade) are the unit-test
/// references of the shader code in deferred/lighting/voxel_gi.glsl.

#include <fuhgl/gl/framebuffer.hpp>
#include <fuhgl/gl/program.hpp>
#include <fuhgl/gl/texture.hpp>
#include <fuhgl/math.hpp>

#include <array>
#include <cmath>
#include <vector>

namespace fuhgl::render {
class CascadeShadowMap;
class Light;
}
namespace fuhglgraphics::shader {
class ShaderLibrary;
}

namespace fuhglgraphics::render {

struct VoxelGiSettings {
    int resolution = 64;         ///< voxels per axis (power of two, 16..256)
    float extent = 40.f;         ///< edge length of the volume around the camera [m]
    float intensity = 1.f;       ///< bounce light scale
    float occlusion = 0.85f;     ///< how strongly voxel occlusion darkens the ambient / sky light (0..1)
    float bounce = 0.8f;         ///< multi-bounce: share of last frame's indirect light re-injected (0..1)
    float specular = 0.5f;       ///< glossy reflection cone strength (0 = off)
    float coneAperture = 0.577f; ///< tan of the diffuse cone half angle (0.577 = 60 degree cones)
    float maxDistance = 0.5f;    ///< cone length as a fraction of `extent`
    float normalOffset = 1.5f;   ///< cone start offset along the normal [voxels] (self-occlusion)
    float ambientInject = 1.f;   ///< scene ambient lighting the voxels (sky bounce)
    int updateInterval = 1;      ///< re-voxelize every N frames (light injection runs every frame)
    bool followCamera = true;    ///< volume around the camera; false = around `center`
    fuhgl::math::Vec3 center{0.f, 0.f, 0.f}; ///< for a camera high above the scene: the point it looks at
};

/// @brief Placement of the voxel volume: min corner, voxel size, resolution.
struct VoxelGrid {
    fuhgl::math::Vec3 origin{0.f, 0.f, 0.f};
    float voxelSize = 1.f;
    int resolution = 0;
    float extent() const { return voxelSize * static_cast<float>(resolution); }
};

/// @brief Grid of `resolution`^3 voxels spanning about `extent` metres, centred on `center` and
/// snapped to whole voxels (the voxels stay where they are while the camera moves).
VoxelGrid voxelGridAround(const fuhgl::math::Vec3& center, float extent, int resolution);

/// @brief Voxel containing `p`; false outside the grid.
bool voxelIndex(const VoxelGrid& g, const fuhgl::math::Vec3& p, int& x, int& y, int& z);

/// @brief Whether a sphere (xyz centre, w radius) touches the grid; everything else need not be voxelized.
bool voxelGridTouches(const VoxelGrid& g, const fuhgl::math::Vec4& sphere);

/// @brief Indices of the lights that matter most to the grid, in their order: directional ones and those without
/// a range first, then the nearest. At most `most`.
std::vector<int> voxelLights(const VoxelGrid& g, const std::vector<fuhgl::render::Light>& lights, int most);

/// @brief World-space centre of voxel (x, y, z).
fuhgl::math::Vec3 voxelCenter(const VoxelGrid& g, int x, int y, int z);

/// @brief Fade of the GI toward the grid edges: 1 inside, 0 at (and beyond) the boundary,
/// smooth over the outer `band` fraction of the half extent.
float voxelEdgeFade(const VoxelGrid& g, const fuhgl::math::Vec3& p, float band = 0.2f);

/// @brief One cone of the diffuse set in tangent space (z = normal): direction and weight.
/// One cone along the normal (weight pi/4) and five at 60 degrees (3pi/20 each); the weights
/// sum to pi, so sum(weight * radiance) is the irradiance.
struct VoxelCone {
    fuhgl::math::Vec3 dir;
    float weight;
};
const std::array<VoxelCone, 6>& voxelDiffuseCones();

/// @brief Front-to-back compositing of one premultiplied sample (rgb radiance x coverage, a
/// coverage) into the cone accumulator, as in the shader.
inline void voxelAccumulate(fuhgl::math::Vec4& acc, const fuhgl::math::Vec4& s) {
    const float t = 1.f - acc.w;
    acc.x += t * s.x;
    acc.y += t * s.y;
    acc.z += t * s.z;
    acc.w += t * s.w;
}

/// @brief Sample distances of one cone: starts one voxel out, each step advances half the
/// cone diameter (at least half a voxel) until `maxDist`. Returns the distances.
std::vector<float> voxelConeSchedule(float tanHalfAngle, float voxelSize, float maxDist);

/// @brief Mip level for a cone footprint of diameter `diameter` (0 = one voxel).
inline float voxelConeLod(float diameter, float voxelSize, int levels) {
    const float l = std::log2(std::fmax(diameter / voxelSize, 1.f));
    return std::fmin(l, static_cast<float>(levels - 1));
}

/// @brief Mip count of a cubic volume of `resolution` voxels per axis.
int voxelMipCount(int resolution);

/// @brief GL side: voxel volumes, voxelization program and the light injection compute pass.
class VoxelGi {
public:
    /// @brief Creates (or resizes) the volumes and builds the programs. False below GL 4.3 or
    /// when a program does not compile. `materialBlockBinding`: UBO binding point of the
    /// renderer's MaterialBlock (the voxelization reads albedo / emission from it).
    bool create(int resolution, shader::ShaderLibrary* library = nullptr, int materialBlockBinding = 1);
    bool ready() const { return ready_; }
    int resolution() const { return res_; }
    int levels() const { return levels_; }

    /// @brief Clears the voxel attributes and prepares the voxelization state for `grid`
    /// (empty framebuffer of resolution^2, no depth test, no culling, images bound).
    /// Returns the voxelization program; per axis call setAxis(), then draw the items with
    /// the uniforms uModel / uInstanced and the material block bound like the G-buffer pass.
    fuhgl::Program& beginVoxelize(const VoxelGrid& grid);
    void setAxis(int axis);
    /// @brief Ends the voxelization (memory barrier). The caller restores its viewport/FBO.
    void endVoxelize();

    struct InjectInputs {
        const std::vector<fuhgl::render::Light>* lights = nullptr;
        const fuhgl::render::CascadeShadowMap* cascades = nullptr; ///< shadows of `shadowLight`
        int shadowLight = -1;
        fuhgl::math::Vec3 ambient{0.f, 0.f, 0.f};
        const VoxelGiSettings* settings = nullptr;
    };
    /// @brief Lights the voxels into the next radiance volume and builds its mips.
    void inject(const InjectInputs& in);

    /// @brief Radiance volume of the last inject() (premultiplied, mipmapped).
    const fuhgl::Texture& radiance() const { return radiance_[cur_]; }
    const VoxelGrid& grid() const { return grid_; }
    bool hasRadiance() const { return injected_; }

    /// @brief Reads one radiance level back as RGBA floats (tests).
    std::vector<float> readRadiance(int level) const;
    /// @brief Reads the voxel albedo (level 0, RGBA8 -> 0..1) back (tests).
    std::vector<float> readAlbedo() const;

private:
    fuhgl::Program voxelize_, clear_, inject_;
    fuhgl::Texture albedo_, normal_, emissive_;
    fuhgl::Texture radiance_[2];
    fuhgl::Texture dummyTarget_;
    fuhgl::Framebuffer fbo_;
    VoxelGrid grid_;
    int res_ = 0, levels_ = 0, cur_ = 0;
    bool ready_ = false, programs_ = false, injected_ = false;
};

} // namespace fuhglgraphics::render
