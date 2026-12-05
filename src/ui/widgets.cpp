// G41 2D UI layer: widget implementations (pure CPU logic; render() queues into Batch2D).

#include <fuhglgraphics/ui/widgets.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fuhglgraphics::ui {

namespace {

float clamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// --- UTF-8 helpers (byte offsets that always sit on code point boundaries) ---
bool isCont(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }
std::size_t prevCp(const std::string& s, std::size_t i) {
    if (i == 0) return 0;
    --i;
    while (i > 0 && isCont(s[i])) --i;
    return i;
}
std::size_t nextCp(const std::string& s, std::size_t i) {
    if (i >= s.size()) return s.size();
    ++i;
    while (i < s.size() && isCont(s[i])) ++i;
    return i;
}
std::size_t cpCount(const std::string& s) {
    std::size_t n = 0;
    for (const char c : s) n += isCont(c) ? 0u : 1u;
    return n;
}
/// Single-line input text: drops control characters (incl. newlines), keeps UTF-8.
std::string sanitizeLine(const std::string& t) {
    std::string out;
    out.reserve(t.size());
    for (const char c : t) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u == '\t') out += ' ';
        else if (u >= 32 && u != 127) out += c;
    }
    return out;
}
/// Same color, alpha scaled by k (state tints without touching rgb).
fuhgl::math::Vec4 alphaMul(fuhgl::math::Vec4 c, float k) {
    c.w = clamp01(c.w * k);
    return c;
}

bool isSpaceAt(const std::string& s, std::size_t i) { return i < s.size() && s[i] == ' '; }
std::size_t wordLeft(const std::string& s, std::size_t i) {
    while (i > 0 && isSpaceAt(s, prevCp(s, i))) i = prevCp(s, i);
    while (i > 0 && !isSpaceAt(s, prevCp(s, i))) i = prevCp(s, i);
    return i;
}
std::size_t wordRight(const std::string& s, std::size_t i) {
    while (i < s.size() && !isSpaceAt(s, i)) i = nextCp(s, i);
    while (i < s.size() && isSpaceAt(s, i)) i = nextCp(s, i);
    return i;
}

bool isActivateKey(const Event& e) {
    return e.type == EventType::Key && e.keyDown && (e.key == KeySpace || e.key == KeyEnter);
}

// Shared left-click handling of the "press inside, release inside" controls.
// Returns 1 = activate, 0 = handled (no action), -1 = not handled.
int clickLogic(Widget& w, const Event& e) {
    if (e.type != EventType::MouseButton || e.button != MouseButton::Left) return -1;
    if (e.down && w.containsAbs(e.x, e.y)) {
        w.pressed = true;
        return 0;
    }
    if (!e.down && w.pressed) {
        w.pressed = false;
        return w.containsAbs(e.x, e.y) ? 1 : 0;
    }
    return -1;
}

// Small chevron (v) used by ComboBox.
void chevron(Batch2D& b, float cx, float cy, float s, const fuhgl::math::Vec4& c) {
    b.line(cx - s, cy - s * 0.5f, cx, cy + s * 0.5f, c, 1.5f);
    b.line(cx, cy + s * 0.5f, cx + s, cy - s * 0.5f, c, 1.5f);
}

} // namespace

// ------------------------------------------------------------------------------ Label

std::vector<std::string> Label::lines(float width) const {
    const Font f = font();
    if (wrap && width > 0.f) return f.wrap(text.get(), width);
    std::vector<std::string> out;
    std::string cur;
    for (const char c : text.get()) {
        if (c == '\n') {
            out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    out.push_back(cur);
    return out;
}

fuhgl::math::Vec2 Label::desiredSize() const {
    const Font f = font();
    const fuhgl::math::Vec2 m = f.measure(text.get());
    if (!wrap) return {std::max(m.x, sizeHint.prefW), std::max(m.y, sizeHint.prefH)};
    const float w = rect.w > 0.f ? rect.w : sizeHint.prefW;
    if (w <= 0.f) return m;
    const float h = static_cast<float>(lines(w).size()) * f.lineHeight();
    return {std::min(m.x, w), std::max(h, sizeHint.prefH)};
}

void Label::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const Font f = font();
    const float ax = ox + rect.x, ay = oy + rect.y;
    const std::vector<std::string> ls = lines(rect.w);
    const float lh = f.lineHeight();
    const fuhgl::math::Vec4 c = color.w > 0.f ? color : (enabled ? th.text : th.textDisabled);
    float y = ay + (rect.h - lh * static_cast<float>(ls.size())) * 0.5f;
    for (const std::string& l : ls) {
        const float lw = f.measure(l).x;
        float tx = ax;
        if (align == Align::Center) tx = ax + (rect.w - lw) * 0.5f;
        else if (align == Align::Right) tx = ax + rect.w - lw;
        b.text(f, l, tx, y, c);
        y += lh;
    }
}

// ----------------------------------------------------------------------------- Button

Button::Button() {
    focusable = true;
    sizeHint.prefW = 90.f;
    sizeHint.prefH = 24.f;
}

fuhgl::math::Vec2 Button::desiredSize() const {
    const Font f = font();
    const fuhgl::math::Vec2 m = f.measure(text.get());
    return {std::max(sizeHint.prefW, m.x + 16.f), std::max(sizeHint.prefH, m.y + 10.f)};
}

bool Button::onEvent(const Event& e) {
    if (!enabled) return false;
    if (isActivateKey(e) && focused) {
        clicked.emit();
        return true;
    }
    const int r = clickLogic(*this, e);
    if (r == 1) clicked.emit();
    return r >= 0;
}

void Button::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
    b.fillRect(r, controlColor(th, *this), nullptr, {}, th.cornerRadius);
    b.outlineRect(r, focused ? th.accent : th.border, th.borderWidth, th.cornerRadius);
    const Font f = font();
    const fuhgl::math::Vec2 ts = f.measure(text.get());
    const float press = pressed ? 1.f : 0.f; // 1 px "push" while pressed
    b.text(f, text.get(), r.x + (r.w - ts.x) * 0.5f, r.y + (r.h - ts.y) * 0.5f + press,
           enabled ? th.text : th.textDisabled);
}

