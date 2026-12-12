#pragma once
/// @file building_colliders.hpp
/// @brief Game collision for generated buildings: one vertical prism per building (world XZ
/// outline + height range) and a uniform grid to query them.
///
/// generateWorld() fills GeneratedWorld::buildingColliders. Geo footprint buildings keep their
/// real OSM outline (L-shapes, courtyards stay walkable), generator houses get their rotated
/// bounding box. The prisms are a few floats per building instead of the render triangles, so
/// a game can test a player, an NPC or a ray against a whole town without touching meshes.
/// They are not part of worldHash().

#include <fuhgl/math.hpp>

#include <vector>

namespace fuhglgraphics::procedural {

struct GeneratedWorld;

/// @brief One building as a vertical prism.
struct BuildingCollider {
    std::vector<fuhgl::math::Vec2> ring; ///< world XZ outline (x, z), closed implicitly, either winding
    float baseY = 0.f;                   ///< lowest wall point (world y)
    float topY = 0.f;                    ///< highest wall/roof point (world y)
    int building = -1;                   ///< index into GeneratedWorld::buildings, or into cities[city].buildings
    int city = -1;                       ///< -1: GeneratedWorld::buildings; else index into GeneratedWorld::cities
    fuhgl::math::Vec2 boundsMin{0.f, 0.f}; ///< XZ bounding box of `ring`
    fuhgl::math::Vec2 boundsMax{0.f, 0.f};

    /// @brief Recomputes boundsMin/boundsMax from `ring`.
    void updateBounds();
    /// @brief True when (x, z) lies inside the outline (height not tested).
    bool containsXZ(float x, float z) const;
};

/// @brief Colliders for every building of `world` that has none in
/// world.buildingColliders yet (generator houses: rotated bounding box), with the heights of
/// all entries taken from the placed meshes. Sorted by (city, building). generateWorld()
/// calls this; call it again after editing world.buildings.
std::vector<BuildingCollider> computeBuildingColliders(const GeneratedWorld& world);

/// @brief Uniform XZ grid over building colliders: point, circle and ray queries in
/// O(colliders per cell) instead of O(all buildings).
class BuildingCollisionGrid {
public:
    /// @brief Takes a copy of `colliders`. cellSize <= 0 picks ~2x the median building size.
    void build(const std::vector<BuildingCollider>& colliders, float cellSize = 0.f);

    const std::vector<BuildingCollider>& colliders() const { return colliders_; }
    float cellSize() const { return cell_; }

    /// @brief Collider index whose prism contains (x, y, z), or -1.
    int colliderAt(float x, float y, float z) const;

    /// @brief Collider indices whose bounds overlap the XZ box (each once, ascending).
    void query(float minX, float minZ, float maxX, float maxZ, std::vector<int>& out) const;

    /// @brief Pushes a vertical capsule (center x/z, radius, feet y0, head y1) out of every
    /// building it overlaps. Returns true when it moved. Use for player / NPC movement.
    bool resolveCircle(float& x, float& z, float radius, float y0, float y1) const;

    /// @brief First building hit by the segment from `from` to `to`: returns the collider
    /// index (or -1) and the hit fraction in [0, 1] via `t` (walls and roof cap; the prism
    /// top is flat at topY). Use for line of sight, camera collision, projectiles.
    int raycast(const fuhgl::math::Vec3& from, const fuhgl::math::Vec3& to, float* t = nullptr) const;

private:
    void cellRange(float minX, float minZ, float maxX, float maxZ, int& i0, int& j0, int& i1, int& j1) const;

    std::vector<BuildingCollider> colliders_;
    std::vector<int> cellStart_; ///< (nx*nz + 1) offsets into cellItems_
    std::vector<int> cellItems_;
    fuhgl::math::Vec2 origin_{0.f, 0.f};
    float cell_ = 1.f;
    int nx_ = 0, nz_ = 0;
    mutable std::vector<unsigned> stamp_; ///< query dedup (not thread-safe: one grid per thread)
    mutable unsigned stampId_ = 0;
};

} // namespace fuhglgraphics::procedural
