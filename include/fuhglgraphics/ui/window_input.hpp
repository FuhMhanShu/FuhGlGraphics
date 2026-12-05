#pragma once

/// @file window_input.hpp
/// @brief G41 UI <-> fuhgl::Window: translates the window's native callbacks (mouse, wheel,
/// keys, typed text, resize) into ui::Event and feeds UiRoot::dispatch(); wires the system
/// clipboard into UiRoot and applies the hovered widget's cursor shape. Qt-free — the glue
/// the Qt-free editor (Editor 2.0) and any game UI use instead of writing their own.
///
/// attach() takes over the window's key / mouse / cursor / scroll / char / resize callbacks
/// (the application keeps its own by using the hooks below). The on*() methods are public so
/// tests and MCP-driven input can feed events without a window.

#include "input.hpp"
#include "ui_root.hpp"

#include <fuhgl/window.hpp>

#include <functional>

#ifndef FUHGL_WINDOW_TEXT_F52
#error "FuhGLCore F52 (Window text input / clipboard / cursor shapes) is required — update FuhGLCore"
#endif

namespace fuhglgraphics::ui {

/// @brief fuhgl::Key -> UI key code (ASCII for letters/digits/space, ui::Key* for specials);
/// 0 for keys the UI has no code for (modifiers, F-keys).
int toUiKey(fuhgl::Key key);
/// @brief ui::CursorKind -> window cursor shape.
fuhgl::CursorShape toWindowCursor(CursorKind kind);

class WindowInput {
public:
    explicit WindowInput(UiRoot& ui) : ui_(&ui) {}
    WindowInput(const WindowInput&) = delete;
    WindowInput& operator=(const WindowInput&) = delete;
    ~WindowInput() { detach(); }

    /// @brief Connects `window` to the UI: callbacks, clipboard (UiRoot::clipboardGet/Set) and
    /// the initial size (setSize(framebuffer)). Replaces the window's callbacks.
    void attach(fuhgl::Window& window);
    /// @brief Removes the callbacks and the clipboard hooks again.
    void detach();
    bool attached() const { return window_ != nullptr; }

    /// @brief Call once per frame after pollEvents(): applies the cursor shape of the hovered
    /// widget (only calls the window when the shape changed).
    void update();

    // --- application hooks ---------------------------------------------------------------
    /// @brief Called with every event the UI did NOT consume (3D view navigation, shortcuts).
    std::function<void(const Event&)> onUnhandled;
    /// @brief Called with the window's resize before the UI size is updated (optional).
    std::function<void(int fbWidth, int fbHeight)> onResize;

    // --- translation entry points (also usable without a window) -----------------------------
    void onCursorPos(double x, double y);
    void onMouseButton(fuhgl::MouseButton b, fuhgl::Action a);
    void onScroll(double dx, double dy);
    void onKey(fuhgl::Key key, fuhgl::Action action);
    void onChar(char32_t codepoint);
    /// @brief Window-space (screen coordinates) -> UI logical pixels; identity when no window.
    void setPointerScale(float sx, float sy) { sx_ = sx; sy_ = sy; }
    int modifiers() const { return mods_; }

private:
    UiRoot* ui_;
    fuhgl::Window* window_ = nullptr;
    float x_ = 0.f, y_ = 0.f; ///< last pointer position in UI logical pixels
    float sx_ = 1.f, sy_ = 1.f;
    int mods_ = ModNone;
    int shown_ = -1;          ///< last cursor shape applied to the window
    bool shiftL_ = false, shiftR_ = false, ctrlL_ = false, ctrlR_ = false, altL_ = false, altR_ = false;

    void deliver(const Event& e);
    void syncScale();
};

} // namespace fuhglgraphics::ui