// --------------------------------------------------------------------------- Checkbox

Checkbox::Checkbox() {
    focusable = true;
    sizeHint.prefH = 20.f;
    checked.onChanged().connect([this] { toggled.emit(); });
}

bool Checkbox::onEvent(const Event& e) {
    if (!enabled) return false;
    if (e.type == EventType::Key && e.keyDown && e.key == KeySpace && focused) {
        activate();
        return true;
    }
    const int r = clickLogic(*this, e);
    if (r == 1) activate();
    return r >= 0;
}

fuhgl::math::Vec2 Checkbox::desiredSize() const {
    const Font f = font();
    return {14.f + 6.f + f.measure(label).x, std::max({f.lineHeight() + 4.f, 18.f, sizeHint.prefH})};
}

void Checkbox::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const float ax = ox + rect.x, ay = oy + rect.y;
    const Font f = font();
    const float box = std::max(6.f, std::min(14.f, rect.h - 4.f));
    const Rect boxR{ax, ay + (rect.h - box) * 0.5f, box, box};
    const bool on = checked.get();
    b.fillRect(boxR, on && enabled ? th.accent : controlColor(th, *this), nullptr, {}, 3.f);
    b.outlineRect(boxR, focused ? th.accent : th.border, th.borderWidth, 3.f);
    if (on) {
        const float m = box * 0.22f;
        b.line(boxR.x + m, boxR.y + box * 0.5f, boxR.x + box * 0.42f, boxR.bottom() - m, th.checkMark, 2.f);
        b.line(boxR.x + box * 0.42f, boxR.bottom() - m, boxR.right() - m, boxR.y + m, th.checkMark, 2.f);
    }
    b.text(f, label, ax + box + 6.f, ay + (rect.h - f.lineHeight()) * 0.5f, enabled ? th.text : th.textDisabled);
}

void RadioButton::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const float ax = ox + rect.x, ay = oy + rect.y;
    const Font f = font();
    const float box = std::max(6.f, std::min(14.f, rect.h - 4.f));
    const float cx = ax + box * 0.5f, cy = ay + rect.h * 0.5f, r = box * 0.5f;
    b.fillCircle(cx, cy, r, controlColor(th, *this));
    b.strokeCircle(cx, cy, r, focused || checked.get() ? th.accent : th.border, th.borderWidth);
    if (checked.get()) b.fillCircle(cx, cy, r * 0.45f, enabled ? th.accent : th.textDisabled);
    b.text(f, label, ax + box + 6.f, ay + (rect.h - f.lineHeight()) * 0.5f, enabled ? th.text : th.textDisabled);
}

RadioGroup::RadioGroup() {
    selected.onChanged().connect([this] { sync(); });
}

int RadioGroup::add(RadioButton& rb) {
    const int idx = static_cast<int>(buttons_.size());
    buttons_.push_back(&rb);
    rb.checked.onChanged().connect([this, idx, &rb] {
        if (rb.checked.get()) selected.set(idx);
    });
    if (rb.checked.get()) selected.set(idx);
    else sync();
    return idx;
}

void RadioGroup::sync() {
    for (std::size_t i = 0; i < buttons_.size(); ++i)
        buttons_[i]->checked.set(static_cast<int>(i) == selected.get());
}

// ----------------------------------------------------------------------------- Slider

Slider::Slider() {
    focusable = true;
    sizeHint.prefW = 120.f;
    sizeHint.prefH = 20.f;
}

float Slider::normalized() const {
    const float range = max - min;
    return range != 0.f ? (value.get() - min) / range : 0.f;
}

void Slider::setValue(float v) {
    const float lo = std::min(min, max), hi = std::max(min, max);
    v = clampf(v, lo, hi);
    if (step > 0.f) v = clampf(min + std::round((v - min) / step) * step, lo, hi);
    value.set(v);
}

void Slider::setFromX(float x) {
    const float usable = abs.w - kHandleW;
    const float n = clamp01(usable > 0.f ? (x - abs.x - kHandleW * 0.5f) / usable : 0.f);
    setValue(min + n * (max - min));
}

