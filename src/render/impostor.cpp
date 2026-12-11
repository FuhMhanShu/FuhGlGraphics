#include "fuhglgraphics/render/impostor.hpp"

#include "fuhglgraphics/shader/embedded_shaders.hpp"
#include "fuhglgraphics/shader/shader_library.hpp"

#include <fuhgl/gl/buffer.hpp>
#include <fuhgl/gl/framebuffer.hpp>
#include <fuhgl/gl/loader.hpp>
#include <fuhgl/gl/program.hpp>
#include <fuhgl/gl/renderbuffer.hpp>
#include <fuhgl/gl/state.hpp>
#include <fuhgl/gl/texture.hpp>
#include <fuhgl/gl/vao.hpp>
#include <fuhgl/render/material.hpp>
#include <fuhgl/render/mesh.hpp>

#include <algorithm>
#include <string>

namespace fuhglgraphics::render {

struct Impostor::Impl {
    fuhgl::Texture albedo, normal;
    mutable fuhgl::render::Mesh quad;
    int views = 0, resolution = 0;
    fuhgl::math::Vec4 sphere{0.f, 0.f, 0.f, 1.f};
    bool ready = false;
};

Impostor::Impostor() : impl_(std::make_unique<Impl>()) {}
Impostor::~Impostor() = default;
Impostor::Impostor(Impostor&&) noexcept = default;
Impostor& Impostor::operator=(Impostor&&) noexcept = default;

bool Impostor::ready() const { return impl_->ready; }
int Impostor::views() const { return impl_->views; }
int Impostor::resolution() const { return impl_->resolution; }
fuhgl::math::Vec4 Impostor::sphere() const { return impl_->sphere; }
const fuhgl::Texture& Impostor::albedo() const { return impl_->albedo; }
const fuhgl::Texture& Impostor::normal() const { return impl_->normal; }
fuhgl::render::Mesh& Impostor::quad() const { return impl_->quad; }

namespace {

std::string sourceOf(const shader::ShaderLibrary& lib, const char* name) {
    bool found = false;
    std::string s = lib.source(name, &found);
    return found ? s : std::string(shader::embeddedSource(name));
}

bool makeAtlas(fuhgl::Texture& t, int w, int h) {
    if (!t.create(fuhgl::Texture::Target::Tex2D)) return false;
    t.bind();
    t.setImage2D(0, fuhgl::gl::GL_RGBA8, w, h, fuhgl::gl::GL_RGBA, fuhgl::gl::GL_UNSIGNED_BYTE, nullptr);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR_MIPMAP_LINEAR);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
    t.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
    return true;
}

} // namespace

