#pragma once

/// @file batch2d.hpp
/// @brief G41 2D UI layer: Batch2D — one dynamic VBO, one shader, everything (solid
/// rects, textured quads, rounded rects + rounded outlines, circles, lines, bitmap text)
/// queued per frame and drawn in as few draw calls as texture / scissor switches allow.
/// Renders into the currently bound framebuffer — usable as a screen-space overlay post
/// pass AND into an offscreen texture (WorldSurface) for a menu on a 3D screen model.
///
/// Conventions like FuhGLCore: PIMPL, no exceptions for domain errors (bool + log),
/// GL 3.3 baseline, namespace fuhglgraphics::ui.

#include "font.hpp"
#include "geometry.hpp"

#include <fuhgl/gl/buffer.hpp>
#include <fuhgl/gl/program.hpp>
#include <fuhgl/gl/shader.hpp>
#include <fuhgl/gl/texture.hpp>
#include <fuhgl/gl/vao.hpp>
#include <fuhgl/math.hpp>

#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::ui {

/// @brief Batched 2D renderer. Usage: create() once with a current GL context; per
/// frame: begin(w, h), queue primitives, end(). Coordinates are logical pixels, (0,0) =
/// top-left, y down. Alpha blending on, depth test off.
///
/// Clipping: pushScissor()/popScissor() are recorded per draw segment, so a scissor
/// applies exactly to the primitives queued while it is active (not to the whole batch).
class Batch2D {
public:
    Batch2D();
    ~Batch2D();

    Batch2D(const Batch2D&) = delete;
    Batch2D& operator=(const Batch2D&) = delete;
    Batch2D(Batch2D&&) noexcept;
    Batch2D& operator=(Batch2D&&) noexcept;

    /// @brief Creates the shader, the dynamic VBO (maxQuads * 6 vertices), the embedded
    /// 8x8 font atlas texture and a 1x1 white texture. Needs a current GL context.
    bool create(int maxQuads = 8192);
    bool isCreated() const;

    /// @brief Sets viewport + ortho projection (y down), saves GL state, enables blending.
    /// `width`/`height` are framebuffer pixels; `scale` > 1 renders in logical units
    /// (HiDPI: logical size = framebuffer size / scale, everything is drawn `scale`x larger).
    void begin(int width, int height, float scale = 1.f);
    /// @brief Flushes the queue (draw calls) and restores the saved GL state (enable bits,
    /// blend func, viewport, scissor box).
    void end();

    /// @brief Queues a filled quad. `tex` = nullptr -> solid color (white texture);
    /// `uv` = sub-rect of the texture in UV space (for atlases/9-slice). `cornerRadius`
    /// > 0 rounds the corners (SDF in the fragment shader, clamped to half the short side).
    void fillRect(Rect r, const fuhgl::math::Vec4& color, const fuhgl::Texture* tex = nullptr,
                  Rect uv = {0.f, 0.f, 1.f, 1.f}, float cornerRadius = 0.f);
    /// @brief Queues a rectangular outline. `cornerRadius` > 0 draws an anti-aliased
    /// rounded outline (one SDF quad) that matches fillRect(..., cornerRadius).
    void outlineRect(Rect r, const fuhgl::math::Vec4& color, float thickness = 1.f, float cornerRadius = 0.f);
    /// @brief Queues an anti-aliased filled circle.
    void fillCircle(float cx, float cy, float radius, const fuhgl::math::Vec4& color);
    /// @brief Queues an anti-aliased circle outline.
    void strokeCircle(float cx, float cy, float radius, const fuhgl::math::Vec4& color, float thickness = 1.f);
    /// @brief Queues a line as a thickness-wide quad.
    void line(float x1, float y1, float x2, float y2, const fuhgl::math::Vec4& color, float thickness = 1.f);
    /// @brief Queues text with the embedded 8x8 font (one atlas quad per glyph). '\n'
    /// starts a new line; non-ASCII code points render as '?' (see Font::toGlyphs).
    /// The origin is snapped to whole pixels so glyphs stay crisp.
    void text(const Font& font, const std::string& s, float x, float y, const fuhgl::math::Vec4& color);

    /// @brief Intersects the current scissor rect with `r` and makes it active for all
    /// primitives queued until the matching popScissor().
    void pushScissor(Rect r);
    /// @brief Pops the scissor stack (no clipping when empty).
    void popScissor();
    /// @brief The active clip rect in logical pixels (whole target when none is pushed).
    Rect currentScissor() const;

    /// @brief Draws everything queued so far (called by end(); public for explicit flushes).
    void flush();

    /// @brief Draw calls issued since begin() (stats / tests).
    int drawCalls() const;
    /// @brief The embedded font atlas texture (used by text()).
    const fuhgl::Texture* fontAtlas() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fuhglgraphics::ui
