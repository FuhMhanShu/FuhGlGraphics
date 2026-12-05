// Unit tests for ui::TabView, ui::SplitView, ui::PropertyGrid and LineEdit commit-on-blur.
// Pure CPU (no GL). ASCII-only source.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/ui/containers.hpp>
#include <fuhglgraphics/ui/property_grid.hpp>
#include <fuhglgraphics/ui/ui_root.hpp>

#include <cmath>

using namespace fuhglgraphics::ui;

namespace {

Event keyEv(int key) {
    Event e;
    e.type = EventType::Key;
    e.key = key;
    e.keyDown = true;
    return e;
}
Event charEv(const char* t) {
    Event e;
    e.type = EventType::Char;
    e.text = t;
    return e;
}
Event mouse(float x, float y, bool down, bool button) {
    Event e;
    e.type = button ? EventType::MouseButton : EventType::MouseMove;
    e.x = x;
    e.y = y;
    e.down = down;
    return e;
}
void click(UiRoot& u, float x, float y) {
    u.dispatch(mouse(x, y, false, false));
    u.dispatch(mouse(x, y, true, true));
    u.dispatch(mouse(x, y, false, true));
}
void typeInto(UiRoot& u, LineEdit& e, const char* text) {
    u.focus(&e);
    e.selectAll();
    u.dispatch(charEv(text));
}
bool near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }

void tabViewTests() {
    UiRoot u;
    u.setSize(400, 300);
    auto& tv = u.root.add<TabView>();
    tv.rect = {10.f, 10.f, 300.f, 200.f};
    tv.addPage<Container>("Scene");
    tv.addPage<Container>("Assets");
    tv.addPage<Container>("Log");
    u.layout();
    CHECK(tv.pageCount() == 3 && tv.titles.size() == 3);
    CHECK(tv.current.get() == 0);
    CHECK(tv.page(0)->visible && !tv.page(1)->visible && !tv.page(2)->visible);
    CHECK(near(tv.page(0)->abs.y, tv.abs.y + tv.tabHeight));

    int changes = 0;
    tv.current.onChanged().connect([&changes] { ++changes; });
    const Rect r1 = tv.tabRect(1);
    CHECK(r1.w > 0.f && tv.tabAt(r1.x + 2.f, r1.y + 2.f) == 1);
    CHECK(tv.tabAt(r1.x + 2.f, r1.y + tv.tabHeight + 5.f) == -1);
    click(u, r1.x + 3.f, r1.y + 3.f);
    u.layout();
    CHECK(tv.current.get() == 1 && changes == 1);
    CHECK(!tv.page(0)->visible && tv.page(1)->visible);

    // keyboard: tab view is focusable (click focused it), Left/Right wrap
    CHECK(tv.focused);
    u.dispatch(keyEv(KeyRight));
    u.dispatch(keyEv(KeyRight));
    CHECK(tv.current.get() == 0); // 1 -> 2 -> wraps to 0
    u.dispatch(keyEv(KeyLeft));
    CHECK(tv.current.get() == 2);

    // out-of-range index gets clamped by layout
    tv.current.set(17);
    u.layout();
    CHECK(tv.current.get() == 2);

    // clicks inside a page reach the page's children, not the tab bar
    auto& btn = static_cast<Container*>(tv.page(2))->add<Button>();
    btn.rect = {5.f, 5.f, 60.f, 20.f};
    int clicks = 0;
    btn.clicked.connect([&clicks] { ++clicks; });
    u.layout();
    click(u, btn.abs.x + 5.f, btn.abs.y + 5.f);
    CHECK(clicks == 1 && tv.current.get() == 2);
}

