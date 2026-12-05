// G41 2D UI layer: MenuBar + ContextMenu (see menu.hpp).

#include <fuhglgraphics/ui/menu.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::ui {

// ------------------------------------------------------------------------------ MenuList

MenuItem& MenuList::add(const std::string& text, std::function<void()> action, const std::string& shortcut) {
    MenuItem m;
    m.text = text;
    m.action = std::move(action);
    m.shortcut = shortcut;
    items.push_back(std::move(m));
    return items.back();
}

void MenuList::addSeparator() {
    MenuItem m;
    m.separator = true;
    items.push_back(std::move(m));
}

fuhgl::math::Vec2 MenuList::size(const Font& f) const {
    float w = 0.f, h = 4.f;
    for (const MenuItem& it : items) {
        if (it.separator) {
            h += separatorHeight;
            continue;
        }
        float iw = checkWidth + f.measure(it.text).x + 2.f * padX;
        if (!it.shortcut.empty()) iw += 24.f + f.measure(it.shortcut).x;
        w = std::max(w, iw);
        h += itemHeight;
    }
    return {std::max(w, 60.f), h};
}

int MenuList::itemAt(const Rect& r, float x, float y) const {
    if (!r.contains(x, y)) return -1;
    float iy = r.y + 2.f;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const float h = items[i].separator ? separatorHeight : itemHeight;
        if (y >= iy && y < iy + h) return items[i].separator ? -1 : static_cast<int>(i);
        iy += h;
    }
    return -1;
}

int MenuList::step(int from, int dir) const {
    const int n = static_cast<int>(items.size());
    if (n == 0) return -1;
    int i = from;
    for (int k = 0; k < n; ++k) {
        i = i < 0 ? (dir > 0 ? 0 : n - 1) : (i + dir + n) % n;
        const MenuItem& it = items[static_cast<std::size_t>(i)];
        if (!it.separator && it.enabled) return i;
    }
    return -1;
}

void MenuList::render(Batch2D& b, const Theme& th, const Font& f, const Rect& r, int hover) const {
    b.fillRect(r.translated(0.f, 2.f), {0.f, 0.f, 0.f, 0.25f}, nullptr, {}, th.cornerRadius); // drop shadow
    b.fillRect(r, th.panelBg, nullptr, {}, th.cornerRadius);
    float iy = r.y + 2.f;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const MenuItem& it = items[i];
        if (it.separator) {
            b.fillRect({r.x + 4.f, std::round(iy + separatorHeight * 0.5f), r.w - 8.f, 1.f}, th.border);
            iy += separatorHeight;
            continue;
        }
        const Rect row{r.x + 2.f, iy, r.w - 4.f, itemHeight};
        if (static_cast<int>(i) == hover && it.enabled) b.fillRect(row, th.selection, nullptr, {}, 2.f);
        const auto& col = it.enabled ? th.text : th.textDisabled;
        const float ty = iy + (itemHeight - f.lineHeight()) * 0.5f;
        if (it.checkable && it.checked) b.text(f, "x", row.x + padX * 0.5f, ty, col);
        b.text(f, it.text, row.x + checkWidth + padX * 0.5f, ty, col);
        if (!it.shortcut.empty())
            b.text(f, it.shortcut, row.right() - padX - f.measure(it.shortcut).x, ty, th.textDisabled);
        iy += itemHeight;
    }
    b.outlineRect(r, th.border, th.borderWidth, th.cornerRadius);
}

bool MenuList::activate(int i) {
    if (i < 0 || i >= static_cast<int>(items.size())) return false;
    MenuItem& it = items[static_cast<std::size_t>(i)];
    if (it.separator || !it.enabled) return false;
    if (it.checkable) it.checked = !it.checked;
    if (it.action) it.action();
    return true;
}

// ------------------------------------------------------------------------------ MenuBar

MenuBar::MenuBar() {
    focusable = true;
}

MenuList& MenuBar::addMenu(const std::string& title) {
    menus_.push_back(std::make_unique<Menu>());
    menus_.back()->title = title;
    return menus_.back()->list;
}

float MenuBar::titleW(int i) const {
    return font().measure(menus_[static_cast<std::size_t>(i)]->title).x + 2.f * titlePadding;
}

Rect MenuBar::titleRect(int i) const {
    if (i < 0 || i >= menuCount()) return {};
    float x = abs.x;
    for (int k = 0; k < i; ++k) x += titleW(k);
    return {x, abs.y, titleW(i), abs.h};
}

int MenuBar::titleAt(float x, float y) const {
    for (int i = 0; i < menuCount(); ++i)
        if (titleRect(i).contains(x, y)) return i;
    return -1;
}

void MenuBar::open(int i) {
    if (i < 0 || i >= menuCount()) i = -1;
    open_ = i;
    hoverItem_ = -1;
}