bool Slider::onEvent(const Event& e) {
    if (!enabled) return false;
    if (e.type == EventType::MouseButton && e.button == MouseButton::Left) {
        if (e.down && containsAbs(e.x, e.y)) {
            pressed = true;
            setFromX(e.x);
            return true;
        }
        if (!e.down && pressed) {
            pressed = false;
            return true;
        }
    }
    if (e.type == EventType::MouseMove && pressed) {
        setFromX(e.x);
        return true;
    }
    if (e.type == EventType::Wheel && e.wheelDelta != 0.f) {
        setValue(value.get() + (e.wheelDelta > 0.f ? 1.f : -1.f) * keyStep());
        return true;
    }
    if (e.type == EventType::Key && e.keyDown) {
        switch (e.key) {
        case KeyLeft:
        case KeyDown: setValue(value.get() - keyStep()); return true;
        case KeyRight:
        case KeyUp: setValue(value.get() + keyStep()); return true;
        case KeyPageDown: setValue(value.get() - 10.f * keyStep()); return true;
        case KeyPageUp: setValue(value.get() + 10.f * keyStep()); return true;
        case KeyHome: setValue(min); return true;
        case KeyEnd: setValue(max); return true;
        default: break;
        }
    }
    return false;
}

void Slider::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const float ax = ox + rect.x, ay = oy + rect.y;
    const float n = clamp01(normalized());
    const float trackH = 6.f;
    const float usable = std::max(0.f, rect.w - kHandleW);
    const Rect track{ax, ay + (rect.h - trackH) * 0.5f, rect.w, trackH};
    const float hx = ax + usable * n;
    b.fillRect(track, controlColor(th, *this), nullptr, {}, 3.f);
    b.fillRect({track.x, track.y, hx + kHandleW * 0.5f - track.x, trackH}, enabled ? th.accent : th.controlDisabled,
               nullptr, {}, 3.f);
    const Rect handle{hx, ay + 2.f, kHandleW, rect.h - 4.f};
    b.fillRect(handle, enabled ? (pressed || hovered ? th.text : alphaMul(th.text, 0.85f)) : th.textDisabled, nullptr, {}, 3.f);
    if (focused) b.outlineRect(handle.inset(-2.f), th.accent, th.borderWidth, 4.f);
}

// ------------------------------------------------------------------------ ProgressBar

ProgressBar::ProgressBar() {
    sizeHint.prefW = 140.f;
    sizeHint.prefH = 12.f;
}

fuhgl::math::Vec2 ProgressBar::desiredSize() const {
    return {sizeHint.prefW, showText ? std::max(sizeHint.prefH, font().lineHeight() + 4.f) : sizeHint.prefH};
}

void ProgressBar::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
    const float v = clamp01(value.get());
    b.fillRect(r, th.controlBg, nullptr, {}, th.cornerRadius);
    if (v > 0.f) {
        // the fill is clipped instead of shrunk so its rounded right end only appears at 100%
        b.pushScissor({r.x, r.y, r.w * v, r.h});
        b.fillRect(r, enabled ? th.accent : th.controlDisabled, nullptr, {}, th.cornerRadius);
        b.popScissor();
    }
    b.outlineRect(r, th.border, th.borderWidth, th.cornerRadius);
    if (showText) {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(std::lround(v * 100.f)));
        const Font f = font();
        const fuhgl::math::Vec2 ts = f.measure(buf);
        b.text(f, buf, r.x + (r.w - ts.x) * 0.5f, r.y + (r.h - ts.y) * 0.5f, th.text);
    }
}

// --------------------------------------------------------------------------- LineEdit

LineEdit::LineEdit() {
    focusable = true;
    sizeHint.prefW = 160.f;
    sizeHint.prefH = 22.f;
    text.onChanged().connect([this] { clampCaret(); });
}

void LineEdit::clampCaret() {
    const std::string& s = text.get();
    auto fix = [&s](std::size_t& i) {
        if (i > s.size()) i = s.size();
        while (i > 0 && i < s.size() && isCont(s[i])) --i;
    };
    fix(caret);
    fix(anchor);
}

std::string LineEdit::selectedText() const { return text.get().substr(selStart(), selEnd() - selStart()); }

void LineEdit::selectAll() {
    anchor = 0;
    caret = text.get().size();
}

void LineEdit::setText(const std::string& s) {
    text.set(s);
    valid = !validator || validator(s);
}

void LineEdit::deleteSelection() {
    if (!hasSelection()) return;
    std::string s = text.get();
    const std::size_t a = selStart();
    s.erase(a, selEnd() - a);
    caret = anchor = a;
    setText(s);
}

void LineEdit::insert(const std::string& raw) {
    std::string t = sanitizeLine(raw);
    std::string s = text.get();
    const std::size_t a = selStart();
    s.erase(a, selEnd() - a);
    if (maxLength > 0) { // keep only as many code points as still fit
        const std::size_t have = cpCount(s);
        const std::size_t room = have >= maxLength ? 0 : maxLength - have;
        std::size_t cut = 0, n = 0;
        while (cut < t.size() && n < room) {
            cut = nextCp(t, cut);
            ++n;
        }
        t.erase(cut);
    }
    if (t.empty() && selStart() == selEnd()) return;
    s.insert(a, t);
    if (validator && !validator(s)) { // reject invalid edits, flag the error state
        valid = false;
        return;
    }
    caret = anchor = a + t.size();
    text.set(s);
    valid = true;
}

std::string LineEdit::displayText() const {
    if (password) return std::string(cpCount(text.get()), '*');
    std::string g = Font::toGlyphs(text.get());
    std::replace(g.begin(), g.end(), '\n', ' ');
    return g;
}

std::size_t LineEdit::glyphIndex(std::size_t byteIndex) const {
    const std::string head = text.get().substr(0, std::min(byteIndex, text.get().size()));
    return password ? cpCount(head) : Font::toGlyphs(head).size();
}

