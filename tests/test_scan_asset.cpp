// Unit tests for P8 photogrammetry assets (no GL context): the radial rock field, the
// two-chart unwrap, the bake (normal / ORM), de-lighting, the LOD chain, the tileable detail
// maps and the CPU twins of the scan material shader path.

#include "test_framework.hpp"

#include <fuhglgraphics/procedural/scan_asset.hpp>
#include <fuhglgraphics/render/effects.hpp>
#include <fuhglgraphics/render/scan_material.hpp>

#include <cmath>

using namespace fuhglgraphics::procedural;
using namespace fuhglgraphics::render;
using fuhgl::math::Vec2;
using fuhgl::math::Vec3;

namespace {
double meanChannel(const ScanImage& img, int c) {
    double s = 0.0;
    for (std::size_t i = 0; i < img.pixels.size(); i += static_cast<std::size_t>(img.channels)) s += img.pixels[i + c];
    return s / (static_cast<double>(img.pixels.size()) / img.channels) / 255.0;
}
} // namespace

void runScanAssetTests() {
    // --- registry ---
    {
        Effect e;
        CHECK(effectFromName("scan materials", e) && e == Effect::ScanMaterials);
        CHECK(effectSupported(Effect::ScanMaterials, 3, 3)); // plain G-buffer feature
    }
    // --- CPU twins of the shader path ---
    {
        ScanMaterial m;
        m.detailFadeStart = 2.f;
        m.detailFadeEnd = 6.f;
        CHECK_NEAR(scanDetailFade(0.f, m), 1.f, 1e-6f);
        CHECK_NEAR(scanDetailFade(4.f, m), 0.5f, 1e-6f);
        CHECK_NEAR(scanDetailFade(7.f, m), 0.f, 1e-6f);
        CHECK(scanDetailFade(3.f, m) > scanDetailFade(5.f, m));
        CHECK(scanFeatureMask(m) == 0);
        const Vec3 w = scanTriplanarWeights(normalize(Vec3(0.2f, 0.9f, 0.1f)));
        CHECK_NEAR(w.x + w.y + w.z, 1.f, 1e-5f);
        CHECK(w.y > 0.9f);
        const Vec3 a(0.4f, 0.3f, 0.2f);
        CHECK_NEAR(scanDetailOverlay(a, 0.5f, 1.f).x, 0.4f, 1e-6f); // grey 0.5 = neutral
        CHECK(scanDetailOverlay(a, 0.8f, 1.f).x > 0.4f);
        CHECK_NEAR(scanAo(1.f, 0.5f, 1.f), 0.5f, 1e-6f);
        CHECK_NEAR(scanAo(1.f, 0.5f, 0.f), 1.f, 1e-6f);
    }
    // --- chart mapping: inside its half, continuous, both hemispheres separate ---
    {
        const Vec2 up = scanChartUv(Vec3(0.f, 1.f, 0.f), 0);
        CHECK_NEAR(up.x, 0.25f, 1e-5f);
        CHECK_NEAR(up.y, 0.5f, 1e-5f);
        const Vec2 dn = scanChartUv(Vec3(0.f, -1.f, 0.f), 1);
        CHECK_NEAR(dn.x, 0.75f, 1e-5f);
        bool inside = true, smooth = true;
        for (int i = 0; i < 64; ++i) {
            const float th = 0.05f + 1.4f * static_cast<float>(i) / 64.f, ph = 0.37f * static_cast<float>(i);
            const Vec3 d(std::sin(th) * std::cos(ph), std::cos(th), std::sin(th) * std::sin(ph));
            const Vec2 uv = scanChartUv(d, 0);
            inside = inside && uv.x >= 0.f && uv.x <= 0.5f && uv.y >= 0.f && uv.y <= 1.f;
            const Vec2 uv2 = scanChartUv(normalize(d + Vec3(0.004f, 0.f, 0.003f)), 0);
            smooth = smooth && std::fabs(uv2.x - uv.x) < 0.01f && std::fabs(uv2.y - uv.y) < 0.01f;
            const Vec2 lo = scanChartUv(Vec3(d.x, -d.y, d.z), 1);
            inside = inside && lo.x >= 0.5f && lo.x <= 1.f;
        }
        CHECK(inside);
        CHECK(smooth);
    }
    // --- rock field: positive radius, flat base, deterministic ---
    {
        ScanRockParams p;
        p.seed = 7;
        const float rDown = scanRockRadius(p, Vec3(0.f, -1.f, 0.f));
        CHECK(rDown > 0.f && rDown <= p.flatBase * p.radius + 1e-3f);
        CHECK(scanRockRadius(p, Vec3(1.f, 0.2f, 0.f)) > 0.3f * p.radius);
        CHECK(scanRockRadius(p, Vec3(0.3f, 0.5f, 0.8f)) == scanRockRadius(p, Vec3(0.3f, 0.5f, 0.8f)));
        ScanRockParams q = p;
        q.seed = 8;
        CHECK(scanRockRadius(p, Vec3(0.3f, 0.5f, 0.8f)) != scanRockRadius(q, Vec3(0.3f, 0.5f, 0.8f)));
    }
    // --- the pipeline on a small asset ---
    {
        ScanRockParams p;
        p.seed = 3;
        p.highSubdivisions = 4; // 5120 triangles
        p.lowTriangles = 400;
        p.lodLevels = 3;
        p.textureHeight = 96;
        p.aoRays = 8;
        const ScanAsset a = makeScanRock(p);
        CHECK(scanTriangleCount(a.high) == 5120u);
        CHECK(a.lods.size() >= 2u);
        CHECK(scanTriangleCount(a.lods[0]) <= 420u && scanTriangleCount(a.lods[0]) >= 300u);
        for (std::size_t l = 1; l < a.lods.size(); ++l) CHECK(scanTriangleCount(a.lods[l]) < scanTriangleCount(a.lods[l - 1]));
        CHECK(a.albedo.width == 192 && a.albedo.height == 96);
        CHECK(a.normal.width == 192 && a.orm.height == 96);
        // UVs in the atlas, triangles front-facing in UV space (shader tangent frame)
        const auto& m = a.lods[0];
        bool uvOk = true;
        for (std::size_t v = 0; v < m.vertexCount(); ++v) {
            const float u = m.vertices[v * 11 + 9], w = m.vertices[v * 11 + 10];
            uvOk = uvOk && u >= 0.f && u <= 1.f && w >= 0.f && w <= 1.f;
        }
        CHECK(uvOk);
        int pos = 0, tris = 0;
        for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3, ++tris) {
            auto uv = [&](unsigned i) { return Vec2(m.vertices[i * 11 + 9], m.vertices[i * 11 + 10]); };
            const Vec2 x = uv(m.indices[t]), y = uv(m.indices[t + 1]), z = uv(m.indices[t + 2]);
            if ((y.x - x.x) * (z.y - x.y) - (z.x - x.x) * (y.y - x.y) > 0.f) ++pos;
        }
        CHECK(pos > tris * 97 / 100);
        // normal map: tangent space, mostly facing +z but with relief
        CHECK(meanChannel(a.normal, 2) > 0.85);
        CHECK_NEAR(meanChannel(a.normal, 0), 0.5, 0.08);
        // ORM: AO in (0, 1) with occlusion, rough rock, no metal
        CHECK(a.meanAo > 0.4f && a.meanAo < 0.98f);
        CHECK(a.meanRoughness > 0.6f && a.meanRoughness <= 1.f);
        CHECK(meanChannel(a.orm, 2) < 0.01);
        // de-lighting brings the colours closer to the ground truth
        CHECK(a.captureError > 0.f);
        CHECK(a.delitError < a.captureError);
        // deterministic for a seed
        const ScanAsset b = makeScanRock(p);
        CHECK(b.albedo.pixels == a.albedo.pixels);
        CHECK(b.lods[0].indices == a.lods[0].indices);
        // delight = false keeps the captured colours
        ScanRockParams pc = p;
        pc.delight = false;
        CHECK(makeScanRock(pc).albedo.pixels == a.captured.pixels);
    }
    // --- delightAlbedo on a known case: constant albedo times an AO pattern ---
    {
        ScanImage cap, orm;
        cap.resize(64, 32, 4);
        orm.resize(64, 32, 4);
        std::vector<std::uint8_t> mask(64 * 32, 1);
        double spreadIn = 0.0;
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 64; ++x) {
                const float ao = 0.5f + 0.5f * static_cast<float>((x / 4 + y / 4) % 2);
                const float c = 0.3f * ao;
                cap.at(x, y)[0] = cap.at(x, y)[1] = cap.at(x, y)[2] =
                    static_cast<std::uint8_t>(std::lround(std::pow(c, 1.f / 2.2f) * 255.f));
                cap.at(x, y)[3] = 255;
                orm.at(x, y)[0] = static_cast<std::uint8_t>(std::lround(ao * 255.f));
                spreadIn = std::max(spreadIn, std::fabs(static_cast<double>(cap.at(x, y)[0]) - cap.at(0, 0)[0]));
            }
        const ScanImage out = delightAlbedo(cap, orm, mask);
        int lo = 255, hi = 0;
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 64; ++x) {
                lo = std::min<int>(lo, out.at(x, y)[0]);
                hi = std::max<int>(hi, out.at(x, y)[0]);
            }
        CHECK(spreadIn > 30.0);
        CHECK(hi - lo <= 4); // the AO pattern is gone
    }
    // --- dilation fills the gutter ---
    {
        ScanImage img;
        img.resize(8, 8, 4);
        std::vector<std::uint8_t> mask(64, 0);
        img.at(3, 3)[0] = 200;
        mask[3 * 8 + 3] = 1;
        dilateImage(img, mask, 2);
        CHECK(img.at(5, 5)[0] == 200 && img.at(1, 3)[0] == 200);
        CHECK(img.at(6, 6)[0] == 0);
    }
    // --- tileable detail maps ---
    {
        const ScanImage n = makeDetailNormal(64, 5);
        const ScanImage al = makeDetailAlbedo(64, 5);
        CHECK(n.width == 64 && al.height == 64);
        CHECK(meanChannel(n, 2) > 0.8);
        CHECK_NEAR(meanChannel(al, 0), 0.5, 0.08);
        // wrap: the last column continues into the first like any inner neighbour pair
        double edge = 0.0, inner = 0.0;
        for (int y = 0; y < 64; ++y) {
            edge += std::fabs(static_cast<double>(al.at(63, y)[0]) - al.at(0, y)[0]);
            inner += std::fabs(static_cast<double>(al.at(31, y)[0]) - al.at(32, y)[0]);
        }
        CHECK(edge < inner * 2.5 + 64.0);
    }
}