Rect MenuBar::popupRect() const {
    if (open_ < 0) return {};
    const Rect t = titleRect(open_);
    const auto sz = menus_[static_cast<std::size_t>(open_)]->list.size(font());
    return {t.x, abs.bottom(), sz.x, sz.y};
}

bool MenuBar::onEvent(const Event& e) {
    if (!enabled) return false;
    if (e.type == EventType::MouseMove) {
        if (open_ < 0) return false;
        const int t = titleAt(e.x, e.y);
        if (t >= 0 && t != open_) open(t);
        hoverItem_ = popupOpen() ? menus_[static_cast<std::size_t>(open_)]->list.itemAt(popupRect(), e.x, e.y) : -1;
        return true;
    }
    if (e.type == EventType::MouseButton && e.button == MouseButton::Left && e.down) {
        const int t = titleAt(e.x, e.y);
        if (t >= 0) {
            open(open_ == t ? -1 : t);
            return true;
        }
        if (popupOpen()) {
            MenuList& l = menus_[static_cast<std::size_t>(open_)]->list;
            const int i = l.itemAt(popupRect(), e.x, e.y);
            if (i >= 0) {
                if (l.items[static_cast<std::size_t>(i)].enabled) {
                    open(-1); // close first: the action may rebuild the menus
                    l.activate(i);
                }
                return true;
            }
        }
        return false;
    }
    if (e.type == EventType::Key && e.keyDown && popupOpen()) {
        MenuList& l = menus_[static_cast<std::size_t>(open_)]->list;
        switch (e.key) {
        case KeyDown: hoverItem_ = l.step(hoverItem_, +1); return true;
        case KeyUp: hoverItem_ = l.step(hoverItem_, -1); return true;
        case KeyLeft: open((open_ + menuCount() - 1) % menuCount()); return true;
        case KeyRight: open((open_ + 1) % menuCount()); return true;
        case KeyEnter:
            if (hoverItem_ >= 0) {
                const int i = hoverItem_;
                open(-1);
                l.activate(i);
            }
            return true;
        default: break;
        }
    }
    return false;
}

void MenuBar::onFocusChanged(bool focusIn) {
    if (!focusIn) open(-1);
}

fuhgl::math::Vec2 MenuBar::desiredSize() const {
    float w = 0.f;
    for (int i = 0; i < menuCount(); ++i) w += titleW(i);
    return {w, font().lineHeight() + 8.f};
}

void MenuBar::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
    b.fillRect(r, th.titleBarBg.w > 0.f ? th.titleBarBg : th.panelBg);
    const Font f = font();
    float x = r.x;
    for (int i = 0; i < menuCount(); ++i) {
        const float w = titleW(i);
        if (i == open_) b.fillRect({x, r.y, w, r.h}, th.selection);
        b.text(f, menus_[static_cast<std::size_t>(i)]->title, x + titlePadding, r.y + (r.h - f.lineHeight()) * 0.5f, th.text);
        x += w;
    }
    b.fillRect({r.x, r.bottom() - 1.f, r.w, 1.f}, th.border);
}

void MenuBar::renderPopup(Batch2D& b, const Theme& th) const {
    if (open_ < 0) return;
    menus_[static_cast<std::size_t>(open_)]->list.render(b, th, font(), popupRect(), hoverItem_);
}

// -------------------------------------------------------------------------- ContextMenu

ContextMenu::ContextMenu() {
    sizeHint.prefW = 0.f;
    sizeHint.prefH = 0.f;
}

void ContextMenu::openAt(float x, float y, float boundsW, float boundsH) {
    x_ = x;
    y_ = y;
    bw_ = boundsW;
    bh_ = boundsH;
    open_ = true;
    hoverItem_ = -1;
}

Rect ContextMenu::popupRect() const {
    const auto sz = list.size(font());
    float x = x_, y = y_;
    if (bw_ > 0.f) x = std::max(0.f, std::min(x, bw_ - sz.x));
    if (bh_ > 0.f) y = std::max(0.f, std::min(y, bh_ - sz.y));
    return {x, y, sz.x, sz.y};
}

bool ContextMenu::onEvent(const Event& e) {
    if (!enabled || !popupOpen()) return false;
    if (e.type == EventType::MouseMove) {
        hoverItem_ = list.itemAt(popupRect(), e.x, e.y);
        return true;
    }
    if (e.type == EventType::MouseButton && e.down) {
        const int i = list.itemAt(popupRect(), e.x, e.y);
        if (i >= 0 && list.items[static_cast<std::size_t>(i)].enabled) {
            closePopup();
            list.activate(i);
        }
        return popupRect().contains(e.x, e.y);
    }
    return false;
}

void ContextMenu::renderPopup(Batch2D& b, const Theme& th) const {
    list.render(b, th, font(), popupRect(), hoverItem_);
}

} // namespace fuhglgraphics::ui
