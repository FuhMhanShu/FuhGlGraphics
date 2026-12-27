// PA-1c preview: a natural cave level (generateCaveLevel) rendered with the GL 3.1
// forward renderer. Run without --out for CI (depth readback only); --out writes a PNG.
//
//   --mode level     whole cave, isometric (default)
//   --mode chamber   one chamber up close (--chamber N, default: the largest)
//   --era medieval|antique|modern, --seed N, --chambers N, --voxel S, --closed
//   --river, --crystals F, --mushrooms F (PA-3d)
//   --atmosphere F, --shafts F, --dust F, --caustics F, --detail F (atmosphere: skylight holes need --closed; data only,
//                    the forward renderer draws the holes, columns and scree but no particles)
//   --mines F, --timber M, --no-rails, --carts F, --storage F, --collapse F (mine galleries; timber = frame spacing in m)
//   --fauna F        bats, spiders, olms and cave fish (PA-3e; density 0..1, drawn 2.5x for readability)
#include <fuhglgraphics/procedural/cave_fauna.hpp>
#include <fuhglgraphics/procedural/cave_level.hpp>
#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>
#include "../screenshot/png_writer.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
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
    Vec3 right{1, 0, 0}, up{0, 1, 0};
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    float r0 = 1e9f, r1 = -1e9f, u0 = 1e9f, u1 = -1e9f;
    bool clip = false;
    Vec3 clipLo{}, clipHi{};

    void grow(Vec3 v) {
        if (clip && (v.x < clipLo.x || v.x > clipHi.x || v.z < clipLo.z || v.z > clipHi.z)) return;
        lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)};
        hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)};
        r0 = std::min(r0, dot(v, right)); r1 = std::max(r1, dot(v, right));
        u0 = std::min(u0, dot(v, up)); u1 = std::max(u1, dot(v, up));
    }
    const fuhgl::render::Material* material(float metallic, float roughness, Vec3 emissive = {}) {
        auto m = fuhgl::render::materials::matte({1, 1, 1});
        m.metallic = metallic; m.roughness = roughness; m.emissive = emissive;
        materials.push_back(std::move(m));
        return &materials.back();
    }
    void mesh(const MeshData& data, const Mat4& model, const fuhgl::render::Material* mat, bool fit) {
        if (data.indices.empty()) return;
        meshes.emplace_back();
        meshes.back().setMeshData(data);
        draws.push_back({&meshes.back(), mat, model});
        if (!fit) return;
        for (std::size_t i = 0; i < data.vertices.size(); i += MeshData::kFloatsPerVertex) {
            const Vec4 w = model * Vec4{data.vertices[i], data.vertices[i + 1], data.vertices[i + 2], 1.f};
            grow({w.x, w.y, w.z});
        }
    }
};
} // namespace

