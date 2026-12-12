// Footprint buildings: extrude an arbitrary outline (OSM footprint) into walls with window
// rows, plinth, string course and cornice, and a pitched (weighted edge offsets) or flat roof.

#include <fuhglgraphics/procedural/footprint_building.hpp>

#include <fuhglgraphics/math/deterministic.hpp>
#include <fuhglgraphics/procedural/citygen.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::procedural {

namespace dmath = fuhglgraphics::math::dmath;
using fuhgl::math::Vec2;
using fuhgl::math::Vec3;
using fuhgl::render::MeshData;

namespace {

float cross2(const Vec2& a, const Vec2& b) { return a.x * b.y - a.y * b.x; }
float dot2(const Vec2& a, const Vec2& b) { return a.x * b.x + a.y * b.y; }
float len2(const Vec2& a) { return dmath::hypot(a.x, a.y); }

void pushV(MeshData& md, const Vec3& p, const Vec3& n, const Vec3& c, float u, float v) {
    md.vertices.insert(md.vertices.end(), {p.x, p.y, p.z, n.x, n.y, n.z, c.x, c.y, c.z, u, v});
}

/// Quad a-b-c-d (around the perimeter); the winding is chosen so the face looks along `n`.
void quad(MeshData& md, const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Vec3& n,
          const Vec3& col, const Vec2& ua, const Vec2& ub, const Vec2& uc, const Vec2& ud) {
    const auto base = static_cast<std::uint32_t>(md.vertexCount());
    pushV(md, a, n, col, ua.x, ua.y);
    pushV(md, b, n, col, ub.x, ub.y);
    pushV(md, c, n, col, uc.x, uc.y);
    pushV(md, d, n, col, ud.x, ud.y);
    const Vec3 fn = fuhgl::math::cross(b - a, c - a);
    if (fn.x * n.x + fn.y * n.y + fn.z * n.z >= 0.f)
        md.indices.insert(md.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    else
        md.indices.insert(md.indices.end(), {base, base + 2, base + 1, base, base + 3, base + 2});
}

void quadPlain(MeshData& md, const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Vec3& n,
               const Vec3& col) {
    quad(md, a, b, c, d, n, col, {0.f, 0.f}, {1.f, 0.f}, {1.f, 1.f}, {0.f, 1.f});
}

/// Horizontal polygon (CCW) at height y, facing up (or down), planar metric UVs.
void cap(MeshData& md, const std::vector<Vec2>& poly, float y, bool up, const Vec3& col, const Vec2& tile) {
    if (poly.size() < 3) return;
    const std::vector<std::uint32_t> tri = earClip(poly);
    if (tri.empty()) return;
    const auto base = static_cast<std::uint32_t>(md.vertexCount());
    const Vec3 n{0.f, up ? 1.f : -1.f, 0.f};
    for (const Vec2& p : poly) pushV(md, {p.x, y, p.y}, n, col, p.x / tile.x, p.y / tile.y);
    for (std::size_t k = 0; k + 2 < tri.size(); k += 3) {
        const Vec2 &a = poly[tri[k]], &b = poly[tri[k + 1]], &c = poly[tri[k + 2]];
        // facing up in a y-up right-handed frame: (b-a) x (c-a) has +y when cross2(..) < 0
        const bool faceUp = cross2(b - a, c - a) < 0.f;
        if (faceUp == up)
            md.indices.insert(md.indices.end(), {base + tri[k], base + tri[k + 1], base + tri[k + 2]});
        else
            md.indices.insert(md.indices.end(), {base + tri[k], base + tri[k + 2], base + tri[k + 1]});
    }
}

bool segmentsCross(const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d) {
    const float d1 = cross2(b - a, c - a), d2 = cross2(b - a, d - a);
    const float d3 = cross2(d - c, a - c), d4 = cross2(d - c, b - c);
    return ((d1 > 0.f) != (d2 > 0.f)) && ((d3 > 0.f) != (d4 > 0.f)) && d1 != 0.f && d2 != 0.f &&
           d3 != 0.f && d4 != 0.f;
}

bool simplePolygon(const std::vector<Vec2>& poly) {
    const std::size_t n = poly.size();
    if (n > 256) return true; // too costly; trust the edge-direction test
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = i + 2; j < n; ++j) {
            if (i == 0 && j == n - 1) continue; // neighbors via the closing edge
            if (segmentsCross(poly[i], poly[(i + 1) % n], poly[j], poly[(j + 1) % n])) return false;
        }
    return true;
}

Vec3 at(const Vec2& p, float y) { return {p.x, y, p.y}; }

} // namespace

