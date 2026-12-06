// Unit tests for the G41 2D UI layer (pure CPU — no GL context needed): Rect, Font
// metrics/wrap, Property/Binding (incl. loop-freedom), layouts, hit-testing, event
// dispatch/focus and the widget behaviors (Button, Checkbox, Slider, LineEdit, ListBox),
// plus the second round: UTF-8 glyph mapping, re-entrant signals, content-origin layout,
// keyboard activation, RadioGroup, ComboBox popups, ScrollArea, movable panels, tooltips,
// Shift+Tab, UiRoot::remove and HiDPI scale.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/ui/ui_root.hpp>
#include <fuhglgraphics/ui/widgets.hpp>

#include <string>

using namespace fuhglgraphics::ui;

namespace {

Event mouseMove(float x, float y) {
    Event e;
    e.type = EventType::MouseMove;
    e.x = x;
    e.y = y;
    return e;
}
Event mouseBtn(float x, float y, bool down) {
    Event e;
    e.type = EventType::MouseButton;
    e.x = x;
    e.y = y;
    e.button = MouseButton::Left;
    e.down = down;
    return e;
}
Event wheelEv(float x, float y, float delta) {
    Event e;
    e.type = EventType::Wheel;
    e.x = x;
    e.y = y;
    e.wheelDelta = delta;
    return e;
}
Event keyEv(int key, int mods = 0) {
    Event e;
    e.type = EventType::Key;
    e.key = key;
    e.keyDown = true;
    e.modifiers = mods;
    return e;
}
Event charEv(const std::string& t) {
    Event e;
    e.type = EventType::Char;
    e.text = t;
    return e;
}
Event keyEvShift(int key, int mods = ModShift) { return keyEv(key, mods); }
void click(UiRoot& ui, float x, float y) {
    ui.dispatch(mouseMove(x, y));
    ui.dispatch(mouseBtn(x, y, true));
    ui.dispatch(mouseBtn(x, y, false));
}

} // namespace

