// P6 cloth simulation: position-based dynamics on a garment grid (see anim/cloth.hpp).

#include "fuhglgraphics/anim/cloth.hpp"

#include <fuhgl/render/mesh.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::anim {

using fuhgl::math::Vec3;

ClothSdfGrid ClothSdfGrid::bake(const std::function<float(const Vec3&)>& sdf, const Vec3& bmin, const Vec3& bmax,
                                float cell) {
    ClothSdfGrid g;
    g.cell = std::max(cell, 1e-3f);
    g.origin = bmin;
    g.nx = std::max(2, static_cast<int>(std::ceil((bmax.x - bmin.x) / g.cell)) + 1);
    g.ny = std::max(2, static_cast<int>(std::ceil((bmax.y - bmin.y) / g.cell)) + 1);
    g.nz = std::max(2, static_cast<int>(std::ceil((bmax.z - bmin.z) / g.cell)) + 1);
    g.d.resize(static_cast<std::size_t>(g.nx) * g.ny * g.nz);
    std::size_t i = 0;
    for (int z = 0; z < g.nz; ++z)
        for (int y = 0; y < g.ny; ++y)
            for (int x = 0; x < g.nx; ++x)
                g.d[i++] = sdf(bmin + Vec3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)} * g.cell);
    return g;
}

float ClothSdfGrid::operator()(const Vec3& p) const {
    if (d.empty()) return 1e30f;
    const Vec3 q = (p - origin) / cell;
    const float mx = static_cast<float>(nx - 1), my = static_cast<float>(ny - 1), mz = static_cast<float>(nz - 1);
    const Vec3 c{std::clamp(q.x, 0.f, mx), std::clamp(q.y, 0.f, my), std::clamp(q.z, 0.f, mz)};
    const float outside = fuhgl::math::length(q - c) * cell;
    const int x0 = std::min(static_cast<int>(c.x), nx - 2), y0 = std::min(static_cast<int>(c.y), ny - 2),
              z0 = std::min(static_cast<int>(c.z), nz - 2);
    const float fx = c.x - static_cast<float>(x0), fy = c.y - static_cast<float>(y0), fz = c.z - static_cast<float>(z0);
    auto at = [&](int x, int y, int z) {
        return d[(static_cast<std::size_t>(z) * ny + static_cast<std::size_t>(y)) * nx + static_cast<std::size_t>(x)];
    };
    auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
    const float c00 = lerp(at(x0, y0, z0), at(x0 + 1, y0, z0), fx), c10 = lerp(at(x0, y0 + 1, z0), at(x0 + 1, y0 + 1, z0), fx);
    const float c01 = lerp(at(x0, y0, z0 + 1), at(x0 + 1, y0, z0 + 1), fx),
                c11 = lerp(at(x0, y0 + 1, z0 + 1), at(x0 + 1, y0 + 1, z0 + 1), fx);
    return lerp(lerp(c00, c10, fy), lerp(c01, c11, fy), fz) + outside;
}

float capsuleDistance(const ClothCapsule& c, const Vec3& p) {
    const Vec3 ab = c.b - c.a;
    const float len2 = fuhgl::math::dot(ab, ab);
    const float t = len2 > 1e-12f ? std::clamp(fuhgl::math::dot(p - c.a, ab) / len2, 0.f, 1.f) : 0.f;
    const Vec3 q = c.a + ab * t;
    return fuhgl::math::length(p - q) - (c.ra + (c.rb - c.ra) * t);
}

