// Shows a base human (character/human_base.hpp) through the forward path that also runs on OpenGL 3.1, and
// measures it. The model is not part of this repository; FuhGameEngine ships one (assets/human/base_human.glb).
//
//   fuhglgraphics_human_screenshot base_human.glb OUTPUT_PREFIX     pictures: people, faces, levels, pose
//   fuhglgraphics_human_screenshot base_human.glb --bench           frame times (milliseconds incl. glFinish)
#include "../screenshot/png_writer.hpp"

#include <fuhglgraphics/character/human_base.hpp>
#include <fuhglgraphics/character/human_look.hpp>
#include <fuhglgraphics/render/skinned_forward.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace fuhglgraphics;
using namespace fuhgl::math;

namespace {

struct Person {
    std::map<std::string, float> shapes;
    std::vector<std::string> pieces{"underwear.bottom", "underwear.top"};
    character::HumanLook look{};
    std::map<std::string, Vec3> colors{}; ///< linear, per piece
    Vec3 iris{0.16f, 0.07f, 0.03f};
};

struct Figure {
    anim::GpuSkinner skinner;
    character::HumanFigure shape;
    std::vector<render::SkinnedPart> parts;
    fuhgl::Texture skin{fuhgl::Texture::Target::Tex2D}, eyes{fuhgl::Texture::Target::Tex2D};
    Mat4 model{};
};

void upload(fuhgl::Texture& t, int width, int height, const unsigned char* rgba) {
    t.bind();
    t.setImage2D(0, fuhgl::gl::GL_RGBA8, width, height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, rgba);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR_MIPMAP_LINEAR);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_REPEAT);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_REPEAT);
    t.generateMipmap();
}

struct Stage {
    character::HumanBase base;
    render::SkinnedForwardPass pass;
    std::vector<fuhgl::Texture> textures;
    fuhgl::Framebuffer target, resolved;
    fuhgl::Renderbuffer color, depth, resolvedColor;
    int width = 0, height = 0;

    bool size(int w, int h, int samples) {
        width = w; height = h;
        using A = fuhgl::Framebuffer::Attachment;
        for (fuhgl::Framebuffer* f : {&target, &resolved}) if (!f->create()) return false;
        for (fuhgl::Renderbuffer* r : {&color, &depth, &resolvedColor}) if (!r->create()) return false;
        color.bind(); color.storageMultisample(samples, fuhgl::gl::GL_RGBA8, w, h);
        depth.bind(); depth.storageMultisample(samples, fuhgl::gl::GL_DEPTH_COMPONENT24, w, h);
        resolvedColor.bind(); resolvedColor.storage(fuhgl::gl::GL_RGBA8, w, h);
        target.bind(); target.attachRenderbuffer(A::Color0, color); target.attachRenderbuffer(A::Depth, depth);
        if (!target.isComplete()) return false;
        resolved.bind(); resolved.attachRenderbuffer(A::Color0, resolvedColor);
        return resolved.isComplete();
    }

    std::unique_ptr<Figure> figure(const Person& who, int level, Vec3 at, float yaw, const std::map<std::string, Quat>& pose = {}, int skinSize = 1024) {
        auto f = std::make_unique<Figure>();
        std::string err;
        std::vector<std::uint8_t> skin;
        if (!character::buildHumanFigure(base, who.shapes, who.pieces, level, f->shape, &err) || !f->skinner.create(f->shape.mesh, f->shape.skin) ||
            !character::paintHumanSkin(base, who.look, skinSize, skin, &err)) {
            std::fprintf(stderr, "%s\n", err.c_str());
            std::exit(1);
        }
        upload(f->skin, skinSize, skinSize, skin.data());
        int ew = 0, eh = 0;
        if (!character::paintHumanEyes(base, who.iris, skin, ew, eh, &err)) std::exit(1);
        upload(f->eyes, ew, eh, skin.data());
        std::vector<Quat> rotations(base.joints.size());
        for (const auto& [name, q] : pose) if (const int j = base.joint(name); j >= 0) rotations[static_cast<std::size_t>(j)] = q;
        std::vector<Mat4> palette;
        character::humanPalette(base, f->shape.joints, rotations, palette);
        f->skinner.uploadPalette(palette);
        float floor = 1e9f;
        for (std::size_t v = 0; v < f->shape.mesh.vertexCount(); ++v) floor = std::min(floor, f->shape.mesh.vertices[v * 11 + 1]);
        for (const character::HumanPart& p : f->shape.levels.front().parts) {
            const character::HumanMaterial& m = base.materials[static_cast<std::size_t>(p.material)];
            render::SkinnedPart part{p.first, p.count, m.color, m.roughness, 0.f, m.image >= 0 ? &textures[static_cast<std::size_t>(m.image)] : nullptr};
            part.alphaCutoff = m.alphaCutoff;
            part.twoSided = m.alphaCutoff > 0.f;
            if (m.name == "skin") { part.color = {1, 1, 1}; part.texture = &f->skin; part.softness = 0.3f; part.bump = 0.0009f; }
            else if (m.name == "eyes") part.texture = &f->eyes;
            else if (m.name == "cloth") { part.bump = 0.008f; part.twoSided = true; }
            else if (m.name == "leather") part.bump = 0.002f;
            else if (m.name == "hair" || m.name == "haircap") part.color = who.look.hairColor * 1.7f;
            if (m.name == "leather" && p.piece == "top.tunic") part.color = {0.07f, 0.035f, 0.018f};
            else if (const auto c = who.colors.find(p.piece); c != who.colors.end()) part.color = c->second;
            else if (p.piece.rfind("underwear", 0) == 0) part.color = {0.09f, 0.1f, 0.13f};
            f->parts.push_back(part);
        }
        f->model = translate({at.x, at.y - floor, at.z}) * rotateY(yaw);
        return f;
    }

