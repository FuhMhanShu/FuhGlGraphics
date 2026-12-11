#include <fuhglgraphics/water/river.hpp>

#include <fuhgl/math/noise.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::water {

using fuhgl::math::Vec2;
using fuhgl::math::Vec3;

namespace {

constexpr float kG = 9.81f;

float sstep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

Vec2 norm2(const Vec2& v, const Vec2& fallback) {
    const float l = std::sqrt(v.x * v.x + v.y * v.y);
    return l > 1e-6f ? Vec2{v.x / l, v.y / l} : fallback;
}

Vec2 rot2(const Vec2& v, float a) {
    const float c = std::cos(a), s = std::sin(a);
    return {v.x * c - v.y * s, v.x * s + v.y * c};
}

void pushVertex(fuhgl::render::MeshData& m, const Vec3& p, const Vec3& n, const Vec3& vel, float foam, float depth) {
    m.vertices.insert(m.vertices.end(), {p.x, p.y, p.z, n.x, n.y, n.z, vel.x, vel.y, vel.z, foam, depth});
}

} // namespace

float manningSpeed(float depth, float slope, float roughness, float minV, float maxV) {
    const float v = (1.f / std::max(roughness, 1e-3f)) * std::pow(std::max(depth, 0.f), 2.f / 3.f) *
                    std::sqrt(std::max(slope, 0.f));
    return std::clamp(v, minV, maxV);
}

float waterfallThrow(float v0, float height) {
    return std::max(v0, 0.f) * std::sqrt(2.f * std::max(height, 0.f) / kG);
}