void ClothSim::init(const std::vector<Vec3>& positions, int rows, int cols, bool wrapColumns,
                    const std::vector<unsigned char>& pinned) {
    rows_ = std::max(rows, 0);
    cols_ = std::max(cols, 0);
    wrap_ = wrapColumns && cols_ > 2;
    const std::size_t n = static_cast<std::size_t>(rows_) * static_cast<std::size_t>(cols_);
    x_.assign(positions.begin(), positions.begin() + static_cast<std::ptrdiff_t>(std::min(n, positions.size())));
    x_.resize(n, Vec3{0.f, 0.f, 0.f});
    prev_ = x_;
    invMass_.assign(n, 1.f);
    pins_.clear();
    for (std::size_t i = 0; i < n; ++i)
        if (i < pinned.size() && pinned[i]) {
            invMass_[i] = 0.f;
            pins_.push_back(static_cast<int>(i));
        }
    cons_.clear();
    time_ = 0.0;
    auto add = [&](int a, int b, float k, bool structural) {
        cons_.push_back({a, b, fuhgl::math::length(x_[static_cast<std::size_t>(a)] - x_[static_cast<std::size_t>(b)]), k,
                         structural});
    };
    const int cmax = wrap_ ? cols_ : cols_ - 1;
    for (int r = 0; r < rows_; ++r)
        for (int c = 0; c < cols_; ++c) {
            const int i = idx(r, c);
            const int cr = (c + 1) % cols_, cr2 = (c + 2) % cols_;
            if (c < cmax) add(i, idx(r, cr), 1.f, true);
            if (r + 1 < rows_) add(i, idx(r + 1, c), 1.f, true);
            if (r + 1 < rows_ && c < cmax) {
                add(i, idx(r + 1, cr), 0.5f, false); // shear (stiffness slot 0.5 -> params.shear)
                add(idx(r, cr), idx(r + 1, c), 0.5f, false);
            }
            if (r + 2 < rows_) add(i, idx(r + 2, c), 0.25f, false); // bend (slot 0.25 -> params.bend)
            if ((wrap_ || c + 2 < cols_) && cols_ > 2) add(i, idx(r, cr2), 0.25f, false);
        }
}

void ClothSim::setPinTargets(const std::vector<Vec3>& targets) {
    for (std::size_t k = 0; k < pins_.size() && k < targets.size(); ++k) {
        const std::size_t i = static_cast<std::size_t>(pins_[k]);
        x_[i] = targets[k];
    }
}

float ClothSim::bodyDistance(const Vec3& p, Vec3* normal) const {
    float best = 1e30f;
    int bestCap = -1;
    for (std::size_t k = 0; k < capsules.size(); ++k) {
        const float d = capsuleDistance(capsules[k], p);
        if (d < best) {
            best = d;
            bestCap = static_cast<int>(k);
        }
    }
    bool fromSdf = false;
    if (sdf_) {
        const float d = sdf_(p);
        if (d < best) {
            best = d;
            fromSdf = true;
        }
    }
    if (normal) {
        Vec3 g{0.f, 1.f, 0.f};
        if (fromSdf) {
            const float h = 0.004f;
            g = Vec3{sdf_({p.x + h, p.y, p.z}) - sdf_({p.x - h, p.y, p.z}), sdf_({p.x, p.y + h, p.z}) - sdf_({p.x, p.y - h, p.z}),
                     sdf_({p.x, p.y, p.z + h}) - sdf_({p.x, p.y, p.z - h})};
        } else if (bestCap >= 0) {
            const ClothCapsule& c = capsules[static_cast<std::size_t>(bestCap)];
            const Vec3 ab = c.b - c.a;
            const float len2 = fuhgl::math::dot(ab, ab);
            const float t = len2 > 1e-12f ? std::clamp(fuhgl::math::dot(p - c.a, ab) / len2, 0.f, 1.f) : 0.f;
            g = p - (c.a + ab * t);
        }
        const float l = fuhgl::math::length(g);
        *normal = l > 1e-9f ? g / l : Vec3{0.f, 1.f, 0.f};
    }
    return best;
}

void ClothSim::collide(int i) {
    const std::size_t s = static_cast<std::size_t>(i);
    if (invMass_[s] == 0.f) return;
    Vec3 n;
    const float d = bodyDistance(x_[s], &n);
    const float pen = params.thickness - d;
    if (pen <= 0.f) return;
    x_[s] = x_[s] + n * pen;
    // friction: damp the tangential motion of this substep
    const Vec3 mv = x_[s] - prev_[s];
    const Vec3 tang = mv - n * fuhgl::math::dot(mv, n);
    x_[s] = x_[s] - tang * std::clamp(params.friction, 0.f, 1.f);
}

