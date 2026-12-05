// Unit tests for ui::MenuBar, ui::ContextMenu and ui::TextArea. Pure CPU (no GL). ASCII-only.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/ui/menu.hpp>
#include <fuhglgraphics/ui/text_area.hpp>
#include <fuhglgraphics/ui/ui_root.hpp>

#include <cmath>
#include <string>

using namespace fuhglgraphics::ui;

namespace {

bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }

Event keyEv(int key, int mods = 0) {
    Event e;
    e.type = EventType::Key;
    e.key = key;
    e.keyDown = true;
    e.modifiers = mods;
    return e;
}
Event charEv(const char* t) {
    Event e;
    e.type = EventType::Char;
    e.text = t;
    return e;
}
Event mouse(float x, float y, bool down, bool button, MouseButton b = MouseButton::Left) {
    Event e;
    e.type = button ? EventType::MouseButton : EventType::MouseMove;
    e.x = x;
    e.y = y;
    e.down = down;
    e.button = b;
    return e;
}
void click(UiRoot& u, float x, float y, MouseButton b = MouseButton::Left) {
    u.dispatch(mouse(x, y, false, false));
    u.dispatch(mouse(x, y, true, true, b));
    u.dispatch(mouse(x, y, false, true, b));
}

void menuTests() {
    UiRoot u;
    u.setSize(400, 300);
    auto& bar = u.root.add<MenuBar>();
    bar.rect = {0.f, 0.f, 400.f, 22.f};
    std::string log;
    MenuList& file = bar.addMenu("File");
    file.add("New", [&] { log += "new;"; }, "Ctrl+N");
    file.addSeparator();
    MenuItem& dis = file.add("Save", [&] { log += "save;"; });
    dis.enabled = false;
    MenuItem& chk = file.add("Grid", [&] { log += "grid;"; });
    chk.checkable = true;
    MenuList& edit = bar.addMenu("Edit");
    edit.add("Undo", [&] { log += "undo;"; });
    u.layout();

    CHECK(bar.menuCount() == 2 && bar.openMenu() == -1 && !bar.popupOpen());
    const Rect t0 = bar.titleRect(0), t1 = bar.titleRect(1);
    CHECK(t0.w > 0.f && near(t1.x, t0.right()) && bar.titleAt(t1.x + 2.f, 5.f) == 1);

    // open File: popup appears below the title
    click(u, t0.x + 3.f, 5.f);
    CHECK(bar.openMenu() == 0 && bar.popupOpen());
    u.layout(); // collects the popup
    const Rect pr = bar.popupRect();
    CHECK(near(pr.x, t0.x) && near(pr.y, bar.abs.bottom()) && pr.h > 40.f);

    // hovering another title switches the menu
    u.dispatch(mouse(t1.x + 3.f, 5.f, false, false));
    CHECK(bar.openMenu() == 1);
    u.dispatch(mouse(t0.x + 3.f, 5.f, false, false));
    CHECK(bar.openMenu() == 0);

    // item rows: New (index 0), separator, Save (disabled), Grid
    const float rowY = pr.y + 2.f + file.itemHeight * 0.5f;
    CHECK(file.itemAt(pr, pr.x + 5.f, rowY) == 0);
    CHECK(file.itemAt(pr, pr.x + 5.f, pr.y + 2.f + file.itemHeight + 2.f) == -1); // separator
    click(u, pr.x + 5.f, rowY);
    CHECK(log == "new;" && bar.openMenu() == -1);

    // disabled item: nothing happens, menu stays open
    click(u, t0.x + 3.f, 5.f);
    u.layout();
    const float saveY = pr.y + 2.f + file.itemHeight + file.separatorHeight + file.itemHeight * 0.5f;
    click(u, pr.x + 5.f, saveY);
    CHECK(log == "new;" && bar.openMenu() == 0);

    // checkable item toggles
    const float gridY = saveY + file.itemHeight;
    click(u, pr.x + 5.f, gridY);
    CHECK(log == "new;grid;" && chk.checked);
    click(u, t0.x + 3.f, 5.f);
    u.layout();
    click(u, pr.x + 5.f, gridY);
    CHECK(!chk.checked);

    // keyboard: Down skips separator + disabled items, Enter runs, Right switches menu
    log.clear();
    click(u, t0.x + 3.f, 5.f);
    u.layout();
    u.dispatch(keyEv(KeyDown));
    CHECK(bar.hoverItem() == 0);
    u.dispatch(keyEv(KeyDown));
    CHECK(bar.hoverItem() == 3); // 1 = separator, 2 = disabled
    u.dispatch(keyEv(KeyDown));
    CHECK(bar.hoverItem() == 0); // wraps
    u.dispatch(keyEv(KeyRight));
    CHECK(bar.openMenu() == 1);
    u.dispatch(keyEv(KeyDown));
    u.dispatch(keyEv(KeyEnter));
    CHECK(log == "undo;" && bar.openMenu() == -1);

    // Esc and click elsewhere close the popup
    click(u, t0.x + 3.f, 5.f);
    u.layout();
    CHECK(bar.openMenu() == 0);
    u.dispatch(keyEv(KeyEscape));
    CHECK(bar.openMenu() == -1);
    click(u, t0.x + 3.f, 5.f);
    click(u, 300.f, 200.f);
    CHECK(bar.openMenu() == -1);
}