River traceRiver(const HeightFn& height, const RiverParams& p) {
    River r;
    if (!height) return r;
    const fuhgl::math::Noise noise(p.seed * 2654435761u + 17u);
    const float step = std::max(p.step, 0.1f);
    auto grad = [&](const Vec2& q) {
        const float e = step * 0.5f;
        return Vec2{(height(q.x + e, q.y) - height(q.x - e, q.y)) / (2.f * e),
                    (height(q.x, q.y + e) - height(q.x, q.y - e)) / (2.f * e)};
    };
    auto inBounds = [&](const Vec2& q) {
        return q.x >= p.boundsMin.x && q.y >= p.boundsMin.y && q.x <= p.boundsMax.x && q.y <= p.boundsMax.y;
    };

    // --- 1. course: steepest descent + momentum + meander, pits are crossed (the surface
    // stays level/monotone and the carver cuts the trench) ---------------------------------
    Vec2 pos = p.source;
    Vec2 dir = norm2(p.initialDir, Vec2{0.f, 0.f});
    {
        const Vec2 g = grad(pos);
        if (dir.x == 0.f && dir.y == 0.f) dir = norm2(Vec2{-g.x, -g.y}, Vec2{0.f, 1.f});
    }
    float surf = height(pos.x, pos.y) - p.bankDrop;
    int buried = 0; // samples deep below the terrain (a basin without outlet)
    for (int i = 0; i < std::max(p.maxSteps, 2); ++i) {
        RiverPoint rp;
        rp.terrain = height(pos.x, pos.y);
        rp.pos = {pos.x, surf, pos.y};
        rp.dir = dir;
        r.path.push_back(rp);
        if (surf <= p.sinkLevel) {
            r.reachedSink = true;
            break;
        }
        // desired direction: downhill, bent by the meander noise
        const Vec2 g = grad(pos);
        Vec2 down = norm2(Vec2{-g.x, -g.y}, dir);
        const float m = noise.fbm3(pos.x * p.meanderScale, 0.37f, pos.y * p.meanderScale, 2) * 2.2f * p.meander;
        down = rot2(down, m);
        // look ahead: of 9 candidate headings within +-80 deg of the blended direction take
        // the lowest ground (water finds the gap), weighted toward keeping the course
        const Vec2 blended = norm2(Vec2{dir.x * p.inertia + down.x * (1.f - p.inertia),
                                        dir.y * p.inertia + down.y * (1.f - p.inertia)}, dir);
        Vec2 best = blended;
        float bestScore = 1e30f;
        for (int k = -4; k <= 4; ++k) {
            const Vec2 c = rot2(blended, static_cast<float>(k) * 0.35f);
            const float hc = height(pos.x + c.x * step * 2.f, pos.y + c.y * step * 2.f);
            const float score = hc + std::fabs(static_cast<float>(k)) * 0.04f * step;
            if (score < bestScore) {
                bestScore = score;
                best = c;
            }
        }
        // never turn back on itself
        if (best.x * dir.x + best.y * dir.y < -0.2f) best = blended;
        dir = norm2(Vec2{dir.x * 0.35f + best.x * 0.65f, dir.y * 0.35f + best.y * 0.65f}, dir);
        const Vec2 next{pos.x + dir.x * step, pos.y + dir.y * step};
        if (!inBounds(next)) break;
        const float hn = height(next.x, next.y);
        float surfNext = std::min(surf - p.minSurfaceSlope * step, hn - p.bankDrop);
        if (surfNext <= p.sinkLevel) surfNext = p.sinkLevel;
        buried = (hn - surfNext > 10.f) ? buried + 1 : 0;
        if (buried > 25) break; // no outlet: the trench would become a canyon
        pos = next;
        surf = surfNext;
    }
    if (r.path.size() < 2) return r;

    // --- 2. smooth the centerline (keeps the meanders, removes the step jitter) ----------
    for (int it = 0; it < 2; ++it) {
        std::vector<RiverPoint> s = r.path;
        for (std::size_t i = 1; i + 1 < r.path.size(); ++i) {
            s[i].pos.x = 0.25f * r.path[i - 1].pos.x + 0.5f * r.path[i].pos.x + 0.25f * r.path[i + 1].pos.x;
            s[i].pos.z = 0.25f * r.path[i - 1].pos.z + 0.5f * r.path[i].pos.z + 0.25f * r.path[i + 1].pos.z;
        }
        r.path = s;
    }
    const std::size_t n = r.path.size();
    float dist = 0.f;
    for (std::size_t i = 0; i < n; ++i) {
        if (i > 0) {
            const float dx = r.path[i].pos.x - r.path[i - 1].pos.x, dz = r.path[i].pos.z - r.path[i - 1].pos.z;
            dist += std::sqrt(dx * dx + dz * dz);
        }
        r.path[i].distance = dist;
        const std::size_t a = i > 0 ? i - 1 : i, b = i + 1 < n ? i + 1 : i;
        r.path[i].dir = norm2(Vec2{r.path[b].pos.x - r.path[a].pos.x, r.path[b].pos.z - r.path[a].pos.z}, r.path[i].dir);
    }
    r.length = dist;

    // --- 3. waterfalls: a surface drop >= fallMinHeight within fallMaxRun ----------------
    const int look = std::max(1, static_cast<int>(std::ceil(p.fallMaxRun / step)));
    std::vector<char> inFall(n, 0);
    for (std::size_t i = 0; i + 1 < n; ++i) {
        std::size_t k = 0;
        for (std::size_t j = i + 1; j < n && j <= i + static_cast<std::size_t>(look); ++j)
            if (r.path[i].pos.y - r.path[j].pos.y >= p.fallMinHeight) {
                k = j;
                break;
            }
        if (k == 0) continue;
        // a fall needs a sheer step (steeper than ~42 deg); a steep slope is rapids. The lip
        // is the last sample before that step, not the start of the lookahead window.
        std::size_t s = i;
        while (s < k && r.path[s].pos.y - r.path[s + 1].pos.y <= 0.9f * step) ++s;
        if (s >= k) continue;
        // the curtain continues while the next samples keep dropping steeply (one cliff)
        k = s + 1;
        while (k + 1 < n && r.path[k].pos.y - r.path[k + 1].pos.y > 0.6f * step) ++k;
        if (r.path[s].pos.y - r.path[k].pos.y < p.fallMinHeight) {
            i = k - 1;
            continue;
        }
        i = s;
        Waterfall wf;
        wf.pathIndex = static_cast<int>(i);
        wf.lip = r.path[i].pos;
        wf.dir = r.path[i].dir;
        wf.height = r.path[i].pos.y - r.path[k].pos.y;
        wf.base = {0.f, r.path[k].pos.y, 0.f}; // xz after the speeds are known
        r.path[i].lip = true;
        for (std::size_t j = i + 1; j < k; ++j) inFall[j] = 1;
        r.falls.push_back(wf);
        i = k - 1; // resume scanning at the base
    }

    // --- 4. hydraulics: discharge, depth, slope, Manning speed, width by continuity ------
    std::vector<float> slope(n, p.minSurfaceSlope);
    for (std::size_t i = 0; i < n; ++i) {
        if (r.path[i].lip || inFall[i]) continue;
        const std::size_t b = std::min(n - 1, i + 1);
        const float run = std::max(r.path[b].distance - r.path[i].distance, 1e-3f);
        if (b + 1 <= n && !inFall[b] && !r.path[i].lip) slope[i] = std::max((r.path[i].pos.y - r.path[b].pos.y) / run, 0.f);
    }
    std::vector<float> sm(n);
    for (std::size_t i = 0; i < n; ++i) { // a 7-sample mean keeps single bumps out of the speed
        float s = 0.f, w = 0.f;
        for (int o = -3; o <= 3; ++o) {
            const long j = static_cast<long>(i) + o;
            if (j < 0 || j >= static_cast<long>(n) || inFall[static_cast<std::size_t>(j)]) continue;
            s += slope[static_cast<std::size_t>(j)];
            w += 1.f;
        }
        sm[i] = w > 0.f ? s / w : slope[i];
    }
    for (std::size_t i = 0; i < n; ++i) {
        RiverPoint& rp = r.path[i];
        rp.discharge = p.sourceDischarge + p.dischargeGrowth * rp.distance;
        rp.depth = p.depthPerDischarge * std::pow(rp.discharge, 0.4f);
        rp.slope = std::max(sm[i], p.minSurfaceSlope);
        rp.speed = manningSpeed(rp.depth, rp.slope, p.roughness, p.minSpeed, p.maxSpeed);
        rp.width = std::clamp(rp.discharge / std::max(rp.depth * rp.speed, 1e-3f), 1.2f, 90.f);
        rp.foam = sstep(p.rapidsSlope, p.rapidsSlope * 3.f, rp.slope);
    }
    // the curtain launches with the lip speed; the plunge pool sits where the sheet lands
    for (Waterfall& wf : r.falls) {
        const RiverPoint& lip = r.path[static_cast<std::size_t>(wf.pathIndex)];
        wf.width = lip.width;
        wf.speed = std::max(lip.speed, 0.8f);
        wf.throwDistance = waterfallThrow(wf.speed, wf.height);
        wf.impactSpeed = std::sqrt(wf.speed * wf.speed + 2.f * kG * wf.height);
        wf.base.x = wf.lip.x + wf.dir.x * wf.throwDistance;
        wf.base.z = wf.lip.z + wf.dir.y * wf.throwDistance;
        // plunge-pool foam decays downstream over a run that grows with the fall energy
        const float baseDist = lip.distance + wf.throwDistance;
        const float decay = 5.f + 0.9f * wf.height;
        for (RiverPoint& q : r.path)
            if (q.distance > baseDist - 1.f)
                q.foam = std::max(q.foam, std::exp(-std::max(q.distance - baseDist, 0.f) / decay) * std::min(1.f, 0.4f + wf.height * 0.08f));
        for (int s = -1; s <= 1; ++s)
            r.sprayPoints.push_back({wf.base.x - wf.dir.y * wf.width * 0.3f * s, wf.base.y + 0.3f,
                                     wf.base.z + wf.dir.x * wf.width * 0.3f * s});
    }
    // the points inside a fall carry the lip values (they are not drawn as ribbon)
    for (std::size_t i = 1; i < n; ++i)
        if (inFall[i]) {
            const RiverPoint& prev = r.path[i - 1];
            r.path[i].width = prev.width;
            r.path[i].speed = prev.speed;
            r.path[i].depth = prev.depth;
        }
    r.mouth = r.path.back().pos;
    r.drop = r.path.front().pos.y - r.path.back().pos.y;
    buildRiverMeshes(r, p);
    return r;
}