void ClothSim::substep(float h) {
    const std::size_t n = x_.size();
    // wind: drag on the normal component of the relative wind (gusts travel along the wind)
    std::vector<Vec3> nrm;
    const float windSpeed = fuhgl::math::length(params.wind);
    if (windSpeed > 1e-4f) nrm = normals();
    const Vec3 windDir = windSpeed > 1e-4f ? params.wind / windSpeed : Vec3{0.f, 0.f, 0.f};
    const float keep = std::pow(std::clamp(1.f - params.damping, 0.f, 1.f), h);
    for (std::size_t i = 0; i < n; ++i) {
        if (invMass_[i] == 0.f) {
            prev_[i] = x_[i];
            continue;
        }
        Vec3 v = (x_[i] - prev_[i]) * keep;
        Vec3 acc = params.gravity;
        if (!nrm.empty()) {
            const float phase = fuhgl::math::dot(x_[i], windDir) * 0.9f - static_cast<float>(time_) * 2.1f;
            const float g = 1.f + params.gust * (0.6f * std::sin(phase) + 0.4f * std::sin(phase * 2.3f + 1.7f));
            const Vec3 rel = params.wind * g - v / h;
            const float vn = fuhgl::math::dot(rel, nrm[i]);
            acc = acc + nrm[i] * (vn * params.windDrag * 4.f);
        }
        prev_[i] = x_[i];
        x_[i] = x_[i] + v + acc * (h * h);
    }
    const int iters = std::max(params.iterations, 1);
    auto perIter = [&](float k) { return 1.f - std::pow(1.f - std::clamp(k, 0.f, 0.999f), 1.f / static_cast<float>(iters)); };
    const float kStretch = perIter(params.stretch), kShear = perIter(params.shear), kBend = perIter(params.bend);
    for (int it = 0; it < iters; ++it) {
        for (const Constraint& c : cons_) {
            const std::size_t a = static_cast<std::size_t>(c.a), b = static_cast<std::size_t>(c.b);
            const float w = invMass_[a] + invMass_[b];
            if (w <= 0.f) continue;
            const Vec3 d = x_[b] - x_[a];
            const float len = fuhgl::math::length(d);
            if (len < 1e-9f) continue;
            const float k = c.structural ? kStretch : (c.stiffness > 0.4f ? kShear : kBend);
            // stretch is resisted fully, compression of bend/shear links only weakly (cloth buckles)
            float diff = (len - c.rest) / len;
            if (!c.structural && diff < 0.f) diff *= 0.3f;
            const Vec3 corr = d * (diff * k / w);
            x_[a] = x_[a] + corr * invMass_[a];
            x_[b] = x_[b] - corr * invMass_[b];
        }
        if (it == iters - 1 || it == iters / 2)
            for (std::size_t i = 0; i < n; ++i) collide(static_cast<int>(i));
    }
    time_ += h;
}

void ClothSim::step(float dt) {
    if (!enabled || x_.empty() || dt <= 0.f) return;
    dt = std::min(dt, params.maxStep);
    const int sub = std::max(params.substeps, 1);
    for (int s = 0; s < sub; ++s) substep(dt / static_cast<float>(sub));
}

void ClothSim::settle(float seconds) {
    const int steps = static_cast<int>(std::ceil(std::max(seconds, 0.f) * 60.f));
    const bool was = enabled;
    enabled = true;
    for (int i = 0; i < steps; ++i) step(1.f / 60.f);
    enabled = was;
}

