#pragma once

/// @file widget.hpp
/// @brief G41 2D UI layer: Widget base class + Container + layouts (Free/HBox/VBox/Grid).
/// A widget tree is laid out top-down every frame by UiRoot (rect is relative to the
/// parent's content origin, abs is the cached absolute rect used for hit-testing/render).
/// Pure CPU — no GL (render() only queues into a Batch2D).

#include "batch2d.hpp"
#include "geometry.hpp"
#include "input.hpp"
#include "theme.hpp"

#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::ui {

class Container;

/// @brief One layout pass over a container's children (area = absolute content rect).
/// Layouts write each visible child's `rect` relative to `area`'s origin (the content
/// origin); invisible children take no space.
class Layout {
public:
    virtual ~Layout() = default;
    virtual void arrange(Container& c, Rect area) = 0;
};

/// @brief Base class of all widgets.
class Widget {
public:
    virtual ~Widget() = default;

    std::string name;
    std::string tooltip;   ///< shown by UiRoot after Theme::tooltipDelay of hovering (empty = none)
    Rect rect;   ///< relative to the parent's content origin (set by the parent's layout)
    Rect abs;    ///< absolute (cached by UiRoot's layout pass; used for hit-test/render)
    bool visible = true;
    bool enabled = true;
    bool focusable = false;
    bool hovered = false;  ///< cursor is over this widget
    bool pressed = false;  ///< mouse button went down on this widget
    bool focused = false;  ///< keyboard focus
    float time = 0.f;      ///< UiRoot clock (caret blink, double click etc.)
    float fontScale = 0.f; ///< glyph scale; 0 = use Theme::fontScale
    Widget* parent = nullptr;
    const Theme* theme = nullptr; ///< set by UiRoot's layout pass (metrics in desiredSize())

    /// @brief Size hints for box/grid layouts.
    struct SizeHint {
        float minW = 0.f, minH = 0.f;
        float prefW = 0.f, prefH = 0.f;
        float stretch = 0.f; ///< > 0: share of the remaining main-axis space, proportional to stretch
    } sizeHint;

    /// @brief Glyph scale actually used: own fontScale, else the theme's, else 1.5.
    float effectiveFontScale() const {
        if (fontScale > 0.f) return fontScale;
        return theme ? theme->fontScale : 1.5f;
    }
    /// @brief Font at effectiveFontScale().
    Font font() const { return Font{effectiveFontScale()}; }

    /// @brief Preferred size (box/grid layouts use it; free layout ignores it).
    virtual fuhgl::math::Vec2 desiredSize() const { return {sizeHint.prefW, sizeHint.prefH}; }
    /// @brief Handles one input event (absolute cursor coords in e.x/e.y). true = handled;
    /// unhandled Key/Char/Wheel events bubble to the parent.
    virtual bool onEvent(const Event&) { return false; }
    /// @brief Cursor shown while the pointer is over this widget (interactive widgets override).
    virtual CursorKind cursorKind() const { return CursorKind::Arrow; }
    /// @brief Called by UiRoot when the keyboard focus enters (true) or leaves (false).
    virtual void onFocusChanged(bool) {}
    /// @brief Queues this widget's primitives. (ox, oy) = absolute content origin of the parent.
    virtual void render(Batch2D&, const Theme&, float ox, float oy) const { (void)ox; (void)oy; }
    /// @brief Deepest visible+enabled widget under the absolute point (nullptr when none).
    virtual Widget* hitTest(float x, float y);
    /// @brief Content area for child layout (absolute), default = own abs rect.
    virtual Rect contentArea(const Rect& absRect) const { return absRect; }
    /// @brief Absolute origin the children's `rect` is relative to (default: content area
    /// origin; ScrollArea subtracts its scroll offset).
    virtual fuhgl::math::Vec2 childOrigin(const Rect& absRect) const {
        const Rect c = contentArea(absRect);
        return {c.x, c.y};
    }
    /// @brief Runs the layout over the children (Container only).
    virtual void arrangeChildren(const Rect&) {}

