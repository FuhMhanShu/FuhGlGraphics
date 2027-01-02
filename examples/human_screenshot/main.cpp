// Shows a base human (character/human_base.hpp) through the forward path that also runs on OpenGL 3.1, and
// measures it. The model is not part of this repository; FuhGameEngine ships one (assets/human/base_human.glb).
//
//   fuhglgraphics_human_screenshot base_human.glb OUTPUT_PREFIX     pictures: views, shapes, levels, pose, face
//   fuhglgraphics_human_screenshot base_human.glb --bench           frame times (milliseconds incl. glFinish)
#include "../screenshot/png_writer.hpp"

#include <fuhglgraphics/character/human_base.hpp>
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

struct Figure {
    anim::GpuSkinner skinner;
    character::HumanShape shape;
    std::vector<render::SkinnedPart> parts;
    Mat4 model{};
};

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

    std::unique_ptr<Figure> figure(const std::map<std::string, float>& weights, int level, Vec3 at, float yaw,
                                   const std::map<std::string, Quat>& pose = {}, Vec3 skin = {0.60f, 0.36f, 0.26f}) {
        auto f = std::make_unique<Figure>();
        std::string err;
        if (!character::shapeHuman(base, weights, f->shape, &err) || !f->skinner.create(f->shape.mesh, base.skin)) {
            std::fprintf(stderr, "%s\n", err.c_str());
            std::exit(1);
        }
        std::vector<Quat> rotations(base.joints.size());
        for (const auto& [name, q] : pose) if (const int j = base.joint(name); j >= 0) rotations[static_cast<std::size_t>(j)] = q;
        std::vector<Mat4> palette;
        character::humanPalette(base, f->shape.joints, rotations, palette);
        f->skinner.uploadPalette(palette);
        for (const character::HumanPart& p : base.levels[static_cast<std::size_t>(level)].parts) {
            const character::HumanMaterial& m = base.materials[static_cast<std::size_t>(p.material)];
            const bool isSkin = m.name == "skin";
            f->parts.push_back({p.first, p.count, isSkin ? skin : m.color, m.roughness, isSkin ? 0.3f : 0.f, m.image >= 0 ? &textures[static_cast<std::size_t>(m.image)] : nullptr});
        }
        float floor = 1e9f;
        for (std::size_t v = 0; v < f->shape.mesh.vertexCount(); ++v) floor = std::min(floor, f->shape.mesh.vertices[v * 11 + 1]);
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
    const std::map<std::string, float> man{{"Male", 1.f}}, woman{{"Female", 1.f}};
    { List l; int i = 0;
      for (const auto* who : {&woman, &man}) for (const float yaw : {0.f, kPi / 2.f, kPi}) l.push_back(s.figure(*who, 0, {1.05f * (-2.5f + static_cast<float>(i++)), 0, 0}, yaw));
      s.draw(l, {0, 1.0f, 7.2f}, {0, 0.9f, 0}, 27.f); if (!s.save(out + "views.png")) return 1; }
    { List l; int i = 0;
      const std::vector<std::pair<std::map<std::string, float>, Vec3>> people{
          {{{"Female", 1.f}, {"HeightLow", 0.4f}}, {0.62f, 0.40f, 0.30f}}, {{{"Male", 1.f}, {"MuscleHigh", 1.f}, {"HeightHigh", 0.25f}}, {0.13f, 0.062f, 0.036f}},
          {{{"Female", 1.f}, {"WeightHigh", 1.f}}, {0.36f, 0.19f, 0.11f}}, {{{"Male", 1.f}, {"WeightHigh", 1.f}}, {0.60f, 0.36f, 0.26f}},
          {{{"Male", 1.f}, {"Old", 1.f}, {"MuscleLow", 0.6f}}, {0.58f, 0.37f, 0.29f}}, {{{"Female", 1.f}, {"WeightLow", 0.8f}, {"HeightHigh", 0.3f}}, {0.45f, 0.25f, 0.15f}}};
      for (const auto& [w, skin] : people) l.push_back(s.figure(w, 0, {-2.5f + static_cast<float>(i++), 0, 0}, 0.25f, {}, skin));
      s.draw(l, {0, 1.0f, 7.2f}, {0, 0.95f, 0}, 27.f); if (!s.save(out + "shapes.png")) return 1; }
    { List l;
      for (int level = 0; level < static_cast<int>(s.base.levels.size()); ++level) l.push_back(s.figure(man, level, {-2.f + static_cast<float>(level), 0, 0}, 0.3f));
      s.draw(l, {0, 1.0f, 6.4f}, {0, 0.9f, 0}, 30.f); if (!s.save(out + "levels.png")) return 1; }
    { List l;
      l.push_back(s.figure(woman, 0, {-1.0f, 0, 0}, 0.9f, walking())); l.push_back(s.figure(man, 1, {0.1f, 0, 0}, 0.9f, walking())); l.push_back(s.figure(man, 2, {1.2f, 0, 0}, 0.9f, walking()));
      s.draw(l, {0, 1.0f, 4.6f}, {0, 0.95f, 0}, 27.f); if (!s.save(out + "pose.png")) return 1; }
    { List l; int i = 0;
      for (std::map<std::string, float> w : {std::map<std::string, float>{{"Female", 1.f}}, {{"Female", 1.f}, {"Smile", 0.5f}}, {{"Male", 1.f}}}) {
          auto f = s.figure(w, 0, {}, 0.35f);
          const Vec3 head = f->shape.joints[static_cast<std::size_t>(s.base.joint("head"))];
          f->model = translate({-0.38f + 0.38f * static_cast<float>(i++), 1.5f - head.y, -head.z}) * rotateY(0.35f);
          l.push_back(std::move(f)); }
      s.draw(l, {0, 1.58f, 2.6f}, {0, 1.535f, 0}, 14.f); if (!s.save(out + "faces.png")) return 1; }
    return 0;
}

int bench(Stage& s) {
    std::printf("renderer: %s\nlevel,triangles per figure,figures,pose+upload ms,frame ms (median of 60)\n", fuhgl::gl::queryDeviceInfo().renderer.c_str());
    for (int level = 0; level < static_cast<int>(s.base.levels.size()); ++level)
        for (const int count : {1, 10, 30}) {
            std::vector<std::unique_ptr<Figure>> l;
            for (int i = 0; i < count; ++i) l.push_back(s.figure({{"Male", 1.f}}, level, {static_cast<float>(i % 10) - 4.5f, 0, -static_cast<float>(i / 10)}, 0.3f));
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
            std::printf("%s,%d,%d,%.3f,%.3f\n", s.base.levels[static_cast<std::size_t>(level)].name.c_str(), s.base.levels[static_cast<std::size_t>(level)].triangles, count, cpu[cpu.size() / 2], frame[frame.size() / 2]);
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
        t.bind();
        t.setImage2D(0, fuhgl::gl::GL_RGBA8, image.width, image.height, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, image.rgba.data());
        t.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR_MIPMAP_LINEAR);
        t.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
        t.generateMipmap();
        s.textures.push_back(std::move(t));
    }
    return measure ? bench(s) : pictures(s, argv[2]);
}