void contextMenuTests() {
    UiRoot u;
    u.setSize(200, 120);
    auto& cm = u.root.add<ContextMenu>();
    int hits = 0;
    cm.list.add("Delete", [&] { ++hits; });
    cm.list.add("Rename");
    u.layout();
    CHECK(!cm.isOpen() && !cm.popupOpen());
    cm.openAt(190.f, 115.f, 200.f, 120.f); // clamped into the window
    u.layout();
    const Rect pr = cm.popupRect();
    CHECK(cm.popupOpen() && pr.right() <= 200.01f && pr.bottom() <= 120.01f && pr.x >= 0.f);
    click(u, pr.x + 4.f, pr.y + 2.f + cm.list.itemHeight * 0.5f);
    CHECK(hits == 1 && !cm.isOpen());
    cm.openAt(10.f, 10.f);
    u.layout();
    click(u, 150.f, 100.f); // click outside closes without running anything
    CHECK(!cm.isOpen() && hits == 1);
}

void textAreaTests() {
    UiRoot u;
    u.setSize(300, 200);
    auto& ta = u.root.add<TextArea>();
    ta.rect = {0.f, 0.f, 200.f, 100.f};
    u.layout();
    u.focus(&ta);
    std::string clip;
    ta.clipboardGet = [&] { return clip; };
    ta.clipboardSet = [&](const std::string& s) { clip = s; };

    u.dispatch(charEv("ab"));
    u.dispatch(keyEv(KeyEnter));
    u.dispatch(charEv("cde"));
    CHECK(ta.text.get() == "ab\ncde" && ta.lineCount() == 2 && ta.lineOf(ta.caret) == 1 && ta.columnOf(ta.caret) == 3);

    // Up keeps the column (clamped to the shorter line), Down restores it
    u.dispatch(keyEv(KeyUp));
    CHECK(ta.lineOf(ta.caret) == 0 && ta.columnOf(ta.caret) == 2);
    u.dispatch(keyEv(KeyDown));
    CHECK(ta.lineOf(ta.caret) == 1 && ta.columnOf(ta.caret) == 3);
    // Home / End / Ctrl+Home
    u.dispatch(keyEv(KeyHome));
    CHECK(ta.columnOf(ta.caret) == 0);
    u.dispatch(keyEv(KeyEnd));
    CHECK(ta.columnOf(ta.caret) == 3);
    u.dispatch(keyEv(KeyHome, ModCtrl));
    CHECK(ta.caret == 0);

    // backspace joins lines, delete removes forward
    u.dispatch(keyEv(KeyDown));
    u.dispatch(keyEv(KeyHome));
    u.dispatch(keyEv(KeyBackspace));
    CHECK(ta.text.get() == "abcde" && ta.lineCount() == 1);
    u.dispatch(keyEv(KeyHome));
    u.dispatch(keyEv(KeyDelete));
    CHECK(ta.text.get() == "bcde");

    // selection: Shift+Right x2, copy, cut, paste
    u.dispatch(keyEv(KeyRight, ModShift));
    u.dispatch(keyEv(KeyRight, ModShift));
    CHECK(ta.hasSelection() && ta.selectedText() == "bc");
    u.dispatch(keyEv('c', ModCtrl));
    CHECK(clip == "bc");
    u.dispatch(keyEv('x', ModCtrl));
    CHECK(ta.text.get() == "de");
    clip = "X\r\nY\tZ";
    u.dispatch(keyEv('v', ModCtrl)); // CRLF -> LF, tab -> 4 spaces
    CHECK(ta.text.get() == "X\nY    Zde" && ta.lineCount() == 2);
    u.dispatch(keyEv('a', ModCtrl));
    CHECK(ta.selectedText() == ta.text.get());
    u.dispatch(charEv("q")); // replaces the selection
    CHECK(ta.text.get() == "q");

    // mouse: click places the caret, drag selects (8x8 glyphs, font scale from theme)
    ta.text.set("hello\nworld");
    u.layout();
    const float cw = ta.font().cell(), lh = ta.lineStep();
    const Rect in = ta.abs.inset(4.f);
    u.dispatch(mouse(in.x + cw * 2.2f, in.y + lh * 1.5f, false, false));
    u.dispatch(mouse(in.x + cw * 2.2f, in.y + lh * 1.5f, true, true));
    CHECK(ta.lineOf(ta.caret) == 1 && ta.columnOf(ta.caret) == 2);
    u.dispatch(mouse(in.x + cw * 4.f, in.y + lh * 0.5f, false, false));
    CHECK(ta.hasSelection() && ta.selectedText() == "o\nwo");
    u.dispatch(mouse(in.x + cw * 4.f, in.y + lh * 0.5f, false, true));

    // setCaret clamps to the line
    ta.setCaret(0, 99);
    CHECK(ta.caret == 5);
    ta.setCaret(99, 1);
    CHECK(ta.lineOf(ta.caret) == 1 && ta.columnOf(ta.caret) == 1);

    // word jumps
    ta.text.set("foo bar_baz  qux");
    ta.setCaret(0, 0);
    u.dispatch(keyEv(KeyRight, ModCtrl));
    CHECK(ta.columnOf(ta.caret) == 3);
    u.dispatch(keyEv(KeyRight, ModCtrl));
    CHECK(ta.columnOf(ta.caret) == 11);
    u.dispatch(keyEv(KeyLeft, ModCtrl));
    CHECK(ta.columnOf(ta.caret) == 4);

    // UTF-8: one cursor step per code point
    ta.text.set("a\xC3\xA4" "b");
    ta.setCaret(0, 0);
    u.dispatch(keyEv(KeyRight));
    u.dispatch(keyEv(KeyRight));
    CHECK(ta.caret == 3 && ta.columnOf(ta.caret) == 2);
    u.dispatch(keyEv(KeyBackspace));
    CHECK(ta.text.get() == "ab");

    // scrolling: many lines, wheel, caret visibility
    ta.clear();
    for (int i = 0; i < 40; ++i) ta.append("line " + std::to_string(i));
    u.layout();
    CHECK(ta.lineCount() == 40 && ta.maxScrollY() > 0.f);
    Event w;
    w.type = EventType::Wheel;
    w.x = 10.f;
    w.y = 10.f;
    w.wheelDelta = -1.f;
    u.dispatch(w);
    CHECK(ta.scrollY > 0.f);
    ta.setCaret(39, 0);
    CHECK(near(ta.scrollY, ta.maxScrollY(), 1.f));
    ta.setCaret(0, 0);
    CHECK(ta.scrollY == 0.f);
}

