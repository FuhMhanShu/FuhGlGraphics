#include "fuhglgraphics/ui/window_input.hpp"

#include <string>

namespace fuhglgraphics::ui {

namespace {

void appendUtf8(std::string& out, char32_t cp) {
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

} // namespace

int toUiKey(fuhgl::Key key) {
    using K = fuhgl::Key;
    switch (key) {
        case K::Escape: return KeyEscape;
        case K::Space: return KeySpace;
        case K::Enter: return KeyEnter;
        case K::Backspace: return KeyBackspace;
        case K::Tab: return KeyTab;
        case K::Delete: return KeyDelete;
        case K::Left: return KeyLeft;
        case K::Right: return KeyRight;
        case K::Up: return KeyUp;
        case K::Down: return KeyDown;
        case K::Home: return KeyHome;
        case K::End: return KeyEnd;
        case K::PageUp: return KeyPageUp;
        case K::PageDown: return KeyPageDown;
        default: break;
    }
    const int k = static_cast<int>(key);
    if (k >= static_cast<int>(K::A) && k <= static_cast<int>(K::Z)) return 'A' + (k - static_cast<int>(K::A));
    if (k >= static_cast<int>(K::Digit0) && k <= static_cast<int>(K::Digit9)) return '0' + (k - static_cast<int>(K::Digit0));
    return 0;
}

fuhgl::CursorShape toWindowCursor(CursorKind kind) {
    switch (kind) {
        case CursorKind::IBeam: return fuhgl::CursorShape::IBeam;
        case CursorKind::Hand: return fuhgl::CursorShape::Hand;
        case CursorKind::ResizeHorizontal: return fuhgl::CursorShape::ResizeHorizontal;
        case CursorKind::ResizeVertical: return fuhgl::CursorShape::ResizeVertical;
        case CursorKind::ResizeAll: return fuhgl::CursorShape::ResizeAll;
        default: return fuhgl::CursorShape::Arrow;
    }
}

void WindowInput::attach(fuhgl::Window& window) {
    detach();
    window_ = &window;
    window.setCursorPosCallback([this](double x, double y) { onCursorPos(x, y); });
    window.setMouseButtonCallback([this](fuhgl::MouseButton b, fuhgl::Action a) { onMouseButton(b, a); });
    window.setScrollCallback([this](double dx, double dy) { onScroll(dx, dy); });
    window.setKeyCallback([this](fuhgl::Key k, fuhgl::Action a) { onKey(k, a); });
    window.setCharCallback([this](char32_t c) { onChar(c); });
    window.setResizeCallback([this](int, int) { syncScale(); });
    ui_->clipboardGet = [this]() { return window_ ? window_->clipboardText() : std::string(); };
    ui_->clipboardSet = [this](const std::string& t) { if (window_) window_->setClipboardText(t); };
    syncScale();
}

void WindowInput::detach() {
    if (!window_) return;
    window_->setCursorPosCallback(nullptr);
    window_->setMouseButtonCallback(nullptr);
    window_->setScrollCallback(nullptr);
    window_->setKeyCallback(nullptr);
    window_->setCharCallback(nullptr);
    window_->setResizeCallback(nullptr);
    ui_->clipboardGet = nullptr;
    ui_->clipboardSet = nullptr;
    window_ = nullptr;
    shown_ = -1;
}

void WindowInput::syncScale() {
    if (!window_) return;
    const int fbW = window_->framebufferWidth(), fbH = window_->framebufferHeight();
    if (onResize) onResize(fbW, fbH);
    ui_->setSize(fbW, fbH);
    // pointer coordinates arrive in screen units: -> framebuffer pixels -> logical (/ ui scale)
    const float ws = static_cast<float>(window_->width() > 0 ? window_->width() : 1);
    const float hs = static_cast<float>(window_->height() > 0 ? window_->height() : 1);
    const float us = ui_->scale > 0.f ? ui_->scale : 1.f;
    sx_ = static_cast<float>(fbW) / ws / us;
    sy_ = static_cast<float>(fbH) / hs / us;
}

void WindowInput::deliver(const Event& e) {
    if (!ui_->dispatch(e) && onUnhandled) onUnhandled(e);
}

void WindowInput::onCursorPos(double x, double y) {
    x_ = static_cast<float>(x) * sx_;
    y_ = static_cast<float>(y) * sy_;
    Event e;
    e.type = EventType::MouseMove;
    e.x = x_;
    e.y = y_;
    e.modifiers = mods_;
    deliver(e);
}

void WindowInput::onMouseButton(fuhgl::MouseButton b, fuhgl::Action a) {
    if (a == fuhgl::Action::Repeat) return;
    Event e;
    e.type = EventType::MouseButton;
    e.x = x_;
    e.y = y_;
    e.button = b == fuhgl::MouseButton::Left ? MouseButton::Left : b == fuhgl::MouseButton::Right ? MouseButton::Right : MouseButton::Middle;
    e.down = a == fuhgl::Action::Press;
    e.modifiers = mods_;
    deliver(e);
}

void WindowInput::onScroll(double, double dy) {
    Event e;
    e.type = EventType::Wheel;
    e.x = x_;
    e.y = y_;
    e.wheelDelta = static_cast<float>(dy);
    e.modifiers = mods_;
    deliver(e);
}

void WindowInput::onKey(fuhgl::Key key, fuhgl::Action action) {
    using K = fuhgl::Key;
    const bool down = action != fuhgl::Action::Release;
    // modifier tracking (the events themselves are not forwarded)
    switch (key) {
        case K::LeftShift: shiftL_ = down; break;
        case K::RightShift: shiftR_ = down; break;
        case K::LeftControl: ctrlL_ = down; break;
        case K::RightControl: ctrlR_ = down; break;
        case K::LeftAlt: altL_ = down; break;
        case K::RightAlt: altR_ = down; break;
        default: break;
    }
    mods_ = ((ctrlL_ || ctrlR_) ? ModCtrl : 0) | ((shiftL_ || shiftR_) ? ModShift : 0) | ((altL_ || altR_) ? ModAlt : 0);
    const int code = toUiKey(key);
    if (code == 0) return;
    Event e;
    e.type = EventType::Key;
    e.key = code;
    e.keyDown = down;
    e.modifiers = mods_;
    e.x = x_;
    e.y = y_;
    deliver(e);
}

void WindowInput::onChar(char32_t cp) {
    Event e;
    e.type = EventType::Char;
    appendUtf8(e.text, cp);
    e.modifiers = mods_;
    e.x = x_;
    e.y = y_;
    deliver(e);
}

void WindowInput::update() {
    if (!window_) return;
    const Widget* h = ui_->hovered();
    const CursorKind kind = h && h->effectivelyEnabled() ? h->cursorKind() : CursorKind::Arrow;
    if (static_cast<int>(kind) != shown_) {
        shown_ = static_cast<int>(kind);
        window_->setCursorShape(toWindowCursor(kind));
    }
}

} // namespace fuhglgraphics::ui
