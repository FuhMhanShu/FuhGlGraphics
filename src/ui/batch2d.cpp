// G41 2D UI layer: Batch2D implementation — batched quads/lines/text in one dynamic
// VBO, one GLSL 330 program, texture-segmented draw calls, scissor stack.

#include <fuhglgraphics/ui/batch2d.hpp>

#include <fuhgl/gl/state.hpp>
#include <fuhgl/render/text.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fuhglgraphics::ui {

namespace gl = fuhgl::gl;

namespace {

// Vertex layout: pos(2) uv(2) color(4) local(2) quadSize(2) radius(1) stroke(1) = 14 floats.
constexpr int kFloatsPerVertex = 14;
constexpr gl::GLsizei kStride = kFloatsPerVertex * 4;

// Font atlas: every 8x8 glyph sits in a 10 px wide slot (1 px transparent gutter left and
// right) so bilinear sampling at a glyph edge never picks up the neighbouring glyph.
constexpr int kGlyphSlot = fuhgl::render::kFontGlyphSize + 2;
constexpr int kAtlasW = fuhgl::render::kFontGlyphCount * kGlyphSlot;

const char* kVertSrc = R"glsl(#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColor;
layout(location = 3) in vec2 aLocal;
layout(location = 4) in vec2 aQuadSize;
layout(location = 5) in float aRadius;
layout(location = 6) in float aStroke;
uniform mat4 uProj;
out vec2 vUv;
out vec4 vColor;
out vec2 vLocal;
out vec2 vQuadSize;
out float vRadius;
out float vStroke;
void main() {
    vUv = aUv;
    vColor = aColor;
    vLocal = aLocal;
    vQuadSize = aQuadSize;
    vRadius = aRadius;
    vStroke = aStroke;
    gl_Position = uProj * vec4(aPos, 0.0, 1.0);
}
)glsl";

const char* kFragSrc = R"glsl(#version 330 core
in vec2 vUv;
in vec4 vColor;
in vec2 vLocal;
in vec2 vQuadSize;
in float vRadius;
in float vStroke;
uniform sampler2D uTex;
uniform float uScale;
out vec4 frag;
float sdRoundBox(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - (b - r);
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}
void main() {
    vec4 t = texture(uTex, vUv);
    float a = t.a * vColor.a;
    if (vRadius > 0.0 || vStroke > 0.0) {
        // distances in framebuffer pixels so the 1 px AA edge stays 1 px at any UI scale
        vec2 size = vQuadSize * uScale;
        float r = min(vRadius * uScale, 0.5 * min(size.x, size.y));
        vec2 p = (vLocal - 0.5) * size;
        float d = sdRoundBox(p, size * 0.5, r);
        float cov = clamp(0.5 - d, 0.0, 1.0);
        if (vStroke > 0.0) cov *= clamp(d + vStroke * uScale + 0.5, 0.0, 1.0);
        a *= cov;
    }
    frag = vec4(vColor.rgb * t.rgb, a);
}
)glsl";

} // namespace

struct Batch2D::Impl {
    fuhgl::Program prog;
    fuhgl::VertexArray vao;
    fuhgl::Buffer vbo{fuhgl::Buffer::Target::Array};
    fuhgl::Texture fontAtlas{fuhgl::Texture::Target::Tex2D};
    fuhgl::Texture white{fuhgl::Texture::Target::Tex2D};

    std::vector<float> verts;              ///< kFloatsPerVertex floats per vertex, 6 per quad
    struct Segment {
        const fuhgl::Texture* tex = nullptr; ///< nullptr = white
        bool clip = false;                   ///< scissor active for this segment
        Rect clipRect;                       ///< logical pixels
        int first = 0;
        int count = 0;
    };
    std::vector<Segment> segments;
    bool segOpen = false;                    ///< segments.back() accepts more quads

    std::vector<Rect> scissors;
    fuhgl::math::Mat4 proj{};
    int fbWidth = 0, fbHeight = 0;           ///< framebuffer pixels
    float scale = 1.f;
    int maxQuads = 0;
    int drawCalls = 0;

