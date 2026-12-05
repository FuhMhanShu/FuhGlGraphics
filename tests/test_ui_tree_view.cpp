// Unit tests for ui::TreeView: structure editing, expand/collapse, selection, keyboard +
// mouse handling, lazy children, scrolling, large trees. Pure CPU (no GL).

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/ui/tree_view.hpp>
#include <fuhglgraphics/ui/ui_root.hpp>

#include <chrono>
#include <cstdio>

using namespace fuhglgraphics::ui;

namespace {

Event keyEv(int key) {
    Event e;
    e.type = EventType::Key;
    e.key = key;
    e.keyDown = true;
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

} // namespace

void runUiTreeViewTests() {
    UiRoot u;
    u.setSize(300, 200);
    auto& t = u.root.add<TreeView>();
    t.rect = {0.f, 0.f, 220.f, 90.f}; // 5 rows of 18 px
    // A(0){A1(1){A1a(2)}, A2(3)}, B(4), C(5, lazy)
    CHECK(t.add(-1, 0, "A") && t.add(0, 1, "A1") && t.add(1, 2, "A1a") && t.add(0, 3, "A2") && t.add(-1, 4, "B"));
    TreeNode* c = t.add(-1, 5, "C");
    CHECK(c != nullptr);
    c->lazy = true;
    CHECK(t.add(-1, 0, "dup") == nullptr && t.add(99, 6, "orphan") == nullptr && t.add(-1, -3, "neg") == nullptr);
    u.layout();
    u.focus(&t);
    CHECK(t.rowCount() == 3); // collapsed: A, B, C
    CHECK(t.parentOf(2) == 1 && t.parentOf(0) == -1 && t.parentOf(77) == -1);

    // select() expands ancestors and shows the row
    CHECK(t.select(2) && t.selected.get() == 2);
    CHECK(t.rowCount() == 6 && t.rowOf(2) == 2 && t.rowOf(4) == 4);
    int depth = -1;
    CHECK(t.rowNode(2, &depth)->text == "A1a" && depth == 2);
    CHECK(!t.select(1234));

    // keyboard: Left on a leaf jumps to the parent, Left again collapses, Right expands / enters
    u.dispatch(keyEv(KeyLeft));
    CHECK(t.selected.get() == 1);
    u.dispatch(keyEv(KeyLeft));
    CHECK(t.rowCount() == 5 && !t.find(1)->expanded && t.lastToggled() == 1);
    u.dispatch(keyEv(KeyRight));
    CHECK(t.rowCount() == 6 && t.find(1)->expanded);
    u.dispatch(keyEv(KeyRight)); // already open: moves to the first child
    CHECK(t.selected.get() == 2);
    u.dispatch(keyEv(KeyHome));
    CHECK(t.selected.get() == 0);
    u.dispatch(keyEv(KeyEnd));
    CHECK(t.selected.get() == 5);
    u.dispatch(keyEv(KeyUp));
    CHECK(t.selected.get() == 4);
    int activated = 0;
    t.activated.connect([&] { ++activated; });
    u.dispatch(keyEv(KeyEnter));
    CHECK(activated == 1);

    // lazy children load exactly once; an empty result leaves a leaf
    int loads = 0;
    t.loadChildren = [&](TreeNode& n) {
        ++loads;
        n.children.push_back(TreeNode{50, "C1", {}, false, false, {}});
        n.children.push_back(TreeNode{51, "C2", {}, false, false, {}});
    };
    CHECK(t.expand(5, true) && loads == 1 && t.rowCount() == 8 && t.find(5)->expanded && !t.find(5)->lazy);
    CHECK(t.find(50) != nullptr && t.parentOf(51) == 5); // nodes added by the callback are indexed
    CHECK(t.expand(5, false) && t.expand(5, true) && loads == 1);
    TreeNode* d = t.add(-1, 6, "D");
    d->lazy = true;
    t.loadChildren = [&](TreeNode&) { ++loads; };
    CHECK(t.expand(6, true) && loads == 2 && !t.find(6)->hasChildren() && !t.find(6)->expanded);
    CHECK(!t.expand(4, true)); // plain leaf

    // mouse: click selects, click on the arrow toggles, double click activates
    t.collapseAll();
    CHECK(t.rowCount() == 4); // A, B, C, D (all collapsed)
    const float rowH = t.itemHeight;
    const float cy0 = t.abs.y + rowH * 0.5f;
    click(u, t.abs.x + 7.f, cy0); // arrow of row 0 (A)
    CHECK(t.find(0)->expanded && t.lastToggled() == 0);
    click(u, t.abs.x + 60.f, cy0 + rowH); // row 1 = A1 text
    CHECK(t.selected.get() == 1);
    activated = 0;
    click(u, t.abs.x + 60.f, cy0 + rowH); // second click at the same UI time = double click
    CHECK(activated == 1);
    CHECK(t.find(1)->expanded); // double click on a node with children toggles it as well

    // removal: selection inside the removed subtree is cleared, structure shrinks
    t.select(2);
    const std::size_t before = t.rowCount();
    CHECK(t.remove(1) && t.selected.get() == -1 && t.find(2) == nullptr && t.rowCount() < before);
    CHECK(!t.remove(1) && !t.remove(-1));
    CHECK(t.setLabel(0, "Renamed") && t.find(0)->text == "Renamed" && !t.setLabel(99, "x"));

    // scrolling + large trees
    t.clear();
    CHECK(t.rowCount() == 0 && t.selected.get() == -1);
    for (int i = 0; i < 100; ++i) t.add(-1, i, "row " + std::to_string(i));
    CHECK(t.rowCount() == 100 && t.maxScroll() > 0.f);
    Event wheel;
    wheel.type = EventType::Wheel;
    wheel.x = t.abs.x + 10.f;
    wheel.y = t.abs.y + 10.f;
    wheel.wheelDelta = -1.f;
    CHECK(u.dispatch(wheel) && t.scroll > 0.f);
    t.select(99);
    CHECK(t.scroll == t.maxScroll());
    t.select(0);
    CHECK(t.scroll == 0.f);

    {
        TreeView big;
        big.rect = {0.f, 0.f, 300.f, 400.f};
        big.abs = big.rect;
        int id = 0;
        const auto tb = std::chrono::steady_clock::now();
        for (int a = 0; a < 100; ++a) {
            const int pa = id++;
            big.add(-1, pa, "a");
            for (int b = 0; b < 100; ++b) {
                const int pb = id++;
                big.add(pa, pb, "b");
                for (int k = 0; k < 9; ++k) big.add(pb, id++, "c");
            }
        }
        CHECK(id == 100 * 100 * 10 + 100);
        const double buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tb).count();
        CHECK(buildMs < 3000.0); // add() is O(1): 100k nodes (the O(n) variant needed tens of seconds)
        CHECK(big.find(id - 1) != nullptr && big.parentOf(id - 1) >= 0);
        const auto t0 = std::chrono::steady_clock::now();
        big.expandAll();
        const std::size_t rows = big.rowCount();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(rows == 100100u);
        CHECK(ms < 2000.0);
        std::fprintf(stderr, "test_ui_tree_view: %d nodes added in %.1f ms, expandAll + row build for %zu rows: %.1f ms\n", id, buildMs, rows, ms);
    }
}