std::size_t LineEdit::byteIndexAtX(float absX) const {
    const Rect inner = abs.inset(4.f);
    const std::size_t g = font().indexAt(displayText(), absX - inner.x + scrollX_);
    const std::string& s = text.get();
    std::size_t i = 0;
    while (i < s.size() && glyphIndex(i) < g) i = nextCp(s, i);
    return i;
}

void LineEdit::moveCaret(std::size_t to, bool extend) {
    caret = std::min(to, text.get().size());
    if (!extend) anchor = caret;
}

void LineEdit::onFocusChanged(bool focusIn) {
    dragging_ = false;
    if (focusIn) {
        textAtFocus_ = text.get();
        if (selectAllOnFocus) selectAll();
    } else {
        anchor = caret;
        if (valid && text.get() != textAtFocus_) { // commit-on-blur (inspector style editing)
            textAtFocus_ = text.get();
            committed.emit();
        }
    }
}

bool LineEdit::onEvent(const Event& e) {
    if (!enabled) return false;
    const bool shift = (e.modifiers & ModShift) != 0;
    const bool ctrl = (e.modifiers & ModCtrl) != 0;
    if (e.type == EventType::MouseButton && e.button == MouseButton::Left) {
        if (e.down && containsAbs(e.x, e.y)) {
            dragging_ = true;
            moveCaret(byteIndexAtX(e.x), shift);
            return true;
        }
        if (!e.down && dragging_) {
            dragging_ = false;
            return true;
        }
        return false;
    }
    if (e.type == EventType::MouseMove && dragging_) {
        moveCaret(byteIndexAtX(e.x), true);
        return true;
    }
    if (!focused) return false;
    if (e.type == EventType::Char && !e.text.empty()) {
        if (ctrl) return false; // Ctrl+<letter> arrives as a Key event
        insert(e.text);
        return true;
    }
    if (e.type != EventType::Key || !e.keyDown) return false;
    const std::string& s = text.get();
    switch (e.key) {
    case KeyBackspace:
        if (hasSelection()) deleteSelection();
        else if (caret > 0) {
            anchor = ctrl ? wordLeft(s, caret) : prevCp(s, caret);
            deleteSelection();
        }
        return true;
    case KeyDelete:
        if (hasSelection()) deleteSelection();
        else if (caret < s.size()) {
            anchor = ctrl ? wordRight(s, caret) : nextCp(s, caret);
            deleteSelection();
        }
        return true;
    case KeyLeft:
        if (hasSelection() && !shift) moveCaret(selStart(), false);
        else moveCaret(ctrl ? wordLeft(s, caret) : prevCp(s, caret), shift);
        return true;
    case KeyRight:
        if (hasSelection() && !shift) moveCaret(selEnd(), false);
        else moveCaret(ctrl ? wordRight(s, caret) : nextCp(s, caret), shift);
        return true;
    case KeyHome:
        moveCaret(0, shift);
        return true;
    case KeyEnd:
        moveCaret(s.size(), shift);
        return true;
    case KeyEnter:
        textAtFocus_ = text.get(); // an Enter commit also resets the blur baseline
        committed.emit();
        return true;
    default:
        break;
    }
    if (ctrl) {
        const int k = e.key >= 'A' && e.key <= 'Z' ? e.key - 'A' + 'a' : e.key;
        if (k == 'a') {
            selectAll();
            return true;
        }
        if ((k == 'c' || k == 'x') && hasSelection()) {
            if (clipboardSet && !password) clipboardSet(selectedText());
            if (k == 'x') deleteSelection();
            return true;
        }
        if (k == 'v') {
            if (clipboardGet) insert(clipboardGet());
            return true;
        }
    }
    return false;
}

fuhgl::math::Vec2 LineEdit::desiredSize() const {
    return {sizeHint.prefW, std::max(sizeHint.prefH, font().lineHeight() + 10.f)};
}

void LineEdit::updateScroll(float innerW) const {
    const float cw = font().cell();
    const float caretX = static_cast<float>(glyphIndex(caret)) * cw;
    const float textW = static_cast<float>(displayText().size()) * cw;
    if (caretX - scrollX_ > innerW - 1.f) scrollX_ = caretX - innerW + 1.f;
    if (caretX < scrollX_) scrollX_ = caretX;
    scrollX_ = clampf(scrollX_, 0.f, std::max(0.f, textW - innerW + 1.f));
}

void LineEdit::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
    const Font f = font();
    const float cw = f.cell(), lh = f.lineHeight();
    b.fillRect(r, enabled ? (hovered ? th.controlHover : th.controlBg) : th.controlDisabled, nullptr, {},
               th.cornerRadius);
    const fuhgl::math::Vec4 bc = !valid ? th.error : (focused ? th.accent : th.border);
    b.outlineRect(r, bc, focused || !valid ? th.borderWidth + 0.5f : th.borderWidth, th.cornerRadius);
    const Rect inner = r.inset(4.f);
    updateScroll(inner.w);
    b.pushScissor(inner);
    const float ty = inner.y + (inner.h - lh) * 0.5f;
    const float tx = inner.x - scrollX_;
    if (hasSelection()) {
        const float x0 = tx + static_cast<float>(glyphIndex(selStart())) * cw;
        const float x1 = tx + static_cast<float>(glyphIndex(selEnd())) * cw;
        b.fillRect({x0, ty - 1.f, x1 - x0, lh + 2.f}, th.selection);
    }
    if (text.get().empty() && !focused && !placeholder.empty())
        b.text(f, placeholder, inner.x, ty, th.placeholder);
    else
        b.text(f, displayText(), tx, ty, enabled ? th.text : th.textDisabled);
    if (focused && std::fmod(time, 1.f) < 0.55f) {
        const float cx = std::round(tx + static_cast<float>(glyphIndex(caret)) * cw);
        b.line(cx, ty - 1.f, cx, ty + lh + 1.f, th.text, 1.f);
    }
    b.popScissor();
}

