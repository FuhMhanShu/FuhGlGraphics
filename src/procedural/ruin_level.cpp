// PA-3c: overgrown ruins (see ruin_level.hpp).
//
// Pipeline: base dungeon level -> refine walls/trim/floors -> break walls down
// to a ragged, course-stepped height field (vertices clamped, degenerate
// triangles dropped, fresh breaks lightened) -> rubble at the wall feet ->
// trees in some rooms (floor heaves around them, props cleared) -> props and
// doors decay -> soil patches and grass tufts -> ivy, roots, vines on the
// remains -> stone weathering -> hash.
#include "fuhglgraphics/procedural/ruin_level.hpp"
#include "fuhglgraphics/procedural/vegetation.hpp"
#include "fuhglgraphics/procedural/weathering.hpp"
#include "grown_detail.hpp"
#include <fuhglgraphics/math/noise.hpp>

namespace fuhglgraphics::procedural {
namespace {
using namespace grown;
using fuhgl::math::cross;
using fuhgl::math::dot;
using fuhgl::math::length;

bool validParams(const RuinLevelParams& p) {
    return inRange(p.decay, 0, 1) && inRange(p.overgrowth, 0, 1) && inRange(p.trees, 0, 1) && inRange(p.weathering, 0, 1) &&
           inRange(p.season, 0, 1) &&
           (p.terrainMargin == 0 || inRange(p.terrainMargin, 2, 40));
}

/// Removes zero-area triangles (after clamping).
void dropDegenerate(MeshData& m) {
    std::vector<unsigned> keep;
    keep.reserve(m.indices.size());
    for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
        const Vec3 a = vpos(m, m.indices[i]), b = vpos(m, m.indices[i + 1]), c = vpos(m, m.indices[i + 2]);
        if (length(cross(b - a, c - a)) > 1e-6f) keep.insert(keep.end(), {m.indices[i], m.indices[i + 1], m.indices[i + 2]});
    }
    m.indices.swap(keep);
}

void box(MeshData& m, Vec3 center, Vec3 half, float yaw, float tiltX, float tiltZ, Vec3 color) {
    MeshOut o{&m};
    auto rot = [&](Vec3 v) {
        // tilt about x, then z, then yaw about y
        const float cx = dm::cos(tiltX), sx = dm::sin(tiltX), cz = dm::cos(tiltZ), sz = dm::sin(tiltZ);
        v = {v.x, v.y * cx - v.z * sx, v.y * sx + v.z * cx};
        v = {v.x * cz - v.y * sz, v.x * sz + v.y * cz, v.z};
        const float c = dm::cos(yaw), s = dm::sin(yaw);
        return Vec3{v.x * c + v.z * s, v.y, -v.x * s + v.z * c};
    };
    static const float faces[6][4][3] = {
        {{1, -1, -1}, {1, 1, -1}, {1, 1, 1}, {1, -1, 1}},     {{-1, -1, 1}, {-1, 1, 1}, {-1, 1, -1}, {-1, -1, -1}},
        {{-1, 1, -1}, {-1, 1, 1}, {1, 1, 1}, {1, 1, -1}},     {{-1, -1, 1}, {-1, -1, -1}, {1, -1, -1}, {1, -1, 1}},
        {{-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}},     {{1, -1, -1}, {-1, -1, -1}, {-1, 1, -1}, {1, 1, -1}}};
    static const float normals[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int f = 0; f < 6; ++f) {
        const Vec3 n = rot({normals[f][0], normals[f][1], normals[f][2]});
        const Vec3 shade = color * (f == 2 ? 1.08f : f == 3 ? .7f : .92f);
        unsigned id[4];
        for (int k = 0; k < 4; ++k)
            id[k] = o.vertex(center + rot({faces[f][k][0] * half.x, faces[f][k][1] * half.y, faces[f][k][2] * half.z}), n, shade);
        o.quad(id[0], id[1], id[2], id[3]);
    }
}

/// Grass tuft: thin bent blades, both windings.
void tuft(MeshData& m, Rng& rng, Vec3 base, float height, Vec3 tint) {
    MeshOut o{&m};
    const int blades = 5 + static_cast<int>(rng.unit() * 6);
    for (int b = 0; b < blades; ++b) {
        const float a = rng.range(0, kTwoPi), r = rng.range(0, .07f);
        const Vec3 root = base + Vec3{dm::cos(a) * r, 0, dm::sin(a) * r};
        const float lean = rng.range(.15f, .5f), dir = rng.range(0, kTwoPi), h = height * rng.range(.6f, 1.15f);
        const Vec3 tip = root + Vec3{dm::cos(dir) * lean * h, h, dm::sin(dir) * lean * h};
        const Vec3 mid = root + Vec3{dm::cos(dir) * lean * h * .35f, h * .55f, dm::sin(dir) * lean * h * .35f};
        const Vec3 side = Vec3{-dm::sin(dir), 0, dm::cos(dir)} * .012f;
        const Vec3 n = safeNormalize(cross(side, tip - root));
        const Vec3 cb = tint * .55f, ct = mix3(tint, Vec3{.75f, .72f, .4f}, rng.unit() * .4f);
        for (int face = 0; face < 2; ++face) {
            const Vec3 nn = face ? n * -1.f : n;
            const unsigned v0 = o.vertex(root - side, nn, cb), v1 = o.vertex(root + side, nn, cb);
            const unsigned v2 = o.vertex(mid + side * .7f, nn, mix3(cb, ct, .6f)), v3 = o.vertex(mid - side * .7f, nn, mix3(cb, ct, .6f));
            const unsigned v4 = o.vertex(tip, nn, ct);
            if (face == 0) { o.quad(v0, v1, v2, v3); o.tri(v3, v2, v4); }
            else { o.quad(v0, v3, v2, v1); o.tri(v3, v4, v2); }
        }
    }
}

/// Irregular flat patch (soil/moss) slightly above the floor.
void patch(MeshData& m, Rng& rng, const math::Noise& noise, Vec3 c, float r, Vec3 color) {
    MeshOut o{&m};
    const int segs = 14;
    const unsigned center = o.vertex(c + Vec3{0, .012f, 0}, {0, 1, 0}, color * .9f);
    for (int k = 0; k < segs; ++k) {
        const float a = kTwoPi * static_cast<float>(k) / segs;
        const float rr = r * (.75f + .45f * noise.perlin2(c.x + dm::cos(a) * 1.3f, c.z + dm::sin(a) * 1.3f) + .15f * rng.unit());
        o.vertex(c + Vec3{dm::cos(a) * rr, .006f, dm::sin(a) * rr}, {0, 1, 0}, color * (1.f + .1f * rng.unit()));
    }
    for (int k = 0; k < segs; ++k) o.tri(center, center + 1 + static_cast<unsigned>((k + 1) % segs), center + 1 + static_cast<unsigned>(k));
}
}  // namespace