void runUiTests() {
    // --- Rect ---
    const Rect r{10.f, 20.f, 100.f, 50.f};
    CHECK(r.contains(10.f, 20.f));
    CHECK(r.contains(109.f, 69.f));
    CHECK(!r.contains(110.f, 70.f));
    CHECK(!r.contains(9.f, 20.f));
    CHECK((r.intersected(Rect{50.f, 40.f, 100.f, 100.f}) == Rect{50.f, 40.f, 60.f, 30.f}));
    CHECK(r.intersected(Rect{200.f, 200.f, 10.f, 10.f}).empty());
    CHECK((r.inset(5.f) == Rect{15.f, 25.f, 90.f, 40.f}));

    // --- Font metrics + wrap ---
    const Font f{2.f};
    CHECK_NEAR(f.cell(), 16.0, 1e-6);
    CHECK_NEAR(f.measure("abcd").x, 64.0, 1e-6);
    CHECK_NEAR(f.lineHeight(), 16.0, 1e-6);
    const auto words = f.wrap("aa bb cc", 3.5f * f.cell()); // 3.5 cells: "aa bb" (5) does not fit
    CHECK(words.size() == 3 && words[0] == "aa" && words[2] == "cc");
    const auto split = f.wrap("abcdef", 2.f * f.cell()); // hard-split overlong word
    CHECK(split.size() == 3 && split[0] == "ab" && split[2] == "ef");
    CHECK(f.wrap("", 100.f).size() == 1);

    // --- Property / Binding ---
    Property<int> a{1}, b{1};
    int fires = 0;
    a.onChanged().connect([&fires] { ++fires; });
    a.set(1);
    CHECK(fires == 0); // no change -> no signal
    a.set(2);
    CHECK(fires == 1 && a.get() == 2);
    bindTwoWay(a, b);
    a.set(5);
    CHECK(b.get() == 5);
    b.set(7);
    CHECK(a.get() == 7);
    CHECK(fires == 3); // set(2), set(5), write-back of b.set(7) — the loop terminates
    Property<std::string> src{"x"}, dst{"?"};
    bindOneWay(src, dst);
    CHECK(dst.get() == "x");
    src.set("y");
    CHECK(dst.get() == "y");
    src.set("z");
    CHECK(dst.get() == "z");

    // --- layouts + hit-testing ---
    UiRoot ui;
    ui.setSize(400, 300);
    auto& panel = ui.root.add<Panel>();
    panel.name = "panel";
    panel.rect = {10.f, 10.f, 220.f, 200.f};
    panel.title = "Settings";
    panel.setLayout(std::make_unique<VBoxLayout>());
    auto& btn = panel.add<Button>();
    btn.name = "ok";
    btn.text = "OK";
    auto& cb = panel.add<Checkbox>();
    cb.name = "opt";
    cb.label = "enable";
    auto& sl = panel.add<Slider>();
    sl.name = "vol";
    auto& le = panel.add<LineEdit>();
    le.name = "name";
    auto& lb = panel.add<ListBox>();
    lb.name = "list";
    lb.items = {"alpha", "beta", "gamma", "delta", "eps", "zeta", "eta", "theta"};
    ui.layout();
    CHECK((panel.abs == Rect{10.f, 10.f, 220.f, 200.f}));
    // VBox: children stacked top-down inside the panel content area, full width
    CHECK(btn.abs.y < cb.abs.y && cb.abs.y < sl.abs.y && sl.abs.y < le.abs.y && le.abs.y < lb.abs.y);
    CHECK(btn.abs.x >= panel.abs.x && btn.abs.right() <= panel.abs.right());
    CHECK(btn.abs.w > 100.f);
    // hit-testing returns the deepest widget
    CHECK(ui.root.hitTest(btn.abs.center().x, btn.abs.center().y) == &btn);
    CHECK(ui.root.hitTest(cb.abs.center().x, cb.abs.center().y) == &cb);
    CHECK(ui.root.hitTest(2.f, 2.f) == &ui.root); // outside the panel -> root

    // --- HBox / Grid ---
    UiRoot ui2;
    ui2.setSize(400, 300);
    auto& row = ui2.root.add<Container>();
    row.rect = {0.f, 0.f, 400.f, 40.f};
    row.setLayout(std::make_unique<HBoxLayout>());
    auto& b1 = row.add<Button>();
    auto& b2 = row.add<Button>();
    b1.sizeHint.prefW = 50.f;
    b2.sizeHint.prefW = 50.f;
    ui2.layout();
    CHECK(b1.abs.right() <= b2.abs.x); // side by side
    UiRoot ui3;
    ui3.setSize(400, 300);
    auto& grid = ui3.root.add<Container>();
    grid.rect = {0.f, 0.f, 400.f, 300.f};
    auto gl = std::make_unique<GridLayout>();
    gl->columns = 2;
    grid.setLayout(std::move(gl));
    auto& g0 = grid.add<Label>();
    auto& g1 = grid.add<Label>();
    auto& g2 = grid.add<Label>();
    ui3.layout();
    CHECK(g1.abs.x > g0.abs.x && g1.abs.y == g0.abs.y); // same row, next column
    CHECK(g2.abs.y > g0.abs.y && g2.abs.x == g0.abs.x); // second row, first column

    // --- Button click + focus ---
    int clicks = 0;
    btn.clicked.connect([&clicks] { ++clicks; });
    click(ui, btn.abs.center().x, btn.abs.center().y);
    CHECK(clicks == 1);
    CHECK(ui.focused() == &btn); // focusable widget got the focus on mouse-down
    click(ui, 2.f, 2.f);         // click on the root background
    CHECK(clicks == 1);          // no click
    CHECK(ui.focused() == nullptr);

    // --- Checkbox + two-way binding to a "backend" property ---
    Property<bool> model{false};
    bindTwoWay(model, cb.checked);
    int toggles = 0;
    cb.toggled.connect([&toggles] { ++toggles; });
    click(ui, cb.abs.center().x, cb.abs.center().y);
    CHECK(cb.checked.get() && model.get() && toggles == 1);
    model.set(false); // backend -> GUI
    CHECK(!cb.checked.get());
    CHECK(toggles == 2);

    // --- Slider drag ---
    ui.dispatch(mouseBtn(sl.abs.x + sl.abs.w * 0.75f, sl.abs.center().y, true));
    ui.dispatch(mouseMove(sl.abs.x + sl.abs.w * 0.75f, sl.abs.center().y));
    ui.dispatch(mouseBtn(sl.abs.x + sl.abs.w * 0.75f, sl.abs.center().y, false));
    CHECK_NEAR(sl.value.get(), 0.75, 0.02);
    ui.dispatch(keyEv(KeyLeft)); // arrows adjust the focused? slider is not focused; dispatch goes to focused (nullptr) — set focus first
    ui.focus(&sl);
    ui.dispatch(keyEv(KeyLeft));
    CHECK(sl.value.get() < 0.75f);

    // --- LineEdit: typing, editing keys, commit, validator ---
    int commits = 0;
    le.committed.connect([&commits] { ++commits; });
    click(ui, le.abs.center().x, le.abs.center().y);
    CHECK(ui.focused() == &le);
    ui.dispatch(charEv("hi"));
    CHECK(le.text.get() == "hi" && le.caret == 2);
    ui.dispatch(keyEv(KeyLeft));
    ui.dispatch(charEv("X"));
    CHECK(le.text.get() == "hXi");
    ui.dispatch(keyEv(KeyBackspace));
    CHECK(le.text.get() == "hi");
    ui.dispatch(keyEv(KeyHome));
    ui.dispatch(keyEv(KeyRight));
    ui.dispatch(keyEv(KeyDelete)); // removes 'i' at caret 1 -> "h"
    CHECK(le.text.get() == "h");
    ui.dispatch(keyEv(KeyEnter));
    CHECK(commits == 1);
    le.validator = [](const std::string& s) { return s.size() <= 3; };
    ui.dispatch(charEv("abcd")); // "habcd" (5) > 3 -> rejected
    CHECK(le.text.get() == "h");
    CHECK(!le.valid);
    ui.dispatch(keyEv(KeyEnd));
    ui.dispatch(keyEv(KeyBackspace));
    ui.dispatch(charEv("ok")); // "ok" passes
    CHECK(le.text.get() == "ok" && le.valid);
    // clipboard via UiRoot callbacks
    std::string clip;
    ui.clipboardSet = [&clip](const std::string& s) { clip = s; };
    ui.focus(&le);
    ui.dispatch(keyEv('a', ModCtrl)); // select all
    ui.dispatch(keyEv('c', ModCtrl)); // copy
    CHECK(clip == "ok");

    // --- ListBox: click select + wheel scroll ---
    ui.dispatch(mouseMove(lb.abs.center().x, lb.abs.y + 1.5f * lb.itemHeight));
    ui.dispatch(mouseBtn(lb.abs.center().x, lb.abs.y + 1.5f * lb.itemHeight, true));
    ui.dispatch(mouseBtn(lb.abs.center().x, lb.abs.y + 1.5f * lb.itemHeight, false));
    CHECK(lb.selected.get() == 1);
    ui.dispatch(wheelEv(lb.abs.center().x, lb.abs.center().y, -1.f)); // wheel down -> scroll down
    CHECK(lb.scroll > 0.f);
    ui.dispatch(wheelEv(lb.abs.center().x, lb.abs.center().y, 100.f));
    CHECK(lb.scroll == 0.f); // clamped at the top

    // --- Tab focus cycling ---
    ui.focus(nullptr);
    ui.dispatch(keyEv(KeyTab));
    CHECK(ui.focused() != nullptr);
    Widget* first = ui.focused();
    ui.dispatch(keyEv(KeyTab));
    CHECK(ui.focused() != nullptr && ui.focused() != first);
    ui.dispatch(keyEv(KeyEscape));
    CHECK(ui.focused() == nullptr);

    // ================= second round: fixes + new features =================

    // --- Font: UTF-8 -> glyphs, multi-line measure, wrap never loops ---
    CHECK(Font::toGlyphs("a\xC3\xA9" "b") == "a?b");   // one '?' per code point, not per byte
    CHECK(Font::toGlyphs("\xC3\xA4\xC3\xB6\xC3\xBC\xC3\x84\xC3\x96\xC3\x9C\xC3\x9F") == std::string("\x01\x02\x03\x04\x05\x06\x07"));
    CHECK(Font::toGlyphs(Font::toGlyphs("Gr\xC3\xBC\xC3\x9F" "e")) == Font::toGlyphs("Gr\xC3\xBC\xC3\x9F" "e")); // idempotent
    CHECK(Font::toGlyphs("x\ty\r") == "x y");          // tab -> space, other controls dropped
    CHECK_NEAR(f.measure("\xE2\x82\xAC").x, 16.0, 1e-6); // euro sign = one glyph cell
    CHECK_NEAR(f.measure("ab\nabcd").x, 64.0, 1e-6);
    CHECK_NEAR(f.measure("ab\nabcd").y, 32.0, 1e-6);
    const auto tiny = f.wrap("abc", 1.f);                // narrower than one glyph: 1 glyph per line
    CHECK(tiny.size() == 3 && tiny[0] == "a");
    const auto nl = f.wrap("a\n\nb", 100.f);
    CHECK(nl.size() == 3 && nl[1].empty());

    // --- Signal: connect/disconnect while emitting is safe ---
    {
        Signal sig;
        int n1 = 0, n2 = 0, n3 = 0;
        int h1 = 0;
        h1 = sig.connect([&] { ++n1; sig.disconnect(h1); }); // one-shot slot
        sig.connect([&] { ++n2; sig.connect([&] { ++n3; }); }); // adds a slot while emitting
        sig.emit();
        CHECK(n1 == 1 && n2 == 1 && n3 == 0); // new slot fires from the next emit on
        sig.emit();
        CHECK(n1 == 1 && n2 == 2 && n3 == 1);
        CHECK(sig.slotCount() == 3);
    }

    // --- layout: children sit in the content area (below the title bar), hidden ones take no space ---
    {
        UiRoot u;
        u.setSize(300, 300);
        auto& p = u.root.add<Panel>();
        p.rect = {20.f, 20.f, 200.f, 200.f};
        p.title = "T";
        p.setLayout(std::make_unique<VBoxLayout>());
        auto& top = p.add<Button>();
        auto& hidden = p.add<Button>();
        hidden.visible = false;
        auto& c = p.add<Button>();
        u.layout();
        CHECK_NEAR(top.abs.y, 20.0 + p.titleBarHeight + p.padding, 1e-4);
        CHECK_NEAR(top.abs.x, 20.0 + p.padding, 1e-4);
        CHECK_NEAR(c.abs.y, top.abs.bottom() + 6.0, 1e-4); // hidden button skipped
        CHECK(u.root.find<Button>("nope") == nullptr);
        c.name = "c";
        CHECK(u.root.find<Button>("c") == &c);
        // stretch shares the rest
        auto& srow = u.root.add<Container>();
        srow.padding = 0.f;
        srow.rect = {0.f, 250.f, 300.f, 30.f};
        srow.setLayout(std::make_unique<HBoxLayout>());
        auto& s1 = srow.add<Label>();
        s1.sizeHint.stretch = 1.f;
        auto& s2 = srow.add<Label>();
        s2.sizeHint.stretch = 2.f;
        u.layout();
        CHECK_NEAR(s2.abs.w, 2.0 * s1.abs.w, 1e-3);
        CHECK_NEAR(s1.abs.w + s2.abs.w + 6.0, 300.0, 1e-3);
    }

    // --- UiRoot: keyboard activation, Shift+Tab, dispatch result, remove(), hidden focus ---
    {
        UiRoot u;
        u.setSize(400, 300);
        u.root.setLayout(std::make_unique<VBoxLayout>());
        auto& kb1 = u.root.add<Button>();
        auto& c1 = u.root.add<Checkbox>();
        auto& kb2 = u.root.add<Button>();
        u.layout();
        int n = 0;
        kb1.clicked.connect([&n] { ++n; });
        u.focus(&kb1);
        CHECK(u.dispatch(keyEv(KeySpace)));
        CHECK(u.dispatch(keyEv(KeyEnter)));
        CHECK(n == 2);
        u.dispatch(keyEv(KeyTab));
        CHECK(u.focused() == &c1);
        u.dispatch(keyEv(KeySpace));
        CHECK(c1.checked.get());
        u.dispatch(keyEvShift(KeyTab));
        CHECK(u.focused() == &kb1);
        u.dispatch(keyEvShift(KeyTab)); // wraps around backwards
        CHECK(u.focused() == &kb2);
        // a click on empty root space is not consumed (the 3D view may use it)
        Event down = mouseBtn(399.f, 299.f, true);
        CHECK(!u.dispatch(down));
        u.dispatch(mouseBtn(399.f, 299.f, false));
        // remove() drops the focus into the removed subtree
        u.focus(&kb2);
        auto removed = u.remove(kb2);
        CHECK(removed.get() == &kb2 && u.focused() == nullptr && u.root.children.size() == 2);
        // hiding the focused widget drops the focus on the next layout
        u.focus(&c1);
        c1.visible = false;
        u.layout();
        CHECK(u.focused() == nullptr && !c1.focused);
    }

    // --- RadioGroup: mutual exclusion + bindable index ---
    {
        UiRoot u;
        u.setSize(300, 200);
        u.root.setLayout(std::make_unique<VBoxLayout>());
        RadioGroup g;
        auto& r0 = u.root.add<RadioButton>();
        auto& r1 = u.root.add<RadioButton>();
        auto& r2 = u.root.add<RadioButton>();
        g.add(r0);
        g.add(r1);
        g.add(r2);
        u.layout();
        CHECK(g.selected.get() == -1);
        click(u, r1.abs.center().x, r1.abs.center().y);
        CHECK(g.selected.get() == 1 && r1.checked.get() && !r0.checked.get());
        click(u, r1.abs.center().x, r1.abs.center().y); // clicking the checked one keeps it
        CHECK(r1.checked.get());
        g.selected = 2; // model -> GUI
        CHECK(r2.checked.get() && !r1.checked.get() && !r0.checked.get());
    }

    // --- Slider: step snapping, Home/End, wheel, empty range ---
    {
        Slider s;
        s.min = 0.f;
        s.max = 10.f;
        s.step = 2.f;
        s.focused = true;
        s.setValue(4.9f);
        CHECK_NEAR(s.value.get(), 4.0, 1e-6);
        s.onEvent(keyEv(KeyRight));
        CHECK_NEAR(s.value.get(), 6.0, 1e-6);
        s.onEvent(keyEv(KeyEnd));
        CHECK_NEAR(s.value.get(), 10.0, 1e-6);
        s.onEvent(wheelEv(0.f, 0.f, -1.f));
        CHECK_NEAR(s.value.get(), 8.0, 1e-6);
        s.onEvent(keyEv(KeyHome));
        CHECK_NEAR(s.value.get(), 0.0, 1e-6);
        Slider z;
        z.min = z.max = 3.f;
        CHECK(z.normalized() == 0.f); // no division by zero
    }

    // --- LineEdit: selection, word jumps, UTF-8, maxLength, sanitizing, mouse caret ---
    {
        UiRoot u;
        u.setSize(400, 100);
        auto& e = u.root.add<LineEdit>();
        e.rect = {10.f, 10.f, 300.f, 24.f};
        u.layout();
        u.focus(&e);
        u.dispatch(charEv("hello world"));
        u.dispatch(keyEv(KeyLeft, ModCtrl));         // -> before "world"
        CHECK(e.caret == 6);
        u.dispatch(keyEvShift(KeyEnd));               // select "world"
        CHECK(e.selectedText() == "world");
        u.dispatch(keyEv(KeyBackspace, ModNone));
        CHECK(e.text.get() == "hello ");
        u.dispatch(keyEv(KeyBackspace, ModCtrl));     // delete the previous word
        CHECK(e.text.get().empty());
        u.dispatch(charEv("a\xC3\xA4" "b"));           // UTF-8: caret moves per code point
        CHECK(e.caret == 4);
        u.dispatch(keyEv(KeyLeft));
        u.dispatch(keyEv(KeyBackspace));               // removes the whole 2-byte code point
        CHECK(e.text.get() == "ab" && e.caret == 1);
        e.text = "";
        CHECK(e.caret == 0 && e.anchor == 0);         // external change clamps the caret
        u.dispatch(charEv("line1\nline2\t!"));        // newlines dropped, tab -> space
        CHECK(e.text.get() == "line1line2 !");
        e.text = "";
        e.maxLength = 3;
        u.dispatch(charEv("abcdef"));
        CHECK(e.text.get() == "abc");
        e.maxLength = 0;
        // mouse click places the caret under the cursor (glyph cells of 12 px, inner x = 14)
        const float cw = e.font().cell();
        click(u, e.abs.x + 4.f + 2.f * cw + 1.f, e.abs.center().y);
        CHECK(e.caret == 2);
        // password fields never copy to the clipboard
        std::string clip2 = "unchanged";
        u.clipboardSet = [&clip2](const std::string& t) { clip2 = t; };
        u.focus(nullptr);
        u.focus(&e);
        e.password = true;
        u.dispatch(keyEv('a', ModCtrl));
        u.dispatch(keyEv('c', ModCtrl));
        CHECK(clip2 == "unchanged");
        // horizontal scroll keeps a caret at the end of a long text visible
        e.password = false;
        e.text = std::string(60, 'x');
        u.dispatch(keyEv(KeyEnd));
        CHECK(e.caret == 60);
    }

    // --- ListBox: keyboard selection, ensureVisible, activated ---
    {
        UiRoot u;
        u.setSize(300, 300);
        auto& l = u.root.add<ListBox>();
        l.rect = {0.f, 0.f, 200.f, 90.f}; // 5 rows visible
        for (int i = 0; i < 20; ++i) l.items.push_back("item" + std::to_string(i));
        u.layout();
        u.focus(&l);
        int act = 0;
        l.activated.connect([&act] { ++act; });
        u.dispatch(keyEv(KeyDown));
        CHECK(l.selected.get() == 0);
        u.dispatch(keyEv(KeyEnd));
        CHECK(l.selected.get() == 19);
        CHECK_NEAR(l.scroll, l.maxScroll(), 1e-4); // scrolled to keep it visible
        u.dispatch(keyEv(KeyHome));
        CHECK(l.selected.get() == 0 && l.scroll == 0.f);
        u.dispatch(keyEv(KeyEnter));
        CHECK(act == 1);
        click(u, 50.f, 27.f); // row 1
        click(u, 50.f, 27.f); // double click (same UI time)
        CHECK(l.selected.get() == 1 && act == 2);
    }

    // --- ComboBox: popup open/select/close, popups are hit-tested above the tree ---
    {
        UiRoot u;
        u.setSize(400, 300);
        auto& cbx = u.root.add<ComboBox>();
        cbx.rect = {10.f, 10.f, 150.f, 24.f};
        cbx.items = {"a", "b", "c"};
        auto& below = u.root.add<Button>(); // lies under the popup
        below.rect = {10.f, 40.f, 150.f, 40.f};
        int belowClicks = 0;
        below.clicked.connect([&belowClicks] { ++belowClicks; });
        u.layout();
        click(u, 50.f, 20.f);
        CHECK(cbx.isOpen());
        u.layout();
        const Rect pr = cbx.popupRect();
        click(u, pr.x + 10.f, pr.y + 2.f + 1.5f * cbx.itemHeight); // item "b", over the button
        CHECK(cbx.selected.get() == 1 && !cbx.isOpen() && belowClicks == 0);
        click(u, 50.f, 20.f);
        CHECK(cbx.isOpen());
        click(u, 350.f, 250.f); // click outside closes
        CHECK(!cbx.isOpen());
        u.focus(&cbx);
        u.dispatch(keyEv(KeyDown));
        CHECK(cbx.selected.get() == 2);
        u.dispatch(keyEv(KeySpace));
        CHECK(cbx.isOpen());
        u.dispatch(keyEv(KeyEscape)); // closes the popup, keeps the focus
        CHECK(!cbx.isOpen() && u.focused() == &cbx);
    }

    // --- ScrollArea: wheel bubbles up from children, focus scrolls into view, clipping ---
    {
        UiRoot u;
        u.setSize(300, 300);
        auto& sa = u.root.add<ScrollArea>();
        sa.rect = {0.f, 0.f, 200.f, 100.f};
        std::vector<Button*> bs;
        for (int i = 0; i < 10; ++i) bs.push_back(&sa.add<Button>());
        u.layout();
        CHECK(sa.contentHeight() > 200.f && sa.maxScroll() > 0.f);
        const float y0 = bs[0]->abs.y;
        u.dispatch(mouseMove(50.f, 30.f));
        CHECK(u.dispatch(wheelEv(50.f, 30.f, -1.f))); // over a child button -> bubbles to the area
        CHECK(sa.scrollY > 0.f);
        u.layout();
        CHECK(bs[0]->abs.y < y0);
        sa.scrollY = 0.f;
        u.layout();
        u.focus(bs[9]);                                   // focus scrolls it into view
        CHECK_NEAR(sa.scrollY, sa.maxScroll(), 1e-3);
        u.layout();
        CHECK(u.root.hitTest(50.f, 1.f) != bs[0]);         // scrolled-out child is clipped
    }

    // --- movable Panel: drag by the title bar, raised to the front ---
    {
        UiRoot u;
        u.setSize(400, 400);
        auto& p1 = u.root.add<Panel>();
        p1.title = "one";
        p1.movable = true;
        p1.rect = {10.f, 10.f, 100.f, 100.f};
        auto& p2 = u.root.add<Panel>();
        p2.title = "two";
        p2.rect = {200.f, 200.f, 100.f, 100.f};
        u.layout();
        u.dispatch(mouseMove(50.f, 15.f));
        u.dispatch(mouseBtn(50.f, 15.f, true));
        u.dispatch(mouseMove(80.f, 45.f));
        u.dispatch(mouseBtn(80.f, 45.f, false));
        CHECK_NEAR(p1.rect.x, 40.0, 1e-4);
        CHECK_NEAR(p1.rect.y, 40.0, 1e-4);
        CHECK(u.root.children.back().get() == &p1); // raised
        (void)p2;
    }

    // --- tooltips + HiDPI scale ---
    {
        UiRoot u;
        u.setSize(800, 600);
        u.scale = 2.f;
        auto& tb = u.root.add<Button>();
        tb.rect = {10.f, 10.f, 100.f, 30.f};
        tb.tooltip = "hint";
        u.layout();
        CHECK_NEAR(u.root.abs.w, 400.0, 1e-4); // laid out in logical pixels
        u.dispatch(mouseMove(20.f, 20.f));
        u.update(0.1f);
        CHECK(u.activeTooltip().empty());
        u.update(1.f);
        CHECK(u.activeTooltip() == "hint");
        u.dispatch(mouseMove(300.f, 300.f));
        CHECK(u.activeTooltip().empty());
    }
}