    std::size_t draw(const std::vector<std::unique_ptr<Figure>>& figures, Vec3 eye, Vec3 look, float fov) {
        fuhgl::FirstPersonCamera camera;
        camera.position = eye;
        camera.fovY = radians(fov);
        const Vec3 d = normalize(look - eye);
        camera.yaw = std::atan2(d.x, -d.z);
        camera.pitch = std::asin(d.y);
        target.bind();
        fuhgl::gl::viewport(0, 0, width, height);
        fuhgl::gl::clearColor(0.19f, 0.21f, 0.24f, 1.f);
        fuhgl::gl::clear(fuhgl::gl::ClearBit::Color | fuhgl::gl::ClearBit::Depth);
        std::vector<render::SkinnedFigure> list;
        for (const auto& f : figures) list.push_back({&f->skinner, f->model, f->parts.data(), f->parts.size()});
        return pass.draw(camera, static_cast<float>(width) / static_cast<float>(height), {}, list.data(), list.size());
    }

    bool save(const std::string& path) {
        target.bind(fuhgl::Framebuffer::Target::Read);
        resolved.bind(fuhgl::Framebuffer::Target::Draw);
        fuhgl::gl::functions().glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, fuhgl::gl::GL_COLOR_BUFFER_BIT, fuhgl::gl::GL_NEAREST);
        resolved.bind();
        std::vector<unsigned char> px(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
        fuhgl::gl::readPixels(0, 0, width, height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, px.data());
        return screenshot::writePng(path.c_str(), px.data(), width, height);
    }
};

std::map<std::string, Quat> walking() {
    const auto x = [](float a) { return fromAxisAngle(a, {1, 0, 0}); };
    const auto z = [](float a) { return fromAxisAngle(a, {0, 0, 1}); };
    return {{"upperleg01.L", x(-0.55f)}, {"lowerleg01.L", x(0.25f)}, {"upperleg01.R", x(0.35f)}, {"lowerleg01.R", x(0.65f)},
            {"foot.R", x(0.35f)}, {"upperarm01.L", x(0.45f) * z(-0.55f)}, {"upperarm01.R", x(-0.5f) * z(0.55f)},
            {"lowerarm01.L", x(-0.35f)}, {"lowerarm01.R", x(-0.9f)}, {"spine03", fromAxisAngle(0.12f, {0, 1, 0})}, {"head", fromAxisAngle(-0.1f, {0, 1, 0})}};
}