std::vector<Vec3> ClothSim::normals() const {
    std::vector<Vec3> out(x_.size(), Vec3{0.f, 0.f, 1.f});
    for (int r = 0; r < rows_; ++r)
        for (int c = 0; c < cols_; ++c) {
            const int cl = wrap_ ? (c + cols_ - 1) % cols_ : std::max(c - 1, 0);
            const int cr = wrap_ ? (c + 1) % cols_ : std::min(c + 1, cols_ - 1);
            const int ru = std::max(r - 1, 0), rd = std::min(r + 1, rows_ - 1);
            const Vec3 right = x_[static_cast<std::size_t>(idx(r, cr))] - x_[static_cast<std::size_t>(idx(r, cl))];
            const Vec3 down = x_[static_cast<std::size_t>(idx(rd, c))] - x_[static_cast<std::size_t>(idx(ru, c))];
            const Vec3 nn = fuhgl::math::cross(right, down);
            const float l = fuhgl::math::length(nn);
            if (l > 1e-12f) out[static_cast<std::size_t>(idx(r, c))] = nn / l;
        }
    return out;
}

float ClothSim::maxStretch() const {
    float m = 0.f;
    for (const Constraint& c : cons_) {
        if (!c.structural || c.rest <= 1e-9f) continue;
        const float len = fuhgl::math::length(x_[static_cast<std::size_t>(c.b)] - x_[static_cast<std::size_t>(c.a)]);
        m = std::max(m, len / c.rest - 1.f);
    }
    return m;
}

float ClothSim::maxPenetration() const {
    float m = 0.f;
    for (const Vec3& p : x_) m = std::max(m, -bodyDistance(p, nullptr));
    return m;
}

void ClothSim::writeMesh(fuhgl::render::MeshData& out, const std::vector<fuhgl::math::Vec2>& uvs, const Vec3& outer,
                         const Vec3& inner, float seamU) const {
    out.vertices.clear();
    out.indices.clear();
    const std::vector<Vec3> nrm = normals();
    const std::size_t n = x_.size();
    // per side: the grid, then (closed tubes) a copy of column 0 as the seam column
    const std::size_t seam = wrap_ ? static_cast<std::size_t>(rows_) : 0u;
    const std::size_t perSide = n + seam;
    out.vertices.reserve(perSide * 2 * 11);
    auto emit = [&](std::size_t i, int side, float du) {
        const Vec3 p = x_[i];
        const Vec3 nn = side == 0 ? nrm[i] : nrm[i] * -1.f;
        const Vec3 col = side == 0 ? outer : inner;
        const fuhgl::math::Vec2 uv = i < uvs.size() ? uvs[i] : fuhgl::math::Vec2{0.f, 0.f};
        out.vertices.insert(out.vertices.end(), {p.x, p.y, p.z, nn.x, nn.y, nn.z, col.x, col.y, col.z, uv.x + du, uv.y});
    };
    for (int side = 0; side < 2; ++side) {
        for (std::size_t i = 0; i < n; ++i) emit(i, side, 0.f);
        for (std::size_t r = 0; r < seam; ++r) emit(static_cast<std::size_t>(idx(static_cast<int>(r), 0)), side, seamU);
    }
    const auto base = static_cast<unsigned int>(perSide);
    const int cmax = wrap_ ? cols_ : cols_ - 1;
    for (int r = 0; r + 1 < rows_; ++r)
        for (int c = 0; c < cmax; ++c) {
            const int cr = (c + 1) % cols_;
            const bool seamQuad = wrap_ && c == cols_ - 1;
            const auto a = static_cast<unsigned int>(idx(r, c));
            const auto b = seamQuad ? static_cast<unsigned int>(n + static_cast<std::size_t>(r))
                                    : static_cast<unsigned int>(idx(r, cr));
            const auto d = static_cast<unsigned int>(idx(r + 1, c));
            const auto e = seamQuad ? static_cast<unsigned int>(n + static_cast<std::size_t>(r + 1))
                                    : static_cast<unsigned int>(idx(r + 1, cr));
            out.indices.insert(out.indices.end(), {a, b, d, b, e, d});                       // outer (CCW)
            out.indices.insert(out.indices.end(), {base + a, base + d, base + b, base + b, base + d, base + e}); // inner
        }
}

} // namespace fuhglgraphics::anim