void splitViewTests() {
    UiRoot u;
    u.setSize(400, 300);
    auto& sv = u.root.add<SplitView>();
    sv.rect = {0.f, 0.f, 306.f, 100.f};
    sv.add<Container>();
    sv.add<Container>();
    u.layout();
    // handle 6 px -> 300 px to share, ratio 0.5
    CHECK(near(sv.first()->rect.w, 150.f) && near(sv.second()->rect.x, 156.f) && near(sv.second()->rect.w, 150.f));
    CHECK(sv.handleRect().contains(153.f, 50.f) && !sv.handleRect().contains(100.f, 50.f));
    CHECK(sv.cursorKind() == CursorKind::ResizeHorizontal);

    int moved = 0;
    sv.changed.connect([&moved] { ++moved; });
    u.dispatch(mouse(153.f, 50.f, false, false));
    u.dispatch(mouse(153.f, 50.f, true, true));
    CHECK(sv.dragging());
    u.dispatch(mouse(103.f, 50.f, false, false)); // drag 50 px to the left
    u.layout();
    CHECK(moved >= 1 && near(sv.first()->rect.w, 100.f, 1.5f));
    u.dispatch(mouse(103.f, 50.f, false, true));
    CHECK(!sv.dragging());

    // minimum sizes clamp the divider
    u.dispatch(mouse(103.f, 50.f, false, false));
    u.dispatch(mouse(103.f, 50.f, true, true));
    u.dispatch(mouse(-500.f, 50.f, false, false));
    u.dispatch(mouse(-500.f, 50.f, false, true));
    u.layout();
    CHECK(near(sv.first()->rect.w, sv.minFirst));
    u.dispatch(mouse(sv.first()->rect.w + 3.f, 50.f, false, false));
    u.dispatch(mouse(sv.first()->rect.w + 3.f, 50.f, true, true));
    u.dispatch(mouse(5000.f, 50.f, false, false));
    u.dispatch(mouse(5000.f, 50.f, false, true));
    u.layout();
    CHECK(near(sv.second()->rect.w, sv.minSecond));

    // resizing keeps the proportion
    sv.ratio = 0.25f;
    sv.rect.w = 606.f;
    u.layout();
    CHECK(near(sv.first()->rect.w, 150.f));

    // vertical split
    auto& vs = u.root.add<SplitView>();
    vs.vertical = true;
    vs.rect = {0.f, 120.f, 100.f, 106.f};
    vs.add<Container>();
    vs.add<Container>();
    u.layout();
    CHECK(near(vs.first()->rect.h, 50.f) && near(vs.second()->rect.y, 56.f) && vs.cursorKind() == CursorKind::ResizeVertical);
}

void commitOnBlurTests() {
    UiRoot u;
    u.setSize(300, 100);
    auto& a = u.root.add<LineEdit>();
    auto& b = u.root.add<LineEdit>();
    a.rect = {0.f, 0.f, 100.f, 20.f};
    b.rect = {0.f, 30.f, 100.f, 20.f};
    u.layout();
    int commits = 0;
    a.committed.connect([&commits] { ++commits; });
    u.focus(&a);
    u.focus(&b); // nothing typed: no commit
    CHECK(commits == 0);
    u.focus(&a);
    u.dispatch(charEv("x"));
    u.focus(&b); // changed text -> commit on blur
    CHECK(commits == 1);
    u.focus(&a);
    u.dispatch(charEv("y"));
    u.dispatch(keyEv(KeyEnter)); // Enter commits ...
    CHECK(commits == 2);
    u.focus(&b); // ... and the blur right after must not commit again
    CHECK(commits == 2);
}