int pictures(Stage& s, const std::string& out) {
    using List = std::vector<std::unique_ptr<Figure>>;
    const auto x = [](float a) { return fromAxisAngle(a, {1, 0, 0}); };
    const auto z = [](float a) { return fromAxisAngle(a, {0, 0, 1}); };
    const std::map<std::string, Quat> stand{{"upperarm01.L", z(-0.62f)}, {"upperarm01.R", z(0.62f)}, {"lowerarm01.L", x(-0.18f)}, {"lowerarm01.R", x(-0.18f)},
                                            {"upperleg01.L", z(-0.06f)}, {"upperleg01.R", z(0.06f)}};
    std::vector<Person> people(6);
    people[0].shapes = {{"Female", 1.f}, {"FaceEuropean", 0.8f}, {"EyeSize+", 0.3f}, {"JawWidth-", 0.5f}};
    people[0].pieces = {"underwear.bottom", "underwear.top", "hair.long", "top.shirt", "bottom.trousers", "shoes.boots"};
    people[0].look.skinTone = 0.12f; people[0].look.freckles = 0.5f; people[0].look.hairColor = {0.20f, 0.075f, 0.025f};
    people[0].colors = {{"top.shirt", {0.30f, 0.36f, 0.24f}}, {"bottom.trousers", {0.09f, 0.075f, 0.06f}}, {"shoes.boots", {0.09f, 0.045f, 0.02f}}};
    people[0].iris = {0.12f, 0.22f, 0.11f};
    people[1].iris = {0.16f, 0.24f, 0.34f};
    people[1].shapes = {{"Male", 1.f}, {"FaceEuropean", 0.7f}, {"MuscleHigh", 0.4f}, {"HeightHigh", 0.2f}, {"JawWidth+", 0.4f}};
    people[1].pieces = {"underwear.bottom", "hair.short", "top.tunic", "bottom.trousers", "shoes.shoes"};
    people[1].look.skinTone = 0.25f; people[1].look.beard = 0.75f; people[1].look.hairColor = {0.055f, 0.033f, 0.02f};
    people[1].colors = {{"top.tunic", {0.34f, 0.13f, 0.07f}}, {"bottom.trousers", {0.13f, 0.12f, 0.11f}}, {"shoes.shoes", {0.05f, 0.03f, 0.02f}}};
    people[2].shapes = {{"Female", 1.f}, {"FaceAfrican", 1.f}, {"WeightHigh", 0.25f}};
    people[2].pieces = {"underwear.bottom", "underwear.top", "hair.short", "top.tshirt", "bottom.skirt", "shoes.shoes"};
    people[2].look.skinTone = 0.8f; people[2].look.hairColor = {0.012f, 0.009f, 0.008f};
    people[2].colors = {{"top.tshirt", {0.75f, 0.68f, 0.52f}}, {"bottom.skirt", {0.10f, 0.20f, 0.33f}}, {"shoes.shoes", {0.25f, 0.2f, 0.15f}}};
    people[3].shapes = {{"Male", 1.f}, {"FaceAsian", 1.f}};
    people[3].pieces = {"underwear.bottom", "hair.short", "top.tshirt", "bottom.shorts", "shoes.shoes"};
    people[3].look.skinTone = 0.3f; people[3].look.undertone = 0.6f; people[3].look.hairColor = {0.010f, 0.009f, 0.010f};
    people[3].colors = {{"top.tshirt", {0.05f, 0.16f, 0.20f}}, {"bottom.shorts", {0.30f, 0.27f, 0.20f}}, {"shoes.shoes", {0.5f, 0.5f, 0.5f}}};
    people[4].shapes = {{"Male", 1.f}, {"Old", 1.f}, {"FaceEuropean", 0.6f}, {"WeightHigh", 0.4f}};
    people[4].pieces = {"underwear.bottom", "top.shirt", "bottom.trousers", "shoes.shoes"};
    people[4].look.scalp = 0.12f; people[4].look.skinTone = 0.15f; people[4].look.wrinkles = 1.f; people[4].look.beard = 0.35f; people[4].look.hairColor = {0.45f, 0.44f, 0.43f};
    people[4].colors = {{"top.shirt", {0.62f, 0.62f, 0.60f}}, {"bottom.trousers", {0.05f, 0.06f, 0.09f}}, {"shoes.shoes", {0.03f, 0.02f, 0.02f}}};
    people[5].shapes = {{"Female", 1.f}, {"FaceAsian", 0.6f}, {"HeightHigh", 0.2f}};
    people[5].pieces = {"underwear.bottom", "underwear.top", "hair.medium"};
    people[5].look.skinTone = 0.4f; people[5].look.hairColor = {0.03f, 0.018f, 0.012f};

    for (const bool back : {false, true}) {
        List l; int i = 0;
        for (const Person& p : people) l.push_back(s.figure(p, 0, {0.66f * (-2.5f + static_cast<float>(i++)), 0, 0}, back ? kPi + 0.3f : 0.15f, stand));
        s.draw(l, {0, 1.1f, 6.2f}, {0, 0.92f, 0}, 21.f);
        if (!s.save(out + (back ? "people_back.png" : "people.png"))) return 1;
    }
    { List l; int i = 0;
      for (const Person& p : people) {
          if (i == 5) break;
          auto f = s.figure(p, 0, {}, 0.3f, stand, 2048);
          const Vec3 head = f->shape.joints[static_cast<std::size_t>(s.base.joint("head"))];
          f->model = translate({0.30f * (-2.f + static_cast<float>(i++)), 1.5f - head.y, -head.z}) * rotateY(0.3f);
          l.push_back(std::move(f)); }
      s.draw(l, {0, 1.58f, 2.6f}, {0, 1.52f, 0}, 17.5f); if (!s.save(out + "faces.png")) return 1; }
    { List l;
      for (int level = 0; level < static_cast<int>(s.base.levels.size()); ++level) l.push_back(s.figure(people[1], level, {0.9f * (-2.f + static_cast<float>(level)), 0, 0}, 0.3f, stand));
      s.draw(l, {0, 1.0f, 6.4f}, {0, 0.9f, 0}, 22.f); if (!s.save(out + "levels.png")) return 1; }
    { List l;
      for (int i = 0; i < 3; ++i) l.push_back(s.figure(people[static_cast<std::size_t>(i)], 1, {-1.1f + 1.1f * static_cast<float>(i), 0, 0}, 0.9f, walking()));
      s.draw(l, {0, 1.0f, 4.6f}, {0, 0.95f, 0}, 27.f); if (!s.save(out + "pose.png")) return 1; }
    return 0;
}