float footprintSignedArea(const std::vector<Vec2>& ring) {
    float a = 0.f;
    for (std::size_t i = 0; i < ring.size(); ++i) a += cross2(ring[i], ring[(i + 1) % ring.size()]);
    return 0.5f * a;
}

std::vector<Vec2> cleanFootprint(const std::vector<Vec2>& ring, float minEdge) {
    std::vector<Vec2> pts;
    for (const Vec2& p : ring)
        if (pts.empty() || len2(p - pts.back()) >= minEdge) pts.push_back(p);
    while (pts.size() > 2 && len2(pts.front() - pts.back()) < minEdge) pts.pop_back();
    bool changed = true;
    while (changed && pts.size() >= 3) {
        changed = false;
        for (std::size_t i = 0; i < pts.size() && pts.size() >= 3; ++i) {
            const Vec2& prev = pts[(i + pts.size() - 1) % pts.size()];
            const Vec2& next = pts[(i + 1) % pts.size()];
            const Vec2 e0 = pts[i] - prev, e1 = next - pts[i];
            const float l0 = len2(e0), l1 = len2(e1);
            if (l0 < 1e-6f || l1 < 1e-6f) { pts.erase(pts.begin() + static_cast<long>(i)); changed = true; break; }
            const float s = cross2(e0, e1) / (l0 * l1), c = dot2(e0, e1) / (l0 * l1);
            // nearly straight (turn < ~6 deg) or a spike (turn > ~170 deg)
            if ((std::fabs(s) < 0.1f && c > 0.f) || c < -0.985f) {
                pts.erase(pts.begin() + static_cast<long>(i));
                changed = true;
                break;
            }
        }
    }
    if (pts.size() < 3) return {};
    if (footprintSignedArea(pts) < 0.f) std::reverse(pts.begin(), pts.end());
    return pts;
}

std::vector<Vec2> offsetFootprint(const std::vector<Vec2>& ring, const std::vector<float>& inward, bool* ok) {
    const std::size_t n = ring.size();
    std::vector<Vec2> out(n);
    if (ok) *ok = false;
    if (n < 3 || inward.size() != n) return out;
    std::vector<Vec2> dir(n), nin(n);
    for (std::size_t i = 0; i < n; ++i) {
        const Vec2 e = ring[(i + 1) % n] - ring[i];
        const float l = std::max(1e-6f, len2(e));
        dir[i] = {e.x / l, e.y / l};
        nin[i] = {-dir[i].y, dir[i].x}; // left of the direction = inside for CCW
    }
    for (std::size_t j = 0; j < n; ++j) {
        const std::size_t i = (j + n - 1) % n; // edge before vertex j
        const Vec2 pa = ring[i] + nin[i] * inward[i];
        const Vec2 pb = ring[j] + nin[j] * inward[j];
        const float den = cross2(dir[i], dir[j]);
        if (std::fabs(den) < 1e-4f) {
            out[j] = ring[j] + (nin[i] * inward[i] + nin[j] * inward[j]) * 0.5f;
        } else {
            const float t = cross2(pb - pa, dir[j]) / den;
            out[j] = pa + dir[i] * t;
        }
    }
    bool good = footprintSignedArea(out) > 1e-4f;
    for (std::size_t i = 0; i < n && good; ++i) {
        const Vec2 e = out[(i + 1) % n] - out[i];
        if (dot2(e, dir[i]) <= 1e-3f) good = false; // edge vanished or flipped
    }
    if (good) good = simplePolygon(out);
    if (ok) *ok = good;
    return out;
}