    bool created = false;
    bool begun = false;
    bool savedBlend = false, savedDepth = false, savedScissor = false, savedCull = false;
    gl::GLint savedBlendFunc[4] = {0, 0, 0, 0};
    gl::GLint savedViewport[4] = {0, 0, 0, 0};
    gl::GLint savedScissorBox[4] = {0, 0, 0, 0};

    void pushVert(float px, float py, float u, float v, const fuhgl::math::Vec4& c,
                  float lx, float ly, float qw, float qh, float radius, float stroke) {
        verts.insert(verts.end(), {px, py, u, v, c.x, c.y, c.z, c.w, lx, ly, qw, qh, radius, stroke});
    }

    /// Makes room for one more quad (flushes when the VBO is full) and makes sure the
    /// open segment matches `tex` + the current scissor.
    void prepareQuad(const fuhgl::Texture* tex) {
        if (verts.size() + 6 * kFloatsPerVertex > static_cast<std::size_t>(maxQuads) * 6 * kFloatsPerVertex)
            flushSegs();
        const bool clip = !scissors.empty();
        const Rect clipRect = clip ? scissors.back() : Rect{};
        if (segOpen) {
            const Segment& s = segments.back();
            if (s.tex == tex && s.clip == clip && (!clip || s.clipRect == clipRect)) return;
        }
        segments.push_back({tex, clip, clipRect, static_cast<int>(verts.size() / kFloatsPerVertex), 0});
        segOpen = true;
    }

    /// Queues one axis-aligned quad (6 verts).
    void pushQuad(Rect r, const fuhgl::math::Vec4& color, const fuhgl::Texture* tex, Rect uv, float radius,
                  float stroke = 0.f) {
        if (r.empty() || color.w <= 0.f) return;
        if (!scissors.empty() && scissors.back().intersected(r).empty()) return; // fully clipped
        prepareQuad(tex);
        const float lx[6] = {0.f, 1.f, 1.f, 0.f, 1.f, 0.f};
        const float ly[6] = {0.f, 0.f, 1.f, 0.f, 1.f, 1.f};
        const float px[6] = {r.x, r.right(), r.right(), r.x, r.right(), r.x};
        const float py[6] = {r.y, r.y, r.bottom(), r.y, r.bottom(), r.bottom()};
        for (int i = 0; i < 6; ++i) {
            const float u = uv.x + lx[i] * uv.w;
            const float v = uv.y + ly[i] * uv.h;
            pushVert(px[i], py[i], u, v, color, lx[i], ly[i], r.w, r.h, radius, stroke);
        }
        segments.back().count += 6;
    }

    void applyClip(const Segment& s) {
        if (!s.clip) {
            gl::disable(gl::Cap::ScissorTest);
            return;
        }
        gl::enable(gl::Cap::ScissorTest);
        const Rect& r = s.clipRect;
        const int x0 = static_cast<int>(std::lround(r.x * scale));
        const int x1 = static_cast<int>(std::lround(r.right() * scale));
        const int y0 = static_cast<int>(std::lround(r.y * scale));
        const int y1 = static_cast<int>(std::lround(r.bottom() * scale));
        gl::scissor(x0, fbHeight - y1, std::max(0, x1 - x0), std::max(0, y1 - y0));
    }

    /// Uploads + draws all queued segments; clears the queue.
    void flushSegs() {
        if (verts.empty() || !begun) {
            verts.clear();
            segments.clear();
            segOpen = false;
            return;
        }
        prog.use();
        prog.setUniform("uProj", proj);
        prog.setUniform("uTex", 0);
        prog.setUniform("uScale", scale);
        vao.bind();
        vbo.bind();
        // orphan the store so a mid-frame flush never waits for the previous draws
        vbo.setData(static_cast<gl::GLsizeiptr>(maxQuads) * 6 * kStride, nullptr, fuhgl::Buffer::Usage::DynamicDraw);
        vbo.setSubData(0, static_cast<gl::GLsizeiptr>(verts.size() * sizeof(float)), verts.data());
        for (const Segment& s : segments) {
            if (s.count == 0) continue;
            if (s.tex) s.tex->bind(gl::GL_TEXTURE0);
            else white.bind(gl::GL_TEXTURE0);
            applyClip(s);
            gl::drawArrays(gl::Primitive::Triangles, s.first, s.count);
            ++drawCalls;
        }
        verts.clear();
        segments.clear();
        segOpen = false;
    }
};

