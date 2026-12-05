// G41 2D UI layer: PropertyGrid (inspector), see property_grid.hpp.

#include <fuhglgraphics/ui/property_grid.hpp>

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstdlib>

namespace fuhglgraphics::ui {

namespace {

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

std::string fmtFloat(float v) {
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.4f", static_cast<double>(v));
    std::string s = buf;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s.empty() || s == "-0" ? "0" : s;
}

bool parseFloat(const std::string& s, float& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (end == s.c_str() || *end != '\0') return false;
    out = v;
    return true;
}

bool numericChars(const std::string& s) {
    for (char c : s)
        if (!((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.' || c == 'e' || c == 'E')) return false;
    return true;
}

/// Small colour preview next to the rgba fields.
class Swatch : public Widget {
public:
    fuhgl::math::Vec4 color{1.f, 1.f, 1.f, 1.f};
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override {
        const Rect r{ox + rect.x, oy + rect.y, rect.w, rect.h};
        b.fillRect(r, color);
        b.outlineRect(r, th.border);
    }
};

} // namespace

PropertyGrid::PropertyGrid() {
    padding = 4.f;
    layout.reset(); // rows are placed by arrangeChildren()
}

PropertyGrid::Row& PropertyGrid::newRow(const std::string& key, const std::string& label) {
    if (cats_.empty()) beginCategory("General");
    Row& r = rows_[key]; // re-adding a key replaces nothing: clear() first for a rebuild
    if (r.container) return r;
    r.cat = static_cast<int>(cats_.size()) - 1;
    r.container = &add<Container>();
    r.container->padding = 0.f;
    r.container->name = key;
    r.label = &r.container->add<Label>();
    r.label->text.set(label);
    order_.push_back(key);
    return r;
}

void PropertyGrid::beginCategory(const std::string& title, bool expanded) {
    Cat c;
    c.title = title;
    c.expanded = expanded;
    c.header = &add<Button>();
    c.header->name = "category:" + title;
    cats_.push_back(c);
    const int idx = static_cast<int>(cats_.size()) - 1;
    refreshHeader(idx);
    c.header->clicked.connect([this, idx] {
        cats_[static_cast<std::size_t>(idx)].expanded = !cats_[static_cast<std::size_t>(idx)].expanded;
        refreshHeader(idx);
    });
}

void PropertyGrid::refreshHeader(int cat) {
    Cat& c = cats_[static_cast<std::size_t>(cat)];
    c.header->text.set(std::string(c.expanded ? "v " : "> ") + c.title);
}

LineEdit& PropertyGrid::numEdit(Row& r, const std::string& init, std::function<void(LineEdit&)> commit) {
    LineEdit& e = r.container->add<LineEdit>();
    e.text.set(init);
    e.validator = numericChars;
    LineEdit* p = &e;
    e.committed.connect([this, p, commit = std::move(commit)] {
        if (!updating_) commit(*p);
    });
    r.w[r.count++] = &e;
    return e;
}

LineEdit* PropertyGrid::edit(const std::string& key, int i) {
    auto it = rows_.find(key);
    if (it == rows_.end() || i < 0 || i >= it->second.count) return nullptr;
    return dynamic_cast<LineEdit*>(it->second.w[i]);
}

void PropertyGrid::addFloat(const std::string& key, const std::string& label, float value,
                            std::function<void(float)> onChange, float minV, float maxV) {
    Row& r = newRow(key, label);
    if (r.count) return;
    numEdit(r, fmtFloat(clampf(value, minV, maxV)), [this, onChange, minV, maxV](LineEdit& e) {
        float v;
        if (!parseFloat(e.text.get(), v)) return;
        v = clampf(v, minV, maxV);
        updating_ = true;
        e.text.set(fmtFloat(v));
        updating_ = false;
        if (onChange) onChange(v);
    });
}

void PropertyGrid::addInt(const std::string& key, const std::string& label, int value, std::function<void(int)> onChange,
                          int minV, int maxV) {
    Row& r = newRow(key, label);
    if (r.count) return;
    numEdit(r, std::to_string(std::max(minV, std::min(maxV, value))), [this, onChange, minV, maxV](LineEdit& e) {
        float f;
        if (!parseFloat(e.text.get(), f)) return;
        const double d = std::max(static_cast<double>(minV), std::min(static_cast<double>(maxV), std::round(static_cast<double>(f))));
        const int v = static_cast<int>(d);
        updating_ = true;
        e.text.set(std::to_string(v));
        updating_ = false;
        if (onChange) onChange(v);
    });
}

void PropertyGrid::addBool(const std::string& key, const std::string& label, bool value, std::function<void(bool)> onChange) {
    Row& r = newRow(key, label);
    if (r.count) return;
    Checkbox& c = r.container->add<Checkbox>();
    c.checked.set(value);
    Checkbox* p = &c;
    c.toggled.connect([this, p, onChange = std::move(onChange)] {
        if (!updating_ && onChange) onChange(p->checked.get());
    });
    r.w[r.count++] = &c;
}

void PropertyGrid::addString(const std::string& key, const std::string& label, const std::string& value,
                             std::function<void(const std::string&)> onChange) {
    Row& r = newRow(key, label);
    if (r.count) return;
    LineEdit& e = r.container->add<LineEdit>();
    e.text.set(value);
    LineEdit* p = &e;
    e.committed.connect([this, p, onChange = std::move(onChange)] {
        if (!updating_ && onChange) onChange(p->text.get());
    });
    r.w[r.count++] = &e;
}

void PropertyGrid::addEnum(const std::string& key, const std::string& label, const std::vector<std::string>& items,
                           int index, std::function<void(int)> onChange) {
    Row& r = newRow(key, label);
    if (r.count) return;
    ComboBox& c = r.container->add<ComboBox>();
    c.items = items;
    c.selected.set(index);
    ComboBox* p = &c;
    c.selected.onChanged().connect([this, p, onChange = std::move(onChange)] {
        if (!updating_ && onChange) onChange(p->selected.get());
    });
    r.w[r.count++] = &c;
}

void PropertyGrid::addVec3(const std::string& key, const std::string& label, const float v[3],
                           std::function<void(const float[3])> onChange) {
    Row& r = newRow(key, label);
    if (r.count) return;
    Row* rp = &r;
    auto commit = [this, rp, onChange = std::move(onChange)](LineEdit&) {
        float out[3];
        for (int i = 0; i < 3; ++i) {
            auto* e = static_cast<LineEdit*>(rp->w[i]);
            if (!parseFloat(e->text.get(), out[i])) return;
        }
        updating_ = true;
        for (int i = 0; i < 3; ++i) static_cast<LineEdit*>(rp->w[i])->text.set(fmtFloat(out[i]));
        updating_ = false;
        if (onChange) onChange(out);
    };
    for (int i = 0; i < 3; ++i) numEdit(r, fmtFloat(v[i]), commit);
}

void PropertyGrid::addColor(const std::string& key, const std::string& label, const float rgba[4],
                            std::function<void(const float[4])> onChange) {
    Row& r = newRow(key, label);
    if (r.count) return;
    Row* rp = &r;
    auto commit = [this, rp, onChange = std::move(onChange)](LineEdit&) {
        float out[4];
        for (int i = 0; i < 4; ++i) {
            auto* e = static_cast<LineEdit*>(rp->w[i]);
            if (!parseFloat(e->text.get(), out[i])) return;
            out[i] = clampf(out[i], 0.f, 1.f);
        }
        updating_ = true;
        for (int i = 0; i < 4; ++i) static_cast<LineEdit*>(rp->w[i])->text.set(fmtFloat(out[i]));
        updating_ = false;
        static_cast<Swatch*>(rp->w[4])->color = {out[0], out[1], out[2], out[3]};
        if (onChange) onChange(out);
    };
    for (int i = 0; i < 4; ++i) numEdit(r, fmtFloat(clampf(rgba[i], 0.f, 1.f)), commit);
    Swatch& sw = r.container->add<Swatch>();
    sw.color = {rgba[0], rgba[1], rgba[2], rgba[3]};
    r.w[r.count++] = &sw;
}

void PropertyGrid::clear() {
    children.clear();
    rows_.clear();
    order_.clear();
    cats_.clear();
    scrollY = 0.f;
}

// --- updating ---------------------------------------------------------------------------------

bool PropertyGrid::setFloat(const std::string& key, float v) {
    LineEdit* e = edit(key, 0);
    if (!e) return false;
    if (!e->focused) { // never clobber a field the user is typing in
        updating_ = true;
        e->text.set(fmtFloat(v));
        updating_ = false;
    }
    return true;
}

bool PropertyGrid::setInt(const std::string& key, int v) {
    LineEdit* e = edit(key, 0);
    if (!e) return false;
    if (!e->focused) {
        updating_ = true;
        e->text.set(std::to_string(v));
        updating_ = false;
    }
    return true;
}

bool PropertyGrid::setBool(const std::string& key, bool v) {
    auto it = rows_.find(key);
    auto* c = it == rows_.end() ? nullptr : dynamic_cast<Checkbox*>(it->second.w[0]);
    if (!c) return false;
    updating_ = true;
    c->checked.set(v);
    updating_ = false;
    return true;
}

bool PropertyGrid::setString(const std::string& key, const std::string& v) {
    LineEdit* e = edit(key, 0);
    if (!e) return false;
    if (!e->focused) {
        updating_ = true;
        e->text.set(v);
        updating_ = false;
    }
    return true;
}

bool PropertyGrid::setEnum(const std::string& key, int index) {
    auto it = rows_.find(key);
    auto* c = it == rows_.end() ? nullptr : dynamic_cast<ComboBox*>(it->second.w[0]);
    if (!c) return false;
    updating_ = true;
    c->selected.set(index);
    updating_ = false;
    return true;
}

bool PropertyGrid::setVec3(const std::string& key, const float v[3]) {
    auto it = rows_.find(key);
    if (it == rows_.end() || it->second.count != 3) return false;
    for (int i = 0; i < 3; ++i) {
        LineEdit* e = edit(key, i);
        if (!e || e->focused) continue;
        updating_ = true;
        e->text.set(fmtFloat(v[i]));
        updating_ = false;
    }
    return true;
}

bool PropertyGrid::setColor(const std::string& key, const float rgba[4]) {
    auto it = rows_.find(key);
    if (it == rows_.end() || it->second.count != 5) return false;
    for (int i = 0; i < 4; ++i) {
        LineEdit* e = edit(key, i);
        if (!e || e->focused) continue;
        updating_ = true;
        e->text.set(fmtFloat(clampf(rgba[i], 0.f, 1.f)));
        updating_ = false;
    }
    static_cast<Swatch*>(it->second.w[4])->color = {rgba[0], rgba[1], rgba[2], rgba[3]};
    return true;
}

void PropertyGrid::setReadOnly(const std::string& key, bool ro) {
    auto it = rows_.find(key);
    if (it == rows_.end()) return;
    for (int i = 0; i < it->second.count; ++i) it->second.w[i]->enabled = !ro;
}

Widget* PropertyGrid::editor(const std::string& key, int i) const {
    auto it = rows_.find(key);
    return it == rows_.end() || i < 0 || i >= it->second.count ? nullptr : it->second.w[i];
}

bool PropertyGrid::categoryExpanded(const std::string& title) const {
    for (const Cat& c : cats_)
        if (c.title == title) return c.expanded;
    return false;
}

void PropertyGrid::setCategoryExpanded(const std::string& title, bool expanded) {
    for (std::size_t i = 0; i < cats_.size(); ++i)
        if (cats_[i].title == title) {
            cats_[i].expanded = expanded;
            refreshHeader(static_cast<int>(i));
        }
}

// --- layout -----------------------------------------------------------------------------------

void PropertyGrid::arrangeChildren(const Rect& absRect) {
    const Rect area = contentArea(absRect);
    const float w = area.w;
    float y = 0.f;
    const float gap = 2.f;
    for (std::size_t ci = 0; ci < cats_.size(); ++ci) {
        Cat& c = cats_[ci];
        c.header->rect = {0.f, y, w, rowHeight};
        y += rowHeight + gap;
        for (const std::string& key : order_) {
            Row& r = rows_[key];
            if (r.cat != static_cast<int>(ci)) continue;
            r.container->visible = c.expanded;
            if (!c.expanded) continue;
            r.container->rect = {0.f, y, w, rowHeight};
            y += rowHeight + gap;
            const float lw = std::min(labelWidth, w * 0.5f);
            r.label->rect = {4.f, 0.f, lw - 4.f, rowHeight};
            const float x0 = lw;
            const bool color = r.count == 5;
            const int n = color ? 4 : std::max(1, r.count);
            const float sw = color ? rowHeight : 0.f;
            const float each = std::max(10.f, (w - x0 - sw - (color ? gap : 0.f) - gap * static_cast<float>(n - 1)) / static_cast<float>(n));
            for (int i = 0; i < r.count; ++i) {
                if (color && i == 4) r.w[i]->rect = {x0 + (each + gap) * 4.f, 1.f, sw, rowHeight - 2.f};
                else r.w[i]->rect = {x0 + (each + gap) * static_cast<float>(i), 0.f, each, rowHeight};
            }
        }
    }
    ScrollArea::arrangeChildren(absRect); // layout == nullptr: only content height + scroll clamp
}

} // namespace fuhglgraphics::ui
