// PA-2b preview: standalone medieval props rendered with the GL 3.1 forward renderer.
// Run without --out for CI (depth readback only); --out writes a PNG.
//
//   --mode lineup   all kinds, one row per family (--family filters a row)
//   --mode lods     selected props at LOD 0 / 1 / 2
//   --mode open     articulated parts (door leaves, lids, portcullis) opened
//   --mode variants one kind (--kind) across seeds, wood tones and wear
#include <fuhglgraphics/procedural/medieval_props.hpp>
#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>
#include "../screenshot/png_writer.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace pg = fuhglgraphics::procedural;
using namespace fuhgl::math;
using fuhgl::render::MeshData;

namespace {
struct Scene {
    std::deque<fuhgl::render::Mesh> meshes;
    std::deque<fuhgl::render::Material> materials;
    std::vector<fuhgl::render::DrawItem> draws;
    std::vector<fuhgl::render::Light> lights;
    Vec3 right{1, 0, 0}, up{0, 1, 0};           ///< camera axes for a tight orthographic fit
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    float r0 = 1e9f, r1 = -1e9f, u0 = 1e9f, u1 = -1e9f;

    void grow(Vec3 v) {
        lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)};
        hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)};
        r0 = std::min(r0, dot(v, right)); r1 = std::max(r1, dot(v, right));
        u0 = std::min(u0, dot(v, up)); u1 = std::max(u1, dot(v, up));
    }
    const fuhgl::render::Material* material(const pg::PropMaterialSlot& slot) {
        auto m = fuhgl::render::materials::matte({1, 1, 1});
        m.metallic = slot.metallic;
        m.roughness = slot.roughness;
        m.emissive = slot.emissive * .45f;
        materials.push_back(std::move(m));
        return &materials.back();
    }
    void mesh(const MeshData& data, const Mat4& model, const fuhgl::render::Material* mat = nullptr) {
        if (data.indices.empty()) return;
        meshes.emplace_back();
        meshes.back().setMeshData(data);
        draws.push_back({&meshes.back(), mat, model});
    }
    /// Draws every part/slot of one LOD; `open` in [0,1] of each joint's range.
    void prop(const pg::MedievalPropData& d, Vec3 at, int lod = 0, float open = 0.f) {
        for (const auto& part : d.parts) {
            Mat4 local = translate(part.pivot);
            const float amount = part.minLimit + (part.maxLimit - part.minLimit) * open;
            if (part.joint == pg::PropJoint::Hinge) local = local * rotate(amount, part.axis);
            if (part.joint == pg::PropJoint::Slide) local = translate(part.pivot + part.axis * amount);
            const Mat4 model = translate(at) * local;
            const auto& slots = part.lods[static_cast<std::size_t>(lod)].slots;
            for (std::size_t s = 0; s < slots.size(); ++s) {
                mesh(slots[s], model, material(d.materials[s]));
                for (std::size_t i = 0; i < slots[s].vertices.size(); i += MeshData::kFloatsPerVertex) {
                    const Vec4 w = model * Vec4{slots[s].vertices[i], slots[s].vertices[i + 1], slots[s].vertices[i + 2], 1.f};
                    grow({w.x, w.y, w.z});
                }
            }
        }
        for (const auto& l : d.lights)
            lights.push_back(fuhgl::render::Light::point(at + l.position, l.color, l.intensity * .6f, l.radius));
    }
    void plinth(Vec3 at, Vec3 half) {
        mesh(fuhgl::render::shapes::boxData(half, {.20f, .21f, .23f}), translate(at - Vec3{0, half.y, 0}));
        for (float x : {-half.x, half.x}) for (float z : {-half.z, half.z}) grow(at + Vec3{x, 0, z});
    }
};

bool generate(pg::MedievalPropKind kind, unsigned seed, pg::MedievalPropData& out,
              pg::WoodTone wood = pg::WoodTone::Oak, float wear = .25f) {
    pg::MedievalPropParams p;
    p.kind = kind; p.seed = seed; p.wood = wood; p.wear = wear;
    std::string error;
    if (!pg::generateMedievalProp(p, out, &error)) {
        std::fprintf(stderr, "%s: %s\n", pg::medievalPropKindName(kind), error.c_str());
        return false;
    }
    return true;
}
} // namespace

