#include "fuhglgraphics/render/scan_material.hpp"

#include "fuhglgraphics/procedural/scan_asset.hpp"

namespace fuhglgraphics::render {

std::unique_ptr<fuhgl::Texture> uploadScanImage(const procedural::ScanImage& img, bool repeat) {
    if (img.empty() || img.channels != 4) return nullptr;
    auto t = std::make_unique<fuhgl::Texture>();
    if (!t->create(fuhgl::Texture::Target::Tex2D)) return nullptr;
    t->bind();
    t->setImage2D(0, static_cast<fuhgl::gl::GLint>(fuhgl::gl::GL_RGBA8), img.width, img.height, fuhgl::gl::GL_RGBA,
                  fuhgl::gl::GL_UNSIGNED_BYTE, img.pixels.data());
    const auto wrap = static_cast<fuhgl::gl::GLint>(repeat ? fuhgl::gl::GL_REPEAT : fuhgl::gl::GL_CLAMP_TO_EDGE);
    t->setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, wrap);
    t->setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, wrap);
    t->setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, static_cast<fuhgl::gl::GLint>(fuhgl::gl::GL_LINEAR_MIPMAP_LINEAR));
    t->setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, static_cast<fuhgl::gl::GLint>(fuhgl::gl::GL_LINEAR));
    t->generateMipmap();
    return t;
}

} // namespace fuhglgraphics::render