    // --- popups (drawn above the whole tree, hit-tested first; e.g. ComboBox list) ---
    /// @brief true while this widget shows a popup.
    virtual bool popupOpen() const { return false; }
    /// @brief The popup's absolute rect (only meaningful while popupOpen()).
    virtual Rect popupRect() const { return {}; }
    /// @brief Queues the popup (called by UiRoot after the tree, unclipped).
    virtual void renderPopup(Batch2D&, const Theme&) const {}
    /// @brief Closes the popup (UiRoot calls it on a click outside / focus loss).
    virtual void closePopup() {}

    bool containsAbs(float x, float y) const { return visible && enabled && abs.contains(x, y); }
    /// @brief Visible + enabled including all ancestors.
    bool effectivelyEnabled() const {
        for (const Widget* w = this; w; w = w->parent)
            if (!w->visible || !w->enabled) return false;
        return true;
    }
    /// @brief true when `w` is this widget or one of its descendants.
    bool isAncestorOf(const Widget* w) const {
        for (; w; w = w->parent)
            if (w == this) return true;
        return false;
    }
};

/// @brief Widget with children + a layout.
class Container : public Widget {
public:
    std::vector<std::unique_ptr<Widget>> children;
    std::unique_ptr<Layout> layout;
    float padding = 8.f;              ///< content padding (contentArea)
    fuhgl::math::Vec4 background{0.f, 0.f, 0.f, 0.f}; ///< w == 0 -> no background
    bool clipContent = false;         ///< scissor children (render + hit-test) to the content rect

    Container();

    /// @brief Creates a child of type T, appends it and returns a reference.
    template <typename T, typename... Args>
    T& add(Args&&... args) {
        auto w = std::make_unique<T>(std::forward<Args>(args)...);
        T& ref = *w;
        ref.parent = this;
        children.push_back(std::move(w));
        return ref;
    }
    /// @brief Detaches `w` (direct child) and hands ownership back (nullptr if not a child).
    /// When the widget belongs to a UiRoot, prefer UiRoot::remove() — it also drops the
    /// root's focus/hover/capture references to the removed subtree.
    std::unique_ptr<Widget> remove(Widget& w);
    /// @brief Moves a direct child to the end of the list (drawn last = on top).
    void raise(Widget& w);
    void setLayout(std::unique_ptr<Layout> l) { layout = std::move(l); }

    /// @brief Depth-first search for a descendant by name (and type), nullptr if none.
    Widget* findWidget(const std::string& n);
    template <typename T>
    T* find(const std::string& n) {
        return dynamic_cast<T*>(findWidget(n));
    }

    Widget* hitTest(float x, float y) override;
    Rect contentArea(const Rect& absRect) const override { return absRect.inset(padding); }
    void arrangeChildren(const Rect& absRect) override;
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;

protected:
    /// @brief Renders the visible children at the content origin of `absRect` (with the
    /// content clip when clipContent is set). Shared by all container subclasses.
    void renderChildren(Batch2D& b, const Theme& th, const Rect& absRect) const;
};

/// @brief No layout: children keep their rect (absolute positioning in content coords).
class FreeLayout : public Layout {
public:
    void arrange(Container&, Rect) override {}
};

/// @brief Horizontal row: children get their preferred width (stretch shares the rest),
/// full cross-axis height, separated by `spacing`, inset by `padding` (in addition to
/// the container's own padding; default 0).
class HBoxLayout : public Layout {
public:
    float spacing = 6.f;
    float padding = 0.f;
    void arrange(Container& c, Rect area) override;
};

/// @brief Vertical column (see HBoxLayout).
class VBoxLayout : public Layout {
public:
    float spacing = 6.f;
    float padding = 0.f;
    void arrange(Container& c, Rect area) override;
};

/// @brief Row-major grid with `columns` columns. Cell height = `rowHeight` when > 0,
/// else the area is divided evenly between the rows.
class GridLayout : public Layout {
public:
    int columns = 1;
    float spacing = 6.f;
    float padding = 0.f;
    float rowHeight = 0.f;
    void arrange(Container& c, Rect area) override;
};

} // namespace fuhglgraphics::ui
