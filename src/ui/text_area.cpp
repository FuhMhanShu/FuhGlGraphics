// G41 2D UI layer: TextArea (see text_area.hpp).

#include <fuhglgraphics/ui/text_area.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::ui {

namespace {

bool isCont(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }
std::size_t nextCp(const std::string& s, std::size_t i) {
    if (i >= s.size()) return s.size();
    ++i;
    while (i < s.size() && isCont(s[i])) ++i;
    return i;
}
std::size_t prevCp(const std::string& s, std::size_t i) {
    if (i == 0) return 0;
    --i;
    while (i > 0 && isCont(s[i])) --i;
    return i;
}
bool wordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || (static_cast<unsigned char>(c) & 0x80); }
std::size_t wordLeft(const std::string& s, std::size_t i) {
    while (i > 0 && s[i - 1] != '\n' && !wordChar(s[i - 1])) --i;
    while (i > 0 && wordChar(s[i - 1])) --i;
    return i;
}
std::size_t wordRight(const std::string& s, std::size_t i) {
    while (i < s.size() && s[i] != '\n' && !wordChar(s[i])) ++i;
    while (i < s.size() && wordChar(s[i])) ++i;
    return i;
}
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

/// '\r\n' / '\r' -> '\n', tabs -> 4 spaces, other control characters dropped.
std::string sanitize(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (c == '\r') {
            out += '\n';
            if (i + 1 < in.size() && in[i + 1] == '\n') ++i;
        } else if (c == '\t') {
            out += "    ";
        } else if (c == '\n' || static_cast<unsigned char>(c) >= 0x20) {
            out += c;
        }
    }
    return out;
}

} // namespace

TextArea::TextArea() {
    focusable = true;
    sizeHint.prefW = 240.f;
    sizeHint.prefH = 120.f;
    text.onChanged().connect([this] {
        dirty_ = true;
        const std::size_t n = text.get().size();
        auto fix = [this, n](std::size_t& i) {
            i = std::min(i, n);
            while (i > 0 && i < n && isCont(text.get()[i])) --i;
        };
        fix(caret);
        fix(anchor);
        scrollY = clampf(scrollY, 0.f, maxScrollY());
    });
}

void TextArea::rebuild() const {
    if (!dirty_) return;
    starts_.assign(1, 0);
    const std::string& s = text.get();
    for (std::size_t i = 0; i < s.size(); ++i)
        if (s[i] == '\n') starts_.push_back(i + 1);
    dirty_ = false;
}

int TextArea::lineCount() const {
    rebuild();
    return static_cast<int>(starts_.size());
}

int TextArea::lineOf(std::size_t byte) const {
    rebuild();
    auto it = std::upper_bound(starts_.begin(), starts_.end(), byte);
    return static_cast<int>(it - starts_.begin()) - 1;
}

std::size_t TextArea::lineEnd(int line) const {
    rebuild();
    return line + 1 < static_cast<int>(starts_.size()) ? starts_[static_cast<std::size_t>(line) + 1] - 1 : text.get().size();
}

int TextArea::columnOf(std::size_t byte) const {
    rebuild();
    const std::string& s = text.get();
    byte = std::min(byte, s.size());
    int col = 0;
    for (std::size_t i = starts_[static_cast<std::size_t>(lineOf(byte))]; i < byte; i = nextCp(s, i)) ++col;
    return col;
}

std::size_t TextArea::byteAt(int line, int column) const {
    rebuild();
    line = std::max(0, std::min(line, lineCount() - 1));
    const std::string& s = text.get();
    const std::size_t end = lineEnd(line);
    std::size_t i = starts_[static_cast<std::size_t>(line)];
    for (int c = 0; c < column && i < end; ++c) i = nextCp(s, i);
    return std::min(i, end);
}

Rect TextArea::inner() const {
    const float sb = theme ? theme->scrollbarWidth : 6.f;
    Rect r = abs.inset(4.f);
    r.w = std::max(0.f, r.w - sb);
    return r;
}

float TextArea::maxScrollY() const {
    return std::max(0.f, contentHeight() - inner().h);
}

void TextArea::ensureCaretVisible() {
    const Rect in = inner();
    if (in.w <= 0.f || in.h <= 0.f) return;
    const float lh = lineStep(), cw = font().cell();
    const float top = static_cast<float>(lineOf(caret)) * lh;
    if (top < scrollY) scrollY = top;
    if (top + lh > scrollY + in.h) scrollY = top + lh - in.h;
    scrollY = clampf(scrollY, 0.f, maxScrollY());
    const float cx = static_cast<float>(columnOf(caret)) * cw;
    if (cx < scrollX) scrollX = cx;
    if (cx + cw > scrollX + in.w) scrollX = cx + cw - in.w;
    scrollX = std::max(0.f, scrollX);
}