Batch2D::Batch2D() : impl_(std::make_unique<Impl>()) {}
Batch2D::~Batch2D() = default;
Batch2D::Batch2D(Batch2D&&) noexcept = default;
Batch2D& Batch2D::operator=(Batch2D&&) noexcept = default;

bool Batch2D::create(int maxQuads) {
    Impl& im = *impl_;
    im.maxQuads = maxQuads > 0 ? maxQuads : 1;

    fuhgl::Shader vs(fuhgl::Shader::Type::Vertex);
    fuhgl::Shader fs(fuhgl::Shader::Type::Fragment);
    if (!vs.compile(kVertSrc) || !fs.compile(kFragSrc)) {
        std::fprintf(stderr, "ui::Batch2D: shader compile failed: %s | %s\n", vs.infoLog().c_str(), fs.infoLog().c_str());
        return false;
    }
    if (!im.prog.create()) return false;
    im.prog.attach(vs);
    im.prog.attach(fs);
    if (!im.prog.link()) {
        std::fprintf(stderr, "ui::Batch2D: link failed: %s\n", im.prog.infoLog().c_str());
        return false;
    }

    if (!im.vao.create() || !im.vbo.create(fuhgl::Buffer::Target::Array)) return false;
    im.vao.bind();
    im.vbo.bind();
    im.vbo.setData(static_cast<gl::GLsizeiptr>(im.maxQuads) * 6 * kStride, nullptr, fuhgl::Buffer::Usage::DynamicDraw);
    im.vao.setAttrib(0, 2, gl::GL_FLOAT, false, kStride, 0);
    im.vao.setAttrib(1, 2, gl::GL_FLOAT, false, kStride, 8);
    im.vao.setAttrib(2, 4, gl::GL_FLOAT, false, kStride, 16);
    im.vao.setAttrib(3, 2, gl::GL_FLOAT, false, kStride, 32);
    im.vao.setAttrib(4, 2, gl::GL_FLOAT, false, kStride, 40);
    im.vao.setAttrib(5, 1, gl::GL_FLOAT, false, kStride, 48);
    im.vao.setAttrib(6, 1, gl::GL_FLOAT, false, kStride, 52);
    for (gl::GLuint i = 0; i < 7; ++i) im.vao.enableAttrib(i);
    fuhgl::VertexArray::unbind();

    // 1x1 white texture (solid quads).
    if (!im.white.create(fuhgl::Texture::Target::Tex2D)) return false;
    const unsigned char whitePx[4] = {255, 255, 255, 255};
    im.white.bind();
    im.white.setImage2D(0, gl::GL_RGBA8, 1, 1, gl::GL_RGBA, gl::GL_UNSIGNED_BYTE, whitePx);
    im.white.setParameteri(gl::GL_TEXTURE_MIN_FILTER, gl::GL_NEAREST);
    im.white.setParameteri(gl::GL_TEXTURE_MAG_FILTER, gl::GL_NEAREST);
    im.white.setParameteri(gl::GL_TEXTURE_WRAP_S, gl::GL_CLAMP_TO_EDGE);
    im.white.setParameteri(gl::GL_TEXTURE_WRAP_T, gl::GL_CLAMP_TO_EDGE);

    // Embedded 8x8 font atlas: 128 glyph slots of 10 x 8 px (1 px gutter on both sides),
    // RGBA (rgb = white, a = coverage).
    constexpr int kGlyphs = fuhgl::render::kFontGlyphCount;
    constexpr int kCell = fuhgl::render::kFontGlyphSize;
    constexpr int kAtlasH = kCell;
    std::vector<unsigned char> atlas(static_cast<std::size_t>(kAtlasW) * kAtlasH * 4, 0);
    for (std::size_t i = 0; i < atlas.size(); i += 4) atlas[i] = atlas[i + 1] = atlas[i + 2] = 255;
    for (int g = 0; g < kGlyphs; ++g) {
        std::uint8_t ext[8];
        const std::uint8_t* rows = fuhgl::render::font8x8Glyph(static_cast<unsigned char>(g));
        if (g >= 1 && g <= 7) { // German letters: composed from the base glyphs (bit px = column px)
            const auto base = [](char c) { return fuhgl::render::font8x8Glyph(static_cast<unsigned char>(c)); };
            switch (g) {
                case 1: case 2: case 3: { // lower case: the umlaut dots sit above the x-height (rows 0/1 are free)
                    const std::uint8_t* s = base(g == 1 ? 'a' : g == 2 ? 'o' : 'u');
                    for (int r = 0; r < 8; ++r) ext[r] = s[r];
                    ext[0] = 0x12;
                    ext[1] = 0x00;
                    break;
                }
                case 4: case 5: case 6: { // capitals: the letter moves down one row, dots on top
                    const std::uint8_t* s = base(g == 4 ? 'A' : g == 5 ? 'O' : 'U');
                    ext[0] = 0x12;
                    for (int r = 1; r < 8; ++r) ext[r] = s[r - 1];
                    break;
                }
                default: { // sharp s
                    static const std::uint8_t kSharpS[8] = {0x1C, 0x36, 0x33, 0x1B, 0x33, 0x33, 0x1B, 0x00};
                    for (int r = 0; r < 8; ++r) ext[r] = kSharpS[r];
                    break;
                }
            }
            rows = ext;
        }
        for (int py = 0; py < kAtlasH; ++py) {
            for (int px = 0; px < kCell; ++px) {
                const bool on = (rows[py] >> px) & 1;
                unsigned char* p = atlas.data() + (static_cast<std::size_t>(py) * kAtlasW + g * kGlyphSlot + 1 + px) * 4;
                p[3] = on ? 255 : 0;
            }
        }
    }
    if (!im.fontAtlas.create(fuhgl::Texture::Target::Tex2D)) return false;
    im.fontAtlas.bind();
    im.fontAtlas.setImage2D(0, gl::GL_RGBA8, kAtlasW, kAtlasH, gl::GL_RGBA, gl::GL_UNSIGNED_BYTE, atlas.data());
    im.fontAtlas.setParameteri(gl::GL_TEXTURE_MIN_FILTER, gl::GL_LINEAR);
    im.fontAtlas.setParameteri(gl::GL_TEXTURE_MAG_FILTER, gl::GL_LINEAR);
    im.fontAtlas.setParameteri(gl::GL_TEXTURE_WRAP_S, gl::GL_CLAMP_TO_EDGE);
    im.fontAtlas.setParameteri(gl::GL_TEXTURE_WRAP_T, gl::GL_CLAMP_TO_EDGE);

    im.created = true;
    return true;
}

