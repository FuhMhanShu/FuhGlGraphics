// Unit tests for the UI <-> Window glue (ui/window_input.hpp): key translation, modifier
// tracking, Unicode text, mouse/wheel routing, cursor kinds, unhandled-event hook. No window
// or GL needed \u2014 the on*() entry points are driven directly.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/ui/ui_root.hpp>
#include <fuhglgraphics/ui/widgets.hpp>
#include <fuhglgraphics/ui/window_input.hpp>

#include <string>
#include <vector>

using namespace fuhglgraphics::ui;
using fuhgl::Action;
using WKey = fuhgl::Key;

void runUiWindowInputTests() {
    // key translation
    CHECK(toUiKey(WKey::A) == 'A' && toUiKey(WKey::Z) == 'Z' && toUiKey(WKey::Digit0) == '0' && toUiKey(WKey::Digit9) == '9');
    CHECK(toUiKey(WKey::Enter) == KeyEnter && toUiKey(WKey::Backspace) == KeyBackspace && toUiKey(WKey::Tab) == KeyTab);
    CHECK(toUiKey(WKey::Delete) == KeyDelete && toUiKey(WKey::Home) == KeyHome && toUiKey(WKey::End) == KeyEnd);
    CHECK(toUiKey(WKey::PageUp) == KeyPageUp && toUiKey(WKey::PageDown) == KeyPageDown && toUiKey(WKey::Escape) == KeyEscape);
    CHECK(toUiKey(WKey::Space) == ' ' && toUiKey(WKey::Left) == KeyLeft && toUiKey(WKey::Down) == KeyDown);
    CHECK(toUiKey(WKey::LeftShift) == 0 && toUiKey(WKey::F5) == 0 && toUiKey(WKey::Unknown) == 0);
    CHECK(toWindowCursor(CursorKind::IBeam) == fuhgl::CursorShape::IBeam && toWindowCursor(CursorKind::Arrow) == fuhgl::CursorShape::Arrow);

    UiRoot ui;
    ui.setSize(400, 200);
    auto& edit = ui.root.add<LineEdit>();
    edit.rect = {10.f, 10.f, 300.f, 24.f};
    auto& button = ui.root.add<Button>();
    button.rect = {10.f, 60.f, 100.f, 24.f};
    int clicks = 0;
    button.clicked.connect([&] { ++clicks; });
    ui.layout();
    ui.focus(&edit);

    WindowInput in(ui);
    std::vector<Event> unhandled;
    in.onUnhandled = [&](const Event& e) { unhandled.push_back(e); };

    // typed text incl. non-ASCII code points reaches the focused LineEdit as UTF-8
    for (char32_t c : std::u32string(U"H\u00E9\u20AC\U0001F600")) in.onChar(c);
    CHECK(edit.text.get() == "H\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");
    CHECK(edit.caret == edit.text.get().size());

    // modifiers: Shift+Home selects, Ctrl+A selects all, Ctrl is not text
    in.onKey(WKey::LeftShift, Action::Press);
    CHECK(in.modifiers() == ModShift);
    in.onKey(WKey::Home, Action::Press);
    in.onKey(WKey::Home, Action::Release);
    in.onKey(WKey::LeftShift, Action::Release);
    CHECK(in.modifiers() == ModNone && edit.hasSelection() && edit.selectedText() == edit.text.get());
    in.onKey(WKey::Right, Action::Press); // collapses the selection to the end
    CHECK(!edit.hasSelection());
    in.onKey(WKey::LeftControl, Action::Press);
    in.onKey(WKey::A, Action::Press);
    in.onChar(U'a'); // some platforms still send the character: Ctrl+<letter> must not insert it
    in.onKey(WKey::LeftControl, Action::Release);
    CHECK(edit.selectedText() == edit.text.get() && edit.text.get().find('a') == std::string::npos);
    in.onKey(WKey::Backspace, Action::Press);
    CHECK(edit.text.get().empty());
    in.onKey(WKey::Backspace, Action::Repeat); // auto-repeat counts as a key down: nothing left to delete, no crash
    CHECK(edit.text.get().empty());

    // clipboard wiring (set by attach(); here through the UiRoot hooks the LineEdit uses after focus())
    std::string clip;
    ui.clipboardSet = [&](const std::string& t) { clip = t; };
    ui.clipboardGet = [&] { return clip; };
    ui.focus(nullptr);
    ui.focus(&edit);
    in.onChar(U'x');
    in.onChar(U'y');
    in.onKey(WKey::LeftControl, Action::Press);
    in.onKey(WKey::A, Action::Press);
    in.onKey(WKey::C, Action::Press);
    in.onKey(WKey::End, Action::Press);
    in.onKey(WKey::V, Action::Press);
    in.onKey(WKey::LeftControl, Action::Release);
    CHECK(clip == "xy" && edit.text.get() == "xyxy");

    // pointer scale: window units -> UI logical pixels (HiDPI x2 window, UI scale 1)
    in.setPointerScale(2.f, 2.f);
    in.onCursorPos(5.0, 30.0); // -> (10, 60): on the button
    CHECK(ui.hovered() == &button && button.cursorKind() == CursorKind::Hand);
    in.onMouseButton(fuhgl::MouseButton::Left, Action::Press);
    in.onMouseButton(fuhgl::MouseButton::Left, Action::Release);
    CHECK(clicks == 1);
    in.setPointerScale(1.f, 1.f);
    in.onCursorPos(20.0, 20.0);
    CHECK(ui.hovered() == &edit && edit.cursorKind() == CursorKind::IBeam);
    button.enabled = false;
    CHECK(button.cursorKind() == CursorKind::Arrow);
    button.enabled = true;

    // events no widget consumes go to the application hook
    unhandled.clear();
    in.onCursorPos(300.0, 150.0); // empty root space
    in.onMouseButton(fuhgl::MouseButton::Right, Action::Press);
    in.onMouseButton(fuhgl::MouseButton::Right, Action::Release);
    in.onScroll(0.0, 1.0);
    bool sawRightPress = false, sawWheel = false;
    for (const Event& e : unhandled) {
        sawRightPress |= e.type == EventType::MouseButton && e.button == MouseButton::Right && e.down;
        sawWheel |= e.type == EventType::Wheel && e.wheelDelta == 1.f;
    }
    CHECK(sawRightPress && sawWheel);
}
