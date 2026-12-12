// P8 screenshot tool: photogrammetry-style rocks from the procedural scan pipeline
// (procedural/scan_asset.hpp: high poly -> QEM low poly + LODs -> two-chart unwrap -> normal /
// ORM / albedo bake -> de-lighting) rendered with Effect::ScanMaterials off and on as a
// side-by-side compare. Off: baked albedo + normal map with the scalar mean roughness. On: the
// ORM map (baked AO, per-texel roughness) and the close-range triplanar detail normal/albedo.
//   fuhglgraphics_scan_asset_screenshot [--prefix p8_scan] [--width 1280] [--height 540]
//       [--frames 8] [--tex 512] [--closeup] [--captured]
// --captured renders the un-delit "photographed" colours (to show what de-lighting removes).

#include <fuhglgraphics/graphics.hpp>
#include <fuhglgraphics/procedural/scan_asset.hpp>
#include <fuhglgraphics/render/scan_material.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>

#include "../screenshot/png_writer.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

struct Args {
    std::string prefix = "p8_scan";
    int width = 1280, height = 540, frames = 8, tex = 512;
    bool closeup = false, captured = false;
};

Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--prefix") == 0 && i + 1 < argc) a.prefix = argv[++i];
        else if (std::strcmp(argv[i], "--width") == 0 && i + 1 < argc) a.width = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--height") == 0 && i + 1 < argc) a.height = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) a.frames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--tex") == 0 && i + 1 < argc) a.tex = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--closeup") == 0) a.closeup = true;
        else if (std::strcmp(argv[i], "--captured") == 0) a.captured = true;
    }
    return a;
}

/// procedural::ScanImage -> texture (render/ only takes raw RGBA8: no render -> procedural edge)
std::unique_ptr<fuhgl::Texture> uploadImage(const fuhglgraphics::procedural::ScanImage& img, bool repeat) {
    return fuhglgraphics::render::uploadScanImage(img.width, img.height, img.pixels.data(), repeat);
}

/// One scanned rock on the GPU: LOD meshes, maps, the preset material and its scan entry.
struct GpuRock {
    fuhglgraphics::procedural::ScanAsset asset;
    fuhgl::render::LodMesh lod;
    std::unique_ptr<fuhgl::Texture> albedo, normal, orm;
    fuhgl::render::Material material;
    fuhglgraphics::render::ScanMaterial scan;
};

bool makeRock(GpuRock& r, const fuhglgraphics::procedural::ScanRockParams& p, bool captured) {
    using namespace fuhglgraphics;
    const auto t0 = std::chrono::steady_clock::now();
    r.asset = procedural::makeScanRock(p);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::vector<fuhgl::render::Mesh> levels;
    for (const auto& md : r.asset.lods) {
        levels.emplace_back();
        if (!levels.back().create()) return false;
        levels.back().setMeshData(md);
    }
    const fuhgl::math::Vec4 bs = fuhgl::render::computeBoundingSphere(r.asset.lods[0]);
    std::vector<float> fr;
    for (std::size_t i = 1; i < levels.size(); ++i) fr.push_back(0.5f / static_cast<float>(1u << (i - 1)));
    if (!r.lod.create(std::move(levels), fuhgl::render::LodMesh::defaultDistances(fuhgl::math::radians(50.f), bs.w, fr)))
        return false;
    r.albedo = uploadImage(captured ? r.asset.captured : r.asset.albedo, false);
    r.normal = uploadImage(r.asset.normal, false);
    r.orm = uploadImage(r.asset.orm, false);
    r.material.builtinShader = true;
    r.material.albedoTexture = r.albedo.get();
    r.material.normalMap = r.normal.get();
    r.material.roughness = r.asset.meanRoughness; // fallback with the effect off
    r.material.metallic = 0.f;
    r.material.ao = 1.f;
    r.scan.orm = r.orm.get();
    std::fprintf(stderr, "scan rock seed %u: high %zu tris, LODs", p.seed, procedural::scanTriangleCount(r.asset.high));
    for (const auto& md : r.asset.lods) std::fprintf(stderr, " %zu", procedural::scanTriangleCount(md));
    std::fprintf(stderr, ", %.0f ms, de-light error %.3f -> %.3f\n", ms, r.asset.captureError, r.asset.delitError);
    return r.albedo && r.normal && r.orm;
}

} // namespace

