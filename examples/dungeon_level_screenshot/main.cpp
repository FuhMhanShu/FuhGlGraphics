// PA-1b preview: a furnished, period-styled dungeon level (generateDungeonLevel)
// rendered with the GL 3.1 forward renderer. Run without --out for CI (depth
// readback only); --out writes a PNG.
//
//   --mode level   whole level, isometric (default)
//   --mode room    one room up close (--room N, default: the largest hall)
//   --era medieval|antique|modern, --seed N, --rooms N, --ceilings, --plain
//   --chapels F, --prisons F, --kitchens F  share (0..1) of rooms with that role, --max-per-type N
//   --role chapel|prison|kitchen|...        room mode: show the first room with that role
#include <fuhglgraphics/procedural/dungeon_level.hpp>
#include <fuhgl/fuhgl.hpp>
#include <fuhgl/render.hpp>
#include "../screenshot/png_writer.hpp"

#include <algorithm>
#include <charconv>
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
    bool clip = false;                 ///< only grow the fit inside [clipLo, clipHi]
    Vec3 clipLo{}, clipHi{};

    void grow(Vec3 v) {
        if (clip && (v.x < clipLo.x || v.x > clipHi.x || v.z < clipLo.z || v.z > clipHi.z)) return;
        lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)};
        hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)};
        r0 = std::min(r0, dot(v, right)); r1 = std::max(r1, dot(v, right));
        u0 = std::min(u0, dot(v, up)); u1 = std::max(u1, dot(v, up));
    }
    const fuhgl::render::Material* material(float metallic, float roughness, Vec3 emissive) {
        auto m = fuhgl::render::materials::matte({1, 1, 1});
        m.metallic = metallic; m.roughness = roughness; m.emissive = emissive;
        materials.push_back(std::move(m));
        return &materials.back();
    }
    void mesh(const MeshData& data, const Mat4& model, const fuhgl::render::Material* mat = nullptr, bool fit = true) {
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
    std::string mode = "level", output, role;
    pg::DungeonLevelParams params;
    int room = -1, width = 1600, height = 1000;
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
        else if (arg == "--rooms") { if (!number(params.roomCount)) return 2; }
        else if (arg == "--room") { if (!number(room)) return 2; }
        else if (arg == "--chapels") { if (!number(params.roomMix.chapel)) return 2; }
        else if (arg == "--prisons") { if (!number(params.roomMix.prison)) return 2; }
        else if (arg == "--kitchens") { if (!number(params.roomMix.kitchen)) return 2; }
        else if (arg == "--armories") { if (!number(params.roomMix.armory)) return 2; }
        else if (arg == "--libraries") { if (!number(params.roomMix.library)) return 2; }
        else if (arg == "--crypts") { if (!number(params.roomMix.crypt)) return 2; }
        else if (arg == "--grand") { if (!number(params.grandRooms)) return 2; }
        else if (arg == "--decay") { if (!number(params.decay)) return 2; }
        else if (arg == "--crooked") { if (!number(params.crooked)) return 2; }
        else if (arg == "--cell") { if (!number(params.cellSize)) return 2; }
        else if (arg == "--max-per-type") { if (!number(params.maxPerType)) return 2; }
        else if (arg == "--role" && i + 1 < argc) role = argv[++i];
        else if (arg == "--ceilings") params.ceilings = true;
        else if (arg == "--plain") { params.ornate = false; }
        else if (arg == "--empty") { params.furnish = false; }
        else if (arg == "--width") { if (!number(width) || width < 64 || width > 4096) return 2; }
        else if (arg == "--height") { if (!number(height) || height < 64 || height > 4096) return 2; }
        else {
            std::fprintf(stderr, "Usage: dungeon_level_screenshot [--mode level|room] [--era medieval|antique|modern] [--seed N] "
                                 "[--rooms N] [--room N] [--chapels F] [--prisons F] [--kitchens F] [--armories F] [--libraries F] [--crypts F] "
                                 "[--grand N] [--decay F] [--crooked F] [--cell M] [--max-per-type N] [--role NAME] "
                                 "[--ceilings] [--plain] [--empty] [--width W] [--height H] [--out file.png]\n");
            return 2;
        }
    }
    if (mode != "level" && mode != "room") return 2;
    pg::DungeonLevel level;
    std::string error;
    if (!pg::generateDungeonLevel(params, level, &error)) {
        std::fprintf(stderr, "generateDungeonLevel: %s\n", error.c_str());
        return 1;
    }
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    fuhgl::Window window;
    if (!window.create("Dungeon level preview", width, height)) return 77;
    fuhgl::render::ForwardRenderer renderer;
    if (!renderer.create(width, height)) return 1;
    renderer.setClearColor({.06f, .07f, .09f});
    renderer.setAmbient({.34f, .33f, .32f});
    renderer.addLight(fuhgl::render::Light::directional({-.45f, -1.f, -.6f}, {1.f, .93f, .80f}, 1.45f));
    renderer.addLight(fuhgl::render::Light::directional({.6f, -.4f, .5f}, {.55f, .62f, .75f}, .4f));

    fuhgl::IsometricCamera camera;
    camera.yaw = .62f; camera.pitch = mode == "room" ? 1.08f : .9f;
    camera.distance = 160; camera.nearPlane = .1f; camera.farPlane = 400;
    Scene scene;
    scene.right = camera.right(); scene.up = camera.up();

    // Room mode: pick the largest hall (or --room), fit its interior.
    if (mode == "room") {
        if (room < 0 && !role.empty())
            for (const auto& r : level.rooms)
                if (role == pg::dungeonRoomTypeName(r.type)) { room = static_cast<int>(r.id); break; }
        if (room < 0) {
            int best = -1;
            for (const auto& r : level.rooms) {
                const int score = r.cellsX * r.cellsZ * 4 + (r.type == pg::DungeonRoomType::Hall ? 2 : 0);
                if (score > best) { best = score; room = static_cast<int>(r.id); }
            }
        }
        if (room < 0 || room >= static_cast<int>(level.rooms.size())) return 2;
        const auto& r = level.rooms[static_cast<std::size_t>(room)];
        scene.clip = true;
        scene.clipLo = r.center - Vec3{r.halfInterior.x + .6f, 0, r.halfInterior.z + .6f};
        scene.clipHi = r.center + Vec3{r.halfInterior.x + .6f, 0, r.halfInterior.z + .6f};
        std::printf("Room %d: %s, %dx%d cells\n", room, pg::dungeonRoomTypeName(r.type), r.cellsX, r.cellsZ);
    }
    const Mat4 id = translate(Vec3{});
    scene.mesh(level.floors, id);
    scene.mesh(level.walls, id);
    scene.mesh(level.trim, id);
    scene.mesh(level.decor, id);
    // level.ceilings is not drawn: it would hide the interior from this view.
    std::size_t lit = 0;
    std::vector<fuhgl::render::Light> lights;
    for (const auto& pl : level.props) {
        pg::PropAsset prop;
        if (!pg::generatePlacedProp(pl, prop, 1, &error)) { std::fprintf(stderr, "%s: %s\n", pl.assetId.c_str(), error.c_str()); return 1; }
        const Mat4 model = translate(pl.position) * rotate(pl.yaw, Vec3{0, 1, 0});
        for (const auto& part : prop.parts) {
            const Mat4 local = model * translate(part.pivot);
            const auto& slots = part.lods.front().slots;
            for (std::size_t s = 0; s < slots.size(); ++s) {
                const auto& m = prop.materials[s];
                scene.mesh(slots[s], local, scene.material(m.metallic, m.roughness, m.emissive * .45f), false);
            }
        }
    }
    // Point lights from the level (renderer limit: 64 including the two suns).
    const Vec3 focus = mode == "room" ? (scene.clipLo + scene.clipHi) * .5f : Vec3{};
    std::vector<pg::DungeonLevelLight> sorted = level.lights;
    std::stable_sort(sorted.begin(), sorted.end(), [&](const auto& a, const auto& b) {
        return length(a.position - focus) < length(b.position - focus);
    });
    for (const auto& l : sorted) {
        if (lit >= 60) break;
        renderer.addLight(fuhgl::render::Light::point(l.position, l.color, l.intensity * .9f, l.radius * 1.3f));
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
    std::size_t tris = (level.floors.indices.size() + level.walls.indices.size() + level.trim.indices.size()) / 3;
    std::printf("%s level %s: %zu rooms, %zu portals, %zu props, %zu lights, %zu architecture triangles, %zu visible depth pixels\n",
                pg::eraName(params.era), mode.c_str(), level.rooms.size(), level.portals.size(), level.props.size(),
                level.lights.size(), tris, static_cast<std::size_t>(visible));
    if (visible < width * height / 100) return 1;
    if (!output.empty()) {
        std::vector<unsigned char> rgba(static_cast<std::size_t>(width) * height * 4);
        fuhgl::gl::readPixels(0, 0, width, height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, rgba.data());
        if (!fuhglgraphics::screenshot::writePng(output.c_str(), rgba.data(), width, height)) return 1;
    }
    return 0;
}
