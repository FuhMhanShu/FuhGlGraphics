// CPU mesh builder for hard-surface assets (see mesh_builder.hpp).

#include <fuhglgraphics/procedural/mesh_builder.hpp>

#include <cmath>

namespace fuhglgraphics::procedural {

using fuhgl::math::Vec3;
using fuhgl::math::Vec4;
namespace fm = fuhgl::math;

void MeshBuilder::vertex(const Vec3& p, const Vec3& n, const Vec3& color, float u, float v) {
    const Vec4 wp = transform * Vec4{p, 1.f};
    const Vec4 wn = transform * Vec4{n, 0.f};
    const float len = std::sqrt(wn.x * wn.x + wn.y * wn.y + wn.z * wn.z);
    const Vec3 nn = len > 1e-12f ? Vec3{wn.x / len, wn.y / len, wn.z / len} : Vec3{0.f, 1.f, 0.f};
    data.vertices.insert(data.vertices.end(), {wp.x, wp.y, wp.z, nn.x, nn.y, nn.z, color.x, color.y, color.z, u, v});
}

void MeshBuilder::quadUV(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Vec3& color, float u0,
                         float v0, float u1, float v1) {
    Vec3 n = fm::cross(b - a, d - a);
    const float l = fm::length(n);
    n = l > 1e-12f ? n * (1.f / l) : Vec3{0.f, 1.f, 0.f};
    const unsigned o = vertexCount();
    vertex(a, n, color, u0, v0);
    vertex(b, n, color, u1, v0);
    vertex(c, n, color, u1, v1);
    vertex(d, n, color, u0, v1);
    data.indices.insert(data.indices.end(), {o, o + 1, o + 2, o, o + 2, o + 3});
}

void MeshBuilder::quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Vec3& color) {
    Vec3 n = fm::cross(b - a, d - a);
    const float l = fm::length(n);
    n = l > 1e-12f ? n * (1.f / l) : Vec3{0.f, 1.f, 0.f};
    const Vec3 ab = b - a;
    const float lab = fm::length(ab);
    const Vec3 eu = lab > 1e-12f ? ab * (1.f / lab) : Vec3{1.f, 0.f, 0.f};
    const Vec3 ev = fm::cross(n, eu);
    auto uv = [&](const Vec3& p, float& u, float& v) {
        u = fm::dot(p - a, eu) * uvScale.x;
        v = fm::dot(p - a, ev) * uvScale.y;
    };
    const unsigned o = vertexCount();
    float u, v;
    uv(a, u, v); vertex(a, n, color, u, v);
    uv(b, u, v); vertex(b, n, color, u, v);
    uv(c, u, v); vertex(c, n, color, u, v);
    uv(d, u, v); vertex(d, n, color, u, v);
    data.indices.insert(data.indices.end(), {o, o + 1, o + 2, o, o + 2, o + 3});
}

void MeshBuilder::quadOut(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Vec3& color,
                          const Vec3& inside) {
    const Vec3 n = fm::cross(b - a, d - a);
    const Vec3 fc = (a + b + c + d) * 0.25f;
    if (fm::dot(n, fc - inside) >= 0.f) quad(a, b, c, d, color);
    else quad(a, d, c, b, color);
}

void MeshBuilder::hexa(const Vec3* c, const Vec3& color) {
    Vec3 ctr{0.f, 0.f, 0.f};
    for (int i = 0; i < 8; ++i) ctr = ctr + c[i];
    ctr = ctr * 0.125f;
    quadOut(c[0], c[1], c[2], c[3], color, ctr);
    quadOut(c[4], c[5], c[6], c[7], color, ctr);
    for (int i = 0; i < 4; ++i) {
        const int j = (i + 1) % 4;
        quadOut(c[i], c[j], c[j + 4], c[i + 4], color, ctr);
    }
}

void MeshBuilder::box(const Vec3& ctr, const Vec3& h, const Vec3& color) {
    const Vec3 c[8] = {ctr + Vec3{-h.x, -h.y, -h.z}, ctr + Vec3{h.x, -h.y, -h.z}, ctr + Vec3{h.x, -h.y, h.z},
                       ctr + Vec3{-h.x, -h.y, h.z},  ctr + Vec3{-h.x, h.y, -h.z}, ctr + Vec3{h.x, h.y, -h.z},
                       ctr + Vec3{h.x, h.y, h.z},    ctr + Vec3{-h.x, h.y, h.z}};
    hexa(c, color);
}

void MeshBuilder::post(float x, float z, float y0, float y1, float hx, float hz, const Vec3& color) {
    box({x, (y0 + y1) * 0.5f, z}, {hx, (y1 - y0) * 0.5f, hz}, color);
}