void buildRiverMeshes(River& r, const RiverParams& p) {
    r.surface = {};
    r.curtains = {};
    const std::size_t n = r.path.size();
    if (n < 2) return;
    const int segs = std::max(2, p.crossSegments);
    const int cols = segs + 1;
    // which samples lie inside a waterfall (between a lip and its base sample)
    std::vector<char> skip(n, 0);
    for (const Waterfall& wf : r.falls) {
        const std::size_t i = static_cast<std::size_t>(wf.pathIndex);
        for (std::size_t j = i + 1; j < n && r.path[j].pos.y > wf.base.y + 1e-4f; ++j) skip[j] = 1;
    }
    // --- ribbons: one strip per reach (cut at every lip, restarting at the base) ----------
    std::vector<int> rowStart(n, -1);
    for (std::size_t i = 0; i < n; ++i) {
        if (skip[i]) continue;
        const RiverPoint& rp = r.path[i];
        const Vec2 perp{-rp.dir.y, rp.dir.x};
        const float hw = rp.width * 0.5f;
        const float reach = hw * (1.f + p.bankOverlap);
        const Vec3 nrm = fuhgl::math::normalize(Vec3{rp.dir.x * rp.slope, 1.f, rp.dir.y * rp.slope});
        rowStart[i] = static_cast<int>(r.surface.vertexCount());
        for (int c = 0; c < cols; ++c) {
            const float o = (2.f * static_cast<float>(c) / static_cast<float>(segs) - 1.f) * reach;
            const float q = std::min(std::fabs(o) / std::max(hw, 1e-3f), 1.f);
            const float profile = std::max(0.25f, 1.f - 0.65f * q * q); // slower near the banks
            Vec3 vel{rp.dir.x * rp.speed * profile, -rp.slope * rp.speed * profile, rp.dir.y * rp.speed * profile};
            const float depth = std::max(rp.depth * (1.f - q * q), 0.f);
            Vec3 pos{rp.pos.x + perp.x * o, rp.pos.y, rp.pos.z + perp.y * o};
            float foam = rp.foam * (0.75f + 0.25f * q);
            if (rp.lip) { // stretch the last row to the edge so the curtain attaches
                pos.x += rp.dir.x * 0.15f;
                pos.z += rp.dir.y * 0.15f;
                foam = std::max(foam, 0.25f);
            }
            pushVertex(r.surface, pos, nrm, vel, std::clamp(foam, 0.f, 1.f), depth);
        }
    }
    for (std::size_t i = 0; i + 1 < n; ++i) {
        if (rowStart[i] < 0 || rowStart[i + 1] < 0 || r.path[i].lip) continue;
        const unsigned a0 = static_cast<unsigned>(rowStart[i]), b0 = static_cast<unsigned>(rowStart[i + 1]);
        for (int c = 0; c < segs; ++c) {
            const unsigned a = a0 + c, b = b0 + c;
            // counter-clockwise seen from above (normal +y)
            r.surface.indices.insert(r.surface.indices.end(), {a, a + 1, b, a + 1, b + 1, b});
        }
    }
    // --- waterfall curtains: ballistic sheets from the lip to the pool surface ----------
    for (const Waterfall& wf : r.falls) {
        const Vec2 perp{-wf.dir.y, wf.dir.x};
        const float v0 = wf.speed;
        const float tEnd = std::sqrt(2.f * (wf.height + 0.4f) / kG); // a little below the pool surface
        const int rows = std::clamp(static_cast<int>(wf.height * 1.5f) + 6, 8, 64);
        const unsigned base = static_cast<unsigned>(r.curtains.vertexCount());
        for (int rI = 0; rI <= rows; ++rI) {
            const float t = tEnd * static_cast<float>(rI) / static_cast<float>(rows);
            const float fall = 0.5f * kG * t * t;
            const float spread = 1.f + 0.18f * (fall / std::max(wf.height, 1e-3f)); // the sheet fans out
            const Vec3 nrm = fuhgl::math::normalize(Vec3{wf.dir.x * kG * t, v0, wf.dir.y * kG * t});
            const Vec3 vel{wf.dir.x * v0, -kG * t, wf.dir.y * v0};
            const float foam = 0.3f + 0.7f * sstep(0.f, tEnd * 0.55f, t);
            for (int c = 0; c < cols; ++c) {
                const float o = (2.f * static_cast<float>(c) / static_cast<float>(segs) - 1.f) * wf.width * 0.5f * spread;
                // the sheet is thinner at the sides: a slight curl back at the edges
                const float edge = std::fabs(o) / std::max(wf.width * 0.5f * spread, 1e-3f);
                const float curl = -0.25f * edge * edge * std::min(1.f, t * 2.f);
                const Vec3 pos{wf.lip.x + wf.dir.x * (v0 * t + curl) + perp.x * o, wf.lip.y - fall,
                               wf.lip.z + wf.dir.y * (v0 * t + curl) + perp.y * o};
                pushVertex(r.curtains, pos, nrm, vel, std::clamp(foam + 0.2f * edge, 0.f, 1.f), 0.25f * (1.f - 0.6f * edge));
            }
        }
        for (int rI = 0; rI < rows; ++rI)
            for (int c = 0; c < segs; ++c) {
                const unsigned a = base + static_cast<unsigned>(rI * cols + c), b = a + static_cast<unsigned>(cols);
                r.curtains.indices.insert(r.curtains.indices.end(), {a, b, a + 1, a + 1, b, b + 1});
            }
    }
}

