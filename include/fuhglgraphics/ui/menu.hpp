#pragma once

/// @file menu.hpp
/// @brief G41 UI: MenuBar (File/Edit/... with drop-down popups) and ContextMenu (right-click
/// popup). Both are widgets that use the UiRoot popup mechanism (drawn on top, closed by a click
/// elsewhere or Esc). Items carry an action callback, optional shortcut text and check marks;
/// separators and disabled items are supported. One menu level (no sub-menus yet).

#include "widget.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::ui {

struct MenuItem {
    std::string text;
    std::string shortcut;      ///< right-aligned hint text, e.g. "Ctrl+S" (display only)
    std::function<void()> action;
    bool separator = false;
    bool enabled = true;
    bool checkable = false;
    bool checked = false;      ///< toggled automatically on activation when checkable
};

/// @brief An ordered list of items + shared metrics/rendering for the popups.
class MenuList {
public:
    std::vector<MenuItem> items;
    float itemHeight = 20.f;
    float separatorHeight = 7.f;
    float padX = 8.f;
    float checkWidth = 16.f;

    MenuItem& add(const std::string& text, std::function<void()> action = nullptr, const std::string& shortcut = "");
    void addSeparator();
    /// @brief Popup size for the given font.
    fuhgl::math::Vec2 size(const Font& f) const;
    /// @brief Item index at an absolute point inside the popup rect `r` (-1 = none / separator).
    int itemAt(const Rect& r, float x, float y) const;
    /// @brief Next enabled non-separator item from `from` in direction dir (+1/-1), wrapping; -1 if none.
    int step(int from, int dir) const;
    void render(Batch2D& b, const Theme& th, const Font& f, const Rect& r, int hover) const;
    /// @brief Toggles checkable items and runs the action. False for separators / disabled / invalid.
    bool activate(int i);
};

/// @brief Horizontal menu bar. Click a title to open its drop-down; while one is open, hovering
/// another title switches. Keys (when focused and open): Up/Down, Enter, Left/Right.
class MenuBar : public Widget {
public:
    float titlePadding = 10.f;

    MenuBar();
    /// @brief Adds a menu; the reference stays valid for the lifetime of the bar.
    MenuList& addMenu(const std::string& title);
    int menuCount() const { return static_cast<int>(menus_.size()); }
    MenuList* menu(int i) { return i >= 0 && i < menuCount() ? &menus_[static_cast<std::size_t>(i)]->list : nullptr; }
    /// @brief Applies `fn` to every menu title and every item text/shortcut-free label (translation).
    template <class Fn>
    void mapTexts(Fn fn) {
        for (auto& m : menus_) {
            fn(m->title);
            for (auto& it : m->list.items) fn(it.text);
        }
    }
    int openMenu() const { return open_; }
    void open(int i);
    int hoverItem() const { return hoverItem_; }
    /// @brief Absolute rect of a title (valid after layout()).
    Rect titleRect(int i) const;
    int titleAt(float x, float y) const;

    CursorKind cursorKind() const override { return CursorKind::Arrow; }
    bool onEvent(const Event& e) override;
    fuhgl::math::Vec2 desiredSize() const override;
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;

    bool popupOpen() const override { return open_ >= 0 && !menus_[static_cast<std::size_t>(open_)]->list.items.empty(); }
    Rect popupRect() const override;
    void renderPopup(Batch2D& b, const Theme& th) const override;
    void closePopup() override { open(-1); }
    void onFocusChanged(bool focusIn) override;

private:
    struct Menu {
        std::string title;
        MenuList list;
    };
    std::vector<std::unique_ptr<Menu>> menus_;
    int open_ = -1;
    int hoverItem_ = -1;
    float titleW(int i) const;
};

/// @brief Right-click popup. Place it anywhere in the tree (it has no visual of its own) and call
/// openAt() from the application's right-click handler.
class ContextMenu : public Widget {
public:
    MenuList list;

    ContextMenu();
    /// @brief Opens the popup at an absolute position, kept inside [0,boundsW] x [0,boundsH]
    /// (pass 0 to skip clamping).
    void openAt(float x, float y, float boundsW = 0.f, float boundsH = 0.f);
    bool isOpen() const { return open_; }
    int hoverItem() const { return hoverItem_; }

    bool onEvent(const Event& e) override;
    void render(Batch2D&, const Theme&, float, float) const override {}

    bool popupOpen() const override { return open_ && !list.items.empty(); }
    Rect popupRect() const override;
    void renderPopup(Batch2D& b, const Theme& th) const override;
    void closePopup() override { open_ = false; hoverItem_ = -1; }

private:
    bool open_ = false;
    float x_ = 0.f, y_ = 0.f, bw_ = 0.f, bh_ = 0.f;
    int hoverItem_ = -1;
};

} // namespace fuhglgraphics::ui
