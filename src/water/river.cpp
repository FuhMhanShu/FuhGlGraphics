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

// samples strictly between a lip and its pool sample (not drawn as ribbon, no bed)
std::vector<char> fallMask(const River& r) {
    const std::size_t n = r.path.size();
    std::vector<char> m(n, 0);
    for (const Waterfall& wf : r.falls) {
        const std::size_t li = static_cast<std::size_t>(std::max(wf.pathIndex, 0));
        const std::size_t bi = std::min(static_cast<std::size_t>(std::max(wf.baseIndex, 0)), n);
        for (std::size_t j = li + 1; j < bi; ++j) m[j] = 1;
    }
    return m;
}

bool isLipIndex(const River& r, std::size_t i) {
    for (const Waterfall& wf : r.falls)
        if (static_cast<std::size_t>(wf.pathIndex) == i) return true;
    return false;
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
        wf.baseIndex = static_cast<int>(k);
        r.path[i].lip = true;
        for (std::size_t j = i + 1; j < k; ++j) inFall[j] = 1;
        r.falls.push_back(wf);
        i = k - 1; // resume scanning at the base
    }

    // --- 4. reach geometry: surface slope per sample (7-sample mean, falls excluded) -----
    std::vector<float> slope(n, p.minSurfaceSlope);
    for (std::size_t i = 0; i + 1 < n; ++i) {
        if (r.path[i].lip || inFall[i] || inFall[i + 1]) continue;
        const float run = std::max(r.path[i + 1].distance - r.path[i].distance, 1e-3f);
        slope[i] = std::max((r.path[i].pos.y - r.path[i + 1].pos.y) / run, 0.f);
    }
    for (std::size_t i = 0; i < n; ++i) { // the mean keeps single bumps out of the speed
        float s = 0.f, w = 0.f;
        for (int o = -3; o <= 3; ++o) {
            const long j = static_cast<long>(i) + o;
            if (j < 0 || j >= static_cast<long>(n) || inFall[static_cast<std::size_t>(j)]) continue;
            s += slope[static_cast<std::size_t>(j)];
            w += 1.f;
        }
        RiverPoint& rp = r.path[i];
        rp.slope = std::max(w > 0.f ? s / w : slope[i], p.minSurfaceSlope);
        rp.baseSurface = rp.pos.y;
    }
    for (Waterfall& wf : r.falls) // fixed tessellation: the topology never depends on the flow
        wf.curtainRows = std::clamp(static_cast<int>(wf.height * std::max(p.curtainRowsPerMeter, 0.1f)) + 6, 8, 96);

    // --- 5. flow state: hydraulics, level, waterfalls, meshes ----------------------------
    updateRiverFlow(r, p, RiverFlowState{}, true);
    return r;
}

float brinkDepth(float q) {
    const float yc = std::cbrt(std::max(q, 0.f) * std::max(q, 0.f) / kG);
    return 0.715f * yc;
}

