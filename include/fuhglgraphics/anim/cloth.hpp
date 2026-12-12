#pragma once

/// @file cloth.hpp
/// @brief P6 cloth simulation: position-based dynamics (Mueller et al. 2007) on a garment grid.
///
/// - Particles on a rows x cols grid (row 0 at the top; optional wrap-around in the columns
///   for closed tubes such as skirts). Constraints: structural (row / column neighbours),
///   shear (diagonals) and bending (skip-one neighbours) distance constraints with separate
///   stiffnesses, solved Gauss-Seidel per substep.
/// - Pinned particles (inverse mass 0) follow targets (`setPinTargets`, e.g. skinned to the
///   rig every frame); free particles fall under gravity with velocity damping.
/// - Collision with the body: a signed distance function (e.g. the anatomy SDF of the
///   character, `setSdf`) and/or tapered capsules (`capsules`, cheap enough for animated
///   characters). Penetrating particles are pushed out to `thickness` along the gradient,
///   with friction on the tangential motion.
/// - Wind: per-vertex aerodynamic drag on the normal component of the relative wind, with
///   gusts travelling along the wind.
/// - Deterministic (no random numbers; fixed iteration order). Toggleable: `enabled = false`
///   freezes the cloth in its current shape.
///
/// The output (`writeMesh`) is double-sided: the first `vertexCount()` vertices face outward,
/// the second copy (same positions) faces inward with reversed winding.

#include <fuhgl/math.hpp>

#include <functional>
#include <vector>

namespace fuhgl::render {
struct MeshData;
}

namespace fuhglgraphics::anim {

/// @brief Tapered capsule collider (segment a..b, radii ra..rb).
struct ClothCapsule {
    fuhgl::math::Vec3 a{0.f, 0.f, 0.f}, b{0.f, 1.f, 0.f};
    float ra = 0.1f, rb = 0.1f;
};

/// @brief Signed distance of `p` to a tapered capsule (negative inside).
float capsuleDistance(const ClothCapsule& c, const fuhgl::math::Vec3& p);

/// @brief A signed distance function baked on a regular grid (trilinear lookup). Collision
/// against an expensive analytic SDF (e.g. procedural::AnatomyField) costs ~1 µs per sample;
/// the grid costs a few ns and owns its data, so the cloth no longer references the source.
/// Outside the box it returns the clamped border value plus the distance to the box.
struct ClothSdfGrid {
    fuhgl::math::Vec3 origin{0.f, 0.f, 0.f};
    float cell = 0.02f;
    int nx = 0, ny = 0, nz = 0;
    std::vector<float> d;
    static ClothSdfGrid bake(const std::function<float(const fuhgl::math::Vec3&)>& sdf, const fuhgl::math::Vec3& bmin,
                             const fuhgl::math::Vec3& bmax, float cell);
    float operator()(const fuhgl::math::Vec3& p) const;
};

struct ClothParams {
    fuhgl::math::Vec3 gravity{0.f, -9.81f, 0.f};
    float damping = 0.04f;        ///< velocity loss per second fraction (air + internal friction)
    int substeps = 4;             ///< substeps per step()
    int iterations = 6;           ///< constraint iterations per substep
    float stretch = 1.f;          ///< structural stiffness 0..1
    float shear = 0.6f;           ///< shear stiffness 0..1
    float bend = 0.15f;           ///< bending stiffness 0..1 (0 = silk, 0.5 = stiff wool)
    float thickness = 0.012f;     ///< collision margin to the body [m]
    float friction = 0.4f;        ///< tangential friction on contact 0..1
    fuhgl::math::Vec3 wind{0.f, 0.f, 0.f}; ///< wind velocity [m/s]
    float windDrag = 0.9f;        ///< aerodynamic drag coefficient (per area, normalized)
    float gust = 0.35f;           ///< gust amplitude relative to the wind
    float maxStep = 1.f / 30.f;   ///< larger dt are clamped (stability)
};

class ClothSim {
public:
    bool enabled = true; ///< false: step() does nothing (cloth keeps its shape)
    ClothParams params;
    std::vector<ClothCapsule> capsules; ///< body colliders (besides the SDF)

    /// @brief Grid of `rows` x `cols` particles at `positions` (row-major, row 0 = top);
    /// rest lengths come from these positions. `wrapColumns`: column cols-1 connects to 0.
    /// `pinned[i] != 0`: particle i is pinned (follows its target, initially its position).
    void init(const std::vector<fuhgl::math::Vec3>& positions, int rows, int cols, bool wrapColumns,
              const std::vector<unsigned char>& pinned);
    /// @brief Body SDF collider (negative inside); empty function removes it.
    void setSdf(std::function<float(const fuhgl::math::Vec3&)> sdf) { sdf_ = std::move(sdf); }
    /// @brief New positions for the pinned particles (same order as they appear in the grid).
    void setPinTargets(const std::vector<fuhgl::math::Vec3>& targets);
    /// @brief Advances the simulation by `dt` seconds (clamped to params.maxStep).
    void step(float dt);
    /// @brief Runs `seconds` of simulation at 60 Hz (draping / settling).
    void settle(float seconds);

    int rows() const { return rows_; }
    int cols() const { return cols_; }
    int particleCount() const { return static_cast<int>(x_.size()); }
    const std::vector<fuhgl::math::Vec3>& positions() const { return x_; }
    std::vector<fuhgl::math::Vec3>& positions() { return x_; }
    /// @brief Smooth vertex normals of the grid (outward = cross(down, right)).
    std::vector<fuhgl::math::Vec3> normals() const;
    /// @brief Largest relative stretch of a structural constraint (0 = rest length).
    float maxStretch() const;
    /// @brief Deepest body penetration (SDF and capsules; <= 0 means none), for tests.
    float maxPenetration() const;
    double time() const { return time_; }

    /// @brief Writes the double-sided mesh: positions + normals of the grid, `uv` per grid
    /// vertex (kept from `uvs`), outer color `outer`, inner (lining) color `inner`.
    /// Closed tubes (wrapColumns) get a duplicated seam column whose uv.x is shifted by `seamU`
    /// (e.g. the circumference), so the texture coordinates do not run backwards across the seam.
    void writeMesh(fuhgl::render::MeshData& out, const std::vector<fuhgl::math::Vec2>& uvs,
                   const fuhgl::math::Vec3& outer, const fuhgl::math::Vec3& inner, float seamU = 0.f) const;

private:
    struct Constraint {
        int a, b;
        float rest;
        float stiffness;
        bool structural;
    };
    std::vector<fuhgl::math::Vec3> x_, prev_;
    std::vector<float> invMass_;
    std::vector<int> pins_;
    std::vector<Constraint> cons_;
    std::function<float(const fuhgl::math::Vec3&)> sdf_;
    int rows_ = 0, cols_ = 0;
    bool wrap_ = false;
    double time_ = 0.0;
    int idx(int r, int c) const { return r * cols_ + c; }
    float bodyDistance(const fuhgl::math::Vec3& p, fuhgl::math::Vec3* normal) const;
    void collide(int i);
    void substep(float h);
};

} // namespace fuhglgraphics::anim
