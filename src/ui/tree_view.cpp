// G41 2D UI layer: TreeView (see tree_view.hpp).

#include <fuhglgraphics/ui/tree_view.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::ui {

namespace {

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

bool containsId(const TreeNode& n, std::int64_t id) {
    if (n.id == id) return true;
    for (const auto& c : n.children)
        if (containsId(*c, id)) return true;
    return false;
}

void expandRec(TreeNode& n, int depth, int maxDepth) {
    if (depth >= maxDepth) return;
    for (auto& c : n.children) {
        if (!c->children.empty()) c->expanded = true;
        expandRec(*c, depth + 1, maxDepth);
    }
}

void collapseRec(TreeNode& n) {
    for (auto& c : n.children) {
        c->expanded = false;
        collapseRec(*c);
    }
}

} // namespace

TreeView::TreeView() {
    focusable = true;
    sizeHint.prefW = 220.f;
    sizeHint.prefH = 200.f;
    root.id = -1;
    root.expanded = true;
}

void TreeView::indexRec(TreeNode& n, std::int64_t parentId) const {
    for (auto& c : n.children) {
        index_[c->id] = {c.get(), parentId};
        indexRec(*c, c->id);
    }
}

void TreeView::ensureIndex() const {
    if (!indexDirty_) return;
    index_.clear();
    indexRec(const_cast<TreeNode&>(root), -1);
    indexDirty_ = false;
}

TreeNode* TreeView::find(std::int64_t id) {
    if (id < 0) return nullptr;
    ensureIndex();
    const auto it = index_.find(id);
    return it == index_.end() ? nullptr : it->second.node;
}
const TreeNode* TreeView::find(std::int64_t id) const { return const_cast<TreeView*>(this)->find(id); }

std::int64_t TreeView::parentOf(std::int64_t id) const {
    if (id < 0) return -1;
    ensureIndex();
    const auto it = index_.find(id);
    return it == index_.end() ? -1 : it->second.parent;
}

TreeNode* TreeView::add(std::int64_t parentId, std::int64_t id, const std::string& text) {
    if (id < 0 || find(id)) return nullptr;
    TreeNode* parent = parentId < 0 ? &root : find(parentId);
    if (!parent) return nullptr;
    TreeNode& n = parent->append(id, text);
    index_[id] = {&n, parentId < 0 ? -1 : parentId};
    dirty_ = true;
    return &n;
}

bool TreeView::remove(std::int64_t id) {
    if (id < 0) return false;
    ensureIndex();
    const auto it = index_.find(id);
    if (it == index_.end()) return false;
    TreeNode* parent = it->second.parent < 0 ? &root : find(it->second.parent);
    if (!parent) return false;
    for (std::size_t i = 0; i < parent->children.size(); ++i) {
        if (parent->children[i]->id != id) continue;
        TreeNode& gone = *parent->children[i];
        if (selected.get() >= 0 && containsId(gone, selected.get())) selected.set(-1);
        const std::function<void(const TreeNode&)> unindex = [&](const TreeNode& n) {
            index_.erase(n.id);
            for (const auto& c : n.children) unindex(*c);
        };
        unindex(gone);
        parent->children.erase(parent->children.begin() + static_cast<std::ptrdiff_t>(i)); // node addresses of the others stay valid
        dirty_ = true;
        clampScroll();
        return true;
    }
    return false;
}

void TreeView::clear() {
    root.children.clear();
    selected.set(-1);
    scroll = 0.f;
    hoverRow_ = -1;
    dirty_ = true;
    indexDirty_ = true;
}

bool TreeView::setLabel(std::int64_t id, const std::string& text) {
    TreeNode* n = find(id);
    if (!n) return false;
    n->text = text;
    return true;
}

void TreeView::rebuildRec(TreeNode& n, int depth) const {
    for (auto& c : n.children) {
        rows_.push_back({c.get(), depth});
        if (c->expanded) rebuildRec(*c, depth + 1);
    }
}

void TreeView::rebuild() const {
    if (!dirty_) return;
    rows_.clear();
    rebuildRec(const_cast<TreeNode&>(root), 0);
    dirty_ = false;
}

std::size_t TreeView::rowCount() const {
    rebuild();
    return rows_.size();
}

const TreeNode* TreeView::rowNode(std::size_t i, int* depth) const {
    rebuild();
    if (i >= rows_.size()) return nullptr;
    if (depth) *depth = rows_[i].depth;
    return rows_[i].node;
}

int TreeView::rowOf(std::int64_t id) const {
    rebuild();
    for (std::size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].node->id == id) return static_cast<int>(i);
    return -1;
}

float TreeView::maxScroll() const {
    rebuild();
    return rows_.empty() ? 0.f : std::max(0.f, static_cast<float>(rows_.size()) * itemHeight - abs.h);
}