void updateRiverFlow(River& r, const RiverParams& p, const RiverFlowState& flow, bool rebuildMeshes) {
    r.flow = flow;
    r.sprayPoints.clear();
    const std::size_t n = r.path.size();
    if (n < 2) {
        if (rebuildMeshes) buildRiverMeshes(r, p);
        return;
    }
    const float scale = std::max(flow.dischargeScale, 1e-3f);
    const std::vector<char> inFall = fallMask(r);

    // --- hydraulics: discharge, depth, Manning speed, width by continuity, rapids foam ---
    for (std::size_t i = 0; i < n; ++i) {
        RiverPoint& rp = r.path[i];
        const float q0 = p.sourceDischarge + p.dischargeGrowth * rp.distance;
        rp.baseDepth = p.depthPerDischarge * std::pow(std::max(q0, 1e-4f), 0.4f);
        rp.discharge = q0 * scale;
        rp.depth = p.depthPerDischarge * std::pow(std::max(rp.discharge, 1e-4f), 0.4f);
        rp.speed = manningSpeed(rp.depth, rp.slope, p.roughness, p.minSpeed, p.maxSpeed);
        rp.width = std::clamp(rp.discharge / std::max(rp.depth * rp.speed, 1e-3f), 1.2f, 90.f);
        rp.foam = sstep(p.rapidsSlope, p.rapidsSlope * 3.f, rp.slope);
        // more (less) water raises (lowers) the surface over the fixed bed
        rp.pos.y = rp.baseSurface + (rp.depth - rp.baseDepth) + flow.levelOffset;
    }

    // --- brink drawdown: the surface sags toward the lip, the water accelerates ----------
    if (p.brinkRun > 0.f) {
        for (const Waterfall& wf : r.falls) {
            const std::size_t li = static_cast<std::size_t>(wf.pathIndex);
            if (li >= n) continue;
            const RiverPoint lip = r.path[li];
            const float q = lip.discharge / std::max(lip.width, 1e-3f);
            const float yb = std::min(lip.depth, brinkDepth(q));
            const float run = std::max(p.brinkRun * lip.depth, p.step);
            for (std::size_t j = li + 1; j-- > 0;) {
                const float d = lip.distance - r.path[j].distance;
                if (d > run || inFall[j]) break;
                RiverPoint& rp = r.path[j];
                const float s = sstep(0.f, 1.f, 1.f - d / run);
                const float nd = rp.depth + (yb - rp.depth) * s * s;
                rp.pos.y -= rp.depth - nd;
                rp.speed = std::clamp(rp.discharge / std::max(rp.width * nd, 1e-3f), p.minSpeed, p.maxSpeed);
                rp.depth = nd;
                rp.foam = std::max(rp.foam, 0.12f * s);
            }
        }
    }
    // water never flows uphill (a level change or the drawdown must not break that)
    for (std::size_t i = 1; i < n; ++i) r.path[i].pos.y = std::min(r.path[i].pos.y, r.path[i - 1].pos.y);

    // --- waterfalls: launch at the brink, ballistic throw, impact, pool, spray ----------
    for (RiverPoint& q : r.path) q.lip = false;
    for (Waterfall& wf : r.falls) {
        const std::size_t li = static_cast<std::size_t>(wf.pathIndex);
        const std::size_t bi = std::min(static_cast<std::size_t>(std::max(wf.baseIndex, 0)), n - 1);
        if (li >= n) continue;
        RiverPoint& lip = r.path[li];
        lip.lip = true;
        wf.lip = lip.pos;
        wf.dir = lip.dir;
        wf.width = lip.width;
        wf.brinkDepth = lip.depth;
        wf.unitDischarge = lip.discharge / std::max(lip.width, 1e-3f);
        wf.sheetThickness = lip.depth;
        wf.speed = std::max(lip.speed, 0.8f);
        wf.height = std::max(lip.pos.y - r.path[bi].pos.y, 0.f);
        wf.throwDistance = waterfallThrow(wf.speed, wf.height);
        wf.impactSpeed = std::sqrt(wf.speed * wf.speed + 2.f * kG * wf.height);
        wf.base = {wf.lip.x + wf.dir.x * wf.throwDistance, r.path[bi].pos.y, wf.lip.z + wf.dir.y * wf.throwDistance};
        // heuristic breakup length: thin sheets (small q) tear up after a short fall
        wf.breakupLength = 1.5f + 8.f * std::cbrt(wf.unitDischarge * wf.unitDischarge / kG);
        wf.power = 1000.f * kG * lip.discharge * wf.height;
        wf.sprayRadius = wf.width * 0.5f + 0.6f + 0.12f * wf.impactSpeed;
        wf.mistHeight = 0.3f * std::cbrt(wf.power / 1000.f);
        // plunge-pool foam decays downstream over a run that grows with the fall energy
        const float baseDist = lip.distance + wf.throwDistance;
        const float decay = 5.f + 0.9f * wf.height;
        const float amount = std::min(1.f, 0.4f + wf.height * 0.08f) * std::min(1.f, 0.35f + 0.65f * std::sqrt(scale));
        for (std::size_t j = bi; j < n; ++j) {
            RiverPoint& q = r.path[j];
            q.foam = std::max(q.foam, std::exp(-std::max(q.distance - baseDist, 0.f) / decay) * amount);
        }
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
    if (rebuildMeshes) buildRiverMeshes(r, p);
}

void buildRiverMeshes(River& r, const RiverParams& p) {
    r.surface = {};
    r.curtains = {};
    const std::size_t n = r.path.size();
    if (n < 2) return;
    const int segs = std::max(2, p.crossSegments);
    const int cols = segs + 1;
    // samples inside a waterfall are skipped by index (not by height): stable topology
    const std::vector<char> skip = fallMask(r);
    // pool boil: below a fall the surface wells up and streams outward from the impact
    std::vector<float> boil(n, 0.f), boilSpeed(n, 0.f);
    for (const Waterfall& wf : r.falls) {
        const std::size_t bi = static_cast<std::size_t>(std::max(wf.baseIndex, 0));
        if (bi >= n || static_cast<std::size_t>(wf.pathIndex) >= n) continue;
        const float baseDist = r.path[static_cast<std::size_t>(wf.pathIndex)].distance + wf.throwDistance;
        const float rad = std::max(wf.sprayRadius, 1.f);
        for (std::size_t j = bi; j < n; ++j) {
            const float d = std::fabs(r.path[j].distance - baseDist);
            if (d > rad * 3.f) break;
            const float b = std::exp(-d / rad);
            if (b > boil[j]) {
                boil[j] = b;
                boilSpeed[j] = p.poolBoil * std::max(r.path[j].speed, 0.15f * wf.impactSpeed);
            }
        }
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
            const float u = 2.f * static_cast<float>(c) / static_cast<float>(segs) - 1.f; // -1..1 across
            const float o = u * reach;
            const float q = std::min(std::fabs(o) / std::max(hw, 1e-3f), 1.f);
            const float profile = std::max(0.25f, 1.f - 0.65f * q * q); // slower near the banks
            Vec3 vel{rp.dir.x * rp.speed * profile, -rp.slope * rp.speed * profile, rp.dir.y * rp.speed * profile};
            const float depth = std::max(rp.depth * (1.f - q * q), 0.f);
            Vec3 pos{rp.pos.x + perp.x * o, rp.pos.y, rp.pos.z + perp.y * o};
            float foam = rp.foam * (0.75f + 0.25f * q);
            if (boil[i] > 0.f) { // outward boil + a low dome over the impact
                const float side = std::clamp(u * 1.4f, -1.f, 1.f) * boilSpeed[i] * boil[i];
                vel = vel + Vec3{perp.x * side, 0.f, perp.y * side};
                pos.y += 0.02f * boil[i] * (1.f - q * q) * std::min(boilSpeed[i] * 4.f, 3.f);
            }
            if (rp.lip) { // stretch the last row to the edge so the curtain attaches
                pos.x += rp.dir.x * 0.15f;
                pos.z += rp.dir.y * 0.15f;
                foam = std::max(foam, 0.25f);
            }
            pushVertex(r.surface, pos, nrm, vel, std::clamp(foam, 0.f, 1.f), depth);
        }
    }
    for (std::size_t i = 0; i + 1 < n; ++i) {
        if (rowStart[i] < 0 || rowStart[i + 1] < 0 || isLipIndex(r, i)) continue;
        const unsigned a0 = static_cast<unsigned>(rowStart[i]), b0 = static_cast<unsigned>(rowStart[i + 1]);
        for (int c = 0; c < segs; ++c) {
            const unsigned a = a0 + c, b = b0 + c;
            // counter-clockwise seen from above (normal +y)
            r.surface.indices.insert(r.surface.indices.end(), {a, a + 1, b, a + 1, b + 1, b});
        }
    }
    // --- waterfall curtains: ballistic sheets from the lip to the pool surface ----------
    // Vertex encoding (read by the flow-water pass): velocity.y = -g * t is the fall time
    // t since the lip (the shader animates the wobble / start / stop front with it),
    // uv.x = aeration (white water), uv.y = sheet thickness (m, continuity q / |v|), and the
    // sideways position (0 middle .. 1 edge) as the normal's length |n| = 1 + edge (the shader
    // frays the sheet's side edges with it; the shader normalizes, flowVertex() decodes).
    for (const Waterfall& wf : r.falls) {
        const Vec2 perp{-wf.dir.y, wf.dir.x};
        const float v0 = wf.speed;
        const float tEnd = std::sqrt(2.f * (wf.height + 0.4f) / kG); // a little below the pool surface
        const int rows = wf.curtainRows > 0 ? wf.curtainRows : std::clamp(static_cast<int>(wf.height * 1.5f) + 6, 8, 64);
        const float lb = std::max(wf.breakupLength, 0.5f);
        const float th0 = wf.sheetThickness > 0.f ? wf.sheetThickness : 0.25f;
        const unsigned base = static_cast<unsigned>(r.curtains.vertexCount());
        for (int rI = 0; rI <= rows; ++rI) {
            const float t = tEnd * static_cast<float>(rI) / static_cast<float>(rows);
            const float fall = 0.5f * kG * t * t;
            const float spread = 1.f + 0.18f * (fall / std::max(wf.height, 1e-3f)); // the sheet fans out
            const Vec3 nrm = fuhgl::math::normalize(Vec3{wf.dir.x * kG * t, v0, wf.dir.y * kG * t});
            const Vec3 vel{wf.dir.x * v0, -kG * t, wf.dir.y * v0};
            const float vAbs = std::sqrt(v0 * v0 + kG * kG * t * t);
            const float thick = std::max(th0 * v0 / std::max(vAbs, 1e-3f) / spread, 0.02f);
            // glassy at the lip, aerated after the breakup length, white at the impact
            const float aer = 0.12f + 0.88f * sstep(0.f, lb, fall);
            for (int c = 0; c < cols; ++c) {
                const float o = (2.f * static_cast<float>(c) / static_cast<float>(segs) - 1.f) * wf.width * 0.5f * spread;
                // the sheet is thinner at the sides: a slight curl back at the edges
                const float edge = std::fabs(o) / std::max(wf.width * 0.5f * spread, 1e-3f);
                const float curl = -0.25f * edge * edge * std::min(1.f, t * 2.f);
                const Vec3 pos{wf.lip.x + wf.dir.x * (v0 * t + curl) + perp.x * o, wf.lip.y - fall,
                               wf.lip.z + wf.dir.y * (v0 * t + curl) + perp.y * o};
                pushVertex(r.curtains, pos, nrm * (1.f + edge), vel, std::clamp(aer + 0.2f * edge, 0.f, 1.f), thick * (1.f - 0.6f * edge));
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
        const std::vector<char> inFall = fallMask(*rv);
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