FootprintBuildingMesh buildFootprintBuilding(const FootprintBuildingParams& p) {
    FootprintBuildingMesh out;
    const std::vector<Vec2> ring = cleanFootprint(p.ring);
    const std::size_t n = ring.size();
    if (n < 3) return out;
    std::vector<char> party(n, 0);
    if (p.partyWall.size() == n) party = p.partyWall;

    const Vec2 tileF = facadeTileMeters(p.facade);
    const Vec2 tileR = roofTileMeters(p.roofMaterial);
    const int floors = std::max(1, p.floors);
    const float fh = std::max(2.2f, p.floorHeight);
    const float g0 = p.groundMax + 0.15f;        // ground floor level
    const float base = std::min(p.groundMin, g0) - 0.4f;
    const float eave = g0 + floors * fh;
    out.eaveHeight = eave;

    std::vector<Vec2> dir(n), nout(n);
    std::vector<float> len(n), perimS(n + 1, 0.f);
    for (std::size_t i = 0; i < n; ++i) {
        const Vec2 e = ring[(i + 1) % n] - ring[i];
        len[i] = len2(e);
        dir[i] = e * (1.f / std::max(1e-6f, len[i]));
        nout[i] = {dir[i].y, -dir[i].x};
        perimS[i + 1] = perimS[i] + len[i];
    }
    const float area = footprintSignedArea(ring);
    const float perimeter = perimS[n];

    // --- roof shape: pitched from weighted offsets (party edges stay vertical), else flat ---
    const float tanP = dmath::tan(std::min(60.f, std::max(10.f, p.roofPitchDeg)) * 0.01745329f);
    std::vector<Vec2> inner, outer;
    float roofD = 0.f, overhang = 0.f;
    bool pitched = false;
    const bool anySlope = std::any_of(party.begin(), party.end(), [](char c) { return c == 0; });
    if (p.roof != RoofType::Flat && anySlope) {
        const float wEst = 2.f * area / std::max(1e-3f, perimeter); // half of the narrow width-ish
        const float maxD = std::min(std::max(wEst, 1.f), 7.f);      // ridge at most ~7 m in
        float lo = 0.f, hi = maxD;
        std::vector<float> w(n);
        auto tryD = [&](float d, std::vector<Vec2>& res) {
            for (std::size_t i = 0; i < n; ++i) w[i] = party[i] ? 0.f : d;
            bool ok = false;
            res = offsetFootprint(ring, w, &ok);
            return ok;
        };
        std::vector<Vec2> tmp;
        if (tryD(hi, tmp)) lo = hi;
        else
            for (int it = 0; it < 12; ++it) {
                const float mid = 0.5f * (lo + hi);
                if (tryD(mid, tmp)) lo = mid; else hi = mid;
            }
        if (lo > 0.8f && tryD(lo * 0.985f, inner)) {
            roofD = lo * 0.985f;
            pitched = true;
            overhang = 0.35f;
            for (std::size_t i = 0; i < n; ++i) w[i] = party[i] ? 0.f : -overhang;
            bool okO = false;
            outer = offsetFootprint(ring, w, &okO);
            if (!okO) { outer = ring; overhang = 0.f; }
        }
    }
    out.pitched = pitched;
    const float parapet = pitched ? 0.f : 0.6f;
    const float wallTop = eave + parapet;

    // --- walls (facade texture, metric UVs continuous around the outline) ---
    for (std::size_t i = 0; i < n; ++i) {
        const Vec2 &a = ring[i], &b = ring[(i + 1) % n];
        const Vec3 nn{nout[i].x, 0.f, nout[i].y};
        const float u0 = perimS[i] / tileF.x, u1 = perimS[i + 1] / tileF.x;
        quad(out.walls, at(a, base), at(b, base), at(b, wallTop), at(a, wallTop), nn, p.wallTint,
             {u0, base / tileF.y}, {u1, base / tileF.y}, {u1, wallTop / tileF.y}, {u0, wallTop / tileF.y});
    }

    // --- details: plinth, string course, cornice ---
    const Vec3 plinthCol{0.52f, 0.50f, 0.47f};
    const Vec3 trimShade = p.trimColor * 0.82f;
    auto band = [&](float off, float y0, float y1, const Vec3& col, bool ledgeTop, bool soffit) {
        std::vector<float> w(n, -off);
        bool ok = false;
        const std::vector<Vec2> o = offsetFootprint(ring, w, &ok);
        if (!ok) return;
        for (std::size_t i = 0; i < n; ++i) {
            if (party[i]) continue;
            const std::size_t j = (i + 1) % n;
            const Vec3 nn{nout[i].x, 0.f, nout[i].y};
            quadPlain(out.details, at(o[i], y0), at(o[j], y0), at(o[j], y1), at(o[i], y1), nn, col);
            if (ledgeTop)
                quadPlain(out.details, at(ring[i], y1), at(ring[j], y1), at(o[j], y1), at(o[i], y1), {0.f, 1.f, 0.f}, col);
            if (soffit)
                quadPlain(out.details, at(ring[i], y0), at(ring[j], y0), at(o[j], y0), at(o[i], y0), {0.f, -1.f, 0.f},
                          col * 0.7f);
        }
    };
    band(0.05f, base, g0 + 0.05f, plinthCol, true, false);
    if (floors >= 3) band(0.06f, g0 + fh - 0.12f, g0 + fh + 0.08f, trimShade, true, true);
    band(pitched ? 0.14f : 0.10f, eave - 0.38f, eave - (pitched ? 0.f : 0.05f), p.trimColor, !pitched, true);

    // --- windows, door, shop front ---
    int frontEdge = -1;
    if (p.frontDir.x != 0.f || p.frontDir.y != 0.f) {
        float best = 0.3f;
        for (std::size_t i = 0; i < n; ++i) {
            if (party[i] || len[i] < 3.f) continue;
            const float s = dot2(nout[i], p.frontDir) * std::min(1.f, len[i] / 6.f);
            if (s > best) { best = s; frontEdge = static_cast<int>(i); }
        }
    }
    const Vec3 frameCol = p.trimColor;
    const Vec3 sillCol = trimShade;
    const Vec3 glassCol{0.30f, 0.36f, 0.42f};
    const Vec3 doorCol{0.30f, 0.20f, 0.13f};
    if (p.windows) {
        for (std::size_t i = 0; i < n; ++i) {
            if (party[i] || len[i] < 1.8f) continue;
            const Vec2& a = ring[i];
            const Vec3 nn{nout[i].x, 0.f, nout[i].y};
            const int slots = std::max(1, static_cast<int>((len[i] - 0.6f) / 2.7f));
            const float step = len[i] / slots;
            const bool front = static_cast<int>(i) == frontEdge;
            const int doorSlot = front ? slots / 2 : -1;
            for (int f = 0; f < floors; ++f) {
                const bool shop = f == 0 && front && p.shopFront;
                float ww = std::min(1.25f, step * 0.5f), wh = std::min(1.55f, fh - 1.1f);
                float y0 = g0 + f * fh + 0.9f;
                if (shop) { ww = step * 0.78f; wh = std::min(2.6f, fh - 0.5f); y0 = g0 + 0.3f; }
                for (int k = 0; k < slots; ++k) {
                    const float sc = (k + 0.5f) * step;
                    if (f == 0 && k == doorSlot) {
                        // entrance: frame + door leaf, a step below
                        const float dw = std::min(1.2f, step * 0.6f), dh = std::min(2.35f, fh - 0.4f);
                        const Vec2 l = a + dir[i] * (sc - dw * 0.5f), r = a + dir[i] * (sc + dw * 0.5f);
                        const Vec2 lo = a + dir[i] * (sc - dw * 0.5f - 0.12f), ro = a + dir[i] * (sc + dw * 0.5f + 0.12f);
                        const Vec2 o1 = nout[i] * 0.02f, o2 = nout[i] * 0.035f;
                        quadPlain(out.details, at(lo + o1, g0 - 0.05f), at(ro + o1, g0 - 0.05f),
                                  at(ro + o1, g0 + dh + 0.14f), at(lo + o1, g0 + dh + 0.14f), nn, frameCol);
                        quadPlain(out.details, at(l + o2, g0), at(r + o2, g0), at(r + o2, g0 + dh), at(l + o2, g0 + dh), nn,
                                  doorCol);
                        continue;
                    }
                    if (shop && k == doorSlot) continue;
                    const Vec2 l = a + dir[i] * (sc - ww * 0.5f), r = a + dir[i] * (sc + ww * 0.5f);
                    const Vec2 lf = a + dir[i] * (sc - ww * 0.5f - 0.09f), rf = a + dir[i] * (sc + ww * 0.5f + 0.09f);
                    const Vec2 o1 = nout[i] * 0.015f, o2 = nout[i] * 0.03f, o3 = nout[i] * 0.11f;
                    // frame (larger, behind the glass), glass pane, sloped sill
                    quadPlain(out.details, at(lf + o1, y0 - 0.06f), at(rf + o1, y0 - 0.06f), at(rf + o1, y0 + wh + 0.09f),
                              at(lf + o1, y0 + wh + 0.09f), nn, frameCol);
                    quadPlain(out.glass, at(l + o2, y0), at(r + o2, y0), at(r + o2, y0 + wh), at(l + o2, y0 + wh), nn, glassCol);
                    if (!shop)
                        quadPlain(out.details, at(lf + o1, y0 - 0.04f), at(rf + o1, y0 - 0.04f), at(rf + o3, y0 - 0.1f),
                                  at(lf + o3, y0 - 0.1f), fuhgl::math::normalize(Vec3{nn.x, 1.5f, nn.z}), sillCol);
                    ++out.windowCount;
                }
            }
        }
    }

    // --- roof ---
    if (pitched) {
        const float top = eave + roofD * tanP;
        const float yOut = eave - overhang * tanP;
        const float cosP = 1.f / dmath::sqrt(1.f + tanP * tanP);
        const float sinP = tanP * cosP;
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t j = (i + 1) % n;
            if (party[i]) {
                // gable: the wall continues up to the roof line
                const float u0 = perimS[i] / tileF.x, u1 = perimS[i + 1] / tileF.x;
                const Vec3 nn{nout[i].x, 0.f, nout[i].y};
                quad(out.walls, at(ring[i], eave - 0.01f), at(ring[j], eave - 0.01f), at(inner[j], top), at(inner[i], top),
                     nn, p.wallTint, {u0, eave / tileF.y}, {u1, eave / tileF.y},
                     {u0 + dot2(inner[j] - ring[i], dir[i]) / tileF.x, top / tileF.y},
                     {u0 + dot2(inner[i] - ring[i], dir[i]) / tileF.x, top / tileF.y});
                continue;
            }
            const Vec3 nn = fuhgl::math::normalize(Vec3{nout[i].x * sinP, cosP, nout[i].y * sinP});
            const float slope = (roofD + overhang) / cosP;
            auto uvR = [&](const Vec2& q, float v) { return Vec2{dot2(q - ring[i], dir[i]) / tileR.x, v / tileR.y}; };
            quad(out.roof, at(outer[i], yOut), at(outer[j], yOut), at(inner[j], top), at(inner[i], top), nn, p.roofTint,
                 uvR(outer[i], 0.f), uvR(outer[j], 0.f), uvR(inner[j], slope), uvR(inner[i], slope));
            if (overhang > 0.f) {
                // soffit under the overhang + fascia board
                quadPlain(out.details, at(ring[i], eave - 0.02f), at(ring[j], eave - 0.02f), at(outer[j], yOut - 0.02f),
                          at(outer[i], yOut - 0.02f), {0.f, -1.f, 0.f}, p.trimColor * 0.75f);
                const Vec3 fn{nout[i].x, 0.f, nout[i].y};
                quadPlain(out.details, at(outer[i], yOut - 0.2f), at(outer[j], yOut - 0.2f), at(outer[j], yOut + 0.02f),
                          at(outer[i], yOut + 0.02f), fn, p.trimColor * 0.9f);
            }
        }
        cap(out.roof, inner, top, true, p.roofTint, tileR);
        out.ridgeHeight = top;
    } else {
        // flat roof: membrane inside a parapet (inner faces + coping)
        std::vector<float> w(n, 0.25f);
        bool ok = false;
        std::vector<Vec2> in = offsetFootprint(ring, w, &ok);
        if (!ok) {
            std::fill(w.begin(), w.end(), 0.06f);
            in = offsetFootprint(ring, w, &ok);
        }
        if (!ok) in = ring;
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t j = (i + 1) % n;
            const Vec3 ni{-nout[i].x, 0.f, -nout[i].y};
            const float u0 = perimS[i] / tileF.x, u1 = perimS[i + 1] / tileF.x;
            quad(out.walls, at(in[i], eave), at(in[j], eave), at(in[j], wallTop), at(in[i], wallTop), ni, p.wallTint * 0.9f,
                 {u0, eave / tileF.y}, {u1, eave / tileF.y}, {u1, wallTop / tileF.y}, {u0, wallTop / tileF.y});
            quadPlain(out.details, at(ring[i], wallTop), at(ring[j], wallTop), at(in[j], wallTop), at(in[i], wallTop),
                      {0.f, 1.f, 0.f}, Vec3{0.58f, 0.57f, 0.55f});
        }
        cap(out.roof, in, eave + 0.04f, true, p.roofTint, tileR);
        out.ridgeHeight = wallTop;
    }
    return out;
}

} // namespace fuhglgraphics::procedural