int main(int argc, char** argv) {
    std::string mode = "level", output;
    pg::CaveLevelParams params;
    int chamber = -1, width = 1600, height = 1000;
    float fauna = 0;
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
        else if (arg == "--era" && i + 1 < argc) { if (!pg::eraFromName(argv[++i], params.era)) return 2; }
        else if (arg == "--seed") { if (!number(params.seed)) return 2; }
        else if (arg == "--chambers") { if (!number(params.chamberCount)) return 2; }
        else if (arg == "--chamber") { if (!number(chamber)) return 2; }
        else if (arg == "--voxel") { if (!number(params.voxelSize)) return 2; }
        else if (arg == "--closed") params.cutawayHeight = 0.f;
        else if (arg == "--river") params.river = true;
        else if (arg == "--fauna") { if (!number(fauna) || fauna < 0 || fauna > 1) return 2; }
        else if (arg == "--crystals") { if (!number(params.crystals)) return 2; }
        else if (arg == "--mushrooms") { if (!number(params.mushrooms)) return 2; }
        else if (arg == "--atmosphere") { if (!number(params.atmosphere)) return 2; }
        else if (arg == "--shafts") { if (!number(params.lightShafts)) return 2; }
        else if (arg == "--dust") { if (!number(params.dust)) return 2; }
        else if (arg == "--caustics") { if (!number(params.caustics)) return 2; }
        else if (arg == "--detail") { if (!number(params.detail)) return 2; }
        else if (arg == "--mines") { if (!number(params.mineShare)) return 2; }
        else if (arg == "--timber") { if (!number(params.timberSpacing)) return 2; }
        else if (arg == "--no-rails") params.rails = false;
        else if (arg == "--carts") { if (!number(params.carts)) return 2; }
        else if (arg == "--storage") { if (!number(params.mineStorage)) return 2; }
        else if (arg == "--collapse") { if (!number(params.collapse)) return 2; }
        else if (arg == "--streams") { float v = 0; if (!number(v)) return 2; params.streamCount = static_cast<int>(v); }
        else if (arg == "--lakes") { if (!number(params.lakes)) return 2; }
        else if (arg == "--lake-size") { if (!number(params.lakeSize)) return 2; }
        else if (arg == "--great-halls") { float v = 0; if (!number(v)) return 2; params.greatHalls = static_cast<int>(v); }
        else if (arg == "--rugged") { if (!number(params.rugged)) return 2; }
        else if (arg == "--great-radius") { if (!number(params.greatRadius)) return 2; }
        else if (arg == "--flooded") { if (!number(params.flooded)) return 2; }
        else if (arg == "--bridges") { if (!number(params.bridges)) return 2; }
        else if (arg == "--width") { if (!number(width) || width < 64 || width > 4096) return 2; }
        else if (arg == "--height") { if (!number(height) || height < 64 || height > 4096) return 2; }
        else {
            std::fprintf(stderr, "Usage: cave_level_screenshot [--mode level|chamber|mine] [--era medieval|antique|modern] [--seed N] "
                                 "[--chambers N] [--chamber N] [--voxel S] [--closed] [--river] [--crystals F] [--mushrooms F] [--atmosphere F] [--shafts F] [--dust F] [--caustics F] [--detail F] [--mines F] [--timber M] [--no-rails] [--carts F] [--storage F] [--collapse F] [--streams N] [--lakes F] [--lake-size F] [--flooded F] [--bridges F] [--fauna F] [--width W] [--height H] [--out file.png]\n");
            return 2;
        }
    }
    if (mode != "level" && mode != "chamber" && mode != "mine") return 2;
    pg::CaveLevel cave;
    std::string error;
    const auto t0 = std::chrono::steady_clock::now();
    if (!pg::generateCaveLevel(params, cave, &error)) {
        std::fprintf(stderr, "generateCaveLevel: %s\n", error.c_str());
        return 1;
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    fuhgl::Window window;
    if (!window.create("Cave level preview", width, height)) return 77;
    fuhgl::render::ForwardRenderer renderer;
    if (!renderer.create(width, height)) return 1;
    renderer.setClearColor({.04f, .05f, .06f});
    renderer.setAmbient({.24f, .25f, .27f});
    renderer.addLight(fuhgl::render::Light::directional({-.45f, -1.f, -.6f}, {.85f, .88f, .95f}, 1.1f));
    renderer.addLight(fuhgl::render::Light::directional({.6f, -.5f, .5f}, {.4f, .48f, .6f}, .35f));

    fuhgl::IsometricCamera camera;
    camera.yaw = .62f; camera.pitch = mode == "level" ? .92f : 1.f;
    camera.distance = 200; camera.nearPlane = .1f; camera.farPlane = 500;
    Scene scene;
    scene.right = camera.right(); scene.up = camera.up();
    if (mode == "chamber") {
        if (chamber < 0) {
            float best = -1;
            for (const auto& c : cave.chambers) if (c.radius > best) { best = c.radius; chamber = static_cast<int>(c.id); }
        }
        if (chamber < 0 || chamber >= static_cast<int>(cave.chambers.size())) return 2;
        const auto& c = cave.chambers[static_cast<std::size_t>(chamber)];
        scene.clip = true;
        scene.clipLo = c.center - Vec3{c.radius * 1.35f, 0, c.radius * 1.35f};
        scene.clipHi = c.center + Vec3{c.radius * 1.35f, 0, c.radius * 1.35f};
        std::printf("Chamber %d: %s, radius %.1f, floor %.2f\n", chamber, pg::caveChamberTypeName(c.type), c.radius, c.floorHeight);
    }
    if (mode == "mine") {   // close-up of the middle of a mine gallery (--chamber N picks the N-th gallery)
        if (cave.rails.empty() && cave.frames.empty()) { std::fprintf(stderr, "no mine gallery (use --mines 1)\n"); return 2; }
        const std::size_t n = cave.rails.empty() ? 0 : static_cast<std::size_t>(std::max(0, chamber)) % cave.rails.size();
        const Vec3 m = cave.rails.empty() ? cave.frames.front().position : cave.rails[n].path[cave.rails[n].path.size() / 2];
        scene.clip = true;
        scene.clipLo = m - Vec3{7.f, 0, 7.f};
        scene.clipHi = m + Vec3{7.f, 0, 7.f};
    }
    const Mat4 id = translate(Vec3{});
    const MeshData* parts[] = {&cave.rock, &cave.floor, &cave.stones, &cave.formations, &cave.water, &cave.flow, &cave.crystals, &cave.fungi, &cave.timber, &cave.iron};
    for (int i = 0; i < 10; ++i) {
        const auto& m = cave.materials[static_cast<std::size_t>(i)];
        scene.mesh(*parts[i], id, scene.material(m.metallic, m.roughness, m.emissive), i < 2);
    }
    for (const auto& pl : cave.props) {
        pg::PropAsset prop;
        if (!pg::generatePlacedProp(pl, prop, 1, &error)) return 1;
        const Mat4 model = translate(pl.position) * rotate(pl.yaw, Vec3{0, 1, 0});
        for (const auto& part : prop.parts) {
            const auto& slots = part.lods.front().slots;
            for (std::size_t s = 0; s < slots.size(); ++s) {
                const auto& m = prop.materials[s];
                scene.mesh(slots[s], model * translate(part.pivot), scene.material(m.metallic, m.roughness, m.emissive * .45f), false);
            }
        }
    }
    std::size_t creatures = 0;
    if (fauna > 0) {
        pg::CaveFaunaParams fp;
        fp.seed = params.seed;
        fp.density = fauna;
        fp.scale = 2.5f;
        std::vector<pg::CaveCreaturePlacement> placements;
        if (!pg::populateCave(cave, fp, placements, &error)) { std::fprintf(stderr, "populateCave: %s\n", error.c_str()); return 1; }
        for (const auto& pl : placements) {
            pg::CaveCreature creature;
            if (!pg::generatePlacedCreature(pl, 72, creature, &error)) return 1;
            const Mat4 model = translate(pl.position) * rotate(pl.yaw, Vec3{0, 1, 0});
            scene.mesh(creature.mesh, model, scene.material(0, creature.roughness), false);
            ++creatures;
        }
        std::printf("fauna: %zu creatures\n", creatures);
    }
    const Vec3 focus = mode != "level" ? (scene.clipLo + scene.clipHi) * .5f : Vec3{};
    std::vector<pg::DungeonLevelLight> sorted = cave.lights;
    std::stable_sort(sorted.begin(), sorted.end(), [&](const auto& a, const auto& b) {
        return length(a.position - focus) < length(b.position - focus);
    });
    std::size_t lit = 0;
    for (const auto& l : sorted) {
        if (lit >= 60) break;
        renderer.addLight(fuhgl::render::Light::point(l.position, l.color, l.intensity * 1.1f, l.radius * 1.6f));
        ++lit;
    }
    const Vec3 center = (scene.lo + scene.hi) * .5f;
    camera.target = center + scene.right * ((scene.r0 + scene.r1) * .5f - dot(center, scene.right)) +
                    scene.up * ((scene.u0 + scene.u1) * .5f - dot(center, scene.up));
    camera.baseScale = 1.04f * std::max((scene.u1 - scene.u0) * .5f, (scene.r1 - scene.r0) * .5f * static_cast<float>(height) / width);

    renderer.render(camera, scene.draws, width, height);
    auto* framebuffer = renderer.target();
    if (!framebuffer) return 1;
    framebuffer->bind();
    std::vector<float> depth(static_cast<std::size_t>(width) * height, 1.f);
    fuhgl::gl::readPixels(0, 0, width, height, fuhgl::gl::GL_DEPTH_COMPONENT, fuhgl::gl::GL_FLOAT, depth.data());
    const auto visible = std::count_if(depth.begin(), depth.end(), [](float v) { return v >= 0.f && v < .999f; });
    std::size_t tris = 0;
    for (const MeshData* m : parts) tris += m->indices.size() / 3;
    std::printf("cave %s (%s): %zu chambers, %zu tunnels, %zu puddles, %zu props, %zu lights, %zu triangles, %.0f ms, %zu visible depth pixels\n",
                mode.c_str(), pg::eraName(params.era), cave.chambers.size(), cave.tunnels.size(), cave.puddles.size(),
                cave.props.size(), cave.lights.size(), tris, ms, static_cast<std::size_t>(visible));
    if (visible < width * height / 100) return 1;
    if (!output.empty()) {
        std::vector<unsigned char> rgba(static_cast<std::size_t>(width) * height * 4);
        fuhgl::gl::readPixels(0, 0, width, height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, rgba.data());
        if (!fuhglgraphics::screenshot::writePng(output.c_str(), rgba.data(), width, height)) return 1;
    }
    return 0;
}
