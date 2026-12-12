#include <fuhglgraphics/procedural/building_colliders.hpp>
#include <fuhglgraphics/procedural/worldgen.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::procedural {

using fuhgl::math::Vec2;
using fuhgl::math::Vec3;

void BuildingCollider::updateBounds() {
    boundsMin = {1e30f, 1e30f};
    boundsMax = {-1e30f, -1e30f};
    for (const Vec2& v : ring) {
        boundsMin = {std::min(boundsMin.x, v.x), std::min(boundsMin.y, v.y)};
        boundsMax = {std::max(boundsMax.x, v.x), std::max(boundsMax.y, v.y)};
    }
    if (ring.empty()) boundsMin = boundsMax = {0.f, 0.f};
}

bool BuildingCollider::containsXZ(float x, float z) const {
    if (x < boundsMin.x || x > boundsMax.x || z < boundsMin.y || z > boundsMax.y || ring.size() < 3) return false;
    bool in = false;
    for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
        const Vec2 &a = ring[i], &b = ring[j];
        if ((a.y > z) != (b.y > z) && x < (b.x - a.x) * (z - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

namespace {

/// World-space y range and local XZ box of one placed building's meshes.
struct MeshExtent {
    float x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
    bool valid() const { return x0 <= x1; }
    void add(const fuhgl::render::MeshData& m) {
        for (std::size_t v = 0; v < m.vertexCount(); ++v) {
            const float* f = &m.vertices[v * 11];
            x0 = std::min(x0, f[0]); x1 = std::max(x1, f[0]);
            y0 = std::min(y0, f[1]); y1 = std::max(y1, f[1]);
            z0 = std::min(z0, f[2]); z1 = std::max(z1, f[2]);
        }
    }
};

MeshExtent extentOf(const GeneratedWorld& w, const PlacedMesh& b) {
    const PlacedMesh* src = &b;
    if (b.housePrototype >= 0 && static_cast<std::size_t>(b.housePrototype) < w.housePrototypes.size())
        src = &w.housePrototypes[static_cast<std::size_t>(b.housePrototype)];
    MeshExtent e;
    e.add(src->mesh);
    e.add(src->roofMesh); // walls + roof: details (chimneys, sills) are not worth colliding with
    return e;
}

void collect(const GeneratedWorld& w, const std::vector<PlacedMesh>& list, int city, const Vec3& offset,
             const std::vector<const BuildingCollider*>& given, std::vector<BuildingCollider>& out) {
    for (std::size_t i = 0; i < list.size(); ++i) {
        const PlacedMesh& b = list[i];
        const MeshExtent e = extentOf(w, b);
        if (!e.valid()) continue;
        BuildingCollider c;
        if (given[i]) {
            c = *given[i];
        } else {
            // rotated local box: world = position + rotY(scale * local)
            const float cs = std::cos(b.rotY), sn = std::sin(b.rotY);
            const Vec2 corners[4] = {{e.x0, e.z0}, {e.x1, e.z0}, {e.x1, e.z1}, {e.x0, e.z1}};
            for (const Vec2& q : corners) {
                const float lx = q.x * b.scale, lz = q.y * b.scale;
                c.ring.push_back({b.position.x + offset.x + cs * lx + sn * lz,
                                  b.position.z + offset.z - sn * lx + cs * lz});
            }
        }
        c.building = static_cast<int>(i);
        c.city = city;
        c.baseY = b.position.y + offset.y + e.y0 * b.scale;
        c.topY = b.position.y + offset.y + e.y1 * b.scale;
        c.updateBounds();
        out.push_back(std::move(c));
    }
}

} // namespace

std::vector<BuildingCollider> computeBuildingColliders(const GeneratedWorld& world) {
    // outlines already known (geo footprint buildings), looked up by (city, building)
    std::vector<const BuildingCollider*> given(world.buildings.size(), nullptr);
    std::vector<std::vector<const BuildingCollider*>> givenCity(world.cities.size());
    for (std::size_t c = 0; c < world.cities.size(); ++c) givenCity[c].assign(world.cities[c].buildings.size(), nullptr);
    for (const BuildingCollider& c : world.buildingColliders) {
        if (c.building < 0 || c.ring.size() < 3) continue;
        const auto bi = static_cast<std::size_t>(c.building);
        if (c.city < 0) {
            if (bi < given.size()) given[bi] = &c;
        } else if (static_cast<std::size_t>(c.city) < givenCity.size() && bi < givenCity[c.city].size()) {
            givenCity[c.city][bi] = &c;
        }
    }
    std::vector<BuildingCollider> out;
    out.reserve(world.buildings.size());
    collect(world, world.buildings, -1, {0.f, 0.f, 0.f}, given, out);
    for (std::size_t c = 0; c < world.cities.size(); ++c)
        collect(world, world.cities[c].buildings, static_cast<int>(c), world.cities[c].origin, givenCity[c], out);
    return out;
}

// ---------------------------------------------------------------------------------------

void BuildingCollisionGrid::build(const std::vector<BuildingCollider>& colliders, float cellSize) {
    colliders_ = colliders;
    for (auto& c : colliders_) c.updateBounds();
    Vec2 lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
    std::vector<float> sizes;
    sizes.reserve(colliders_.size());
    for (const auto& c : colliders_) {
        lo = {std::min(lo.x, c.boundsMin.x), std::min(lo.y, c.boundsMin.y)};
        hi = {std::max(hi.x, c.boundsMax.x), std::max(hi.y, c.boundsMax.y)};
        sizes.push_back(std::max(c.boundsMax.x - c.boundsMin.x, c.boundsMax.y - c.boundsMin.y));
    }
    if (colliders_.empty()) {
        nx_ = nz_ = 0;
        cellStart_.assign(1, 0);
        cellItems_.clear();
        return;
    }
    if (cellSize <= 0.f) {
        std::nth_element(sizes.begin(), sizes.begin() + sizes.size() / 2, sizes.end());
        cellSize = std::max(1.f, 2.f * sizes[sizes.size() / 2]);
    }
    // at most ~4M cells
    const float span = std::max(hi.x - lo.x, hi.y - lo.y);
    cellSize = std::max(cellSize, span / 2048.f);
    cell_ = cellSize;
    origin_ = lo;
    nx_ = std::max(1, static_cast<int>(std::ceil((hi.x - lo.x) / cell_)) + 1);
    nz_ = std::max(1, static_cast<int>(std::ceil((hi.y - lo.y) / cell_)) + 1);
    const std::size_t nCells = static_cast<std::size_t>(nx_) * static_cast<std::size_t>(nz_);
    std::vector<int> count(nCells + 1, 0);
    auto forCells = [&](const BuildingCollider& c, auto&& f) {
        int i0, j0, i1, j1;
        cellRange(c.boundsMin.x, c.boundsMin.y, c.boundsMax.x, c.boundsMax.y, i0, j0, i1, j1);
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) f(static_cast<std::size_t>(i) + static_cast<std::size_t>(nx_) * j);
    };
    for (const auto& c : colliders_) forCells(c, [&](std::size_t k) { ++count[k + 1]; });
    for (std::size_t k = 0; k < nCells; ++k) count[k + 1] += count[k];
    cellStart_ = count;
    cellItems_.assign(static_cast<std::size_t>(count[nCells]), 0);
    std::vector<int> fill(count.begin(), count.end() - 1);
    for (std::size_t ci = 0; ci < colliders_.size(); ++ci)
        forCells(colliders_[ci], [&](std::size_t k) { cellItems_[static_cast<std::size_t>(fill[k]++)] = static_cast<int>(ci); });
    stamp_.assign(colliders_.size(), 0u);
    stampId_ = 0;
}

void BuildingCollisionGrid::cellRange(float minX, float minZ, float maxX, float maxZ, int& i0, int& j0, int& i1,
                                      int& j1) const {
    auto clampI = [](float v, int n) {
        const float f = std::floor(v);
        return f < 0.f ? 0 : f >= static_cast<float>(n - 1) ? n - 1 : static_cast<int>(f);
    };
    i0 = clampI((minX - origin_.x) / cell_, nx_);
    i1 = clampI((maxX - origin_.x) / cell_, nx_);
    j0 = clampI((minZ - origin_.y) / cell_, nz_);
    j1 = clampI((maxZ - origin_.y) / cell_, nz_);
}

void BuildingCollisionGrid::query(float minX, float minZ, float maxX, float maxZ, std::vector<int>& out) const {
    out.clear();
    if (nx_ == 0) return;
    if (++stampId_ == 0) { // wrapped: reset the stamps
        std::fill(stamp_.begin(), stamp_.end(), 0u);
        stampId_ = 1;
    }
    int i0, j0, i1, j1;
    cellRange(minX, minZ, maxX, maxZ, i0, j0, i1, j1);
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
            const std::size_t k = static_cast<std::size_t>(i) + static_cast<std::size_t>(nx_) * j;
            for (int s = cellStart_[k]; s < cellStart_[k + 1]; ++s) {
                const int ci = cellItems_[static_cast<std::size_t>(s)];
                const BuildingCollider& c = colliders_[static_cast<std::size_t>(ci)];
                if (stamp_[static_cast<std::size_t>(ci)] == stampId_) continue;
                stamp_[static_cast<std::size_t>(ci)] = stampId_;
                if (c.boundsMax.x < minX || c.boundsMin.x > maxX || c.boundsMax.y < minZ || c.boundsMin.y > maxZ) continue;
                out.push_back(ci);
            }
        }
    std::sort(out.begin(), out.end());
}

int BuildingCollisionGrid::colliderAt(float x, float y, float z) const {
    std::vector<int> near;
    query(x, z, x, z, near);
    for (int ci : near) {
        const BuildingCollider& c = colliders_[static_cast<std::size_t>(ci)];
        if (y >= c.baseY && y <= c.topY && c.containsXZ(x, z)) return ci;
    }
    return -1;
}

bool BuildingCollisionGrid::resolveCircle(float& x, float& z, float radius, float y0, float y1) const {
    bool moved = false;
    std::vector<int> near;
    for (int pass = 0; pass < 4; ++pass) { // corners between two buildings need a few passes
        query(x - radius, z - radius, x + radius, z + radius, near);
        bool any = false;
        for (int ci : near) {
            const BuildingCollider& c = colliders_[static_cast<std::size_t>(ci)];
            if (y1 < c.baseY || y0 > c.topY || c.ring.size() < 3) continue;
            // nearest point on the outline
            float best = 1e30f, px = x, pz = z;
            for (std::size_t i = 0, j = c.ring.size() - 1; i < c.ring.size(); j = i++) {
                const Vec2 &a = c.ring[j], &b = c.ring[i];
                const float ex = b.x - a.x, ez = b.y - a.y, l2 = ex * ex + ez * ez;
                const float t = l2 > 0.f ? std::min(1.f, std::max(0.f, ((x - a.x) * ex + (z - a.y) * ez) / l2)) : 0.f;
                const float qx = a.x + ex * t, qz = a.y + ez * t;
                const float d2 = (x - qx) * (x - qx) + (z - qz) * (z - qz);
                if (d2 < best) { best = d2; px = qx; pz = qz; }
            }
            const bool inside = c.containsXZ(x, z);
            const float d = std::sqrt(best);
            if (!inside && d >= radius) continue;
            float nx = x - px, nz = z - pz;
            if (d > 1e-6f) {
                nx /= d;
                nz /= d;
            } else { // exactly on the wall: push away from the bounds center
                nx = x - 0.5f * (c.boundsMin.x + c.boundsMax.x);
                nz = z - 0.5f * (c.boundsMin.y + c.boundsMax.y);
                const float l = std::sqrt(nx * nx + nz * nz);
                nx = l > 1e-6f ? nx / l : 1.f;
                nz = l > 1e-6f ? nz / l : 0.f;
            }
            if (inside) { nx = -nx; nz = -nz; } // the wall is outward from here
            const float push = inside ? d + radius : radius - d;
            x += nx * (push + 1e-4f);
            z += nz * (push + 1e-4f);
            any = moved = true;
        }
        if (!any) break;
    }
    return moved;
}

int BuildingCollisionGrid::raycast(const Vec3& from, const Vec3& to, float* tOut) const {
    int hit = -1;
    float bestT = 2.f;
    if (tOut) *tOut = 1.f;
    if (nx_ == 0) return -1;
    if (++stampId_ == 0) {
        std::fill(stamp_.begin(), stamp_.end(), 0u);
        stampId_ = 1;
    }
    const float dx = to.x - from.x, dy = to.y - from.y, dz = to.z - from.z;
    auto test = [&](int ci) {
        const BuildingCollider& c = colliders_[static_cast<std::size_t>(ci)];
        if (c.ring.size() < 3) return;
        auto yIn = [&](float t) {
            const float y = from.y + dy * t;
            return y >= c.baseY && y <= c.topY;
        };
        if (yIn(0.f) && c.containsXZ(from.x, from.z)) { // starts inside the prism
            if (0.f < bestT) { bestT = 0.f; hit = ci; }
            return;
        }
        for (std::size_t i = 0, j = c.ring.size() - 1; i < c.ring.size(); j = i++) { // walls
            const Vec2 &a = c.ring[j], &b = c.ring[i];
            const float ex = b.x - a.x, ez = b.y - a.y;
            const float den = dx * ez - dz * ex;
            if (std::fabs(den) < 1e-12f) continue;
            const float ax = a.x - from.x, az = a.y - from.z;
            const float t = (ax * ez - az * ex) / den;
            const float u = (ax * dz - az * dx) / den;
            if (t < 0.f || t > 1.f || u < 0.f || u > 1.f || t >= bestT) continue;
            if (yIn(t)) { bestT = t; hit = ci; }
        }
        if (std::fabs(dy) > 1e-12f) // flat top / bottom caps
            for (const float capY : {c.topY, c.baseY}) {
                const float t = (capY - from.y) / dy;
                if (t < 0.f || t > 1.f || t >= bestT) continue;
                if (c.containsXZ(from.x + dx * t, from.z + dz * t)) { bestT = t; hit = ci; }
            }
    };
    // walk the grid cells along the segment (2D DDA), nearest first; stop once a hit lies
    // before the next cell
    const float ddx = dx / cell_, ddz = dz / cell_;
    float gx = (from.x - origin_.x) / cell_, gz = (from.z - origin_.y) / cell_;
    // clip the segment to the grid rectangle [0, nx] x [0, nz] (grid units)
    float tEnter = 0.f, tExit = 1.f;
    auto clip = [&](float p0, float d, float hi) {
        if (std::fabs(d) < 1e-12f) return p0 >= 0.f && p0 <= hi;
        float a = (0.f - p0) / d, b = (hi - p0) / d;
        if (a > b) std::swap(a, b);
        tEnter = std::max(tEnter, a);
        tExit = std::min(tExit, b);
        return tEnter <= tExit;
    };
    if (!clip(gx, ddx, static_cast<float>(nx_)) || !clip(gz, ddz, static_cast<float>(nz_))) return -1;
    gx = std::min(std::max(gx + ddx * tEnter, 0.f), static_cast<float>(nx_) - 1e-3f);
    gz = std::min(std::max(gz + ddz * tEnter, 0.f), static_cast<float>(nz_) - 1e-3f);
    int i = static_cast<int>(std::floor(gx)), j = static_cast<int>(std::floor(gz));
    const int si = ddx > 0.f ? 1 : -1, sj = ddz > 0.f ? 1 : -1;
    const float inf = 1e30f;
    const float tdx = std::fabs(ddx) > 1e-12f ? 1.f / std::fabs(ddx) : inf;
    const float tdz = std::fabs(ddz) > 1e-12f ? 1.f / std::fabs(ddz) : inf;
    float tmx = std::fabs(ddx) > 1e-12f ? tEnter + (ddx > 0.f ? (std::floor(gx) + 1.f - gx) : (gx - std::floor(gx))) * tdx : inf;
    float tmz = std::fabs(ddz) > 1e-12f ? tEnter + (ddz > 0.f ? (std::floor(gz) + 1.f - gz) : (gz - std::floor(gz))) * tdz : inf;
    float tCell = tEnter; // t at which the current cell is entered
    for (int guard = 0; guard < 2 * (nx_ + nz_) + 4 && tCell <= tExit && tCell < bestT; ++guard) {
        if (i >= 0 && j >= 0 && i < nx_ && j < nz_) {
            const std::size_t k = static_cast<std::size_t>(i) + static_cast<std::size_t>(nx_) * j;
            for (int s = cellStart_[k]; s < cellStart_[k + 1]; ++s) {
                const int ci = cellItems_[static_cast<std::size_t>(s)];
                if (stamp_[static_cast<std::size_t>(ci)] == stampId_) continue;
                stamp_[static_cast<std::size_t>(ci)] = stampId_;
                test(ci);
            }
        } else {
            break; // left the grid
        }
        if (tmx < tmz) { tCell = tmx; tmx += tdx; i += si; }
        else { tCell = tmz; tmz += tdz; j += sj; }
    }
    if (tOut) *tOut = hit >= 0 ? bestT : 1.f;
    return hit;
}

} // namespace fuhglgraphics::procedural
