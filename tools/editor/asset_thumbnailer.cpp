#include "asset_thumbnailer.hpp"

#include "generated_asset_file.hpp"

#include <fuhglgraphics/editor/document.hpp>
#include <fuhglgraphics/io/image.hpp>
#include <fuhglgraphics/render/deferred_renderer.hpp>
#include <fuhglgraphics/scene/node.hpp>

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/framebuffer.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iterator>

namespace fuhglgraphics::editor {

namespace {

std::string lowerExt(const std::string& path) {
    const std::size_t dot = path.find_last_of('.');
    if (dot == std::string::npos) return {};
    std::string e = path.substr(dot);
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

/// Box-filter downscale (or nearest upscale) into kSize x kSize, letterboxed on a dark checker-free
/// background; rows are written top-down.
void fit(const io::ImageData& src, std::vector<unsigned char>& out, int size) {
    out.assign(static_cast<std::size_t>(size) * size * 4, 0);
    for (std::size_t i = 0; i < out.size(); i += 4) {
        out[i] = 40; out[i + 1] = 42; out[i + 2] = 48; out[i + 3] = 255;
    }
    const float scale = std::min(static_cast<float>(size) / src.width, static_cast<float>(size) / src.height);
    const int w = std::max(1, static_cast<int>(src.width * scale));
    const int h = std::max(1, static_cast<int>(src.height * scale));
    const int ox = (size - w) / 2, oy = (size - h) / 2;
    for (int y = 0; y < h; ++y) {
        const int sy0 = y * src.height / h, sy1 = std::max(sy0 + 1, (y + 1) * src.height / h);
        for (int x = 0; x < w; ++x) {
            const int sx0 = x * src.width / w, sx1 = std::max(sx0 + 1, (x + 1) * src.width / w);
            int acc[4] = {0, 0, 0, 0}, n = 0;
            for (int sy = sy0; sy < sy1; ++sy)
                for (int sx = sx0; sx < sx1; ++sx) {
                    const unsigned char* p = &src.rgba[(static_cast<std::size_t>(sy) * src.width + sx) * 4];
                    for (int c = 0; c < 4; ++c) acc[c] += p[c];
                    ++n;
                }
            unsigned char* d = &out[(static_cast<std::size_t>(oy + y) * size + ox + x) * 4];
            const int a = acc[3] / n;
            for (int c = 0; c < 3; ++c) d[c] = static_cast<unsigned char>((acc[c] / n * a + out[(static_cast<std::size_t>(oy + y) * size + ox + x) * 4 + c] * (255 - a)) / 255);
            d[3] = 255;
        }
    }
}

} // namespace

AssetThumbnailer::AssetThumbnailer() = default;
AssetThumbnailer::~AssetThumbnailer() = default;

bool AssetThumbnailer::supported(const std::string& path) {
    const std::string e = lowerExt(path);
    return e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".glb" || e == ".gltf" || e == ".fasset" || e == ".fgasset";
}

bool AssetThumbnailer::makeImage(const std::string& path, std::vector<unsigned char>& rgba) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    io::ImageData img;
    if (!io::decodeImage(bytes, img) || !img.valid()) return false;
    fit(img, rgba, kSize);
    return true;
}

bool AssetThumbnailer::makeModel(const std::string& path, std::vector<unsigned char>& rgba) {
    if (rendererFailed_) return false;
    if (!renderer_) {
        renderer_ = std::make_unique<render::DeferredRenderer>();
        if (!renderer_->create(kSize, kSize, 0)) {
            renderer_.reset();
            rendererFailed_ = true;
            return false;
        }
        renderer_->skyTop = {0.10f, 0.22f, 0.50f};
        renderer_->skyBottom = {0.78f, 0.80f, 0.84f};
        renderer_->setEffectEnabled(render::Effect::Taa, false);
        doc_ = std::make_unique<EditorDocument>();
    }
    doc_->newDocument(false);
    const std::string e = lowerExt(path);
    std::string err;
    bool ok = false;
    if (e == ".fasset") ok = doc_->open(path, &err);
    else if (e == ".fgasset") ok = addGeneratedAssetFile(*doc_, path, nullptr, &err);
    else ok = doc_->loadGltf(path, nullptr, &err);
    if (!ok) return false;

    scene::Scene& sc = doc_->scene();
    sc.updateWorldTransforms();
    fuhgl::FirstPersonCamera cam;
    cam.fovY = fuhgl::math::radians(40.f);
    scene::FrameData frame;
    sc.fillFrame(frame, &cam, kSize, kSize, false); // uncullled: only used to measure the bounds
    if (frame.view.items.empty()) return false;

    // union of the item bounding spheres -> framing
    fuhgl::math::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const auto& it : frame.view.items) {
        if (!it.mesh) continue;
        const fuhgl::math::Vec4 s = fuhgl::math::transformSphere(it.model, it.mesh->boundingSphere());
        lo = {std::min(lo.x, s.x - s.w), std::min(lo.y, s.y - s.w), std::min(lo.z, s.z - s.w)};
        hi = {std::max(hi.x, s.x + s.w), std::max(hi.y, s.y + s.w), std::max(hi.z, s.z + s.w)};
    }
    if (lo.x > hi.x) return false;
    const fuhgl::math::Vec3 c{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
    const float r = std::max(0.05f, 0.5f * std::sqrt((hi.x - lo.x) * (hi.x - lo.x) + (hi.y - lo.y) * (hi.y - lo.y) +
                                                      (hi.z - lo.z) * (hi.z - lo.z)));
    const float dist = r / std::sin(cam.fovY * 0.5f) * 1.05f;
    const fuhgl::math::Vec3 dir = fuhgl::math::normalize(fuhgl::math::Vec3{0.55f, 0.40f, 0.75f});
    cam.position = {c.x + dir.x * dist, c.y + dir.y * dist, c.z + dir.z * dist};
    cam.yaw = std::atan2(-dir.x, dir.z);   // look back at the centre
    cam.pitch = std::asin(-dir.y);
    cam.nearPlane = std::max(0.01f, dist - r * 2.f);
    cam.farPlane = dist + r * 3.f;

    frame = scene::FrameData{};
    sc.fillFrame(frame, &cam, kSize, kSize, false);
    frame.view.lights.clear();
    frame.view.lights.push_back(fuhgl::render::Light::directional({-0.5f, -0.8f, -0.6f}, {1.f, 0.96f, 0.9f}, 3.f));
    frame.view.lights.push_back(fuhgl::render::Light::directional({0.7f, -0.3f, 0.5f}, {0.5f, 0.6f, 0.8f}, 1.f));
    frame.view.ambient = {0.25f, 0.27f, 0.30f};
    renderer_->render(frame.view, &frame.materialIds, &frame.castShadow, nullptr, nullptr, &frame.decals, frame.water,
                      &frame.skins);

    std::vector<unsigned char> bottomUp(static_cast<std::size_t>(kSize) * kSize * 4, 0);
    renderer_->output().bind();
    fuhgl::gl::readPixels(0, 0, kSize, kSize, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, bottomUp.data());
    fuhgl::Framebuffer::unbind();
    rgba.resize(bottomUp.size());
    const std::size_t row = static_cast<std::size_t>(kSize) * 4;
    for (int y = 0; y < kSize; ++y)
        std::copy(bottomUp.begin() + (kSize - 1 - y) * row, bottomUp.begin() + (kSize - y) * row, rgba.begin() + y * row);
    return true;
}

const fuhgl::Texture* AssetThumbnailer::get(const std::string& path) {
    auto it = cache_.find(path);
    if (it != cache_.end()) return it->second.get();
    std::unique_ptr<fuhgl::Texture> tex;
    if (supported(path)) {
        std::vector<unsigned char> rgba;
        const std::string e = lowerExt(path);
        const bool isImage = e == ".png" || e == ".jpg" || e == ".jpeg";
        if (isImage ? makeImage(path, rgba) : makeModel(path, rgba)) {
            tex = std::make_unique<fuhgl::Texture>();
            tex->setImage2D(0, fuhgl::gl::GL_RGBA8, kSize, kSize, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, rgba.data());
            tex->setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR);
            tex->setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
            tex->setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
            tex->setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
        }
    }
    const fuhgl::Texture* res = tex.get();
    cache_[path] = std::move(tex);
    return res;
}

} // namespace fuhglgraphics::editor
