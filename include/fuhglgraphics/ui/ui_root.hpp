#pragma once

/// @file ui_root.hpp
/// @brief G41 2D UI layer: UiRoot — owns the widget tree + the Batch2D, dispatches input
/// events (hover/press/capture/focus, popups, tooltips), runs the layout pass and renders
/// the tree. Usage: create() once (GL context), build widgets under root, setSize(w, h),
/// then per frame dispatch(...) the app's events, update(dt) and render() — or render(w, h)
/// into a post pass / WorldSurface (see overlay.hpp).

#include "batch2d.hpp"
#include "theme.hpp"
#include "widget.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::ui {

class UiRoot {
public:
    Container root;      ///< build the widget tree here (root covers the whole target, no padding)
    Theme theme;         ///< copied by defaultTheme()
    Batch2D batch;       ///< the renderer (created by create())
    /// @brief UI scale (HiDPI): the tree is laid out in logical pixels = framebuffer
    /// pixels / scale, and event coordinates are expected in logical pixels too.
    float scale = 1.f;

    UiRoot();

    /// @brief Creates the Batch2D (needs a current GL context).
    bool create(int maxQuads = 8192);
    bool isCreated() const { return batch.isCreated(); }

    /// @brief Render target size in framebuffer pixels.
    void setSize(int w, int h);
    int width() const { return width_; }
    int height() const { return height_; }
    /// @brief Logical size the tree is laid out in (size / scale).
    float logicalWidth() const { return static_cast<float>(width_) / effScale(); }
    float logicalHeight() const { return static_cast<float>(height_) / effScale(); }

    /// @brief Routes one input event: hover, mouse capture, popups, focus (click + Tab /
    /// Shift+Tab), wheel (to the hovered widget, bubbling up), keys and text to the focused
    /// widget (bubbling up while unhandled). Returns true when a widget consumed it
    /// (false = the app/3D view may use the event, e.g. a click on empty root space).
    bool dispatch(const Event& e);
    /// @brief Advances the UI clock (caret blink, double click, tooltips); call once per frame.
    void update(float dt);
    /// @brief Runs the layout pass at the set size (also called by render(); public so
    /// apps/tests can hit-test + dispatch before the first render, without GL).
    void layout();
    /// @brief Layout + render into the currently bound framebuffer at the set size.
    void render();
    /// @brief Layout + render at an explicit framebuffer size (post pass / WorldSurface target).
    void render(int w, int h);

    Widget* focused() const { return focused_; }
    Widget* hovered() const { return hovered_; }
    Widget* captured() const { return captured_; }
    /// @brief Sets the keyboard focus (nullptr clears; wires the clipboard into a LineEdit;
    /// scrolls enclosing ScrollAreas so the widget is visible).
    void focus(Widget* w);
    /// @brief Moves the focus to the next / previous focusable widget (Tab / Shift+Tab).
    void focusNext(bool backwards = false);

    /// @brief Removes `w` from its parent and drops every root reference (focus, hover,
    /// capture) into its subtree. Returns the detached widget (nullptr if not in the tree).
    std::unique_ptr<Widget> remove(Widget& w);
    /// @brief Drops focus/hover/capture references that point into `w`'s subtree (call
    /// before deleting widgets by other means). layout() also clears references to
    /// widgets that left the tree or became hidden/disabled.
    void forget(const Widget& w);

    /// @brief Text of the tooltip currently shown ("" = none).
    const std::string& activeTooltip() const { return tooltipText_; }

    /// @brief Clipboard callbacks (the app provides the actual clipboard), used by LineEdit.
    std::function<std::string()> clipboardGet;
    std::function<void(const std::string&)> clipboardSet;

private:
    int width_ = 0, height_ = 0;
    float time_ = 0.f;
    Widget* focused_ = nullptr;
    Widget* hovered_ = nullptr;
    Widget* captured_ = nullptr; ///< widget that got the mouse-down (receives move/up)
    float mouseX_ = -1.f, mouseY_ = -1.f;
    float hoverTime_ = 0.f;      ///< seconds the cursor rests on hovered_
    std::string tooltipText_;
    std::vector<Widget*> popups_; ///< widgets with an open popup (collected by layout())

    float effScale() const { return scale > 0.f ? scale : 1.f; }
    void layoutRec(Widget& w, float ox, float oy);
    void prepare(Widget& w);
    void setHover(Widget* w);
    void collectFocusable(Widget& w, std::vector<Widget*>& out);
    void collectPopups(Widget& w);
    Widget* hitTest(float x, float y);
    void closePopupsExcept(const Widget* keep);
    void validateRefs();
    bool bubble(Widget* w, const Event& e);
};

} // namespace fuhglgraphics::ui