bool Impostor::bake(const fuhgl::render::Mesh& mesh, const ImpostorBakeParams& params,
                    fuhglgraphics::shader::ShaderLibrary* library) {
    Impl& im = *impl_;
    im.ready = false;
    if (mesh.vertexCount() <= 0) return false;
    shader::ShaderLibrary& lib = library ? *library : shader::ShaderLibrary::shared();
    fuhgl::Program prog;
    {
        shader::ProgramDesc d;
        d.name = "impostor bake";
        d.stages.push_back({shader::Stage::Vertex, sourceOf(lib, "deferred/impostor_bake.vert"),
                            "deferred/impostor_bake.vert"});
        d.stages.push_back({shader::Stage::Fragment, sourceOf(lib, "deferred/impostor_bake.frag"),
                            "deferred/impostor_bake.frag"});
        if (!prog.create() || !lib.build(prog, d)) return false;
    }
    im.views = std::clamp(params.views, 2, 32);
    im.resolution = std::clamp(params.resolution, 16, 1024);
    im.sphere = mesh.boundingSphere();
    const int W = im.views * im.resolution, H = im.resolution;
    if (!makeAtlas(im.albedo, W, H) || !makeAtlas(im.normal, W, H)) return false;

    fuhgl::Renderbuffer depth;
    fuhgl::Framebuffer fbo;
    if (!depth.create() || !fbo.create()) return false;
    depth.bind();
    depth.storage(fuhgl::gl::GL_DEPTH_COMPONENT24, W, H);
    fbo.bind();
    fbo.attachTexture2D(0u, im.albedo);
    fbo.attachTexture2D(1u, im.normal);
    fbo.attachRenderbuffer(fuhgl::Framebuffer::Attachment::Depth, depth);
    const fuhgl::gl::GLenum bufs[2] = {fuhgl::gl::GL_COLOR_ATTACHMENT0, fuhgl::gl::GL_COLOR_ATTACHMENT1};
    fuhgl::gl::drawBuffers(2, bufs);
    if (!fbo.isComplete()) {
        fuhgl::gl::functions().glBindFramebuffer(fuhgl::gl::GL_FRAMEBUFFER, 0);
        return false;
    }

    // own VAO over the mesh buffers: ignores the mesh's instance data (a batch may own it)
    fuhgl::VertexArray vao;
    if (!vao.create()) return false;
    constexpr fuhgl::gl::GLsizei stride = fuhgl::render::MeshData::kVertexBytes;
    vao.bind();
    mesh.vertexBuffer().bind();
    vao.setAttrib(0, 3, fuhgl::gl::GL_FLOAT, false, stride, 0);
    vao.setAttrib(1, 3, fuhgl::gl::GL_FLOAT, false, stride, 3 * sizeof(float));
    vao.setAttrib(2, 3, fuhgl::gl::GL_FLOAT, false, stride, 6 * sizeof(float));
    vao.setAttrib(3, 2, fuhgl::gl::GL_FLOAT, false, stride, 9 * sizeof(float));
    if (mesh.indexCount() > 0) vao.setElementBuffer(mesh.indexBuffer());

    fuhgl::gl::viewport(0, 0, W, H);
    fuhgl::gl::clearColor(0.f, 0.f, 0.f, 0.f);
    fuhgl::gl::clear(fuhgl::gl::ClearBit::Color | fuhgl::gl::ClearBit::Depth);
    fuhgl::gl::enable(fuhgl::gl::Cap::DepthTest);
    // same face culling as the G-buffer pass, so the atlas shows what the mesh shows
    fuhgl::gl::enable(fuhgl::gl::Cap::CullFace);
    fuhgl::gl::cullFace(fuhgl::gl::Face::Back);
    fuhgl::gl::frontFace(true);
    fuhgl::gl::disable(fuhgl::gl::Cap::Blend);
    prog.use();
    const fuhgl::render::Material* mat = params.material;
    const fuhgl::math::Vec3 alb = mat ? fuhgl::math::Vec3{mat->albedo.x * params.tint.x, mat->albedo.y * params.tint.y,
                                                          mat->albedo.z * params.tint.z}
                                      : params.tint;
    prog.setUniform("uAlbedo", alb);
    const bool tex = mat && mat->albedoTexture;
    prog.setUniform(prog.uniformLocation("uUseTex"), tex ? 1 : 0);
    prog.setUniform(prog.uniformLocation("uMatTex"), 0);
    if (tex) mat->albedoTexture->bind(fuhgl::gl::GL_TEXTURE0);
    const fuhgl::math::Vec3 c{im.sphere.x, im.sphere.y, im.sphere.z};
    const float r = std::max(im.sphere.w, 1e-4f);
    const fuhgl::math::Mat4 proj = fuhgl::math::ortho(-r, r, -r, r, 0.f, 4.f * r);
    for (int i = 0; i < im.views; ++i) {
        const fuhgl::math::Vec3 d = impostorViewDir(i, im.views);
        const fuhgl::math::Mat4 view = fuhgl::math::lookAt(c + d * (2.f * r), c, {0.f, 1.f, 0.f});
        prog.setUniform("uViewProj", proj * view);
        prog.setUniform("uViewDir", d);
        prog.setUniform("uDepthRange", 4.f * r);
        fuhgl::gl::viewport(i * im.resolution, 0, im.resolution, im.resolution);
        if (mesh.indexCount() > 0)
            fuhgl::gl::drawElements(fuhgl::gl::Primitive::Triangles, mesh.indexCount(), mesh.indexType(), nullptr);
        else
            fuhgl::gl::drawArrays(fuhgl::gl::Primitive::Triangles, 0, mesh.vertexCount());
    }
    fuhgl::VertexArray::unbind();
    fuhgl::gl::functions().glBindFramebuffer(fuhgl::gl::GL_FRAMEBUFFER, 0);
    im.albedo.bind();
    im.albedo.generateMipmap();
    im.normal.bind();
    im.normal.generateMipmap();

    if (!im.quad.create()) return false;
    fuhgl::render::MeshData q;
    const float corners[4][2] = {{-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {-1.f, 1.f}};
    for (const auto& k : corners) {
        const float v[11] = {k[0], k[1], 0.f, 0.f, 0.f, 1.f, 1.f, 1.f, 1.f, k[0] * 0.5f + 0.5f, k[1] * 0.5f + 0.5f};
        q.vertices.insert(q.vertices.end(), v, v + 11);
    }
    q.indices = {0, 1, 2, 0, 2, 3};
    im.quad.setMeshData(q, fuhgl::Buffer::Usage::StaticDraw, &im.sphere);
    im.ready = true;
    return true;
}

} // namespace fuhglgraphics::render