// --- RiverCarver -----------------------------------------------------------------------

RiverCarver::RiverCarver(const std::vector<const River*>& rivers, float cellSize) : cell_(std::max(cellSize, 1.f)) {
    build(rivers);
}

RiverCarver::RiverCarver(const River& river, float cellSize) : cell_(std::max(cellSize, 1.f)) {
    build({&river});
}

void RiverCarver::build(const std::vector<const River*>& rivers) {
    for (const River* rv : rivers) {
        if (!rv || rv->path.size() < 2) continue;
        const auto& path = rv->path;
        // samples inside a fall: the cliff keeps its rock (no bed segment through the curtain)
        std::vector<char> inFall(path.size(), 0);
        for (const Waterfall& wf : rv->falls)
            for (std::size_t j = static_cast<std::size_t>(wf.pathIndex) + 1;
                 j < path.size() && path[j].pos.y > wf.base.y + 1e-4f; ++j)
                inFall[j] = 1;
        for (std::size_t i = 0; i + 1 < path.size(); ++i) {
            if (path[i].lip || inFall[i] || inFall[i + 1]) continue;
            const RiverPoint &a = path[i], &b = path[i + 1];
            segs_.push_back({{a.pos.x, a.pos.z}, {b.pos.x, b.pos.z}, a.pos.y, b.pos.y, a.width * 0.5f, b.width * 0.5f,
                             a.depth, b.depth, a.foam, b.foam, a.speed, b.speed, 0.f});
        }
        // plunge pools: short, wide, deep segments at the impact point
        for (const Waterfall& wf : rv->falls) {
            const float pr = wf.width * 0.5f + 1.f + 0.08f * wf.height;
            const Vec2 c{wf.base.x, wf.base.z};
            const Vec2 d{wf.dir.x * 0.5f, wf.dir.y * 0.5f};
            segs_.push_back({{c.x - d.x, c.y - d.y}, {c.x + d.x, c.y + d.y}, wf.base.y, wf.base.y, pr, pr,
                             1.2f, 1.2f, 1.f, 1.f, 1.f, 1.f, 1.6f + 0.05f * wf.height});
        }
    }
    if (segs_.empty()) return;
    Vec2 lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
    for (const Seg& s : segs_) {
        maxReach_ = std::max(maxReach_, std::max(s.ha, s.hb) * 2.4f + 0.5f);
        lo = {std::min(lo.x, std::min(s.a.x, s.b.x)), std::min(lo.y, std::min(s.a.y, s.b.y))};
        hi = {std::max(hi.x, std::max(s.a.x, s.b.x)), std::max(hi.y, std::max(s.a.y, s.b.y))};
    }
    gmin_ = {lo.x - maxReach_, lo.y - maxReach_};
    gw_ = static_cast<int>((hi.x - lo.x + 2.f * maxReach_) / cell_) + 1;
    gh_ = static_cast<int>((hi.y - lo.y + 2.f * maxReach_) / cell_) + 1;
    grid_.assign(static_cast<std::size_t>(gw_) * gh_, {});
    for (std::size_t k = 0; k < segs_.size(); ++k) {
        const Seg& s = segs_[k];
        const float r = std::max(s.ha, s.hb) * 2.4f + 0.5f;
        const int x0 = std::max(0, static_cast<int>((std::min(s.a.x, s.b.x) - r - gmin_.x) / cell_));
        const int x1 = std::min(gw_ - 1, static_cast<int>((std::max(s.a.x, s.b.x) + r - gmin_.x) / cell_));
        const int z0 = std::max(0, static_cast<int>((std::min(s.a.y, s.b.y) - r - gmin_.y) / cell_));
        const int z1 = std::min(gh_ - 1, static_cast<int>((std::max(s.a.y, s.b.y) + r - gmin_.y) / cell_));
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x) grid_[static_cast<std::size_t>(z) * gw_ + x].push_back(static_cast<int>(k));
    }
}

