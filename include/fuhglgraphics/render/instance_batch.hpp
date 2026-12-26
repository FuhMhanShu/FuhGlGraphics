#pragma once

/// @file instance_batch.hpp
/// @brief Culled instanced drawing (Milestone C1, phase 8): one mesh drawn at many world
/// transforms (vegetation, rocks, props, buildings) with per-frame frustum culling and no
/// per-instance CPU work on GL >= 4.3.
///
/// - GL >= 4.3: GpuInstanceCuller (P5, render/gpu_culling.hpp) — a compute shader tests every
///   instance's world bounding sphere (frustum, distance band, optional Hi-Z occlusion),
///   compacts the visible model matrices and writes the instance count into an indirect draw
///   command; draw() is one glDraw*Indirect.
/// - GL 3.3 fallback: the same sphere test on the CPU, the visible matrices are uploaded to a
///   divisor-1 instance buffer (same attribute layout 4..7) and drawn instanced.
/// - Shadows: the batch keeps ALL transforms as the mesh's own instance data
///   (Mesh::setInstanceData), so the renderer's shadow passes draw the full set (shadow
///   casters outside the camera frustum still cast). The mesh therefore belongs to the batch:
///   do not draw it elsewhere without instancing.
///
/// - LOD (C2b): create(LodMesh&) — every instance is drawn with the level its camera distance
///   selects (LodMesh::selectLevel semantics on the world bounding-sphere centre of level 0).
///   GPU path: one culler per level with adjacent distance bands. Shadows use level 0.
///
/// - P5: cull(..., occlusion) adds Hi-Z occlusion culling on the GPU path
///   (Effect::OcclusionCulling); cullShadowCasters() limits the shadow instances to those whose
///   shadow can reach the camera frustum (Effect::ShadowCulling, CPU, both paths).
///
/// - P4: `wind` bends the instances in the wind (Effect::VegetationWind); setImpostor() adds a
///   far distance band drawn as camera-facing impostor quads (Effect::Impostors, see
///   render/impostor.hpp). While impostors are inactive every instance is drawn as mesh.
///
/// Used through DeferredRenderer::setInstanceBatches().

#include <fuhgl/math.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace fuhgl::render {
class Mesh;
class Material;
class LodMesh;
} // namespace fuhgl::render

namespace fuhglgraphics::render {

class Impostor;
class HiZPyramid;

class InstanceBatch {
public:
    enum class Path { None, Gpu, Cpu };

    InstanceBatch();
    ~InstanceBatch();
    InstanceBatch(const InstanceBatch&) = delete;
    InstanceBatch& operator=(const InstanceBatch&) = delete;
    InstanceBatch(InstanceBatch&&) noexcept;
    InstanceBatch& operator=(InstanceBatch&&) noexcept;

    /// @brief Sets up culling for `mesh` (standard vertex layout) with up to `maxInstances`.
    /// GPU path when the context has compute shaders (GL >= 4.3) and `allowGpu`, else CPU.
    bool create(fuhgl::render::Mesh& mesh, int maxInstances, bool allowGpu = true);
    /// @brief C2b: LOD batch — levels + switch distances from `lod` (must outlive the batch).
    bool create(fuhgl::render::LodMesh& lod, int maxInstances, bool allowGpu = true);
    /// @brief World transforms of all instances (count <= maxInstances; static data — call
    /// again when they change).
    void setTransforms(const fuhgl::math::Mat4* world, int count);

    // draw parameters (G-buffer pass)
    const fuhgl::render::Material* material = nullptr; ///< preset material (textures + MaterialBlock)
    std::uint32_t materialId = 0;
    float subsurface = 0.f;
    bool castShadow = true;
    float wind = 0.f; ///< P4: vegetation wind bend (0 = rigid; grass ~1.5, shrubs ~0.3, trees ~0.05)

    // --- P4 impostors ---------------------------------------------------------------------------
    /// @brief Draws instances farther than `distance` (world sphere centre to camera) as quads
    /// of `impostor` (baked, must outlive the batch) while active. nullptr removes the band.
    void setImpostor(const Impostor* impostor, float distance);
    const Impostor* impostor() const;
    float impostorDistance() const;
    /// @brief Called by the renderer before cull(): whether the impostor band is used this frame
    /// (`distanceScale` multiplies the distance).
    void setImpostorsActive(bool on, float distanceScale = 1.f);
    bool impostorsActive() const;
    /// @brief Instanced draw of the visible impostor quads (bound program: deferred/impostor.vert).
    void drawImpostors() const;
    /// @brief Visible impostors of the last cull() (GPU path: synchronizes).
    int visibleImpostors();

    Path path() const { return path_; }
    int instanceCount() const { return count_; }
    int maxInstances() const { return max_; }
    /// @brief setTransforms() calls so far (scene integration uploads only on change).
    std::uint32_t uploads() const { return uploads_; }
    fuhgl::render::Mesh* mesh() const { return mesh_; }
    /// @brief World bounding sphere of the whole batch (xyz centre, w radius).
    fuhgl::math::Vec4 bounds() const { return bounds_; }