// ---------------------------------------------------------------------------- ListBox

ListBox::ListBox() {
    focusable = true;
    sizeHint.prefW = 160.f;
    sizeHint.prefH = 100.f;
}

float ListBox::maxScroll() const {
    return items.empty() ? 0.f : std::max(0.f, static_cast<float>(items.size()) * itemHeight - abs.h);
}

int ListBox::itemAt(float absY) const {
    const float s = std::min(scroll, maxScroll());
    const int idx = static_cast<int>(std::floor((absY - abs.y + s) / itemHeight));
    return idx >= 0 && idx < static_cast<int>(items.size()) ? idx : -1;
}

Rect ListBox::thumbRect() const {
    const float ms = maxScroll();
    if (ms <= 0.f || abs.h <= 0.f) return {};
    const float contentH = static_cast<float>(items.size()) * itemHeight;
    const float thumbH = std::max(16.f, abs.h * abs.h / contentH);
    const float y = abs.y + (abs.h - thumbH) * std::min(scroll, ms) / ms;
    const float w = theme ? theme->scrollbarWidth : 6.f;
    return {abs.right() - w - 2.f, y, w, thumbH};
}

void ListBox::ensureVisible(int i) {
    if (i < 0 || i >= static_cast<int>(items.size())) return;
    const float top = static_cast<float>(i) * itemHeight;
    if (top < scroll) scroll = top;
    if (top + itemHeight > scroll + abs.h) scroll = top + itemHeight - abs.h;
    scroll = clampf(scroll, 0.f, maxScroll());
}

void ListBox::select(int i) {
    if (items.empty()) return;
    i = std::max(0, std::min(i, static_cast<int>(items.size()) - 1));
    selected.set(i);
    ensureVisible(i);
}

bool ListBox::onEvent(const Event& e) {
    if (!enabled) return false;
    const float ms = maxScroll();
    switch (e.type) {
    case EventType::Wheel:
        if (ms <= 0.f) return false; // nothing to scroll: let a parent ScrollArea have it
        scroll = clampf(scroll - e.wheelDelta * itemHeight, 0.f, ms);
        return true;
    case EventType::MouseMove:
        if (draggingThumb_) {
            const Rect t = thumbRect();
            const float range = abs.h - t.h;
            scroll = range > 0.f ? clampf((e.y - dragOffset_ - abs.y) / range * ms, 0.f, ms) : 0.f;
            return true;
        }
        hoverItem_ = containsAbs(e.x, e.y) ? itemAt(e.y) : -1;
        return false;
    case EventType::MouseButton:
        if (e.button != MouseButton::Left) return false;
        if (!e.down) {
            draggingThumb_ = false;
            return true;
        }
        if (!containsAbs(e.x, e.y)) return false;
        if (const Rect t = thumbRect(); !t.empty()) {
            if (t.inset(-2.f).contains(e.x, e.y)) {
                draggingThumb_ = true;
                dragOffset_ = e.y - t.y;
                return true;
            }
            if (e.x >= t.x - 2.f) { // click on the track: page up / down
                scroll = clampf(scroll + (e.y < t.y ? -abs.h : abs.h), 0.f, ms);
                return true;
            }
        }
        if (const int idx = itemAt(e.y); idx >= 0) {
            const bool dbl = idx == lastClickItem_ && time - lastClickTime_ < 0.4f;
            selected.set(idx);
            if (dbl) {
                activated.emit();
                lastClickItem_ = -1;
            } else {
                lastClickItem_ = idx;
                lastClickTime_ = time;
            }
        }
        return true;
    case EventType::Key: {
        if (!e.keyDown || items.empty()) return false;
        const int page = std::max(1, static_cast<int>(abs.h / itemHeight) - 1);
        const int cur = selected.get();
        switch (e.key) {
        case KeyUp: select(cur < 0 ? 0 : cur - 1); return true;
        case KeyDown: select(cur < 0 ? 0 : cur + 1); return true;
        case KeyPageUp: select(cur - page); return true;
        case KeyPageDown: select(cur + page); return true;
        case KeyHome: select(0); return true;
        case KeyEnd: select(static_cast<int>(items.size()) - 1); return true;
        case KeyEnter:
            if (cur >= 0) activated.emit();
            return true;
        default: return false;
        }
    }
    default:
        return false;
    }
}