int main(int argc, char** argv) {
    using namespace fuhglgraphics;
    const Args args = parseArgs(argc, argv);
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    fuhgl::Window window;
    if (!window.create("fuhglgraphics_scan_asset_screenshot", 64, 64)) {
        std::fprintf(stderr, "scan_asset_screenshot: no GL context\n");
        return 2;
    }
    const int halfW = args.width / 2;
    render::DeferredRenderer renderer;
    if (!renderer.create(halfW, args.height, 0)) return 1;
    renderer.skyTop = {0.30f, 0.46f, 0.74f};
    renderer.skyBottom = {0.78f, 0.80f, 0.82f};
    renderer.enableCsmShadows(2048, 4);

    // three rocks of one "scan session": a boulder, a flat slab, a small stone
    procedural::ScanRockParams pb;
    pb.seed = 3;
    pb.radius = 0.85f;
    pb.textureHeight = args.tex;
    procedural::ScanRockParams ps = pb;
    ps.seed = 11;
    ps.radius = 0.6f;
    ps.scale = {1.5f, 0.55f, 1.1f};
    ps.lichen = 0.7f;
    procedural::ScanRockParams pm = pb;
    pm.seed = 21;
    pm.radius = 0.32f;
    pm.lowTriangles = 800;
    pm.textureHeight = std::max(64, args.tex / 2);
    GpuRock rocks[3];
    if (!makeRock(rocks[0], pb, args.captured) || !makeRock(rocks[1], ps, args.captured) ||
        !makeRock(rocks[2], pm, args.captured))
        return 1;
    // shared tiling detail maps
    auto detailN = uploadImage(procedural::makeDetailNormal(256, 77, 1.f), true);
    auto detailA = uploadImage(procedural::makeDetailAlbedo(256, 77), true);
    for (GpuRock& r : rocks) {
        r.scan.detailNormal = detailN.get();
        r.scan.detailAlbedo = detailA.get();
        r.scan.detailTiling = 4.f;
        r.scan.detailStrength = 0.45f;
        r.scan.detailAlbedoStrength = 0.5f;
        renderer.setScanMaterial(&r.material, r.scan);
    }

    scene::Scene scene;
    fuhgl::render::Mesh ground;
    fuhgl::render::shapes::quad(ground, 60.f, {1, 1, 1});
    {
        scene::Node& n = scene.root().createChild("ground");
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(&ground);
        e.albedo = {0.45f, 0.40f, 0.31f};
        e.roughness = 0.95f;
        e.materialId = 1;
        e.localOffset = fuhgl::math::rotateX(-fuhgl::math::kPi * 0.5f);
    }
    auto place = [&](GpuRock& r, const fuhgl::math::Vec3& at, float yaw) {
        scene::Node& n = scene.root().createChild("rock");
        // rest the flat base on the ground (base cut at -flatBase * radius * scale.y-ish)
        float minY = 1e9f;
        const auto& v = r.asset.lods[0].vertices;
        for (std::size_t i = 1; i < v.size(); i += 11) minY = std::min(minY, v[i]);
        n.translation = {at.x, at.y - minY - 0.03f, at.z};
        n.rotation = fuhgl::math::fromAxisAngle(yaw, {0.f, 1.f, 0.f});
        scene::MeshEntry& e = n.attach<scene::MeshComponent>().addMesh(const_cast<fuhgl::render::Mesh*>(&r.lod.level(0))); // drawn via e.lod
        e.lod = &r.lod;
        e.material = &r.material;
        e.materialId = 2;
    };
    place(rocks[0], {0.f, 0.f, 0.f}, 0.4f);
    place(rocks[1], {1.9f, 0.f, -1.2f}, 1.9f);
    place(rocks[2], {-1.25f, 0.f, 0.7f}, 0.9f);
    place(rocks[2], {1.1f, 0.f, 1.0f}, 2.7f);
    scene.root().createChild("sun").attach<scene::LightComponent>().light =
        fuhgl::render::Light::directional({-0.55f, -0.45f, -0.6f}, {1.f, 0.92f, 0.8f}, 3.0f);

    fuhgl::FirstPersonCamera cam;
    cam.fovY = fuhgl::math::radians(50.f);
    cam.farPlane = 200.f;
    cam.position = args.closeup ? fuhgl::math::Vec3{0.35f, 0.95f, 1.45f} : fuhgl::math::Vec3{0.2f, 1.45f, 3.6f};
    cam.pitch = args.closeup ? -0.38f : -0.3f;

    auto shot = [&](bool on, std::vector<unsigned char>& px) {
        for (int i = 0; i < args.frames; ++i) {
            scene::FrameData frame;
            scene.fillFrame(frame, &cam, halfW, args.height);
            frame.view.ambient = {0.24f, 0.27f, 0.33f};
            frame.effects.enable(render::Effect::Tonemap);
            frame.effects.enable(render::Effect::Taa);
            frame.effects.enable(render::Effect::CsmShadows);
            if (on) frame.effects.enable(render::Effect::ScanMaterials);
            frame.effects.params.tonemapOperator = static_cast<int>(render::TonemapOperator::Agx);
            frame.effects.applyTo(renderer);
            renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                            frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface);
        }
        renderer.output().bind();
        px.assign(static_cast<std::size_t>(halfW) * args.height * 4, 0);
        fuhgl::gl::readPixels(0, 0, halfW, args.height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        fuhgl::Framebuffer::unbind();
    };
    std::vector<unsigned char> off, on;
    shot(false, off);
    shot(true, on);
    std::vector<unsigned char> cmp(static_cast<std::size_t>(halfW) * 2 * args.height * 4);
    for (int y = 0; y < args.height; ++y) {
        std::memcpy(&cmp[(static_cast<std::size_t>(y) * halfW * 2) * 4], &off[static_cast<std::size_t>(y) * halfW * 4],
                    static_cast<std::size_t>(halfW) * 4);
        std::memcpy(&cmp[(static_cast<std::size_t>(y) * halfW * 2 + halfW) * 4], &on[static_cast<std::size_t>(y) * halfW * 4],
                    static_cast<std::size_t>(halfW) * 4);
    }
    const std::string path = args.prefix + "_compare.png";
    const bool ok = screenshot::writePng(path.c_str(), cmp.data(), halfW * 2, args.height);
    std::fprintf(stderr, "scan_asset_screenshot: %s %s\n", ok ? "wrote" : "FAILED", path.c_str());
    return ok ? 0 : 1;
}