void TreeView::ensureRowVisible(int i) {
    rebuild();
    if (i < 0 || i >= static_cast<int>(rows_.size())) return;
    const float top = static_cast<float>(i) * itemHeight;
    if (top < scroll) scroll = top;
    if (top + itemHeight > scroll + abs.h) scroll = top + itemHeight - abs.h;
    scroll = clampf(scroll, 0.f, maxScroll());
}

bool TreeView::toggle(TreeNode& n, bool open) {
    if (!n.hasChildren()) return false;
    if (open && n.lazy) {
        n.lazy = false; // loadChildren may leave it a leaf
        if (loadChildren) loadChildren(n);
        indexDirty_ = true; // the callback appended nodes directly
    }
    if (n.expanded == open) {
        dirty_ = true; // lazy load may have added rows
        return true;
    }
    n.expanded = open && !n.children.empty();
    dirty_ = true;
    clampScroll();
    return true;
}

bool TreeView::expand(std::int64_t id, bool open) {
    TreeNode* n = find(id);
    if (!n) return false;
    return toggle(*n, open);
}

void TreeView::expandAll(int maxDepth) {
    expandRec(root, 0, maxDepth);
    dirty_ = true;
    clampScroll();
}

void TreeView::collapseAll() {
    collapseRec(root);
    dirty_ = true;
    clampScroll();
}

bool TreeView::select(std::int64_t id) {
    if (!find(id)) return false;
    // expand the ancestors so the row exists
    std::int64_t p = parentOf(id);
    while (p >= 0) {
        if (TreeNode* pn = find(p)) {
            if (!pn->expanded) {
                pn->expanded = true;
                dirty_ = true;
            }
        }
        p = parentOf(p);
    }
    selected.set(id);
    ensureRowVisible(rowOf(id));
    return true;
}

void TreeView::selectRow(int i) {
    rebuild();
    if (rows_.empty()) return;
    i = std::max(0, std::min(i, static_cast<int>(rows_.size()) - 1));
    selected.set(rows_[static_cast<std::size_t>(i)].node->id);
    ensureRowVisible(i);
}

int TreeView::rowAt(float absY) const {
    rebuild();
    const float s = std::min(scroll, maxScroll());
    const int idx = static_cast<int>(std::floor((absY - abs.y + s) / itemHeight));
    return idx >= 0 && idx < static_cast<int>(rows_.size()) ? idx : -1;
}

Rect TreeView::thumbRect() const {
    const float ms = maxScroll();
    if (ms <= 0.f || abs.h <= 0.f) return {};
    const float contentH = static_cast<float>(rows_.size()) * itemHeight;
    const float thumbH = std::max(16.f, abs.h * abs.h / contentH);
    const float y = abs.y + (abs.h - thumbH) * std::min(scroll, ms) / ms;
    const float w = theme ? theme->scrollbarWidth : 6.f;
    return {abs.right() - w - 2.f, y, w, thumbH};
}