void MeshBuilder::gable(const Vec3& b, float hx, float hz, float y0, float y1, const Vec3& color) {
    // two slopes + two gable triangles (degenerate quads) as one closed prism
    const Vec3 c[8] = {b + Vec3{-hx, y0, -hz}, b + Vec3{hx, y0, -hz}, b + Vec3{hx, y0, hz}, b + Vec3{-hx, y0, hz},
                       b + Vec3{-hx, y1, 0.f}, b + Vec3{hx, y1, 0.f}, b + Vec3{hx, y1, 0.f}, b + Vec3{-hx, y1, 0.f}};
    const Vec3 ctr = b + Vec3{0.f, (y0 * 2.f + y1) / 3.f, 0.f};
    quadOut(c[0], c[1], c[5], c[4], color, ctr); // back slope
    quadOut(c[3], c[2], c[6], c[7], color, ctr); // front slope
    quadOut(c[0], c[1], c[2], c[3], color, ctr); // soffit
    for (int s = 0; s < 2; ++s) {               // gable triangles
        const Vec3 p0 = s ? c[1] : c[0], p1 = s ? c[2] : c[3], p2 = s ? c[5] : c[4];
        Vec3 n = fm::normalize(fm::cross(p1 - p0, p2 - p0));
        const bool flip = fm::dot(n, p0 - ctr) < 0.f;
        if (flip) n = n * -1.f;
        const unsigned o = vertexCount();
        vertex(p0, n, color, p0.z * uvScale.x, p0.y * uvScale.y);
        vertex(p1, n, color, p1.z * uvScale.x, p1.y * uvScale.y);
        vertex(p2, n, color, p2.z * uvScale.x, p2.y * uvScale.y);
        if (flip) data.indices.insert(data.indices.end(), {o, o + 2, o + 1});
        else data.indices.insert(data.indices.end(), {o, o + 1, o + 2});
    }
}

void MeshBuilder::cylinder(const Vec3& p0, const Vec3& p1, float r0, float r1, int segs, const Vec3& color, bool caps) {
    if (segs < 3) segs = 3;
    const Vec3 axis = p1 - p0;
    const float len = fm::length(axis);
    if (len < 1e-6f) return;
    const Vec3 ax = axis * (1.f / len);
    const Vec3 ref = std::fabs(ax.y) < 0.9f ? Vec3{0.f, 1.f, 0.f} : Vec3{1.f, 0.f, 0.f};
    const Vec3 t = fm::normalize(fm::cross(ax, ref)), b = fm::cross(ax, t);
    const float slope = (r0 - r1) / len;
    const float circ = 6.2831853f * std::max(r0, r1);
    const unsigned o = vertexCount();
    for (int i = 0; i <= segs; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(segs);
        const Vec3 r = t * std::cos(a) + b * std::sin(a);
        const Vec3 n = fm::normalize(r + ax * slope);
        const float u = circ * static_cast<float>(i) / static_cast<float>(segs) * uvScale.x;
        vertex(p0 + r * r0, n, color, u, 0.f);
        vertex(p1 + r * r1, n, color, u, len * uvScale.y);
    }
    for (int i = 0; i < segs; ++i) {
        const unsigned a = o + 2u * static_cast<unsigned>(i);
        data.indices.insert(data.indices.end(), {a, a + 2, a + 1, a + 1, a + 2, a + 3});
    }
    if (!caps) return;
    for (int e = 0; e < 2; ++e) {
        const Vec3 c = e ? p1 : p0;
        const float r = e ? r1 : r0;
        if (r <= 0.f) continue;
        const Vec3 n = e ? ax : ax * -1.f;
        const unsigned cc = vertexCount();
        vertex(c, n, color, 0.f, 0.f);
        for (int i = 0; i <= segs; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(segs);
            const float cx = std::cos(a), sy = std::sin(a);
            vertex(c + (t * cx + b * sy) * r, n, color, cx * r * uvScale.x, sy * r * uvScale.y);
        }
        for (int i = 0; i < segs; ++i) {
            const unsigned k = static_cast<unsigned>(i);
            if (e) data.indices.insert(data.indices.end(), {cc, cc + 1 + k, cc + 2 + k});
            else data.indices.insert(data.indices.end(), {cc, cc + 2 + k, cc + 1 + k});
        }
    }
}

void MeshBuilder::disc(const Vec3& c, const Vec3& n, const Vec3& up, float r, int segs, const Vec3& color) {
    const Vec3 rt = fm::normalize(fm::cross(up, n)), upv = fm::cross(n, rt);
    const unsigned cc = vertexCount();
    vertex(c, n, color, 0.5f, 0.5f);
    for (int i = 0; i <= segs; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(segs);
        const float x = std::cos(a), y = std::sin(a);
        vertex(c + rt * (x * r) + upv * (y * r), n, color, 0.5f + 0.5f * x, 0.5f + 0.5f * y);
    }
    for (int i = 0; i < segs; ++i) {
        const unsigned k = static_cast<unsigned>(i);
        data.indices.insert(data.indices.end(), {cc, cc + 1 + k, cc + 2 + k});
    }
}

void MeshBuilder::append(const fuhgl::render::MeshData& m) {
    const unsigned o = vertexCount();
    for (std::size_t i = 0; i + 10 < m.vertices.size(); i += 11) {
        const float* v = &m.vertices[i];
        vertex({v[0], v[1], v[2]}, {v[3], v[4], v[5]}, {v[6], v[7], v[8]}, v[9], v[10]);
    }
    if (m.indices.empty())
        for (unsigned i = 0; i < m.vertices.size() / 11; ++i) data.indices.push_back(o + i);
    else
        for (unsigned i : m.indices) data.indices.push_back(o + i);
}

void MeshBuilder::tint(const Vec3& t) {
    for (std::size_t i = 0; i + 10 < data.vertices.size(); i += 11) {
        data.vertices[i + 6] *= t.x;
        data.vertices[i + 7] *= t.y;
        data.vertices[i + 8] *= t.z;
    }
}

} // namespace fuhglgraphics::procedural