bool RiverCarver::nearest(float x, float z, const Seg*& seg, float& t, float& dist) const {
    if (segs_.empty()) return false;
    const int gx = static_cast<int>((x - gmin_.x) / cell_), gz = static_cast<int>((z - gmin_.y) / cell_);
    if (gx < 0 || gz < 0 || gx >= gw_ || gz >= gh_) return false;
    float best = 1e30f;
    seg = nullptr;
    // relative distance (dist / local half width): a wide pool wins over a thin neighbor
    for (int k : grid_[static_cast<std::size_t>(gz) * gw_ + gx]) {
        const Seg& s = segs_[static_cast<std::size_t>(k)];
        const Vec2 ab{s.b.x - s.a.x, s.b.y - s.a.y}, ap{x - s.a.x, z - s.a.y};
        const float l2 = ab.x * ab.x + ab.y * ab.y;
        const float tt = l2 > 1e-8f ? std::clamp((ap.x * ab.x + ap.y * ab.y) / l2, 0.f, 1.f) : 0.f;
        const float dx = ap.x - ab.x * tt, dz = ap.y - ab.y * tt;
        const float d = std::sqrt(dx * dx + dz * dz);
        const float hw = s.ha + (s.hb - s.ha) * tt;
        const float rel = d / std::max(hw, 0.1f);
        if (rel < best) {
            best = rel;
            seg = &s;
            t = tt;
            dist = d;
        }
    }
    return seg != nullptr;
}