void propertyGridTests() {
    UiRoot u;
    u.setSize(400, 400);
    auto& g = u.root.add<PropertyGrid>();
    g.rect = {0.f, 0.f, 300.f, 300.f};

    float fval = 0.f, lastClamped = -1.f;
    int ival = 0, eval = -1, sCalls = 0;
    bool bval = false;
    std::string sval;
    float pos[3] = {0.f, 0.f, 0.f};
    float col[4] = {0.f, 0.f, 0.f, 0.f};
    int vecCalls = 0, colCalls = 0;

    g.beginCategory("Transform");
    const float p0[3] = {1.f, 2.f, 3.f};
    g.addVec3("t/pos", "Position", p0, [&](const float* v) { for (int i = 0; i < 3; ++i) pos[i] = v[i]; ++vecCalls; });
    g.addFloat("t/mass", "Mass", 2.5f, [&](float v) { fval = v; lastClamped = v; }, 0.f, 10.f);
    g.addInt("t/layer", "Layer", 3, [&](int v) { ival = v; }, 0, 31);
    g.beginCategory("Material");
    g.addBool("m/shadow", "Cast shadow", true, [&](bool v) { bval = v; });
    g.addString("m/name", "Name", "stone", [&](const std::string& s) { sval = s; ++sCalls; });
    g.addEnum("m/mode", "Mode", {"Opaque", "Blend", "Mask"}, 0, [&](int i) { eval = i; });
    const float c0[4] = {0.5f, 0.25f, 1.f, 1.f};
    g.addColor("m/albedo", "Albedo", c0, [&](const float* v) { for (int i = 0; i < 4; ++i) col[i] = v[i]; ++colCalls; });
    u.layout();

    CHECK(g.rowCount() == 7 && g.has("t/pos") && !g.has("nope"));
    CHECK(g.categoryExpanded("Transform") && g.categoryExpanded("Material") && !g.categoryExpanded("Missing"));
    auto* mass = dynamic_cast<LineEdit*>(g.editor("t/mass"));
    CHECK(mass && mass->text.get() == "2.5");
    CHECK(dynamic_cast<LineEdit*>(g.editor("t/pos", 2))->text.get() == "3");
    CHECK(g.editor("t/pos", 3) == nullptr);

    // typing + Enter commits (value clamped to [0, 10])
    typeInto(u, *mass, "42");
    u.dispatch(keyEv(KeyEnter));
    CHECK(near(fval, 10.f) && mass->text.get() == "10");
    // an invalid number triggers nothing
    fval = -5.f;
    typeInto(u, *mass, "-");
    u.dispatch(keyEv(KeyEnter));
    CHECK(near(fval, -5.f));
    // letters are rejected by the validator
    typeInto(u, *mass, "abc");
    CHECK(mass->text.get() != "abc");

    // blur commits (inspector behaviour)
    auto* layer = dynamic_cast<LineEdit*>(g.editor("t/layer"));
    typeInto(u, *layer, "7.6");
    u.focus(nullptr);
    CHECK(ival == 8 && layer->text.get() == "8");

    // vec3: edit one component, callback delivers all three
    auto* py = dynamic_cast<LineEdit*>(g.editor("t/pos", 1));
    typeInto(u, *py, "-4.5");
    u.dispatch(keyEv(KeyEnter));
    CHECK(vecCalls == 1 && near(pos[0], 1.f) && near(pos[1], -4.5f) && near(pos[2], 3.f));

    // set*() updates the display without callbacks; focused fields are left alone
    CHECK(g.setFloat("t/mass", 7.f) && mass->text.get() == "7");
    CHECK(!g.setFloat("missing", 1.f) && !g.setBool("t/mass", true));
    const float np[3] = {9.f, 8.f, 7.f};
    CHECK(g.setVec3("t/pos", np) && vecCalls == 1);
    CHECK(dynamic_cast<LineEdit*>(g.editor("t/pos", 0))->text.get() == "9");
    u.focus(mass);
    g.setFloat("t/mass", 1.f);
    CHECK(mass->text.get() == "7");
    u.focus(nullptr);

    // bool / enum / string / colour
    auto* cb = dynamic_cast<Checkbox*>(g.editor("m/shadow"));
    CHECK(cb && cb->checked.get());
    cb->checked.set(false);
    CHECK(!bval);
    bval = true;
    CHECK(g.setBool("m/shadow", false) && bval); // programmatic: no callback
    auto* cmb = dynamic_cast<ComboBox*>(g.editor("m/mode"));
    cmb->selected.set(2);
    CHECK(eval == 2);
    eval = -1;
    CHECK(g.setEnum("m/mode", 1) && eval == -1 && cmb->selected.get() == 1);
    auto* nm = dynamic_cast<LineEdit*>(g.editor("m/name"));
    typeInto(u, *nm, "granite");
    u.dispatch(keyEv(KeyEnter));
    CHECK(sval == "granite" && sCalls == 1);
    auto* cg = dynamic_cast<LineEdit*>(g.editor("m/albedo", 1));
    typeInto(u, *cg, "3"); // clamped to 1
    u.dispatch(keyEv(KeyEnter));
    CHECK(colCalls == 1 && near(col[1], 1.f) && near(col[0], 0.5f));

    // collapsing a category hides its rows and shrinks the scrollable content
    u.layout();
    const float full = g.contentHeight();
    g.setCategoryExpanded("Transform", false);
    u.layout();
    CHECK(!g.categoryExpanded("Transform") && !mass->parent->visible && g.contentHeight() < full);
    g.setCategoryExpanded("Transform", true);
    u.layout();
    CHECK(mass->parent->visible && near(g.contentHeight(), full));

    g.setReadOnly("m/name", true);
    CHECK(!nm->enabled);

    // rebuild
    u.focus(nullptr);
    g.clear();
    u.layout();
    CHECK(g.rowCount() == 0 && g.children.empty());
    g.addFloat("x", "X", 1.f, nullptr); // implicit "General" category
    u.layout();
    CHECK(g.has("x") && g.categoryExpanded("General"));
}

} // namespace

void runUiContainersTests() {
    tabViewTests();
    splitViewTests();
    commitOnBlurTests();
    propertyGridTests();
}