int main(int argc, char** argv) {
    std::string mode = "lineup", output, family = "all";
    bool stack = false; // lineup: stack a row along z (long, thin tools)
    pg::MedievalPropKind kind = pg::MedievalPropKind::Barrel;
    unsigned seed = 7;
    int width = 1600, height = 1000;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        auto number = [&](auto& value) {
            if (i + 1 >= argc) return false;
            const std::string_view v = argv[++i];
            const auto r = std::from_chars(v.data(), v.data() + v.size(), value);
            return r.ec == std::errc{} && r.ptr == v.data() + v.size();
        };
        if (arg == "--mode" && i + 1 < argc) mode = argv[++i];
        else if (arg == "--out" && i + 1 < argc) output = argv[++i];
        else if (arg == "--family" && i + 1 < argc) family = argv[++i];
        else if (arg == "--stack") stack = true;
        else if (arg == "--kind" && i + 1 < argc) { if (!pg::medievalPropKindFromName(argv[++i], kind)) return 2; }
        else if (arg == "--seed") { if (!number(seed)) return 2; }
        else if (arg == "--width") { if (!number(width) || width < 64 || width > 4096) return 2; }
        else if (arg == "--height") { if (!number(height) || height < 64 || height > 4096) return 2; }
        else {
            std::fprintf(stderr, "Usage: medieval_props_screenshot [--mode lineup|lods|open|variants] "
                                 "[--family all|furniture|door|tool|container|lighting] [--stack] [--kind name] [--seed N] "
                                 "[--width W] [--height H] [--out file.png]\n");
            return 2;
        }
    }
    if (mode != "lineup" && mode != "lods" && mode != "open" && mode != "variants") return 2;
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    fuhgl::Window window;
    if (!window.create("Medieval props preview", width, height)) return 77;
    fuhgl::render::ForwardRenderer renderer;
    if (!renderer.create(width, height)) return 1;
    renderer.setClearColor({.07f, .08f, .10f});
    renderer.setAmbient({.36f, .35f, .34f});
    renderer.addLight(fuhgl::render::Light::directional({-.45f, -1.f, -.6f}, {1.f, .93f, .80f}, 1.7f));
    renderer.addLight(fuhgl::render::Light::directional({.6f, -.4f, .5f}, {.55f, .62f, .75f}, .45f));

    fuhgl::IsometricCamera camera;
    camera.yaw = .5f; camera.pitch = .62f; camera.distance = 100; camera.nearPlane = .1f; camera.farPlane = 250;
    Scene scene;
    scene.right = camera.right(); scene.up = camera.up();
    std::size_t props = 0;
    if (mode == "lineup") {
        // Back to front: tall doors behind, small tools in front.
        const pg::MedievalPropFamily families[] = {pg::MedievalPropFamily::Door, pg::MedievalPropFamily::Furniture,
                                                   pg::MedievalPropFamily::Container, pg::MedievalPropFamily::Lighting,
                                                   pg::MedievalPropFamily::Tool};
        float z = 0;
        for (auto fam : families) {
            if (family != "all" && family != pg::medievalPropFamilyName(fam)) continue;
            std::vector<pg::MedievalPropData> row;
            for (int k = 0; k < pg::kMedievalPropKindCount; ++k) {
                const auto kk = static_cast<pg::MedievalPropKind>(k);
                if (pg::medievalPropFamilyOf(kk) != fam) continue;
                row.emplace_back();
                if (!generate(kk, seed + static_cast<unsigned>(k), row.back())) return 1;
            }
            float depth = 0, total = 0;
            for (const auto& d : row) {
                depth = std::max(depth, d.bounds.maximum.z - d.bounds.minimum.z);
                total += d.bounds.maximum.x - d.bounds.minimum.x + .6f;
            }
            if (stack) {
                float zz = z;
                for (auto it = row.rbegin(); it != row.rend(); ++it) { // tallest (last) at the back
                    const auto& d = *it;
                    const float w = d.bounds.maximum.x - d.bounds.minimum.x, dz = d.bounds.maximum.z - d.bounds.minimum.z;
                    scene.plinth({0, 0, zz + dz * .5f}, {w * .5f + .08f, .02f, dz * .5f + .06f});
                    scene.prop(d, {-(d.bounds.minimum.x + d.bounds.maximum.x) * .5f, 0, zz - d.bounds.minimum.z});
                    zz += dz + .16f;
                    ++props;
                }
                z = zz + .9f;
                continue;
            }
            float x = -total * .5f;
            for (const auto& d : row) {
                const float w = d.bounds.maximum.x - d.bounds.minimum.x;
                const Vec3 at{x + .3f - d.bounds.minimum.x, 0, z - (d.bounds.minimum.z + d.bounds.maximum.z) * .5f};
                scene.plinth({x + .3f + w * .5f, 0, z}, {w * .5f + .22f, .05f, depth * .5f + .22f});
                scene.prop(d, at);
                x += w + .6f;
                ++props;
            }
            z += depth + .9f;
        }
    } else if (mode == "lods") {
        const pg::MedievalPropKind kinds[] = {pg::MedievalPropKind::Chest, pg::MedievalPropKind::Barrel,
                                              pg::MedievalPropKind::ArchedDoor, pg::MedievalPropKind::Lantern,
                                              pg::MedievalPropKind::Chair};
        float x = 0;
        for (auto kk : kinds) {
            pg::MedievalPropData d;
            if (!generate(kk, seed, d)) return 1;
            const float w = d.bounds.maximum.x - d.bounds.minimum.x;
            for (int lod = 0; lod < 3; ++lod) {
                const Vec3 at{x - d.bounds.minimum.x, 0, lod * 1.6f};
                scene.prop(d, at, lod);
                std::printf("%s LOD%d: %u triangles\n", pg::medievalPropKindName(kk), lod, d.lods[static_cast<std::size_t>(lod)].triangles);
            }
            x += w + .7f;
            ++props;
        }
        scene.plinth({x * .5f - .35f, 0, 1.6f}, {x * .5f + .2f, .05f, 2.3f});
    } else if (mode == "open") {
        const pg::MedievalPropKind kinds[] = {pg::MedievalPropKind::PlankDoor, pg::MedievalPropKind::ArchedDoor,
                                              pg::MedievalPropKind::Portcullis, pg::MedievalPropKind::Chest,
                                              pg::MedievalPropKind::Trapdoor};
        float x = 0;
        for (auto kk : kinds) {
            pg::MedievalPropData d;
            if (!generate(kk, seed, d)) return 1;
            const float w = d.bounds.maximum.x - d.bounds.minimum.x;
            scene.prop(d, {x - d.bounds.minimum.x, 0, 0}, 0, .55f);
            x += w + .8f;
            ++props;
        }
        scene.plinth({x * .5f - .4f, 0, 0}, {x * .5f + .2f, .05f, 1.4f});
    } else {
        const pg::WoodTone tones[] = {pg::WoodTone::Oak, pg::WoodTone::Pine, pg::WoodTone::Walnut};
        pg::MedievalPropData probe;
        if (!generate(kind, seed, probe)) return 1;
        const float step = std::max(probe.bounds.maximum.x - probe.bounds.minimum.x,
                                    probe.bounds.maximum.z - probe.bounds.minimum.z) * 1.45f + .2f;
        for (int row = 0; row < 3; ++row) for (int col = 0; col < 4; ++col) {
            pg::MedievalPropData d;
            const float wear = row == 2 ? col / 3.f : .25f;
            if (!generate(kind, seed + static_cast<unsigned>(row * 4 + col), d, tones[row == 1 ? col % 3 : 0], wear)) return 1;
            scene.prop(d, {col * step, 0, row * step});
            ++props;
        }
        scene.plinth({1.5f * step, 0, step}, {2.f * step + .1f, .05f, 1.5f * step + .1f});
    }
    for (const auto& l : scene.lights) renderer.addLight(l);

    // Fit the projected geometry (not its 3D box) with a small margin.
    const Vec3 center = (scene.lo + scene.hi) * .5f;
    camera.target = center + scene.right * ((scene.r0 + scene.r1) * .5f - dot(center, scene.right)) +
                    scene.up * ((scene.u0 + scene.u1) * .5f - dot(center, scene.up));
    camera.baseScale = 1.06f * std::max((scene.u1 - scene.u0) * .5f,
                                        (scene.r1 - scene.r0) * .5f * static_cast<float>(height) / width);

    renderer.render(camera, scene.draws, width, height);
    auto* framebuffer = renderer.target();
    if (!framebuffer) return 1;
    framebuffer->bind();
    std::vector<float> depth(static_cast<std::size_t>(width) * height, 1.f);
    fuhgl::gl::readPixels(0, 0, width, height, fuhgl::gl::GL_DEPTH_COMPONENT, fuhgl::gl::GL_FLOAT, depth.data());
    const auto visible = std::count_if(depth.begin(), depth.end(), [](float v) { return v >= 0.f && v < .999f; });
    std::printf("Medieval props %s: %zu props, %zu draws, %zu visible depth pixels\n", mode.c_str(), props,
                scene.draws.size(), static_cast<std::size_t>(visible));
    if (visible < width * height / 100) return 1;
    if (!output.empty()) {
        std::vector<unsigned char> rgba(static_cast<std::size_t>(width) * height * 4);
        fuhgl::gl::readPixels(0, 0, width, height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, rgba.data());
        if (!fuhglgraphics::screenshot::writePng(output.c_str(), rgba.data(), width, height)) return 1;
    }
    return 0;
}