bool Batch2D::isCreated() const { return impl_->created; }

void Batch2D::begin(int width, int height, float scale) {
    Impl& im = *impl_;
    im.fbWidth = width;
    im.fbHeight = height;
    im.scale = scale > 0.f ? scale : 1.f;
    const float lw = static_cast<float>(width) / im.scale;
    const float lh = static_cast<float>(height) / im.scale;
    im.proj = fuhgl::math::ortho(0.f, lw, lh, 0.f, -1.f, 1.f);
    im.verts.clear();
    im.segments.clear();
    im.segOpen = false;
    im.scissors.clear();
    im.drawCalls = 0;

    auto& f = gl::functions();
    im.savedBlend = gl::isEnabled(gl::Cap::Blend);
    im.savedDepth = gl::isEnabled(gl::Cap::DepthTest);
    im.savedScissor = gl::isEnabled(gl::Cap::ScissorTest);
    im.savedCull = gl::isEnabled(gl::Cap::CullFace);
    f.glGetIntegerv(gl::GL_BLEND_SRC_RGB, &im.savedBlendFunc[0]);
    f.glGetIntegerv(gl::GL_BLEND_DST_RGB, &im.savedBlendFunc[1]);
    f.glGetIntegerv(gl::GL_BLEND_SRC_ALPHA, &im.savedBlendFunc[2]);
    f.glGetIntegerv(gl::GL_BLEND_DST_ALPHA, &im.savedBlendFunc[3]);
    f.glGetIntegerv(gl::GL_VIEWPORT, im.savedViewport);
    f.glGetIntegerv(gl::GL_SCISSOR_BOX, im.savedScissorBox);

    gl::viewport(0, 0, width, height);
    gl::disable(gl::Cap::DepthTest);
    gl::disable(gl::Cap::CullFace);
    gl::disable(gl::Cap::ScissorTest);
    gl::enable(gl::Cap::Blend);
    // separate alpha: a_out = a_src + a_dst * (1 - a_src) — the alpha channel stays sane
    // when compositing translucent UI over an opaque 3D frame
    gl::blendFuncSeparate(gl::BlendFactor::SrcAlpha, gl::BlendFactor::OneMinusSrcAlpha,
                          gl::BlendFactor::One, gl::BlendFactor::OneMinusSrcAlpha);
    im.begun = true;
}

