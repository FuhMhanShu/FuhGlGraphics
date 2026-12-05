#include <fuhglgraphics/render/light_clusters.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::render {

namespace {

struct Aabb {
    float mn[3], mx[3];
};

float sphereAabbDist2(const float c[3], const Aabb& b) {
    float d2 = 0.f;
    for (int k = 0; k < 3; ++k) {
        const float v = c[k];
        if (v < b.mn[k]) d2 += (b.mn[k] - v) * (b.mn[k] - v);
        else if (v > b.mx[k]) d2 += (v - b.mx[k]) * (v - b.mx[k]);
    }
    return d2;
}

} // namespace

void LightClusters::build(const std::vector<fuhgl::render::Light>& allLights, const fuhgl::math::Mat4& view,
                          const fuhgl::math::Mat4& proj, float zNear, float zFar, int width, int height,
                          const LightClusterConfig& cfg) {
    using fuhgl::math::Vec4;
    tilePx_ = std::max(8, cfg.tilePx);
    nx_ = std::max(1, (width + tilePx_ - 1) / tilePx_);
    ny_ = std::max(1, (height + tilePx_ - 1) / tilePx_);
    nz_ = std::max(1, cfg.slices);
    zNear_ = std::max(1e-3f, zNear);
    zFar_ = std::max(zNear_ * 1.001f, zFar);

    const int n = std::min(static_cast<int>(allLights.size()), std::max(0, cfg.maxLights));
    stats_ = Stats{};
    stats_.lights = n;
    stats_.clusters = nx_ * ny_ * nz_;
    globals_.clear();
    entries_.clear();
    const std::size_t clusterCount = static_cast<std::size_t>(stats_.clusters);
    std::vector<std::vector<int>> lists(clusterCount);

    // cluster AABBs in view space: unproject the tile corners on the near plane, scale the
    // ray to each slice depth (perspective: view = ray * depth)
    const fuhgl::math::Mat4 invProj = proj.inverse();
    auto rayAt = [&](float ndcX, float ndcY, float* out) {
        const Vec4 p = invProj * Vec4(ndcX, ndcY, -1.f, 1.f);
        const float w = std::fabs(p.w) > 1e-12f ? p.w : 1e-12f;
        const float vx = p.x / w, vy = p.y / w, vz = p.z / w; // vz < 0 (looking down -Z)
        const float s = 1.f / std::max(1e-12f, -vz);
        out[0] = vx * s;
        out[1] = vy * s;
    };
    std::vector<float> sliceZ(static_cast<std::size_t>(nz_) + 1);
    for (int k = 0; k <= nz_; ++k)
        sliceZ[static_cast<std::size_t>(k)] = zNear_ * std::pow(zFar_ / zNear_, static_cast<float>(k) / static_cast<float>(nz_));

    // light spheres in view space
    struct Sph {
        float c[3];
        float r2;
        bool bounded;
    };
    std::vector<Sph> sph(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        const fuhgl::render::Light& l = allLights[static_cast<std::size_t>(i)];
        Sph& s = sph[static_cast<std::size_t>(i)];
        s.bounded = l.type != fuhgl::render::LightType::Directional && l.range > 0.f;
        const Vec4 v = view * Vec4(l.position.x, l.position.y, l.position.z, 1.f);
        s.c[0] = v.x;
        s.c[1] = v.y;
        s.c[2] = v.z;
        s.r2 = l.range * l.range;
        if (!s.bounded) globals_.push_back(i);
    }
    stats_.globalLights = static_cast<int>(globals_.size());

    for (int y = 0; y < ny_; ++y) {
        for (int x = 0; x < nx_; ++x) {
            // tile in NDC (y flipped: pixel row 0 = bottom in gl_FragCoord, same as NDC -1)
            const float x0 = -1.f + 2.f * static_cast<float>(x * tilePx_) / static_cast<float>(width);
            const float x1 = -1.f + 2.f * static_cast<float>(std::min((x + 1) * tilePx_, width)) / static_cast<float>(width);
            const float y0 = -1.f + 2.f * static_cast<float>(y * tilePx_) / static_cast<float>(height);
            const float y1 = -1.f + 2.f * static_cast<float>(std::min((y + 1) * tilePx_, height)) / static_cast<float>(height);
            float r00[2], r10[2], r01[2], r11[2];
            rayAt(x0, y0, r00);
            rayAt(x1, y0, r10);
            rayAt(x0, y1, r01);
            rayAt(x1, y1, r11);
            const float rx0 = std::min({r00[0], r10[0], r01[0], r11[0]}), rx1 = std::max({r00[0], r10[0], r01[0], r11[0]});
            const float ry0 = std::min({r00[1], r10[1], r01[1], r11[1]}), ry1 = std::max({r00[1], r10[1], r01[1], r11[1]});
            for (int z = 0; z < nz_; ++z) {
                const float za = sliceZ[static_cast<std::size_t>(z)], zb = sliceZ[static_cast<std::size_t>(z) + 1];
                Aabb b;
                // x/y extent grows with depth; for a ray range [rx0, rx1] the box over [za, zb]
                // spans min/max over both depths (sign aware)
                b.mn[0] = std::min({rx0 * za, rx0 * zb, rx1 * za, rx1 * zb});
                b.mx[0] = std::max({rx0 * za, rx0 * zb, rx1 * za, rx1 * zb});
                b.mn[1] = std::min({ry0 * za, ry0 * zb, ry1 * za, ry1 * zb});
                b.mx[1] = std::max({ry0 * za, ry0 * zb, ry1 * za, ry1 * zb});
                // pad by 0.2 % so pixels on a slice / tile border (float rounding on the GPU) never
                // lose a light that reaches them
                const float pad = 0.002f * zb;
                b.mn[0] -= pad;
                b.mx[0] += pad;
                b.mn[1] -= pad;
                b.mx[1] += pad;
                b.mn[2] = -zb - pad; // view space looks down -Z
                b.mx[2] = -za + pad;
                std::vector<int>& list = lists[static_cast<std::size_t>(x + y * nx_ + z * nx_ * ny_)];
                for (int i = 0; i < n; ++i) {
                    const Sph& s = sph[static_cast<std::size_t>(i)];
                    if (!s.bounded) continue;
                    if (sphereAabbDist2(s.c, b) <= s.r2) list.push_back(i);
                }
            }
        }
    }

    // flatten: globals first, then the per-cluster lists
    entries_ = globals_;
    offsets_.assign(clusterCount, 0);
    counts_.assign(clusterCount, 0);
    long long total = 0;
    for (std::size_t c = 0; c < clusterCount; ++c) {
        offsets_[c] = static_cast<std::uint32_t>(entries_.size());
        counts_[c] = static_cast<std::uint32_t>(lists[c].size());
        entries_.insert(entries_.end(), lists[c].begin(), lists[c].end());
        total += static_cast<long long>(lists[c].size());
        stats_.maxPerCluster = std::max(stats_.maxPerCluster, static_cast<int>(lists[c].size()));
    }
    stats_.entries = static_cast<int>(total);
    stats_.avgPerCluster = clusterCount ? static_cast<float>(total) / static_cast<float>(clusterCount) : 0.f;

    // --- pack: lights (same layout as the std140 LightBlock), table, index list --------------
    lightTexels_.assign(static_cast<std::size_t>(std::max(1, n)) * kTexelsPerLight * 4, 0.f);
    for (int start = 0; start < n; start += fuhgl::render::kMaxLights) {
        const int cnt = std::min(fuhgl::render::kMaxLights, n - start);
        const std::vector<fuhgl::render::Light> chunk(allLights.begin() + start, allLights.begin() + start + cnt);
        fuhgl::render::LightBlock blk;
        fuhgl::render::packLightBlock(chunk, blk);
        for (int j = 0; j < cnt; ++j) {
            float* o = &lightTexels_[static_cast<std::size_t>(start + j) * kTexelsPerLight * 4];
            const fuhgl::math::Vec4* v[kTexelsPerLight] = {&blk.posIntensity[j], &blk.color[j], &blk.dirType[j],
                                                           &blk.params0[j], &blk.params1[j]};
            for (int t = 0; t < kTexelsPerLight; ++t) {
                o[t * 4 + 0] = v[t]->x;
                o[t * 4 + 1] = v[t]->y;
                o[t * 4 + 2] = v[t]->z;
                o[t * 4 + 3] = v[t]->w;
            }
        }
    }
    tableTexels_.assign(clusterCount * 4, 0.f);
    for (std::size_t c = 0; c < clusterCount; ++c) {
        tableTexels_[c * 4 + 0] = static_cast<float>(offsets_[c]);
        tableTexels_[c * 4 + 1] = static_cast<float>(counts_[c]);
    }
    const int texels = std::max(1, (static_cast<int>(entries_.size()) + 3) / 4);
    indexRows_ = (texels + kIndexTexelsPerRow - 1) / kIndexTexelsPerRow;
    indexTexels_.assign(static_cast<std::size_t>(indexRows_) * kIndexTexelsPerRow * 4, 0.f);
    for (std::size_t e = 0; e < entries_.size(); ++e) indexTexels_[e] = static_cast<float>(entries_[e]);
}

int LightClusters::sliceOf(float viewDepth) const {
    if (viewDepth <= zNear_) return 0;
    const float t = std::log(viewDepth / zNear_) / std::log(zFar_ / zNear_);
    return std::min(nz_ - 1, std::max(0, static_cast<int>(t * static_cast<float>(nz_))));
}

int LightClusters::clusterAt(float px, float py, float viewDepth) const {
    const int x = std::min(nx_ - 1, std::max(0, static_cast<int>(px) / tilePx_));
    const int y = std::min(ny_ - 1, std::max(0, static_cast<int>(py) / tilePx_));
    return x + y * nx_ + sliceOf(viewDepth) * nx_ * ny_;
}

std::vector<int> LightClusters::lightsOf(int x, int y, int z) const {
    const std::size_t c = static_cast<std::size_t>(x + y * nx_ + z * nx_ * ny_);
    if (c >= offsets_.size()) return {};
    return std::vector<int>(entries_.begin() + offsets_[c], entries_.begin() + offsets_[c] + counts_[c]);
}

} // namespace fuhglgraphics::render
