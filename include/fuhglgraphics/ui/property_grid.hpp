#pragma once

/// @file property_grid.hpp
/// @brief G41 UI: PropertyGrid - the inspector. A scrolling list of labelled editors grouped in
/// collapsible categories; each row is built from the existing widgets (LineEdit / Checkbox /
/// ComboBox). Rows are addressed by a key (any unique string, e.g. "transform/position"); the
/// application sets values with set*() (no change callback while doing so) and receives user
/// edits through the row's callback. Edits apply on Enter or when the field loses focus.

#include "containers.hpp"
#include "widgets.hpp"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace fuhglgraphics::ui {

class PropertyGrid : public ScrollArea {
public:
    float labelWidth = 130.f;
    float rowHeight = 22.f;

    PropertyGrid();

    // --- building ---------------------------------------------------------------------------
    /// @brief Starts a (collapsible) category; rows added afterwards belong to it.
    void beginCategory(const std::string& title, bool expanded = true);
    void addFloat(const std::string& key, const std::string& label, float value, std::function<void(float)> onChange,
                  float minV = -1e30f, float maxV = 1e30f);
    void addInt(const std::string& key, const std::string& label, int value, std::function<void(int)> onChange,
                int minV = -2147483647, int maxV = 2147483647);
    void addBool(const std::string& key, const std::string& label, bool value, std::function<void(bool)> onChange);
    void addString(const std::string& key, const std::string& label, const std::string& value,
                   std::function<void(const std::string&)> onChange);
    void addEnum(const std::string& key, const std::string& label, const std::vector<std::string>& items, int index,
                 std::function<void(int)> onChange);
    /// @brief Three float fields (position / rotation / scale ...).
    void addVec3(const std::string& key, const std::string& label, const float v[3],
                 std::function<void(const float[3])> onChange);
    /// @brief Four float fields r g b a (0..1).
    void addColor(const std::string& key, const std::string& label, const float rgba[4],
                  std::function<void(const float[4])> onChange);
    void clear();

    // --- updating (no callbacks) ------------------------------------------------------------
    bool setFloat(const std::string& key, float v);
    bool setInt(const std::string& key, int v);
    bool setBool(const std::string& key, bool v);
    bool setString(const std::string& key, const std::string& v);
    bool setEnum(const std::string& key, int index);
    bool setVec3(const std::string& key, const float v[3]);
    bool setColor(const std::string& key, const float rgba[4]);
    void setReadOnly(const std::string& key, bool ro);

    // --- queries ----------------------------------------------------------------------------
    bool has(const std::string& key) const { return rows_.count(key) != 0; }
    std::size_t rowCount() const { return rows_.size(); }
    /// @brief The editor widgets of a row (nullptr entries unused), for tests / custom styling.
    Widget* editor(const std::string& key, int i = 0) const;
    bool categoryExpanded(const std::string& title) const;
    void setCategoryExpanded(const std::string& title, bool expanded);

    void arrangeChildren(const Rect& absRect) override;

private:
    struct Row {
        Container* container = nullptr;
        Label* label = nullptr;
        Widget* w[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
        int count = 0;
        int cat = 0;
    };
    struct Cat {
        std::string title;
        Button* header = nullptr;
        bool expanded = true;
    };
    std::map<std::string, Row> rows_;
    std::vector<std::string> order_; ///< row keys in insertion order
    std::vector<Cat> cats_;
    bool updating_ = false; ///< true while set*() writes (suppresses callbacks)

    Row& newRow(const std::string& key, const std::string& label);
    LineEdit& numEdit(Row& r, const std::string& init, std::function<void(LineEdit&)> commit);
    LineEdit* edit(const std::string& key, int i);
    void refreshHeader(int cat);
};

} // namespace fuhglgraphics::ui