float RiverCarver::carve(float x, float z, float h) const {
    const Seg* s = nullptr;
    float t = 0.f, d = 0.f;
    if (!nearest(x, z, s, t, d)) return h;
    const float w = s->wa + (s->wb - s->wa) * t;
    const float hw = std::max(s->ha + (s->hb - s->ha) * t, 0.3f);
    const float dep = s->da + (s->db - s->da) * t + s->pool;
    if (d >= hw * 2.4f) return h;
    if (d < hw) { // channel: parabolic bed, never above the water (thin film at the edge)
        const float q = d / hw;
        const float bed = w - 0.06f - dep * (1.f - q * q);
        return std::min(h, bed);
    }
    // banks: from the water line up to bankDrop above it, then back to the terrain;
    // lower terrain is raised to a levee so the river stays in its bed
    const float bank = w - 0.06f + 0.6f * sstep(hw, hw * 1.6f, d);
    return bank + (h - bank) * sstep(hw * 1.6f, hw * 2.4f, d);
}

bool RiverCarver::waterAt(float x, float z, float* surface, float* foam, float* speed) const {
    const Seg* s = nullptr;
    float t = 0.f, d = 0.f;
    if (!nearest(x, z, s, t, d)) return false;
    const float hw = s->ha + (s->hb - s->ha) * t;
    if (d > hw) return false;
    if (surface) *surface = s->wa + (s->wb - s->wa) * t;
    if (foam) *foam = s->fa + (s->fb - s->fa) * t;
    if (speed) *speed = s->va + (s->vb - s->va) * t;
    return true;
}

} // namespace fuhglgraphics::water