void logViewTests() {
    UiRoot u;
    u.setSize(300, 200);
    auto& ta = u.root.add<TextArea>();
    ta.rect = {0.f, 0.f, 200.f, 80.f};
    ta.readOnly = true;
    ta.stickToBottom = true;
    ta.maxLines = 50;
    u.layout();
    u.focus(&ta);
    for (int i = 0; i < 200; ++i) ta.append("log " + std::to_string(i));
    CHECK(ta.lineCount() == 50);
    CHECK(ta.text.get().rfind("log 150", 0) == 0); // oldest kept line
    CHECK(near(ta.scrollY, ta.maxScrollY(), 1.f) && ta.scrollY > 0.f);
    // read-only: typing and deleting do nothing, selection + copy still work
    const std::string before = ta.text.get();
    u.dispatch(charEv("zzz"));
    u.dispatch(keyEv(KeyBackspace));
    u.dispatch(keyEv(KeyEnter));
    CHECK(ta.text.get() == before);
    std::string clip;
    ta.clipboardSet = [&](const std::string& s) { clip = s; };
    u.dispatch(keyEv('a', ModCtrl));
    u.dispatch(keyEv('c', ModCtrl));
    CHECK(clip == before);
    // scrolled up: new lines must not yank the view down
    Event w;
    w.type = EventType::Wheel;
    w.x = 10.f;
    w.y = 10.f;
    w.wheelDelta = 5.f;
    u.dispatch(w);
    const float y = ta.scrollY;
    CHECK(y < ta.maxScrollY() - 1.f);
    ta.append("new line");
    CHECK(near(ta.scrollY, y, 1.f + ta.lineStep())); // only the trimmed line shifts it
}

} // namespace

void runUiMenuTextAreaTests() {
    menuTests();
    contextMenuTests();
    textAreaTests();
    logViewTests();
}