int bench(Stage& s) {
    std::printf("renderer: %s\nlevel,triangles per figure,figures,pose+upload ms,frame ms (median of 60)\n", fuhgl::gl::queryDeviceInfo().renderer.c_str());
    for (int level = 0; level < static_cast<int>(s.base.levels.size()); ++level)
        for (const int count : {1, 10, 30}) {
            std::vector<std::unique_ptr<Figure>> l;
            for (int i = 0; i < count; ++i) l.push_back(s.figure({{{"Male", 1.f}}, {"underwear.bottom", "hair.short", "top.shirt", "bottom.trousers", "shoes.boots"}}, level, {static_cast<float>(i % 10) - 4.5f, 0, -static_cast<float>(i / 10)}, 0.3f));
            std::vector<Quat> pose(s.base.joints.size());
            std::vector<Mat4> palette;
            std::vector<double> cpu, frame;
            for (int k = 0; k < 64; ++k) {
                const auto t0 = std::chrono::steady_clock::now();
                for (auto& f : l) {
                    for (Quat& q : pose) q = fromAxisAngle(0.02f * std::sin(0.1f * static_cast<float>(k)), {1, 0, 0});
                    character::humanPalette(s.base, f->shape.joints, pose, palette);
                    f->skinner.uploadPalette(palette);
                }
                const auto t1 = std::chrono::steady_clock::now();
                s.draw(l, {0, 1.2f, 9.f}, {0, 0.9f, 0}, 40.f);
                fuhgl::gl::finish();
                const auto t2 = std::chrono::steady_clock::now();
                if (k < 4) continue; // first pictures compile and upload
                cpu.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
                frame.push_back(std::chrono::duration<double, std::milli>(t2 - t0).count());
            }
            std::sort(cpu.begin(), cpu.end()); std::sort(frame.begin(), frame.end());
            std::printf("%s,%d,%d,%.3f,%.3f\n", s.base.levels[static_cast<std::size_t>(level)].name.c_str(), l.front()->shape.levels.front().triangles, count, cpu[cpu.size() / 2], frame[frame.size() / 2]);
            std::fflush(stdout);
        }
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 3) { std::fprintf(stderr, "usage: %s base_human.glb OUTPUT_PREFIX|--bench\n", argv[0]); return 2; }
#ifndef _WIN32
    setenv("FUHGL_BACKEND", "surfaceless", 0);
#endif
    const bool measure = std::strcmp(argv[2], "--bench") == 0;
    Stage s;
    std::string err;
    if (!character::loadHumanBase(argv[1], s.base, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    fuhgl::Window window;
    if (!window.create("human", 64, 64) || !s.pass.create() || !s.size(measure ? 1280 : 1600, measure ? 720 : 900, measure ? 1 : 4)) {
        std::fprintf(stderr, "no usable OpenGL context\n");
        return 77;
    }
    for (const io::GltfImage& image : s.base.images) {
        fuhgl::Texture t{fuhgl::Texture::Target::Tex2D};
        upload(t, image.width, image.height, image.rgba.data());
        s.textures.push_back(std::move(t));
    }
    return measure ? bench(s) : pictures(s, argv[2]);
}
