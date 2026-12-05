#pragma once

/// @file text_area.hpp
/// @brief G41 UI: TextArea - multi-line text editor / log view. Caret + selection (keyboard and
/// mouse), Up/Down with a preferred column, Home/End, PageUp/Down, word jumps, clipboard
/// (Ctrl+A/C/X/V), wheel scrolling, horizontal scrolling (no wrapping). `readOnly` keeps
/// navigation/selection/copy; `append()` + `stickToBottom` + `maxLines` make it a log/chat view.
/// No undo yet.

#include "binding.hpp"
#include "widget.hpp"

#include <functional>
#include <string>
#include <vector>

namespace fuhglgraphics::ui {

class TextArea : public Widget {
public:
    Property<std::string> text;
    bool readOnly = false;
    bool stickToBottom = false;   ///< append() keeps the view at the end while it was at the end
    std::size_t maxLines = 0;     ///< append() drops the oldest lines beyond this (0 = unlimited)
    std::function<std::string()> clipboardGet;  ///< wired to UiRoot's clipboard by focus()
    std::function<void(const std::string&)> clipboardSet;
    std::size_t caret = 0, anchor = 0;          ///< byte offsets; selection = [selStart, selEnd)
    float scrollY = 0.f, scrollX = 0.f;         ///< pixels

    TextArea();

    // --- content ----------------------------------------------------------------------------
    /// @brief Appends a line (a '\n' separates it from existing text).
    void append(const std::string& line);
    void insert(const std::string& s);          ///< replaces the selection (no-op when readOnly)
    void selectAll();
    bool hasSelection() const { return caret != anchor; }
    std::size_t selStart() const { return caret < anchor ? caret : anchor; }
    std::size_t selEnd() const { return caret > anchor ? caret : anchor; }
    std::string selectedText() const { return text.get().substr(selStart(), selEnd() - selStart()); }
    void clear() { text.set(""); caret = anchor = 0; scrollX = scrollY = 0.f; }

    // --- geometry / navigation --------------------------------------------------------------
    int lineCount() const;
    int lineOf(std::size_t byte) const;
    int columnOf(std::size_t byte) const;       ///< code points since the line start
    std::size_t byteAt(int line, int column) const; ///< clamped to the line
    void setCaret(int line, int column, bool extend = false);
    float lineStep() const { return font().lineHeight() + 2.f; } ///< row pitch in pixels
    float contentHeight() const { return static_cast<float>(lineCount()) * lineStep(); }
    float maxScrollY() const;
    void scrollToBottom() { scrollY = maxScrollY(); }
    void ensureCaretVisible();

    CursorKind cursorKind() const override { return CursorKind::IBeam; }
    bool onEvent(const Event& e) override;
    fuhgl::math::Vec2 desiredSize() const override;
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;

private:
    mutable std::vector<std::size_t> starts_; ///< byte offset of every line start
    mutable bool dirty_ = true;
    bool dragging_ = false;
    int preferredCol_ = -1;
    Rect inner() const;
    void rebuild() const;
    std::size_t lineEnd(int line) const;
    std::size_t byteAtXY(float x, float y) const;
    void moveCaret(std::size_t to, bool extend, bool keepCol = false);
    void deleteSelection();
    void moveVertical(int lines, bool extend);
};

} // namespace fuhglgraphics::ui