void Batch2D::end() {
    Impl& im = *impl_;
    if (!im.begun) return;
    flush();
    auto& f = gl::functions();
    if (f.glBlendFuncSeparate)
        f.glBlendFuncSeparate(static_cast<gl::GLenum>(im.savedBlendFunc[0]), static_cast<gl::GLenum>(im.savedBlendFunc[1]),
                              static_cast<gl::GLenum>(im.savedBlendFunc[2]), static_cast<gl::GLenum>(im.savedBlendFunc[3]));
    if (im.savedBlend) gl::enable(gl::Cap::Blend);
    else gl::disable(gl::Cap::Blend);
    if (im.savedDepth) gl::enable(gl::Cap::DepthTest);
    else gl::disable(gl::Cap::DepthTest);
    if (im.savedScissor) gl::enable(gl::Cap::ScissorTest);
    else gl::disable(gl::Cap::ScissorTest);
    if (im.savedCull) gl::enable(gl::Cap::CullFace);
    else gl::disable(gl::Cap::CullFace);
    gl::viewport(im.savedViewport[0], im.savedViewport[1], im.savedViewport[2], im.savedViewport[3]);
    gl::scissor(im.savedScissorBox[0], im.savedScissorBox[1], im.savedScissorBox[2], im.savedScissorBox[3]);
    fuhgl::VertexArray::unbind();
    im.begun = false;
}

void Batch2D::fillRect(Rect r, const fuhgl::math::Vec4& color, const fuhgl::Texture* tex, Rect uv, float cornerRadius) {
    impl_->pushQuad(r, color, tex, uv, cornerRadius);
}

void Batch2D::outlineRect(Rect r, const fuhgl::math::Vec4& color, float thickness, float cornerRadius) {
    Impl& im = *impl_;
    if (thickness <= 0.f) return;
    if (cornerRadius > 0.f) { // one SDF stroke quad, matches the rounded fill exactly
        im.pushQuad(r, color, nullptr, {}, cornerRadius, thickness);
        return;
    }
    im.pushQuad({r.x, r.y, r.w, thickness}, color, nullptr, {}, 0.f);
    im.pushQuad({r.x, r.bottom() - thickness, r.w, thickness}, color, nullptr, {}, 0.f);
    im.pushQuad({r.x, r.y + thickness, thickness, r.h - 2.f * thickness}, color, nullptr, {}, 0.f);
    im.pushQuad({r.right() - thickness, r.y + thickness, thickness, r.h - 2.f * thickness}, color, nullptr, {}, 0.f);
}