void ListBox::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
    b.fillRect(r, enabled ? th.controlBg : th.controlDisabled, nullptr, {}, th.cornerRadius);
    b.pushScissor(r.inset(1.f));
    const Font f = font();
    const fuhgl::math::Vec4 tc = enabled ? th.text : th.textDisabled;
    const float s = std::min(scroll, maxScroll());
    const bool bar = maxScroll() > 0.f;
    const float rowW = r.w - 2.f - (bar ? th.scrollbarWidth + 3.f : 0.f);
    const int first = std::max(0, static_cast<int>(s / itemHeight));
    for (int i = first; i < static_cast<int>(items.size()); ++i) {
        const float iy = r.y + static_cast<float>(i) * itemHeight - s;
        if (iy > r.bottom()) break;
        if (i == selected.get())
            b.fillRect({r.x + 1.f, iy, rowW, itemHeight}, focused ? th.selection : alphaMul(th.selection, 0.7f));
        else if (hovered && i == hoverItem_ && enabled)
            b.fillRect({r.x + 1.f, iy, rowW, itemHeight}, th.itemHover);
        b.text(f, items[static_cast<std::size_t>(i)], r.x + 5.f, iy + (itemHeight - f.lineHeight()) * 0.5f, tc);
    }
    if (bar) {
        const float ms = maxScroll();
        const float contentH = static_cast<float>(items.size()) * itemHeight;
        const float thumbH = std::max(16.f, r.h * r.h / contentH);
        const Rect t{r.right() - th.scrollbarWidth - 2.f, r.y + (r.h - thumbH) * s / ms, th.scrollbarWidth, thumbH};
        b.fillRect(t, alphaMul(th.scrollbar, draggingThumb_ ? 1.8f : 1.f), nullptr, {}, th.scrollbarWidth * 0.5f);
    }
    b.popScissor();
    b.outlineRect(r, focused ? th.accent : th.border, th.borderWidth, th.cornerRadius);
}

// --------------------------------------------------------------------------- ComboBox

ComboBox::ComboBox() {
    focusable = true;
    sizeHint.prefW = 140.f;
    sizeHint.prefH = 24.f;
}

void ComboBox::setOpen(bool o) {
    open_ = o && !items.empty();
    hoverItem_ = -1;
    if (open_) { // scroll so the current selection is visible
        const int n = static_cast<int>(items.size());
        const int vis = std::max(1, std::min(maxVisibleItems, n));
        const int sel = std::max(0, selected.get());
        const float maxS = static_cast<float>(n - vis) * itemHeight;
        scroll_ = clampf(static_cast<float>(sel - vis / 2) * itemHeight, 0.f, std::max(0.f, maxS));
    }
}

Rect ComboBox::popupRect() const {
    const int vis = std::max(1, std::min(maxVisibleItems, static_cast<int>(items.size())));
    return {abs.x, abs.bottom() + 2.f, abs.w, static_cast<float>(vis) * itemHeight + 4.f};
}

void ComboBox::onFocusChanged(bool focusIn) {
    if (!focusIn) setOpen(false);
}

fuhgl::math::Vec2 ComboBox::desiredSize() const {
    const Font f = font();
    float w = f.measure(placeholder).x;
    for (const auto& it : items) w = std::max(w, f.measure(it).x);
    return {std::max(sizeHint.prefW, w + 32.f), std::max(sizeHint.prefH, f.lineHeight() + 10.f)};
}

bool ComboBox::onEvent(const Event& e) {
    if (!enabled) return false;
    const int n = static_cast<int>(items.size());
    const Rect pr = popupRect();
    const float maxS = std::max(0.f, static_cast<float>(n) * itemHeight - (pr.h - 4.f));
    auto itemAt = [&](float y) {
        const int i = static_cast<int>(std::floor((y - pr.y - 2.f + scroll_) / itemHeight));
        return i >= 0 && i < n ? i : -1;
    };
    switch (e.type) {
    case EventType::MouseButton:
        if (e.button != MouseButton::Left) return false;
        if (!e.down) {
            pressed = false;
            return true;
        }
        if (popupOpen() && pr.contains(e.x, e.y)) {
            if (const int i = itemAt(e.y); i >= 0) selected.set(i);
            setOpen(false);
            return true;
        }
        if (containsAbs(e.x, e.y)) {
            setOpen(!open_);
            return true;
        }
        return false;
    case EventType::MouseMove:
        hoverItem_ = popupOpen() && pr.contains(e.x, e.y) ? itemAt(e.y) : -1;
        return popupOpen();
    case EventType::Wheel:
        if (popupOpen() && pr.contains(e.x, e.y)) {
            scroll_ = clampf(scroll_ - e.wheelDelta * itemHeight, 0.f, maxS);
            return true;
        }
        return false;
    case EventType::Key: {
        if (!e.keyDown || !focused) return false;
        const int cur = selected.get();
        switch (e.key) {
        case KeySpace:
        case KeyEnter:
            if (open_ && hoverItem_ >= 0) selected.set(hoverItem_);
            setOpen(!open_);
            return true;
        case KeyEscape:
            if (!open_) return false;
            setOpen(false);
            return true;
        case KeyUp:
        case KeyDown: {
            if (n == 0) return true;
            const int next = std::max(0, std::min(n - 1, cur < 0 ? 0 : cur + (e.key == KeyUp ? -1 : 1)));
            selected.set(next);
            const float top = static_cast<float>(next) * itemHeight;
            if (top < scroll_) scroll_ = top;
            if (top + itemHeight > scroll_ + pr.h - 4.f) scroll_ = top + itemHeight - (pr.h - 4.f);
            scroll_ = clampf(scroll_, 0.f, maxS);
            return true;
        }
        default: return false;
        }
    }
    default:
        return false;
    }
}

