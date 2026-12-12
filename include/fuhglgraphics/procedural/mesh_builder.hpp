#pragma once

/// @file mesh_builder.hpp
/// @brief Small CPU mesh builder for hard-surface assets: flat-shaded quads, hexahedra (boxes
/// with arbitrary corners), cylinders / cones, discs and appended meshes, all written into one
/// fuhgl::render::MeshData (standard layout: pos, normal, color, uv) under a current transform.
/// UVs are metric: every face gets its planar coordinates in meters times `uvScale` (set
/// uvScale = 1 / tileMeters to tile a material texture set, see building_materials.hpp /
/// street_materials.hpp). Pure CPU, deterministic.

#include <fuhgl/math.hpp>
#include <fuhgl/render/mesh.hpp>

namespace fuhglgraphics::procedural {

class MeshBuilder {
public:
    fuhgl::render::MeshData data;
    fuhgl::math::Mat4 transform{};          ///< applied to every emitted vertex (rigid + uniform scale)
    fuhgl::math::Vec2 uvScale{1.f, 1.f};    ///< metric UV multiplier (1 / texture tile meters)

    unsigned vertexCount() const { return static_cast<unsigned>(data.vertices.size() / 11); }
    bool empty() const { return data.vertices.empty(); }

    /// @brief Emits one vertex (position/normal transformed by `transform`).
    void vertex(const fuhgl::math::Vec3& p, const fuhgl::math::Vec3& n, const fuhgl::math::Vec3& color, float u, float v);
    /// @brief Planar quad a-b-c-d (counter-clockwise seen from the front), flat normal.
    /// UVs: metric along a->b (u) and a->d (v).
    void quad(const fuhgl::math::Vec3& a, const fuhgl::math::Vec3& b, const fuhgl::math::Vec3& c,
              const fuhgl::math::Vec3& d, const fuhgl::math::Vec3& color);
    /// @brief Quad with explicit UVs (u0,v0) at a .. (u1,v1) at c (for textured signs).
    void quadUV(const fuhgl::math::Vec3& a, const fuhgl::math::Vec3& b, const fuhgl::math::Vec3& c,
                const fuhgl::math::Vec3& d, const fuhgl::math::Vec3& color, float u0, float v0, float u1, float v1);
    /// @brief Quad whose winding is flipped if needed so its normal points away from `inside`.
    void quadOut(const fuhgl::math::Vec3& a, const fuhgl::math::Vec3& b, const fuhgl::math::Vec3& c,
                 const fuhgl::math::Vec3& d, const fuhgl::math::Vec3& color, const fuhgl::math::Vec3& inside);
    /// @brief Hexahedron: c[0..3] bottom ring, c[4..7] top ring in the same order (any convex shape).
    void hexa(const fuhgl::math::Vec3* c, const fuhgl::math::Vec3& color);
    /// @brief Axis-aligned box (in the current transform) around `center` with half extents.
    void box(const fuhgl::math::Vec3& center, const fuhgl::math::Vec3& half, const fuhgl::math::Vec3& color);
    /// @brief Vertical box from y0 to y1 with footprint half extents (hx, hz) at (x, z).
    void post(float x, float z, float y0, float y1, float hx, float hz, const fuhgl::math::Vec3& color);
    /// @brief Gable prism: footprint half extents (hx along the ridge, hz), eave height y0, ridge y1.
    void gable(const fuhgl::math::Vec3& base, float hx, float hz, float y0, float y1, const fuhgl::math::Vec3& color);
    /// @brief Smooth-sided frustum from p0 (radius r0) to p1 (radius r1); r1 = 0 makes a cone.
    void cylinder(const fuhgl::math::Vec3& p0, const fuhgl::math::Vec3& p1, float r0, float r1, int segments,
                  const fuhgl::math::Vec3& color, bool caps = true);
    /// @brief Flat disc facing `normal`, UV 0..1 across the disc (`up` = texture v direction).
    void disc(const fuhgl::math::Vec3& center, const fuhgl::math::Vec3& normal, const fuhgl::math::Vec3& up,
              float radius, int segments, const fuhgl::math::Vec3& color);
    /// @brief Appends a mesh (indexed or not) under the current transform.
    void append(const fuhgl::render::MeshData& m);
    /// @brief Multiplies every vertex color by `tint`.
    void tint(const fuhgl::math::Vec3& tint);
};

} // namespace fuhglgraphics::procedural
