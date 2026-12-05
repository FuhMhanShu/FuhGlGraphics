#pragma once

/// @file widgets.hpp
/// @brief G41 2D UI layer: the widget set — Label, Button, Checkbox, RadioButton (+
/// RadioGroup), Slider, ProgressBar, LineEdit, ListBox, ComboBox, Separator, Panel,
/// ScrollArea, Image. Values live in ui::Property<T> so the backend can bind to them
/// two-way (ui/binding.hpp). Pure CPU logic; render() only queues primitives into a Batch2D.

#include "binding.hpp"
#include "widget.hpp"

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace fuhglgraphics::ui {

/// @brief Control background color by state (disabled > pressed > hovered > normal).
inline fuhgl::math::Vec4 controlColor(const Theme& th, const Widget& w) {
    if (!w.enabled) return th.controlDisabled;
    if (w.pressed) return th.controlPressed;
    if (w.hovered) return th.controlHover;
    return th.controlBg;
}

/// @brief Static text; '\n' starts a new line, `wrap` word-wraps to the widget width.
class Label : public Widget {
public:
    enum class Align { Left, Center, Right } align = Align::Left;
    Property<std::string> text;
    fuhgl::math::Vec4 color{0.f, 0.f, 0.f, 0.f}; ///< w == 0 -> theme.text
    bool wrap = false; ///< word wrap at the widget width (height grows with the line count)

    fuhgl::math::Vec2 desiredSize() const override;
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;

private:
    std::vector<std::string> lines(float width) const;
};

/// @brief Clickable button; clicked fires on mouse-release inside after a press, or on
/// Space/Enter while focused.
class Button : public Widget {
public:
    Property<std::string> text;
    Signal clicked;

    Button();
    CursorKind cursorKind() const override { return enabled ? CursorKind::Hand : CursorKind::Arrow; }
    bool onEvent(const Event& e) override;
    fuhgl::math::Vec2 desiredSize() const override;
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;
};

/// @brief Toggle with a check box; checked is a Property<bool> (bindable), toggled fires
/// on change. Click or Space toggles.
class Checkbox : public Widget {
public:
    Property<bool> checked{false};
    Signal toggled;
    std::string label;

    Checkbox();
    CursorKind cursorKind() const override { return enabled ? CursorKind::Hand : CursorKind::Arrow; }
    bool onEvent(const Event& e) override;
    fuhgl::math::Vec2 desiredSize() const override;
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;

protected:
    /// @brief Click / Space action (Checkbox: toggle, RadioButton: set).
    virtual void activate() { checked.set(!checked.get()); }
};

/// @brief Like Checkbox but a click only ever sets checked = true; drawn as a circle.
/// Use a RadioGroup for the mutual exclusion (or implement it in the model).
class RadioButton : public Checkbox {
public:
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;

protected:
    void activate() override { checked.set(true); }
};

/// @brief Mutual exclusion for RadioButtons, exposed as a bindable index: selected =
/// index of the checked button in add() order (-1 = none). Setting selected checks the
/// matching button and unchecks the others; checking a button updates selected.
/// The group must outlive the buttons' signals (keep it next to the UiRoot).
class RadioGroup {
public:
    Property<int> selected{-1};

    RadioGroup();
    RadioGroup(const RadioGroup&) = delete;
    RadioGroup& operator=(const RadioGroup&) = delete;

    /// @brief Adds a button; returns its index.
    int add(RadioButton& rb);
    std::size_t size() const { return buttons_.size(); }

private:
    std::vector<RadioButton*> buttons_;
    void sync();
};

/// @brief Horizontal slider; value is a Property<float> in [min, max], draggable, wheel,
/// arrow keys (step), PageUp/PageDown (10 steps), Home/End.
class Slider : public Widget {
public:
    float min = 0.f, max = 1.f;
    float step = 0.f;  ///< > 0: values snap to min + k*step; keyboard step (0 -> 5% of the range)
    Property<float> value{0.f};
    static constexpr float kHandleW = 10.f;

    Slider();
    float normalized() const;
    void setValue(float v);   ///< clamps to [min, max] and snaps to `step`
    void setFromX(float x);   ///< maps an absolute cursor x onto [min, max]
    CursorKind cursorKind() const override { return enabled ? CursorKind::Hand : CursorKind::Arrow; }
    bool onEvent(const Event& e) override;
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;

private:
    float keyStep() const { return step > 0.f ? step : (max - min) * 0.05f; }
};

/// @brief Read-only progress bar, value in [0, 1]; optional centered percentage text.
class ProgressBar : public Widget {
public:
    Property<float> value{0.f};
    bool showText = false; ///< draws "NN%" centered

    ProgressBar();
    fuhgl::math::Vec2 desiredSize() const override;
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;
};

/// @brief Single-line text input: caret, mouse/Shift selection, Ctrl+Left/Right word
/// jumps, clipboard (Ctrl+A/C/X/V), validator (rejects invalid edits, error border),
/// placeholder, maxLength, password mode, horizontal scrolling and committed (Enter).
/// Text is UTF-8; caret/anchor are byte offsets on code point boundaries (non-ASCII code
/// points render as '?' with the 8x8 font).
class LineEdit : public Widget {
public:
    Property<std::string> text;
    Signal committed;                                       ///< Enter, or focus lost with a changed text
    std::function<bool(const std::string&)> validator;      ///< false = reject the edit
    bool valid = true;                                      ///< last edit passed the validator
    std::function<std::string()> clipboardGet;             ///< wired to UiRoot's clipboard by focus()
    std::function<void(const std::string&)> clipboardSet;
    std::size_t caret = 0, anchor = 0;                      ///< selection = [selStart, selEnd)
    std::string placeholder;                                ///< shown while empty and unfocused
    std::size_t maxLength = 0;                              ///< max code points (0 = unlimited)
    bool password = false;                                  ///< render '*' per code point
    bool selectAllOnFocus = false;

    LineEdit();
    std::size_t selStart() const { return caret < anchor ? caret : anchor; }
    std::size_t selEnd() const { return caret > anchor ? caret : anchor; }
    bool hasSelection() const { return caret != anchor; }
    std::string selectedText() const;
    void selectAll();
    void deleteSelection();
    void insert(const std::string& t);
    CursorKind cursorKind() const override { return enabled ? CursorKind::IBeam : CursorKind::Arrow; }
    bool onEvent(const Event& e) override;
    void onFocusChanged(bool focusIn) override;
    fuhgl::math::Vec2 desiredSize() const override;
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;

    /// @brief Horizontal scroll in pixels (kept so the caret stays visible).
    float scrollX() const { return scrollX_; }

private:
    mutable float scrollX_ = 0.f;
    bool dragging_ = false;
    std::string textAtFocus_;                  ///< text when focus entered / last commit (commit-on-blur)
    std::string displayText() const;           ///< glyphs as drawn (password -> '*')
    std::size_t glyphIndex(std::size_t byteIndex) const;
    std::size_t byteIndexAtX(float absX) const;
    void moveCaret(std::size_t to, bool extend);
    void setText(const std::string& s);        ///< validates + updates `valid`
    void clampCaret();
    void updateScroll(float innerW) const;
};

/// @brief Selectable list: click / keyboard (Up/Down/PageUp/PageDown/Home/End) selection,
/// wheel + scrollbar (drag) scrolling, hover highlight; activated fires on double click
/// or Enter. selected is a Property<int> (-1 = none).
class ListBox : public Widget {
public:
    std::vector<std::string> items;
    Property<int> selected{-1};
    Signal activated;
    float itemHeight = 18.f;
    float scroll = 0.f; ///< pixels scrolled down

    ListBox();
    float maxScroll() const;
    /// @brief Scrolls so item `i` is fully visible.
    void ensureVisible(int i);
    CursorKind cursorKind() const override { return enabled ? CursorKind::Hand : CursorKind::Arrow; }
    bool onEvent(const Event& e) override;
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;

    int hoveredItem() const { return hoverItem_; }

private:
    int hoverItem_ = -1;
    bool draggingThumb_ = false;
    float dragOffset_ = 0.f;
    float lastClickTime_ = -10.f;
    int lastClickItem_ = -1;
    int itemAt(float absY) const;
    Rect thumbRect() const; ///< absolute; empty when nothing to scroll
    void select(int i);
};

/// @brief Drop-down selection: click (or Space/Enter) opens a popup list drawn above the
/// rest of the UI; Up/Down change the selection, Escape closes. selected is a Property<int>.
class ComboBox : public Widget {
public:
    std::vector<std::string> items;
    Property<int> selected{-1};
    std::string placeholder = "-";  ///< shown when nothing is selected
    float itemHeight = 18.f;
    int maxVisibleItems = 8;

    ComboBox();
    bool isOpen() const { return open_; }
    void setOpen(bool o);
    CursorKind cursorKind() const override { return enabled ? CursorKind::Hand : CursorKind::Arrow; }
    bool onEvent(const Event& e) override;
    void onFocusChanged(bool focusIn) override;
    fuhgl::math::Vec2 desiredSize() const override;
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;

    bool popupOpen() const override { return open_ && !items.empty(); }
    Rect popupRect() const override;
    void renderPopup(Batch2D& b, const Theme& th) const override;
    void closePopup() override { setOpen(false); }

private:
    bool open_ = false;
    int hoverItem_ = -1;
    float scroll_ = 0.f;
};

/// @brief Thin horizontal (or vertical) divider line.
class Separator : public Widget {
public:
    bool vertical = false;
    Separator();
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;
};

/// @brief Titled container panel (background + border + title bar); children are laid out
/// in the content area below the title bar. `movable` panels can be dragged by the title
/// bar (and are raised to the front on click) — use them under a FreeLayout parent.
class Panel : public Container {
public:
    std::string title;
    float titleBarHeight = 18.f;
    bool movable = false;

    Rect contentArea(const Rect& absRect) const override;
    bool onEvent(const Event& e) override;
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;

    bool dragging() const { return dragging_; }

private:
    bool dragging_ = false;
    float lastX_ = 0.f, lastY_ = 0.f;
};

/// @brief Container with vertical scrolling: children are laid out by `layout` at their
/// natural size; content taller than the view scrolls via wheel (also bubbling up from
/// children) or by dragging the scrollbar thumb. Always clips its content.
class ScrollArea : public Container {
public:
    float scrollY = 0.f;
    float wheelStep = 36.f; ///< pixels per wheel notch

    ScrollArea();
    float contentHeight() const { return contentH_; }
    float maxScroll() const;
    /// @brief Scrolls so that `w` (a descendant) is visible.
    void scrollTo(const Widget& w);

    Rect contentArea(const Rect& absRect) const override;
    fuhgl::math::Vec2 childOrigin(const Rect& absRect) const override;
    void arrangeChildren(const Rect& absRect) override;
    Widget* hitTest(float x, float y) override;
    bool onEvent(const Event& e) override;
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;

private:
    float contentH_ = 0.f;
    bool draggingThumb_ = false;
    float dragOffset_ = 0.f;
    Rect thumbRect() const;
    Rect trackRect() const;
};

/// @brief Textured image with tint and UV sub-rect; optional 9-slice: the outer
/// `sliceUv` fraction of the texture on every side is kept at `sliceBorder` pixels
/// on screen (0 = proportional thirds of the widget), the middle stretches.
class Image : public Widget {
public:
    const fuhgl::Texture* tex = nullptr;
    Rect uv{0.f, 0.f, 1.f, 1.f};
    fuhgl::math::Vec4 tint{1.f, 1.f, 1.f, 1.f};
    bool nineSlice = false;
    float sliceUv = 1.f / 3.f;
    float sliceBorder = 0.f;
    float cornerRadius = 0.f;

    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;
};

} // namespace fuhglgraphics::ui