bool generateRuinLevel(const RuinLevelParams& p, RuinLevel& out, std::string* error) {
    out = RuinLevel{};
    if (!validParams(p)) return fail(error, "Invalid ruin parameters");
    DungeonLevelParams lp = p.level;
    lp.ceilings = false;
    if (!generateDungeonLevel(lp, out.level, error)) return false;
    DungeonLevel& L = out.level;
    Rng rng(lp.seed * 31u + 977u);
    const math::Noise noise(lp.seed * 2654435761u + 4242u);
    const float H = lp.wallHeight, course = .3f;

    // ---- break the walls
    auto breakHeight = [&](float x, float z) {
        const float c = .7f * noise.perlin2(x * .11f + 3.f, z * .11f) + .3f * noise.perlin2(x * .37f, z * .37f - 5.f);
        float h = H * clampf(1.f - p.decay * (.55f + 1.25f * c), .1f, 1.f);
        h = std::floor(h / course + 1e-3f) * course;
        const auto bx = static_cast<std::int32_t>(std::floor(x / .6f)), bz = static_cast<std::int32_t>(std::floor(z / .6f));
        if (hash01(static_cast<std::uint32_t>(bx * 73856093) ^ static_cast<std::uint32_t>(bz * 19349663) ^ lp.seed) < .35f * p.decay) h -= course;
        return std::max(h, .35f);
    };
    struct Fall { Vec3 at, outward; float amount; Vec3 color; };
    std::vector<Fall> falls;
    for (MeshData* m : {&L.walls, &L.trim}) {
        refineMesh(*m, .35f);
        for (std::size_t i = 0; i < m->vertexCount(); ++i) {
            const Vec3 q = vpos(*m, i);
            if (q.y <= .2f || p.decay <= 0) continue;
            const float h = breakHeight(q.x, q.z);
            if (q.y <= h) continue;
            m->vertices[i * MeshData::kFloatsPerVertex + 1] = h;
            // Fresh break: lighter, rougher stone.
            const Vec3 c = vcol(*m, i);
            setCol(*m, i, clamp3(mix3(c, c * 1.15f + Vec3{.03f, .025f, .02f}, .4f)));
            if (m == &L.walls && rng.unit() < .012f) {
                const Vec3 n = vnrm(*m, i);
                const Vec3 hn = safeNormalize({n.x, 0, n.z}, {0, 0, 0});
                if (length(hn) > .5f) falls.push_back({{q.x, h, q.z}, hn, q.y - h, c});
            }
        }
        dropDegenerate(*m);
    }
    refineMesh(L.floors, .6f);

    TriangleGrid floorGrid;
    floorGrid.build({&L.floors}, .8f);
    TriangleGrid wallGrid;
    wallGrid.build({&L.walls}, .8f);
    auto floorBelow = [&](Vec3 q, float& y) {
        float t;
        Vec3 n;
        if (!floorGrid.raycast(q + Vec3{0, .5f, 0}, {0, -1, 0}, 8.f, t, n)) return false;
        y = q.y + .5f - t;
        return true;
    };

    // ---- trees in some rooms (largest first)
    std::vector<unsigned> order(L.rooms.size());
    for (unsigned i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](unsigned a, unsigned b) {
        return L.rooms[a].halfInterior.x * L.rooms[a].halfInterior.z > L.rooms[b].halfInterior.x * L.rooms[b].halfInterior.z;
    });
    const int treeCount = static_cast<int>(std::floor(p.trees * static_cast<float>(L.rooms.size()) * .6f + .5f));
    VegetationGenerator veg;
    for (int k = 0; k < treeCount && k < static_cast<int>(order.size()); ++k) {
        const auto& room = L.rooms[order[static_cast<std::size_t>(k)]];
        if (room.id == L.exit) continue;  // keep the stairwell clear
        const Vec3 at = room.center + Vec3{room.halfInterior.x * rng.range(-.45f, .45f), 0, room.halfInterior.z * rng.range(-.45f, .45f)};
        EcoEnvironment eco;
        eco.temperature = .55f; eco.humidity = .7f; eco.season = p.season;
        eco.seed = lp.seed * 17u + room.id;
        const VegetationMesh tree = veg.generate(VegetationGenerator::randomParams(eco, eco.seed, PlantHabit::Tree));
        float top = 0;
        for (std::size_t i = 0; i < tree.branches.vertexCount(); ++i) top = std::max(top, vpos(tree.branches, i).y);
        for (std::size_t i = 0; i < tree.leaves.vertexCount(); ++i) top = std::max(top, vpos(tree.leaves, i).y);
        if (top <= 0) continue;
        const float target = rng.range(5.5f, 8.5f) * std::min(1.f, room.halfInterior.x / 3.f + .3f);
        const float s = target / top;
        const float yaw = rng.range(0, kTwoPi), cy = dm::cos(yaw), sy = dm::sin(yaw);
        auto place = [&](const MeshData& src, MeshData& dst) {
            MeshData t = src;
            for (std::size_t i = 0; i < t.vertexCount(); ++i) {
                float* v = &t.vertices[i * MeshData::kFloatsPerVertex];
                const float x = v[0] * s, y = v[1] * s, z = v[2] * s;
                v[0] = at.x + x * cy + z * sy; v[1] = at.y + y; v[2] = at.z - x * sy + z * cy;
                const float nx = v[3], nz = v[5];
                v[3] = nx * cy + nz * sy; v[5] = -nx * sy + nz * cy;
            }
            append(dst, t);
        };
        place(tree.branches, out.treeBark);
        place(tree.leaves, out.treeLeaves);
        out.trees.push_back({at, target, room.id});
        // Heave the floor around the trunk and open it at the trunk.
        for (std::size_t i = 0; i < L.floors.vertexCount(); ++i) {
            const Vec3 q = vpos(L.floors, i);
            const float d = std::hypot(q.x - at.x, q.z - at.z);
            if (d > 2.f || std::fabs(q.y - at.y) > .5f) continue;
            const float f = (1.f - d / 2.f);
            L.floors.vertices[i * MeshData::kFloatsPerVertex + 1] += .22f * f * f * (.6f + .5f * noise.perlin2(q.x * 3.f, q.z * 3.f));
        }
    }
    // Remove floor triangles under the trunks (soil shows instead).
    if (!out.trees.empty()) {
        std::vector<unsigned> keep;
        for (std::size_t i = 0; i + 2 < L.floors.indices.size(); i += 3) {
            const Vec3 c = (vpos(L.floors, L.floors.indices[i]) + vpos(L.floors, L.floors.indices[i + 1]) + vpos(L.floors, L.floors.indices[i + 2])) / 3.f;
            bool hole = false;
            for (const auto& t : out.trees) hole = hole || (std::hypot(c.x - t.position.x, c.z - t.position.z) < .55f && std::fabs(c.y - t.position.y) < .6f);
            if (!hole) keep.insert(keep.end(), {L.floors.indices[i], L.floors.indices[i + 1], L.floors.indices[i + 2]});
        }
        L.floors.indices.swap(keep);
        for (const auto& t : out.trees) patch(out.ground, rng, noise, t.position + Vec3{0, .03f, 0}, 1.f, Vec3{.2f, .16f, .1f});
    }
    // Sunken tiles.
    for (std::size_t i = 0; i < L.floors.vertexCount(); ++i) {
        const Vec3 q = vpos(L.floors, i);
        L.floors.vertices[i * MeshData::kFloatsPerVertex + 1] += -.035f * p.decay * smooth01(.1f, .5f, noise.perlin2(q.x * .6f, q.z * .6f));
    }

    // ---- rubble at the wall feet
    for (const Fall& f : falls) {
        const int blocks = 1 + static_cast<int>(f.amount / H * 4.f * rng.unit());
        for (int b = 0; b < blocks; ++b) {
            const float side = rng.unit() < .5f ? 1.f : -1.f;
            const Vec3 q = f.at + f.outward * (side * rng.range(.35f, 1.5f)) + Vec3{rng.range(-.4f, .4f), 0, rng.range(-.4f, .4f)};
            float y;
            if (!floorBelow(q, y) || y > .6f) continue;
            const Vec3 half{rng.range(.14f, .3f), rng.range(.09f, .16f), rng.range(.12f, .22f)};
            box(out.rubble, {q.x, y + half.y * rng.range(.4f, .95f), q.z}, half, rng.range(0, kTwoPi), rng.range(-.35f, .35f),
                rng.range(-.35f, .35f), f.color * rng.range(.62f, .85f));
        }
    }

    // ---- props and doors decay
    {
        std::vector<int> remap(L.props.size(), -1);
        std::vector<DungeonPropPlacement> kept;
        std::vector<char> gone(L.props.size(), 0);
        for (std::size_t i = 0; i < L.props.size(); ++i) {
            const auto& pr = L.props[i];
            const bool door = pr.family == PropFamily::Door;
            float chance = door ? .7f * p.decay : .45f * p.decay;
            for (const auto& t : out.trees)
                if (std::hypot(pr.position.x - t.position.x, pr.position.z - t.position.z) < 1.6f) chance = 1;
            if (pr.support >= 0 && gone[static_cast<std::size_t>(pr.support)]) chance = 1;
            if (rng.unit() < chance) { gone[i] = 1; continue; }
            remap[i] = static_cast<int>(kept.size());
            kept.push_back(pr);
        }
        for (auto& pr : kept) if (pr.support >= 0) pr.support = remap[static_cast<std::size_t>(pr.support)];
        for (auto& po : L.portals) if (po.door >= 0) po.door = remap[static_cast<std::size_t>(po.door)];
        std::vector<DungeonLevelLight> lights;
        for (const auto& l : L.lights) {
            bool lost = false;
            for (std::size_t i = 0; i < L.props.size(); ++i)
                if (gone[i]) {
                    const auto& fp = L.props[i].footprint;
                    lost = lost || (l.position.x >= fp.minimum.x - .05f && l.position.x <= fp.maximum.x + .05f && l.position.z >= fp.minimum.z - .05f &&
                                    l.position.z <= fp.maximum.z + .05f && l.position.y >= fp.minimum.y - .05f && l.position.y <= fp.maximum.y + .05f);
                }
            if (!lost) lights.push_back(l);
        }
        L.props.swap(kept);
        L.lights.swap(lights);
    }

    // ---- soil patches and grass tufts
    if (p.overgrowth > 0) {
        float area = 0;
        for (const auto& r : L.rooms) area += 4.f * r.halfInterior.x * r.halfInterior.z;
        const int patches = static_cast<int>(area * .05f * p.overgrowth);
        const int tufts = static_cast<int>(area * 1.6f * p.overgrowth);
        auto randomFloor = [&](Vec3& q) {
            const auto& r = L.rooms[rng.index(L.rooms.size())];
            q = r.center + Vec3{r.halfInterior.x * rng.range(-1, 1), 0, r.halfInterior.z * rng.range(-1, 1)};
            float y;
            if (!floorBelow(q + Vec3{0, .4f, 0}, y)) return false;
            q.y = y;
            return true;
        };
        auto nearWall = [&](Vec3 q) {
            Vec3 w, wn;
            return wallGrid.closest(q + Vec3{0, .3f, 0}, 1.2f, w, wn) ? length(Vec3{w.x - q.x, 0, w.z - q.z}) : 9.f;
        };
        for (int i = 0; i < patches; ++i) {
            Vec3 q;
            if (!randomFloor(q)) continue;
            const bool moss = rng.unit() < .5f;
            patch(out.ground, rng, noise, q, rng.range(.4f, 1.3f), moss ? Vec3{.22f, .3f, .12f} : Vec3{.25f, .2f, .13f});
        }
        const Vec3 summer{.3f, .45f, .15f}, autumn{.55f, .45f, .2f};
        for (int i = 0, made = 0; made < tufts && i < tufts * 4; ++i) {
            Vec3 q;
            if (!randomFloor(q)) continue;
            const float wallD = nearWall(q);
            const float want = (1.f - smooth01(.2f, 1.1f, wallD)) * .8f + smooth01(.1f, .4f, noise.perlin2(q.x * .4f, q.z * .4f)) * .5f;
            if (rng.unit() > want) continue;
            tuft(out.ground, rng, q, rng.range(.15f, .42f), mix3(summer, autumn, p.season));
            ++made;
        }
    }

    // ---- meadow around the ruin
    if (p.terrainMargin > 0) {
        const float cell = .75f;
        const Vec3 lo{L.bounds.minimum.x - p.terrainMargin, 0.f, L.bounds.minimum.z - p.terrainMargin};
        const int nx = static_cast<int>((L.bounds.maximum.x - L.bounds.minimum.x + 2 * p.terrainMargin) / cell) + 1;
        const int nz = static_cast<int>((L.bounds.maximum.z - L.bounds.minimum.z + 2 * p.terrainMargin) / cell) + 1;
        // Cells covered by the ruin's floors (rooms, corridors, stairwell) stay open.
        std::vector<int> dist(static_cast<std::size_t>(nx) * nz, 1 << 20);
        std::vector<int> queue;
        for (int z = 0; z < nz; ++z)
            for (int x = 0; x < nx; ++x) {
                const Vec3 c = lo + Vec3{(x + .5f) * cell, 0, (z + .5f) * cell};
                float t;
                Vec3 n;
                bool covered = false;
                for (float ox : {-.15f, .15f})
                    for (float oz : {-.15f, .15f})
                        covered = covered || floorGrid.raycast(c + Vec3{ox, 3.f, oz}, {0, -1, 0}, 9.f, t, n);
                if (covered) { dist[static_cast<std::size_t>(z * nx + x)] = 0; queue.push_back(z * nx + x); }
            }
        for (std::size_t q = 0; q < queue.size(); ++q) {
            const int i = queue[q], x = i % nx, z = i / nx;
            for (int d = 0; d < 4; ++d) {
                const int xx = x + (d == 0) - (d == 1), zz = z + (d == 2) - (d == 3);
                if (xx < 0 || zz < 0 || xx >= nx || zz >= nz) continue;
                const int j = zz * nx + xx;
                if (dist[static_cast<std::size_t>(j)] > dist[static_cast<std::size_t>(i)] + 1) {
                    dist[static_cast<std::size_t>(j)] = dist[static_cast<std::size_t>(i)] + 1;
                    queue.push_back(j);
                }
            }
        }
        auto heightAt = [&](int x, int z) {
            const Vec3 c = lo + Vec3{x * cell, 0, z * cell};
            int d = 1 << 20;
            for (int dz = -1; dz <= 0; ++dz)
                for (int dx = -1; dx <= 0; ++dx) {
                    const int xx = std::max(0, std::min(nx - 1, x + dx)), zz = std::max(0, std::min(nz - 1, z + dz));
                    d = std::min(d, dist[static_cast<std::size_t>(zz * nx + xx)]);
                }
            const float away = smooth01(1.f, 6.f, static_cast<float>(d));
            return -.04f + away * (.35f + .45f * noise.perlin2(c.x * .07f, c.z * .07f) + .12f * noise.perlin2(c.x * .4f, c.z * .4f));
        };
        MeshOut o{&out.terrain};
        const Vec3 grass = mix3(Vec3{.26f, .38f, .13f}, Vec3{.45f, .4f, .2f}, p.season * .6f);
        std::vector<unsigned> ids(static_cast<std::size_t>(nx + 1) * (nz + 1));
        for (int z = 0; z <= nz; ++z)
            for (int x = 0; x <= nx; ++x) {
                const float y = heightAt(x, z);
                const Vec3 q = lo + Vec3{x * cell, y, z * cell};
                const float dx = heightAt(x + 1, z) - heightAt(x - 1, z), dz = heightAt(x, z + 1) - heightAt(x, z - 1);
                const float n1 = noise.perlin2(q.x * .3f, q.z * .3f), n2 = noise.perlin2(q.x * 1.7f + 9.f, q.z * 1.7f);
                const Vec3 col = mix3(grass * (.85f + .3f * n1), Vec3{.3f, .25f, .16f}, smooth01(.25f, .5f, n2) * .5f);
                ids[static_cast<std::size_t>(z * (nx + 1) + x)] = o.vertex(q, safeNormalize({-dx, 2 * cell, -dz}), col);
            }
        for (int z = 0; z < nz; ++z)
            for (int x = 0; x < nx; ++x) {
                if (dist[static_cast<std::size_t>(z * nx + x)] == 0) continue;
                const unsigned a = ids[static_cast<std::size_t>(z * (nx + 1) + x)], b = ids[static_cast<std::size_t>(z * (nx + 1) + x + 1)];
                const unsigned c = ids[static_cast<std::size_t>((z + 1) * (nx + 1) + x + 1)], d = ids[static_cast<std::size_t>((z + 1) * (nx + 1) + x)];
                o.quad(a, d, c, b);
            }
        // Grass on the meadow, denser near the walls.
        const int tufts = static_cast<int>(static_cast<float>(nx * nz) * .5f * (.3f + p.overgrowth));
        for (int i = 0; i < tufts; ++i) {
            const int x = static_cast<int>(rng.index(static_cast<std::size_t>(nx))), z = static_cast<int>(rng.index(static_cast<std::size_t>(nz)));
            const int d = dist[static_cast<std::size_t>(z * nx + x)];
            if (d == 0 || rng.unit() > .4f + .6f * (1.f - smooth01(1.f, 8.f, static_cast<float>(d)))) continue;
            const float fx = rng.unit(), fz = rng.unit();
            const float y = heightAt(x, z) * (1 - fx) * (1 - fz) + heightAt(x + 1, z) * fx * (1 - fz) + heightAt(x, z + 1) * (1 - fx) * fz +
                            heightAt(x + 1, z + 1) * fx * fz;
            tuft(out.ground, rng, lo + Vec3{(x + fx) * cell, y - .01f, (z + fz) * cell}, rng.range(.2f, .5f), grass * 1.1f);
        }
    }

    // ---- ivy, roots and vines on the remains
    if (p.overgrowth > 0) {
        OvergrowthParams op;
        op.seed = lp.seed * 7u + 3u;
        const float scale = static_cast<float>(L.rooms.size()) / 9.f;
        op.ivyStrands = std::min(400, static_cast<int>(110 * p.overgrowth * scale + .5f));
        op.ivyLength = 3.5f + 2.f * p.overgrowth;
        op.hangingVines = std::min(400, static_cast<int>(45 * p.overgrowth * scale + .5f));
        op.rootStrands = std::min(200, static_cast<int>(10 * p.overgrowth * scale + .5f));
        op.leafSize = .12f;
        op.season = p.season;
        for (const auto& t : out.trees)
            for (int k = 0; k < 5; ++k) {
                const float a = kTwoPi * static_cast<float>(k) / 5.f + rng.unit();
                op.rootSeeds.push_back(t.position + Vec3{dm::cos(a) * .35f, .05f, dm::sin(a) * .35f});
            }
        // Explicit root seeds disable the auto edge roots: add some edge roots by hand.
        if (!op.rootSeeds.empty()) {
            TriangleGrid wg;
            wg.build({&L.walls}, .8f);
            for (int k = 0, tries = 0; k < op.rootStrands && tries < 4000; ++tries) {
                Vec3 a, b, c, n;
                wg.triangle(rng.index(wg.triangleCount()), a, b, c, n);
                if (n.y < .9f) continue;
                op.rootSeeds.push_back((a + b + c) / 3.f);
                ++k;
            }
        }
        op.rootThickness = .07f;
        if (!growOvergrowth({&L.floors, &L.walls, &L.trim, &out.rubble}, op, out.plants, error)) return false;
    }

    // ---- weathering
    if (p.weathering > 0) {
        WeatheringParams wp;
        wp.seed = lp.seed;
        wp.age = p.weathering;
        wp.moss = clampf(.3f + .7f * p.overgrowth, 0, 1);
        wp.damp = .5f;
        for (MeshData* m : {&L.walls, &L.trim, &L.floors, &out.rubble}) weatherMesh(*m, wp, WeatherSurface::Stone);
    }

    // ---- measurements and hash
    out.minWallHeight = 1e9f;
    out.maxWallHeight = 0;
    for (std::size_t i = 0; i < L.walls.vertexCount(); ++i) out.maxWallHeight = std::max(out.maxWallHeight, vpos(L.walls, i).y);
    {
        // Lowest remaining wall top: lowest up-facing wall vertex above 0.2 m.
        for (std::size_t i = 0; i < L.walls.vertexCount(); ++i)
            if (vnrm(L.walls, i).y > .9f && vpos(L.walls, i).y > .2f) out.minWallHeight = std::min(out.minWallHeight, vpos(L.walls, i).y);
        if (out.minWallHeight > 1e8f) out.minWallHeight = 0;
    }
    std::uint64_t h = fnvU(L.contentHash, kRuinLevelGeneratorVersion);
    h = fnvF(h, p.decay); h = fnvF(h, p.overgrowth); h = fnvF(h, p.trees); h = fnvF(h, p.weathering); h = fnvF(h, p.season);
    for (const MeshData* m : {&L.floors, &L.walls, &L.trim, &out.rubble, &out.ground, &out.terrain, &out.treeBark, &out.treeLeaves})
        h = fnvMesh(h, *m);
    h = fnvU(h, static_cast<std::uint32_t>(out.plants.contentHash));
    h = fnvU(h, static_cast<std::uint32_t>(out.plants.contentHash >> 32));
    for (const auto& pr : L.props) { h = fnvF(h, pr.position.x); h = fnvF(h, pr.position.z); h = fnvU(h, pr.seed); }
    out.contentHash = h;
    return true;
}
}  // namespace fuhglgraphics::procedural