void TextArea::moveCaret(std::size_t to, bool extend, bool keepCol) {
    caret = std::min(to, text.get().size());
    if (!extend) anchor = caret;
    if (!keepCol) preferredCol_ = -1;
    ensureCaretVisible();
}

void TextArea::setCaret(int line, int column, bool extend) {
    moveCaret(byteAt(line, column), extend);
}

void TextArea::selectAll() {
    anchor = 0;
    caret = text.get().size();
}

void TextArea::deleteSelection() {
    if (!hasSelection() || readOnly) return;
    std::string s = text.get();
    const std::size_t a = selStart();
    s.erase(a, selEnd() - a);
    caret = anchor = a;
    text.set(s);
}

void TextArea::insert(const std::string& raw) {
    if (readOnly) return;
    const std::string t = sanitize(raw);
    if (t.empty() && !hasSelection()) return;
    std::string s = text.get();
    const std::size_t a = selStart();
    s.erase(a, selEnd() - a);
    s.insert(a, t);
    caret = anchor = a + t.size();
    preferredCol_ = -1;
    text.set(s);
    ensureCaretVisible();
}

void TextArea::append(const std::string& line) {
    const bool atBottom = scrollY >= maxScrollY() - 1.f;
    std::string s = text.get();
    if (!s.empty()) s += '\n';
    s += sanitize(line);
    std::size_t removed = 0;
    if (maxLines > 0) {
        int lines = 1;
        for (char c : s) lines += c == '\n';
        for (int drop = lines - static_cast<int>(maxLines); drop > 0; --drop) {
            const std::size_t nl = s.find('\n', removed);
            if (nl == std::string::npos) break;
            removed = nl + 1;
        }
        if (removed) s.erase(0, removed);
    }
    caret = caret >= removed ? caret - removed : 0;
    anchor = anchor >= removed ? anchor - removed : 0;
    text.set(s);
    if (stickToBottom && atBottom) scrollToBottom();
}

std::size_t TextArea::byteAtXY(float x, float y) const {
    const Rect in = inner();
    const float lh = lineStep(), cw = font().cell();
    const int line = static_cast<int>(std::floor((y - in.y + scrollY) / lh));
    const int col = static_cast<int>(std::floor((x - in.x + scrollX) / cw + 0.5f));
    return byteAt(line, std::max(0, col));
}

void TextArea::moveVertical(int lines, bool extend) {
    if (preferredCol_ < 0) preferredCol_ = columnOf(caret);
    const int target = std::max(0, std::min(lineCount() - 1, lineOf(caret) + lines));
    if (lines != 0 && target == lineOf(caret)) { // at the first/last line: jump to the line edge
        moveCaret(lines < 0 ? 0 : text.get().size(), extend);
        return;
    }
    moveCaret(byteAt(target, preferredCol_), extend, true);
}

bool TextArea::onEvent(const Event& e) {
    if (!enabled) return false;
    const bool shift = (e.modifiers & ModShift) != 0;
    const bool ctrl = (e.modifiers & ModCtrl) != 0;
    const float lh = lineStep();
    if (e.type == EventType::Wheel) {
        const float ms = maxScrollY();
        if (ms <= 0.f) return false;
        scrollY = clampf(scrollY - e.wheelDelta * 3.f * lh, 0.f, ms);
        return true;
    }
    if (e.type == EventType::MouseButton && e.button == MouseButton::Left) {
        if (e.down && containsAbs(e.x, e.y)) {
            dragging_ = true;
            moveCaret(byteAtXY(e.x, e.y), shift);
            return true;
        }
        if (!e.down && dragging_) {
            dragging_ = false;
            return true;
        }
        return false;
    }
    if (e.type == EventType::MouseMove && dragging_) {
        moveCaret(byteAtXY(e.x, e.y), true);
        return true;
    }
    if (!focused) return false;
    if (e.type == EventType::Char && !e.text.empty()) {
        if (ctrl || readOnly) return false;
        insert(e.text);
        return true;
    }
    if (e.type != EventType::Key || !e.keyDown) return false;
    const std::string& s = text.get();
    const int pageLines = std::max(1, static_cast<int>(inner().h / lh) - 1);
    switch (e.key) {
    case KeyEnter:
        if (readOnly) return false;
        insert("\n");
        return true;
    case KeyBackspace:
        if (readOnly) return false;
        if (hasSelection()) deleteSelection();
        else if (caret > 0) {
            anchor = ctrl ? wordLeft(s, caret) : prevCp(s, caret);
            deleteSelection();
        }
        ensureCaretVisible();
        return true;
    case KeyDelete:
        if (readOnly) return false;
        if (hasSelection()) deleteSelection();
        else if (caret < s.size()) {
            anchor = ctrl ? wordRight(s, caret) : nextCp(s, caret);
            std::swap(caret, anchor);
            deleteSelection();
        }
        ensureCaretVisible();
        return true;
    case KeyLeft:
        if (!shift && hasSelection() && !ctrl) moveCaret(selStart(), false);
        else moveCaret(ctrl ? wordLeft(s, caret) : prevCp(s, caret), shift);
        return true;
    case KeyRight:
        if (!shift && hasSelection() && !ctrl) moveCaret(selEnd(), false);
        else moveCaret(ctrl ? wordRight(s, caret) : nextCp(s, caret), shift);
        return true;
    case KeyUp: moveVertical(-1, shift); return true;
    case KeyDown: moveVertical(+1, shift); return true;
    case KeyPageUp: moveVertical(-pageLines, shift); return true;
    case KeyPageDown: moveVertical(+pageLines, shift); return true;
    case KeyHome: moveCaret(ctrl ? 0 : byteAt(lineOf(caret), 0), shift); return true;
    case KeyEnd: moveCaret(ctrl ? s.size() : lineEnd(lineOf(caret)), shift); return true;
    default: break;
    }
    if (ctrl) {
        const int k = e.key >= 'A' && e.key <= 'Z' ? e.key - 'A' + 'a' : e.key;
        if (k == 'a') {
            selectAll();
            return true;
        }
        if ((k == 'c' || k == 'x') && hasSelection()) {
            if (clipboardSet) clipboardSet(selectedText());
            if (k == 'x') deleteSelection();
            return true;
        }
        if (k == 'v' && !readOnly) {
            if (clipboardGet) insert(clipboardGet());
            return true;
        }
    }
    return false;
}

