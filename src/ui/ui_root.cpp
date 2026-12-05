// G41 2D UI layer: UiRoot implementation — event dispatch, focus, popups, tooltips,
// layout pass, render.

#include <fuhglgraphics/ui/ui_root.hpp>
#include <fuhglgraphics/ui/text_area.hpp>
#include <fuhglgraphics/ui/widgets.hpp>

#include <algorithm>

namespace fuhglgraphics::ui {

UiRoot::UiRoot() {
    root.name = "root";
    root.padding = 0.f; // root children are positioned in target pixels
}

bool UiRoot::create(int maxQuads) { return batch.create(maxQuads); }

void UiRoot::setSize(int w, int h) {
    width_ = w;
    height_ = h;
}

void UiRoot::prepare(Widget& w) {
    w.theme = &theme;
    w.time = time_;
    if (auto* c = dynamic_cast<Container*>(&w))
        for (auto& ch : c->children) {
            ch->parent = c;
            prepare(*ch);
        }
}

void UiRoot::layoutRec(Widget& w, float ox, float oy) {
    w.abs = {ox + w.rect.x, oy + w.rect.y, w.rect.w, w.rect.h};
    w.arrangeChildren(w.abs);
    if (auto* c = dynamic_cast<Container*>(&w)) {
        const fuhgl::math::Vec2 o = w.childOrigin(w.abs);
        for (auto& ch : c->children)
            if (ch->visible) layoutRec(*ch, o.x, o.y);
    }
}

void UiRoot::collectPopups(Widget& w) {
    if (!w.visible) return;
    if (w.popupOpen()) popups_.push_back(&w);
    if (auto* c = dynamic_cast<Container*>(&w))
        for (auto& ch : c->children) collectPopups(*ch);
}

void UiRoot::layout() {
    prepare(root);
    root.rect = {0.f, 0.f, logicalWidth(), logicalHeight()};
    layoutRec(root, 0.f, 0.f);
    validateRefs();
    popups_.clear();
    collectPopups(root);
}

void UiRoot::render() { render(width_, height_); }

void UiRoot::render(int w, int h) {
    const int sw = width_, sh = height_;
    width_ = w;
    height_ = h;
    layout();
    batch.begin(w, h, effScale());
    root.render(batch, theme, 0.f, 0.f);
    for (const Widget* p : popups_) p->renderPopup(batch, theme);
    if (!tooltipText_.empty()) {
        const Font f{theme.fontScale};
        const fuhgl::math::Vec2 ts = f.measure(tooltipText_);
        const float pad = 5.f;
        Rect r{mouseX_ + 12.f, mouseY_ + 18.f, ts.x + 2.f * pad, ts.y + 2.f * pad};
        // keep the tooltip on screen
        r.x = std::max(0.f, std::min(r.x, logicalWidth() - r.w));
        if (r.bottom() > logicalHeight()) r.y = mouseY_ - r.h - 4.f;
        batch.fillRect(r, theme.tooltipBg, nullptr, {}, theme.cornerRadius);
        batch.outlineRect(r, theme.border, theme.borderWidth, theme.cornerRadius);
        batch.text(f, tooltipText_, r.x + pad, r.y + pad, theme.tooltipText);
    }
    batch.end();
    width_ = sw;
    height_ = sh;
}

void UiRoot::update(float dt) {
    time_ += dt;
    prepare(root);
    if (hovered_ && !captured_) {
        hoverTime_ += dt;
        if (hoverTime_ >= theme.tooltipDelay && !hovered_->tooltip.empty()) tooltipText_ = hovered_->tooltip;
    }
}

void UiRoot::setHover(Widget* w) {
    if (w == hovered_) return;
    if (hovered_) hovered_->hovered = false;
    hovered_ = w;
    if (hovered_) hovered_->hovered = true;
    hoverTime_ = 0.f;
    tooltipText_.clear();
}

void UiRoot::focus(Widget* w) {
    auto wireClipboard = [this](Widget* t) {
        if (auto* le = dynamic_cast<LineEdit*>(t)) {
            le->clipboardGet = clipboardGet;
            le->clipboardSet = clipboardSet;
        } else if (auto* ta = dynamic_cast<TextArea*>(t)) {
            ta->clipboardGet = clipboardGet;
            ta->clipboardSet = clipboardSet;
        }
    };
    if (focused_ == w) { // same widget: still (re)wire the clipboard callbacks
        wireClipboard(focused_);
        return;
    }
    Widget* old = focused_;
    focused_ = w;
    if (old) {
        old->focused = false;
        old->onFocusChanged(false);
    }
    if (focused_) {
        focused_->focused = true;
        wireClipboard(focused_);
        focused_->onFocusChanged(true);
        for (Widget* p = focused_->parent; p; p = p->parent)
            if (auto* sa = dynamic_cast<ScrollArea*>(p)) sa->scrollTo(*focused_);
    }
}

void UiRoot::collectFocusable(Widget& w, std::vector<Widget*>& out) {
    if (!w.visible || !w.enabled) return;
    if (w.focusable) out.push_back(&w);
    if (auto* c = dynamic_cast<Container*>(&w))
        for (auto& ch : c->children) collectFocusable(*ch, out);
}

void UiRoot::focusNext(bool backwards) {
    std::vector<Widget*> f;
    collectFocusable(root, f);
    if (f.empty()) return;
    const std::size_t n = f.size();
    std::size_t idx = n;
    for (std::size_t i = 0; i < n; ++i)
        if (f[i] == focused_) idx = i;
    if (idx == n) focus(backwards ? f[n - 1] : f[0]);
    else focus(f[backwards ? (idx + n - 1) % n : (idx + 1) % n]);
}

void UiRoot::forget(const Widget& w) {
    if (focused_ && w.isAncestorOf(focused_)) {
        focused_->focused = false;
        focused_ = nullptr;
    }
    if (hovered_ && w.isAncestorOf(hovered_)) {
        hovered_->hovered = false;
        hovered_ = nullptr;
        tooltipText_.clear();
    }
    if (captured_ && w.isAncestorOf(captured_)) {
        captured_->pressed = false;
        captured_ = nullptr;
    }
    popups_.erase(std::remove_if(popups_.begin(), popups_.end(), [&w](Widget* p) { return w.isAncestorOf(p); }),
                  popups_.end());
}

std::unique_ptr<Widget> UiRoot::remove(Widget& w) {
    auto* p = dynamic_cast<Container*>(w.parent);
    if (!p || &w == &root) return nullptr;
    forget(w);
    return p->remove(w);
}

void UiRoot::validateRefs() {
    // Only pointer comparisons on the live tree: a dangling pointer (widget destroyed
    // without remove()/forget()) is detected without dereferencing it.
    Widget* refs[3] = {focused_, hovered_, captured_};
    bool live[3] = {false, false, false};
    bool usable[3] = {false, false, false};
    std::vector<std::pair<Widget*, bool>> stack{{&root, true}};
    while (!stack.empty()) {
        auto [w, ok] = stack.back();
        stack.pop_back();
        ok = ok && w->visible && w->enabled;
        for (int i = 0; i < 3; ++i)
            if (refs[i] == w) {
                live[i] = true;
                usable[i] = ok;
            }
        if (auto* c = dynamic_cast<Container*>(w))
            for (auto& ch : c->children) stack.push_back({ch.get(), ok});
    }
    if (focused_ && (!live[0] || !usable[0])) {
        if (live[0]) {
            focused_->focused = false;
            focused_->onFocusChanged(false);
        }
        focused_ = nullptr;
    }
    if (hovered_ && (!live[1] || !usable[1])) {
        if (live[1]) hovered_->hovered = false;
        hovered_ = nullptr;
        tooltipText_.clear();
    }
    if (captured_ && (!live[2] || !usable[2])) {
        if (live[2]) captured_->pressed = false;
        captured_ = nullptr;
    }
}

Widget* UiRoot::hitTest(float x, float y) {
    for (auto it = popups_.rbegin(); it != popups_.rend(); ++it)
        if ((*it)->popupOpen() && (*it)->popupRect().contains(x, y)) return *it;
    return root.hitTest(x, y);
}

void UiRoot::closePopupsExcept(const Widget* keep) {
    for (Widget* p : popups_)
        if (p != keep && p->popupOpen()) p->closePopup();
}

bool UiRoot::bubble(Widget* w, const Event& e) {
    for (; w; w = w->parent)
        if (w->enabled && w->onEvent(e)) return true;
    return false;
}

bool UiRoot::dispatch(const Event& e) {
    bool handled = false;
    switch (e.type) {
    case EventType::MouseMove: {
        mouseX_ = e.x;
        mouseY_ = e.y;
        Widget* h = hitTest(e.x, e.y);
        if (captured_) {
            // while a button is held, only the capturing widget counts as hovered
            setHover(h == captured_ ? captured_ : nullptr);
            captured_->onEvent(e);
            handled = true;
        } else {
            setHover(h);
            if (h) h->onEvent(e);
            handled = h && h != &root;
        }
        // popups track the cursor (hover row) even when it is outside their own rect
        for (Widget* p : popups_)
            if (p != h && p != captured_ && p->popupOpen()) p->onEvent(e);
        break;
    }
    case EventType::MouseButton: {
        mouseX_ = e.x;
        mouseY_ = e.y;
        tooltipText_.clear();
        if (e.down) {
            Widget* h = hitTest(e.x, e.y);
            closePopupsExcept(h);
            if (e.button == MouseButton::Left) {
                Widget* f = h;
                while (f && !f->focusable) f = f->parent; // clicking a child focuses its focusable ancestor
                focus(f);
            }
            setHover(h);
            captured_ = h;
            if (h) {
                if (e.button == MouseButton::Left) h->pressed = true;
                h->onEvent(e);
            }
            handled = h && h != &root;
        } else {
            Widget* c = captured_;
            captured_ = nullptr;
            if (c) {
                c->onEvent(e);
                c->pressed = false;
                handled = c != &root;
            }
            setHover(hitTest(e.x, e.y));
        }
        // a click may have opened/closed a popup: refresh the popup list right away
        popups_.clear();
        collectPopups(root);
        break;
    }
    case EventType::Wheel: {
        Widget* t = captured_ ? captured_ : hitTest(e.x, e.y);
        handled = bubble(t, e);
        break;
    }
    case EventType::Key:
        if (e.keyDown && e.key == KeyTab) {
            focusNext((e.modifiers & ModShift) != 0);
            handled = true;
            break;
        }
        handled = focused_ && bubble(focused_, e);
        if (!handled && e.keyDown && e.key == KeyEscape) {
            if (!popups_.empty()) closePopupsExcept(nullptr);
            else if (focused_) focus(nullptr);
            else break;
            handled = true;
        }
        break;
    case EventType::Char:
        handled = focused_ && bubble(focused_, e);
        break;
    }
    return handled;
}

} // namespace fuhglgraphics::ui