    // --- per frame (called by the renderer) -------------------------------------------------
    /// @brief Frustum (+ LOD distance) culling; `cameraPos` selects the LOD levels.
    /// `occlusion` (P5, GPU path only): Hi-Z pyramid of the occluders for the same viewProj.
    void cull(const fuhgl::math::Mat4& viewProj, const fuhgl::math::Vec3& cameraPos,
              const HiZPyramid* occlusion = nullptr);
    void cull(const fuhgl::math::Mat4& viewProj) { cull(viewProj, fuhgl::math::Vec3{0.f, 0.f, 0.f}); }
    /// @brief Instanced draw of the visible instances (bound program reads attribs 4..7).
    void draw() const;
    /// @brief Visible instances of the last cull(): exact on the CPU path; on the GPU path it
    /// reads the atomic counter back (synchronizes — tests/debugging only).
    int visibleCount();
    /// @brief Visible instances drawn with LOD level `level` (same sync caveat on the GPU path).
    int visibleCount(int level);
    int levelCount() const;
    /// @brief P5: instances rejected by the Hi-Z test in the last cull() (GPU path, synchronizes).
    int occludedCount();

    // --- P5 shadow caster culling (renderer, before the shadow pass) -------------------------
    /// @brief Keeps only the instances whose sphere, swept along the light travel direction
    /// `lightDir`, can reach the frustum of `viewProj` in the mesh's instance data (re-uploaded
    /// only when the set changes).
    void cullShadowCasters(const fuhgl::math::Mat4& viewProj, const fuhgl::math::Vec3& lightDir);
    /// @brief Keeps only the instances whose sphere touches the one around `center` (lamp shadows), as
    /// instances of the mesh with LOD level `level`.
    /// @return the mesh to draw, nullptr when none is near.
    fuhgl::render::Mesh* selectShadowCastersNear(const fuhgl::math::Vec3& center, float radius, int level = 0);
    /// @brief Casters for the next selectShadowCastersIn() calls: every instance, or with `lightDir` only
    /// those whose shadow reaches the frustum of `viewProj` (see cullShadowCasters()). Uploads nothing.
    /// @return how many are left.
    int prepareShadowCasters(const fuhgl::math::Mat4& viewProj, const fuhgl::math::Vec3* lightDir);
    /// @brief Of the prepared casters those inside the light view `lightViewProj` (one shadow cascade),
    /// as instances of the mesh with LOD level `level`, uploaded only when they change. Casters with a
    /// world radius below `minRadius` are left out.
    /// @return the mesh to draw, nullptr when none is inside.
    fuhgl::render::Mesh* selectShadowCastersIn(const fuhgl::math::Mat4& lightViewProj, int level, float minRadius = 0.f);
    /// @brief LOD level the batch shows at `distance` (the shadow of a tree needs no more leaves than the tree).
    int levelAt(float distance) const;
    /// @brief All instances cast again (point/spot shadows, effect off).
    void resetShadowCasters();
    /// @brief Instances in the shadow pass (0 = do not draw the mesh in the shadow pass).
    int shadowCasterCount() const;
    /// @brief CPU reference of cullShadowCasters().
    static void cullShadowSpheres(const fuhgl::math::Mat4& viewProj, const fuhgl::math::Vec3& lightDir,
                                  const fuhgl::math::Mat4* world, int count, const fuhgl::math::Vec4& localSphere,
                                  std::vector<int>& casters);

    /// @brief Pure CPU frustum test of world-space spheres (the fallback + the tests' reference):
    /// writes the indices of instances whose sphere intersects the frustum.
    static void cullSpheres(const fuhgl::math::Mat4& viewProj, const fuhgl::math::Mat4* world, int count,
                            const fuhgl::math::Vec4& localSphere, std::vector<int>& visible);
    /// @brief Pure LOD selection (CPU reference): level per instance from the camera distance
    /// of its world sphere centre (`distances` = LodMesh switch distances, ascending).
    static int lodLevel(const fuhgl::math::Mat4& world, const fuhgl::math::Vec4& localSphere,
                        const fuhgl::math::Vec3& cameraPos, const std::vector<float>& distances);

private:
    void applyShadowCasters();
    fuhgl::render::Mesh* applyShadowCasters(int level); ///< shadowTmp to the mesh of that level
    struct Impl;
    std::unique_ptr<Impl> impl_;
    fuhgl::render::Mesh* mesh_ = nullptr;
    Path path_ = Path::None;
    bool setupLevels(int maxInstances, bool allowGpu);
    void applyBands();
    int max_ = 0, count_ = 0, visible_ = 0;
    std::uint32_t uploads_ = 0;
    fuhgl::math::Vec4 bounds_{0.f, 0.f, 0.f, 0.f};
};

} // namespace fuhglgraphics::render