fuhgl::math::Vec2 TextArea::desiredSize() const {
    return {sizeHint.prefW, std::max(sizeHint.prefH, font().lineHeight() + 10.f)};
}

void TextArea::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
    const Font f = font();
    const float cw = f.cell(), lh = lineStep();
    b.fillRect(r, enabled ? (readOnly ? th.panelBg : th.controlBg) : th.controlDisabled, nullptr, {}, th.cornerRadius);
    b.outlineRect(r, focused ? th.accent : th.border, focused ? th.borderWidth + 0.5f : th.borderWidth, th.cornerRadius);
    const float sb = th.scrollbarWidth;
    Rect in = r.inset(4.f);
    in.w = std::max(0.f, in.w - sb);
    b.pushScissor(in);
    rebuild();
    const std::string& s = text.get();
    const int n = lineCount();
    const int first = std::max(0, static_cast<int>(std::floor(scrollY / lh)));
    const int last = std::min(n - 1, static_cast<int>(std::floor((scrollY + in.h) / lh)));
    const std::size_t a = selStart(), z = selEnd();
    for (int i = first; i <= last; ++i) {
        const std::size_t ls = starts_[static_cast<std::size_t>(i)], le = lineEnd(i);
        const float ty = in.y + static_cast<float>(i) * lh - scrollY;
        const float tx = in.x - scrollX;
        if (a != z && z >= ls && a <= le) { // selection part on this line (a selected newline adds one cell)
            const std::size_t s0 = std::max(a, ls), s1 = std::min(z, le);
            const float x0 = tx + static_cast<float>(columnOf(s0)) * cw;
            float x1 = tx + static_cast<float>(columnOf(s1)) * cw;
            if (z > le) x1 += cw * 0.5f;
            b.fillRect({x0, ty, std::max(x1 - x0, 1.f), lh}, th.selection);
        }
        b.text(f, Font::toGlyphs(s.substr(ls, le - ls)), tx, ty + 1.f, enabled ? th.text : th.textDisabled);
    }
    if (focused && !readOnly && std::fmod(time, 1.f) < 0.55f) {
        const float cx = std::round(in.x - scrollX + static_cast<float>(columnOf(caret)) * cw);
        const float cy = in.y + static_cast<float>(lineOf(caret)) * lh - scrollY;
        b.line(cx, cy, cx, cy + lh, th.text, 1.f);
    }
    b.popScissor();
    const float ms = std::max(0.f, static_cast<float>(n) * lh - in.h);
    if (ms > 0.f) { // scrollbar indicator
        const float trackH = r.h - 4.f;
        const float thumbH = std::max(16.f, trackH * in.h / (static_cast<float>(n) * lh));
        const float y = r.y + 2.f + (trackH - thumbH) * clampf(scrollY, 0.f, ms) / ms;
        b.fillRect({r.right() - sb - 3.f, y, sb, thumbH}, th.scrollbar, nullptr, {}, sb * 0.5f);
    }
}

} // namespace fuhglgraphics::ui
