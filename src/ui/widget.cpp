// G41 2D UI layer: Widget/Container/layout implementations (pure CPU).

#include <fuhglgraphics/ui/widget.hpp>

#include <algorithm>

namespace fuhglgraphics::ui {

Widget* Widget::hitTest(float x, float y) {
    return containsAbs(x, y) ? this : nullptr;
}

Container::Container() : layout(std::make_unique<FreeLayout>()) {}

std::unique_ptr<Widget> Container::remove(Widget& w) {
    for (auto it = children.begin(); it != children.end(); ++it)
        if (it->get() == &w) {
            std::unique_ptr<Widget> out = std::move(*it);
            children.erase(it);
            out->parent = nullptr;
            return out;
        }
    return nullptr;
}

void Container::raise(Widget& w) {
    for (auto it = children.begin(); it != children.end(); ++it)
        if (it->get() == &w) {
            std::rotate(it, it + 1, children.end());
            return;
        }
}

Widget* Container::findWidget(const std::string& n) {
    for (auto& ch : children) {
        if (ch->name == n) return ch.get();
        if (auto* c = dynamic_cast<Container*>(ch.get()))
            if (Widget* w = c->findWidget(n)) return w;
    }
    return nullptr;
}

Widget* Container::hitTest(float x, float y) {
    if (!containsAbs(x, y)) return nullptr;
    if (!clipContent || contentArea(abs).contains(x, y))
        for (auto it = children.rbegin(); it != children.rend(); ++it)
            if ((*it)->visible)
                if (Widget* h = (*it)->hitTest(x, y)) return h;
    return this;
}

void Container::arrangeChildren(const Rect& absRect) {
    if (layout) layout->arrange(*this, contentArea(absRect));
}

void Container::renderChildren(Batch2D& b, const Theme& th, const Rect& absRect) const {
    const fuhgl::math::Vec2 o = childOrigin(absRect);
    if (clipContent) b.pushScissor(contentArea(absRect));
    for (const auto& c : children)
        if (c->visible) c->render(b, th, o.x, o.y);
    if (clipContent) b.popScissor();
}

void Container::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
    if (background.w > 0.f) b.fillRect(r, background, nullptr, {}, th.cornerRadius);
    renderChildren(b, th, r);
}

namespace {

// Shared box layout: main axis = x (horizontal) or y (vertical).
void arrangeBox(Container& c, Rect area, float spacing, float padding, bool horizontal) {
    std::vector<Widget*> vis;
    for (auto& ch : c.children)
        if (ch->visible) vis.push_back(ch.get());
    if (vis.empty()) return;
    const Rect in = area.inset(padding);
    const float mainLen = horizontal ? in.w : in.h;
    const float avail = mainLen - spacing * static_cast<float>(vis.size() - 1);
    auto minMain = [&](const Widget* w) { return horizontal ? w->sizeHint.minW : w->sizeHint.minH; };
    auto prefMain = [&](const Widget* w) {
        const auto d = w->desiredSize();
        return std::max(horizontal ? d.x : d.y, minMain(w));
    };
    float fixed = 0.f, stretchSum = 0.f;
    for (const Widget* w : vis) {
        if (w->sizeHint.stretch > 0.f) {
            stretchSum += w->sizeHint.stretch;
            fixed += minMain(w);
        } else {
            fixed += prefMain(w);
        }
    }
    const float rest = std::max(0.f, avail - fixed);
    float pos = horizontal ? in.x : in.y;
    for (Widget* w : vis) {
        float len = w->sizeHint.stretch > 0.f ? minMain(w) + rest * w->sizeHint.stretch / stretchSum : prefMain(w);
        if (horizontal) {
            w->rect = {pos - area.x, in.y - area.y, len, in.h};
        } else {
            w->rect = {in.x - area.x, pos - area.y, in.w, len};
        }
        pos += len + spacing;
    }
}

} // namespace

void HBoxLayout::arrange(Container& c, Rect area) { arrangeBox(c, area, spacing, padding, true); }

void VBoxLayout::arrange(Container& c, Rect area) { arrangeBox(c, area, spacing, padding, false); }

void GridLayout::arrange(Container& c, Rect area) {
    std::vector<Widget*> vis;
    for (auto& ch : c.children)
        if (ch->visible) vis.push_back(ch.get());
    const int n = static_cast<int>(vis.size());
    if (n == 0 || columns <= 0) return;
    const Rect in = area.inset(padding);
    const int cols = std::min(columns, n);
    const int rows = (n + cols - 1) / cols;
    const float cw = (in.w - spacing * static_cast<float>(cols - 1)) / static_cast<float>(cols);
    const float ch = rowHeight > 0.f ? rowHeight
                                     : (in.h - spacing * static_cast<float>(rows - 1)) / static_cast<float>(rows);
    for (int i = 0; i < n; ++i) {
        const int col = i % cols, row = i / cols;
        const float x = in.x + static_cast<float>(col) * (cw + spacing);
        const float y = in.y + static_cast<float>(row) * (ch + spacing);
        vis[static_cast<std::size_t>(i)]->rect = {x - area.x, y - area.y, std::max(0.f, cw), std::max(0.f, ch)};
    }
}

} // namespace fuhglgraphics::ui