void ComboBox::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
    b.fillRect(r, controlColor(th, *this), nullptr, {}, th.cornerRadius);
    b.outlineRect(r, focused || open_ ? th.accent : th.border, th.borderWidth, th.cornerRadius);
    const Font f = font();
    const int sel = selected.get();
    const bool has = sel >= 0 && sel < static_cast<int>(items.size());
    b.pushScissor({r.x + 4.f, r.y, r.w - 24.f, r.h});
    b.text(f, has ? items[static_cast<std::size_t>(sel)] : placeholder, r.x + 6.f, r.y + (r.h - f.lineHeight()) * 0.5f,
           !enabled ? th.textDisabled : (has ? th.text : th.placeholder));
    b.popScissor();
    chevron(b, r.right() - 12.f, r.y + r.h * 0.5f, 4.f, enabled ? th.text : th.textDisabled);
}

void ComboBox::renderPopup(Batch2D& b, const Theme& th) const {
    const Rect pr = popupRect();
    b.fillRect(pr.translated(0.f, 2.f), {0.f, 0.f, 0.f, 0.25f}, nullptr, {}, th.cornerRadius); // drop shadow
    b.fillRect(pr, th.panelBg, nullptr, {}, th.cornerRadius);
    b.pushScissor(pr.inset(1.f));
    const Font f = font();
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        const float iy = pr.y + 2.f + static_cast<float>(i) * itemHeight - scroll_;
        if (iy + itemHeight < pr.y || iy > pr.bottom()) continue;
        const Rect row{pr.x + 2.f, iy, pr.w - 4.f, itemHeight};
        if (i == selected.get()) b.fillRect(row, th.selection, nullptr, {}, 2.f);
        else if (i == hoverItem_) b.fillRect(row, th.itemHover, nullptr, {}, 2.f);
        b.text(f, items[static_cast<std::size_t>(i)], row.x + 4.f, iy + (itemHeight - f.lineHeight()) * 0.5f, th.text);
    }
    b.popScissor();
    b.outlineRect(pr, th.border, th.borderWidth, th.cornerRadius);
}

// -------------------------------------------------------------------------- Separator

Separator::Separator() {
    sizeHint.prefW = 7.f;
    sizeHint.prefH = 7.f;
}

void Separator::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
    const float c = vertical ? std::round(r.x + r.w * 0.5f) : std::round(r.y + r.h * 0.5f);
    if (vertical) b.fillRect({c, r.y, 1.f, r.h}, th.border);
    else b.fillRect({r.x, c, r.w, 1.f}, th.border);
}

// ------------------------------------------------------------------------------ Panel

Rect Panel::contentArea(const Rect& absRect) const {
    const float tb = title.empty() ? 0.f : titleBarHeight;
    return {absRect.x + padding, absRect.y + tb + padding, absRect.w - 2.f * padding, absRect.h - tb - 2.f * padding};
}

bool Panel::onEvent(const Event& e) {
    if (!movable || !enabled) return false;
    if (e.type == EventType::MouseButton && e.button == MouseButton::Left) {
        if (e.down && containsAbs(e.x, e.y) && e.y < abs.y + titleBarHeight) {
            dragging_ = true;
            lastX_ = e.x;
            lastY_ = e.y;
            if (auto* p = dynamic_cast<Container*>(parent)) p->raise(*this);
            return true;
        }
        if (!e.down && dragging_) {
            dragging_ = false;
            return true;
        }
    }
    if (e.type == EventType::MouseMove && dragging_) {
        const float dx = e.x - lastX_, dy = e.y - lastY_;
        rect.x += dx;
        rect.y += dy;
        abs = abs.translated(dx, dy);
        lastX_ = e.x;
        lastY_ = e.y;
        return true;
    }
    return false;
}

void Panel::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
    b.fillRect(r.translated(0.f, 2.f), {0.f, 0.f, 0.f, 0.18f}, nullptr, {}, th.cornerRadius + 1.f); // soft shadow
    b.fillRect(r, background.w > 0.f ? background : th.panelBg, nullptr, {}, th.cornerRadius);
    if (!title.empty()) {
        const Rect bar{r.x, r.y, r.w, titleBarHeight};
        if (th.titleBarBg.w > 0.f) { // tint the title bar; the scissor keeps the top corners rounded
            b.pushScissor(bar);
            b.fillRect(r, th.titleBarBg, nullptr, {}, th.cornerRadius);
            b.popScissor();
        }
        const Font f = font();
        b.pushScissor(bar.inset(padding * 0.5f, 0.f));
        b.text(f, title, r.x + padding, r.y + (titleBarHeight - f.lineHeight()) * 0.5f, th.text);
        b.popScissor();
        b.fillRect({r.x + 1.f, r.y + titleBarHeight, r.w - 2.f, 1.f}, th.border);
    }
    renderChildren(b, th, r);
    b.outlineRect(r, th.border, th.borderWidth, th.cornerRadius);
}

// ------------------------------------------------------------------------- ScrollArea

ScrollArea::ScrollArea() {
    clipContent = true;
    layout = std::make_unique<VBoxLayout>();
}

float ScrollArea::maxScroll() const {
    return std::max(0.f, contentH_ - contentArea(abs).h);
}

Rect ScrollArea::contentArea(const Rect& absRect) const {
    const float sb = (theme ? theme->scrollbarWidth : 6.f) + 4.f; // always reserved: no layout feedback loop
    return {absRect.x + padding, absRect.y + padding, absRect.w - 2.f * padding - sb, absRect.h - 2.f * padding};
}

fuhgl::math::Vec2 ScrollArea::childOrigin(const Rect& absRect) const {
    const Rect c = contentArea(absRect);
    return {c.x, c.y - scrollY};
}

