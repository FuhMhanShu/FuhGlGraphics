#pragma once

/// @file containers.hpp
/// @brief G41 UI: layout containers for the editor shell - TabView (tab bar + one visible page)
/// and SplitView (two panes with a draggable divider; nest them for docking-style layouts).

#include "binding.hpp"
#include "widget.hpp"

#include <string>
#include <utility>
#include <vector>

namespace fuhglgraphics::ui {

/// @brief Tab bar + pages. Every child is a page; `titles[i]` labels page i; only the current
/// page is visible/laid out (the view manages the pages' `visible` flag).
class TabView : public Container {
public:
    std::vector<std::string> titles;
    Property<int> current{0};
    float tabHeight = 22.f;
    float tabPadding = 10.f; ///< horizontal padding inside a tab header

    TabView();
    /// @brief Appends a page of type T (default: Container) with its tab title.
    template <typename T = Container, typename... Args>
    T& addPage(const std::string& title, Args&&... args) {
        titles.push_back(title);
        return add<T>(std::forward<Args>(args)...);
    }
    int pageCount() const { return static_cast<int>(children.size()); }
    Widget* page(int i) { return i >= 0 && i < pageCount() ? children[static_cast<std::size_t>(i)].get() : nullptr; }
    /// @brief Tab header rect (absolute) or an empty rect for an invalid index.
    Rect tabRect(int i) const;
    /// @brief Tab index under an absolute point (-1 = none).
    int tabAt(float x, float y) const;

    Rect contentArea(const Rect& absRect) const override;
    void arrangeChildren(const Rect& absRect) override;
    Widget* hitTest(float x, float y) override;
    bool onEvent(const Event& e) override;
    CursorKind cursorKind() const override { return CursorKind::Hand; }
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;

private:
    float titleW(int i) const;
};

/// @brief Two panes (the first two children) separated by a draggable divider.
class SplitView : public Container {
public:
    bool vertical = false;     ///< false: panes side by side (vertical divider); true: stacked
    float ratio = 0.5f;        ///< share of the first pane in the space left after the divider
    float handle = 6.f;        ///< divider thickness in pixels
    float minFirst = 40.f, minSecond = 40.f;
    Signal changed;            ///< fired while the divider is dragged

    SplitView();
    Widget* first() const { return children.size() > 0 ? children[0].get() : nullptr; }
    Widget* second() const { return children.size() > 1 ? children[1].get() : nullptr; }
    /// @brief Divider rect (absolute, valid after layout()).
    Rect handleRect() const;
    bool dragging() const { return dragging_; }

    void arrangeChildren(const Rect& absRect) override;
    Widget* hitTest(float x, float y) override;
    bool onEvent(const Event& e) override;
    CursorKind cursorKind() const override { return vertical ? CursorKind::ResizeVertical : CursorKind::ResizeHorizontal; }
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;

private:
    float firstSize_ = 0.f; ///< pixels of the first pane after the last layout
    bool dragging_ = false;
    void dragTo(float absX, float absY);
};

} // namespace fuhglgraphics::ui