void Batch2D::fillCircle(float cx, float cy, float radius, const fuhgl::math::Vec4& color) {
    if (radius <= 0.f) return;
    impl_->pushQuad({cx - radius, cy - radius, 2.f * radius, 2.f * radius}, color, nullptr, {}, radius);
}

void Batch2D::strokeCircle(float cx, float cy, float radius, const fuhgl::math::Vec4& color, float thickness) {
    if (radius <= 0.f || thickness <= 0.f) return;
    impl_->pushQuad({cx - radius, cy - radius, 2.f * radius, 2.f * radius}, color, nullptr, {}, radius, thickness);
}

void Batch2D::line(float x1, float y1, float x2, float y2, const fuhgl::math::Vec4& color, float thickness) {
    Impl& im = *impl_;
    const float dx = x2 - x1, dy = y2 - y1;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-6f || color.w <= 0.f) return;
    const float nx = -dy / len * thickness * 0.5f;
    const float ny = dx / len * thickness * 0.5f;
    im.prepareQuad(nullptr);
    const float cx[6] = {x1 - nx, x2 - nx, x2 + nx, x1 - nx, x2 + nx, x1 + nx};
    const float cy[6] = {y1 - ny, y2 - ny, y2 + ny, y1 - ny, y2 + ny, y1 + ny};
    const float lx[6] = {0.f, 1.f, 1.f, 0.f, 1.f, 0.f};
    const float ly[6] = {0.f, 0.f, 1.f, 0.f, 1.f, 1.f};
    for (int i = 0; i < 6; ++i)
        im.pushVert(cx[i], cy[i], 0.f, 0.f, color, lx[i], ly[i], len, thickness, 0.f, 0.f);
    im.segments.back().count += 6;
}

void Batch2D::text(const Font& font, const std::string& s, float x, float y, const fuhgl::math::Vec4& color) {
    Impl& im = *impl_;
    const float cell = font.cell();
    constexpr float kInvAtlasW = 1.f / static_cast<float>(kAtlasW);
    constexpr float kGlyphU = static_cast<float>(fuhgl::render::kFontGlyphSize) * kInvAtlasW;
    // snap the origin to whole framebuffer pixels (crisp glyphs at integer scales)
    const float sx = std::round(x * im.scale) / im.scale;
    float cy = std::round(y * im.scale) / im.scale;
    float cx = sx;
    for (const char ch : Font::toGlyphs(s)) {
        if (ch == '\n') {
            cx = sx;
            cy += font.lineHeight();
            continue;
        }
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c > 32 || (c >= 1 && c <= 7)) {
            const Rect uv{static_cast<float>(c * kGlyphSlot + 1) * kInvAtlasW, 0.f, kGlyphU, 1.f};
            im.pushQuad({cx, cy, cell, cell}, color, &im.fontAtlas, uv, 0.f);
        }
        cx += cell;
    }
}

void Batch2D::pushScissor(Rect r) {
    Impl& im = *impl_;
    im.scissors.push_back(currentScissor().intersected(r));
}

void Batch2D::popScissor() {
    Impl& im = *impl_;
    if (!im.scissors.empty()) im.scissors.pop_back();
}

Rect Batch2D::currentScissor() const {
    const Impl& im = *impl_;
    if (!im.scissors.empty()) return im.scissors.back();
    return {0.f, 0.f, static_cast<float>(im.fbWidth) / im.scale, static_cast<float>(im.fbHeight) / im.scale};
}

void Batch2D::flush() { impl_->flushSegs(); }

int Batch2D::drawCalls() const { return impl_->drawCalls; }

const fuhgl::Texture* Batch2D::fontAtlas() const { return impl_->created ? &impl_->fontAtlas : nullptr; }

} // namespace fuhglgraphics::ui
