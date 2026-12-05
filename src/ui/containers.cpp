// G41 2D UI layer: TabView + SplitView (see containers.hpp).

#include <fuhglgraphics/ui/containers.hpp>

#include <algorithm>

namespace fuhglgraphics::ui {

namespace {
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
} // namespace

// --------------------------------------------------------------------------- TabView

TabView::TabView() {
    focusable = true;
    padding = 0.f;
}

static std::string tabTitleOrDefault(const std::vector<std::string>& titles, int i) {
    return i >= 0 && static_cast<std::size_t>(i) < titles.size() ? titles[static_cast<std::size_t>(i)] : "Tab " + std::to_string(i + 1);
}

float TabView::titleW(int i) const {
    return font().measure(tabTitleOrDefault(titles, i)).x + 2.f * tabPadding;
}

Rect TabView::tabRect(int i) const {
    if (i < 0 || i >= pageCount()) return {};
    float x = abs.x;
    for (int k = 0; k < i; ++k) x += titleW(k) + 2.f;
    return {x, abs.y, titleW(i), tabHeight};
}

int TabView::tabAt(float x, float y) const {
    if (y < abs.y || y >= abs.y + tabHeight) return -1;
    for (int i = 0; i < pageCount(); ++i)
        if (tabRect(i).contains(x, y)) return i;
    return -1;
}

Rect TabView::contentArea(const Rect& absRect) const {
    return {absRect.x + padding, absRect.y + tabHeight + padding, absRect.w - 2.f * padding, absRect.h - tabHeight - 2.f * padding};
}

void TabView::arrangeChildren(const Rect& absRect) {
    const int n = pageCount();
    if (n > 0) current.set(std::max(0, std::min(current.get(), n - 1)));
    const Rect c = contentArea(absRect);
    for (int i = 0; i < n; ++i) {
        Widget& p = *children[static_cast<std::size_t>(i)];
        p.visible = i == current.get();
        p.rect = {0.f, 0.f, c.w, c.h};
    }
}

Widget* TabView::hitTest(float x, float y) {
    if (!containsAbs(x, y)) return nullptr;
    if (tabAt(x, y) >= 0) return this;
    return Container::hitTest(x, y);
}

bool TabView::onEvent(const Event& e) {
    if (!enabled) return false;
    if (e.type == EventType::MouseButton && e.button == MouseButton::Left && e.down) {
        const int i = tabAt(e.x, e.y);
        if (i < 0) return false;
        current.set(i);
        return true;
    }
    if (e.type == EventType::Key && e.keyDown && focused && pageCount() > 0) {
        const int n = pageCount();
        if (e.key == KeyLeft) { current.set((current.get() + n - 1) % n); return true; }
        if (e.key == KeyRight) { current.set((current.get() + 1) % n); return true; }
    }
    return false;
}

void TabView::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
    if (background.w > 0.f) b.fillRect(r, background, nullptr, {}, th.cornerRadius);
    // tab bar
    b.fillRect({r.x, r.y, r.w, tabHeight}, th.titleBarBg.w > 0.f ? th.titleBarBg : th.panelBg);
    const Font f = font();
    float x = r.x;
    for (int i = 0; i < pageCount(); ++i) {
        const float w = titleW(i);
        const bool active = i == current.get();
        const Rect tr{x, r.y, w, tabHeight};
        if (active) b.fillRect(tr, th.controlBg);
        else if (hovered) {
            // cheap hover hint: the tab under the pointer is not tracked per tab; keep inactive tabs flat
        }
        b.text(f, tabTitleOrDefault(titles, i), x + tabPadding, r.y + (tabHeight - f.lineHeight()) * 0.5f,
               active ? th.text : th.textDisabled);
        if (active) b.fillRect({x, r.y + tabHeight - 2.f, w, 2.f}, focused ? th.accent : th.border);
        x += w + 2.f;
    }
    b.fillRect({r.x, r.y + tabHeight - 1.f, r.w, 1.f}, th.border);
    renderChildren(b, th, r);
}

// --------------------------------------------------------------------------- SplitView

SplitView::SplitView() {
    padding = 0.f;
}

Rect SplitView::handleRect() const {
    return vertical ? Rect{abs.x, abs.y + firstSize_, abs.w, handle} : Rect{abs.x + firstSize_, abs.y, handle, abs.h};
}

void SplitView::arrangeChildren(const Rect& absRect) {
    const float total = vertical ? absRect.h : absRect.w;
    const float avail = std::max(0.f, total - handle);
    float a = avail * ratio;
    if (avail >= minFirst + minSecond) a = clampf(a, minFirst, avail - minSecond);
    firstSize_ = a;
    ratio = avail > 0.f ? a / avail : ratio; // a window resize keeps the proportion
    const float b = avail - a;
    if (Widget* w1 = first()) w1->rect = vertical ? Rect{0.f, 0.f, absRect.w, a} : Rect{0.f, 0.f, a, absRect.h};
    if (Widget* w2 = second())
        w2->rect = vertical ? Rect{0.f, a + handle, absRect.w, b} : Rect{a + handle, 0.f, b, absRect.h};
}

Widget* SplitView::hitTest(float x, float y) {
    if (!containsAbs(x, y)) return nullptr;
    if (handleRect().contains(x, y)) return this;
    return Container::hitTest(x, y);
}

void SplitView::dragTo(float absX, float absY) {
    const float total = vertical ? abs.h : abs.w;
    const float avail = std::max(1.f, total - handle);
    const float pos = (vertical ? absY - abs.y : absX - abs.x) - handle * 0.5f;
    float a = pos;
    if (avail >= minFirst + minSecond) a = clampf(a, minFirst, avail - minSecond);
    else a = clampf(a, 0.f, avail);
    ratio = a / avail;
    firstSize_ = a;
    changed.emit();
}

bool SplitView::onEvent(const Event& e) {
    if (!enabled) return false;
    if (e.type == EventType::MouseButton && e.button == MouseButton::Left) {
        if (e.down && handleRect().contains(e.x, e.y)) {
            dragging_ = true;
            return true;
        }
        if (!e.down && dragging_) {
            dragging_ = false;
            return true;
        }
        return false;
    }
    if (e.type == EventType::MouseMove && dragging_) {
        dragTo(e.x, e.y);
        return true;
    }
    return false;
}

void SplitView::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
    if (background.w > 0.f) b.fillRect(r, background, nullptr, {}, th.cornerRadius);
    renderChildren(b, th, r);
    const Rect h = handleRect().translated(r.x - abs.x, r.y - abs.y);
    b.fillRect(h, dragging_ ? th.accent : (hovered ? th.controlHover : th.border));
}

} // namespace fuhglgraphics::ui