bool TreeView::onEvent(const Event& e) {
    if (!enabled) return false;
    rebuild();
    clampScroll();
    const float ms = maxScroll();
    switch (e.type) {
    case EventType::Wheel:
        if (ms <= 0.f) return false;
        scroll = clampf(scroll - e.wheelDelta * itemHeight * 3.f, 0.f, ms);
        return true;
    case EventType::MouseMove:
        if (draggingThumb_) {
            const Rect t = thumbRect();
            const float range = abs.h - t.h;
            scroll = range > 0.f ? clampf((e.y - dragOffset_ - abs.y) / range * ms, 0.f, ms) : 0.f;
            return true;
        }
        hoverRow_ = containsAbs(e.x, e.y) ? rowAt(e.y) : -1;
        return false;
    case EventType::MouseButton: {
        if (e.button != MouseButton::Left) return false;
        if (!e.down) {
            draggingThumb_ = false;
            return true;
        }
        if (!containsAbs(e.x, e.y)) return false;
        if (const Rect t = thumbRect(); !t.empty()) {
            if (t.inset(-2.f).contains(e.x, e.y)) {
                draggingThumb_ = true;
                dragOffset_ = e.y - t.y;
                return true;
            }
            if (e.x >= t.x - 2.f) {
                scroll = clampf(scroll + (e.y < t.y ? -abs.h : abs.h), 0.f, ms);
                return true;
            }
        }
        const int row = rowAt(e.y);
        if (row < 0) return true;
        TreeNode& n = *rows_[static_cast<std::size_t>(row)].node;
        const int depth = rows_[static_cast<std::size_t>(row)].depth;
        const float arrowX = abs.x + 4.f + static_cast<float>(depth) * indent;
        if (n.hasChildren() && e.x >= arrowX - 2.f && e.x < arrowX + indent) { // click on the expander
            lastToggled_ = n.id;
            toggle(n, !n.expanded);
            toggled.emit();
            return true;
        }
        const bool dbl = n.id == lastClickId_ && time - lastClickTime_ < 0.4f;
        selected.set(n.id);
        if (dbl) {
            lastClickId_ = -2;
            if (n.hasChildren()) {
                lastToggled_ = n.id;
                toggle(n, !n.expanded);
                toggled.emit();
            }
            activated.emit();
        } else {
            lastClickId_ = n.id;
            lastClickTime_ = time;
        }
        return true;
    }
    case EventType::Key: {
        if (!e.keyDown || rows_.empty()) return false;
        const int page = std::max(1, static_cast<int>(abs.h / itemHeight) - 1);
        const int cur = rowOf(selected.get());
        switch (e.key) {
        case KeyUp: selectRow(cur < 0 ? 0 : cur - 1); return true;
        case KeyDown: selectRow(cur < 0 ? 0 : cur + 1); return true;
        case KeyPageUp: selectRow(cur - page); return true;
        case KeyPageDown: selectRow(cur + page); return true;
        case KeyHome: selectRow(0); return true;
        case KeyEnd: selectRow(static_cast<int>(rows_.size()) - 1); return true;
        case KeyRight:
            if (cur >= 0) {
                TreeNode& n = *rows_[static_cast<std::size_t>(cur)].node;
                if (n.hasChildren() && !n.expanded) {
                    lastToggled_ = n.id;
                    toggle(n, true);
                    toggled.emit();
                } else if (!n.children.empty()) {
                    selectRow(cur + 1); // first child
                }
            }
            return true;
        case KeyLeft:
            if (cur >= 0) {
                TreeNode& n = *rows_[static_cast<std::size_t>(cur)].node;
                if (n.expanded) {
                    lastToggled_ = n.id;
                    toggle(n, false);
                    toggled.emit();
                } else if (const std::int64_t p = parentOf(n.id); p >= 0) {
                    select(p);
                }
            }
            return true;
        case KeyEnter:
            if (cur >= 0) activated.emit();
            return true;
        case KeySpace:
            if (cur >= 0) {
                TreeNode& n = *rows_[static_cast<std::size_t>(cur)].node;
                if (n.hasChildren()) {
                    lastToggled_ = n.id;
                    toggle(n, !n.expanded);
                    toggled.emit();
                }
            }
            return true;
        default: return false;
        }
    }
    default:
        return false;
    }
}

void TreeView::render(Batch2D& b, const Theme& th, float ox, float oy) const {
    rebuild();
    const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
    b.fillRect(r, enabled ? th.controlBg : th.controlDisabled, nullptr, {}, th.cornerRadius);
    b.pushScissor(r.inset(1.f));
    const Font f = font();
    const float ms = rows_.empty() ? 0.f : std::max(0.f, static_cast<float>(rows_.size()) * itemHeight - r.h);
    const float s = std::min(scroll, ms);
    const bool bar = ms > 0.f;
    const float rowW = r.w - 2.f - (bar ? th.scrollbarWidth + 3.f : 0.f);
    const int first = std::max(0, static_cast<int>(s / itemHeight));
    for (int i = first; i < static_cast<int>(rows_.size()); ++i) {
        const float iy = r.y + static_cast<float>(i) * itemHeight - s;
        if (iy > r.bottom()) break;
        const Row& row = rows_[static_cast<std::size_t>(i)];
        const TreeNode& n = *row.node;
        if (n.id == selected.get())
            b.fillRect({r.x + 1.f, iy, rowW, itemHeight}, focused ? th.selection : fuhgl::math::Vec4{th.selection.x, th.selection.y, th.selection.z, th.selection.w * 0.7f});
        else if (hovered && i == hoverRow_ && enabled)
            b.fillRect({r.x + 1.f, iy, rowW, itemHeight}, th.itemHover);
        const float x0 = r.x + 4.f + static_cast<float>(row.depth) * indent;
        const float ty = iy + (itemHeight - f.lineHeight()) * 0.5f;
        const fuhgl::math::Vec4 tc = !enabled ? th.textDisabled : (n.color.w > 0.f ? n.color : th.text);
        if (n.hasChildren()) b.text(f, n.expanded ? "v" : ">", x0 + 1.f, ty, th.textDisabled);
        b.text(f, n.text, x0 + indent, ty, tc);
    }
    if (bar) {
        const float contentH = static_cast<float>(rows_.size()) * itemHeight;
        const float thumbH = std::max(16.f, r.h * r.h / contentH);
        const Rect t{r.right() - th.scrollbarWidth - 2.f, r.y + (r.h - thumbH) * s / ms, th.scrollbarWidth, thumbH};
        fuhgl::math::Vec4 sc = th.scrollbar;
        if (draggingThumb_) sc.w = std::min(1.f, sc.w * 1.8f);
        b.fillRect(t, sc, nullptr, {}, th.scrollbarWidth * 0.5f);
    }
    b.popScissor();
    b.outlineRect(r, focused ? th.accent : th.border, th.borderWidth, th.cornerRadius);
}

} // namespace fuhglgraphics::ui