void ScrollArea::arrangeChildren(const Rect& absRect) {
    const Rect area = contentArea(absRect);
    if (layout) layout->arrange(*this, area);
    contentH_ = 0.f;
    for (const auto& ch : children)
        if (ch->visible) contentH_ = std::max(contentH_, ch->rect.bottom());
    scrollY = clampf(scrollY, 0.f, std::max(0.f, contentH_ - area.h));
}

Rect ScrollArea::trackRect() const {
    const float w = theme ? theme->scrollbarWidth : 6.f;
    return {abs.right() - w - 3.f, abs.y + 2.f, w, abs.h - 4.f};
}

Rect ScrollArea::thumbRect() const {
    const float ms = maxScroll();
    if (ms <= 0.f) return {};
    const Rect t = trackRect();
    const float viewH = contentArea(abs).h;
    const float thumbH = std::max(16.f, t.h * viewH / contentH_);
    return {t.x, t.y + (t.h - thumbH) * scrollY / ms, t.w, thumbH};
}

void ScrollArea::scrollTo(const Widget& w) {
    if (!isAncestorOf(&w) || &w == this) return;
    const Rect area = contentArea(abs);
    const float top = w.abs.y - area.y + scrollY; // content-relative
    if (top < scrollY) scrollY = top;
    if (top + w.abs.h > scrollY + area.h) scrollY = top + w.abs.h - area.h;
    scrollY = clampf(scrollY, 0.f, maxScroll());
}

Widget* ScrollArea::hitTest(float x, float y) {
    if (!containsAbs(x, y)) return nullptr;
    if (maxScroll() > 0.f && trackRect().inset(-2.f).contains(x, y)) return this;
    return Container::hitTest(x, y);
}

bool ScrollArea::onEvent(const Event& e) {
    if (!enabled) return false;
    const float ms = maxScroll();
    switch (e.type) {
    case EventType::Wheel:
        if (ms <= 0.f) return false;
        scrollY = clampf(scrollY - e.wheelDelta * wheelStep, 0.f, ms);
        return true;
    case EventType::MouseButton: {
        if (e.button != MouseButton::Left) return false;
        if (!e.down) {
            const bool was = draggingThumb_;
            draggingThumb_ = false;
            return was;
        }
        const Rect t = thumbRect();
        if (t.empty() || !trackRect().inset(-2.f).contains(e.x, e.y)) return false;
        if (t.contains(e.x, e.y)) {
            draggingThumb_ = true;
            dragOffset_ = e.y - t.y;
        } else {
            scrollY = clampf(scrollY + (e.y < t.y ? -1.f : 1.f) * contentArea(abs).h, 0.f, ms);
        }
        return true;
    }
    case EventType::MouseMove:
        if (!draggingThumb_) return false;
        {
            const Rect tr = trackRect(), t = thumbRect();
            const float range = tr.h - t.h;
            scrollY = range > 0.f ? clampf((e.y - dragOffset_ - tr.y) / range * ms, 0.f, ms) : 0.f;
        }
        return true;
    case EventType::Key:
        if (!e.keyDown || ms <= 0.f) return false;
        if (e.key == KeyPageUp || e.key == KeyPageDown) {
            scrollY = clampf(scrollY + (e.key == KeyPageUp ? -1.f : 1.f) * contentArea(abs).h, 0.f, ms);
            return true;
        }
        return false;
    default:
        return false;
    }
}

void ScrollArea::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
    if (background.w > 0.f) b.fillRect(r, background, nullptr, {}, th.cornerRadius);
    renderChildren(b, th, r);
    if (maxScroll() > 0.f) {
        const Rect t = thumbRect().translated(r.x - abs.x, r.y - abs.y);
        b.fillRect(t, alphaMul(th.scrollbar, draggingThumb_ ? 1.8f : (hovered ? 1.4f : 1.f)), nullptr, {},
                   th.scrollbarWidth * 0.5f);
    }
}

// ------------------------------------------------------------------------------ Image

void Image::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
    if (!tex) {
        b.fillRect(r, th.controlBg, nullptr, {}, th.cornerRadius);
        return;
    }
    if (!nineSlice) {
        b.fillRect(r, tint, tex, uv, cornerRadius);
        return;
    }
    const float su = clampf(sliceUv, 0.f, 0.5f);
    const float bx = sliceBorder > 0.f ? std::min(sliceBorder, r.w * 0.5f) : r.w / 3.f;
    const float by = sliceBorder > 0.f ? std::min(sliceBorder, r.h * 0.5f) : r.h / 3.f;
    const float u[4] = {uv.x, uv.x + uv.w * su, uv.right() - uv.w * su, uv.right()};
    const float v[4] = {uv.y, uv.y + uv.h * su, uv.bottom() - uv.h * su, uv.bottom()};
    const float x[4] = {r.x, r.x + bx, r.right() - bx, r.right()};
    const float y[4] = {r.y, r.y + by, r.bottom() - by, r.bottom()};
    for (int gy = 0; gy < 3; ++gy)
        for (int gx = 0; gx < 3; ++gx)
            b.fillRect({x[gx], y[gy], x[gx + 1] - x[gx], y[gy + 1] - y[gy]}, tint, tex,
                       {u[gx], v[gy], u[gx + 1] - u[gx], v[gy + 1] - v[gy]}, 0.f);
}

} // namespace fuhglgraphics::ui
