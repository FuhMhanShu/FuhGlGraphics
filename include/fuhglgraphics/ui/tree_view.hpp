#pragma once

/// @file tree_view.hpp
/// @brief G41 UI: TreeView — hierarchical list with expand/collapse, single selection,
/// keyboard navigation, lazy children and a scrollbar. The widget owns a plain `TreeNode`
/// tree (id + label + children); applications mirror their data into it (scene graph,
/// asset folders, ...). Only the visible rows are drawn, so 100k expanded rows cost the
/// same per frame as 30 (the flat row list is rebuilt only when the tree changed).
///
/// Editing contract: use add()/remove()/clear()/expand()/setLabel() — or call setDirty()
/// after touching `root`/`TreeNode::children` directly; rows cache node pointers.

#include "binding.hpp"
#include "widget.hpp"

#include <cstdint>
#include <memory>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace fuhglgraphics::ui {

struct TreeNode {
    std::int64_t id = 0;                                  ///< unique within the tree (>= 0)
    std::string text;
    std::vector<std::unique_ptr<TreeNode>> children;       ///< owned: node addresses stay stable
    bool expanded = false;
    bool lazy = false;                                    ///< has children that are not loaded yet (shows an arrow)
    fuhgl::math::Vec4 color{0.f, 0.f, 0.f, 0.f};          ///< w == 0 -> theme text
    bool hasChildren() const { return lazy || !children.empty(); }
    /// @brief Appends a child (for loadChildren callbacks and bulk building).
    TreeNode& append(std::int64_t childId, const std::string& label) {
        children.push_back(std::make_unique<TreeNode>());
        children.back()->id = childId;
        children.back()->text = label;
        return *children.back();
    }
};

class TreeView : public Widget {
public:
    TreeNode root;                                        ///< invisible root: its children are the top level
    Property<std::int64_t> selected{-1};                  ///< id of the selected node (-1 = none)
    Signal activated;                                     ///< double click / Enter on the selected node
    Signal toggled;                                       ///< a node was expanded/collapsed by the user (see lastToggled())
    /// @brief Called the first time a `lazy` node is expanded: append its children (the view
    /// clears `lazy` afterwards, so an empty result simply shows a leaf).
    std::function<void(TreeNode&)> loadChildren;
    float itemHeight = 18.f;
    float indent = 14.f;
    float scroll = 0.f;                                   ///< pixels scrolled down

    TreeView();

    // --- editing ---------------------------------------------------------------------------
    /// @brief Adds a child under `parentId` (-1 = top level). nullptr when the parent is unknown
    /// or `id` already exists.
    TreeNode* add(std::int64_t parentId, std::int64_t id, const std::string& text);
    /// @brief Removes a node with its subtree (clears the selection when it was inside).
    bool remove(std::int64_t id);
    void clear();
    bool setLabel(std::int64_t id, const std::string& text);
    void setDirty() { dirty_ = true; indexDirty_ = true; }

    // --- queries / state -------------------------------------------------------------------
    TreeNode* find(std::int64_t id);
    const TreeNode* find(std::int64_t id) const;
    /// @brief Parent id of `id` (-1 for top-level nodes and unknown ids).
    std::int64_t parentOf(std::int64_t id) const;
    /// @brief Expands/collapses (fires loadChildren for a lazy node). false for unknown/leaf nodes.
    bool expand(std::int64_t id, bool open = true);
    void expandAll(int maxDepth = 64);
    void collapseAll();
    /// @brief Selects `id`, expands its ancestors and scrolls it into view. false when unknown.
    bool select(std::int64_t id);
    std::int64_t lastToggled() const { return lastToggled_; }
    std::size_t rowCount() const;
    /// @brief The node shown in visible row `i` (nullptr out of range) and its depth.
    const TreeNode* rowNode(std::size_t i, int* depth = nullptr) const;
    int rowOf(std::int64_t id) const; ///< visible row index or -1
    float maxScroll() const;
    /// @brief Scrolls so row `i` is fully visible.
    void ensureRowVisible(int i);
    int hoveredRow() const { return hoverRow_; }

    CursorKind cursorKind() const override { return enabled ? CursorKind::Hand : CursorKind::Arrow; }
    bool onEvent(const Event& e) override;
    fuhgl::math::Vec2 desiredSize() const override { return {sizeHint.prefW, sizeHint.prefH}; }
    void render(Batch2D& b, const Theme& th, float ox, float oy) const override;

private:
    struct Row {
        TreeNode* node;
        int depth;
    };
    struct IndexEntry {
        TreeNode* node;
        std::int64_t parent;
    };
    mutable std::vector<Row> rows_;
    mutable bool dirty_ = true;
    mutable std::unordered_map<std::int64_t, IndexEntry> index_; ///< id -> node + parent id (O(1) find/add)
    mutable bool indexDirty_ = true;
    void ensureIndex() const;
    void indexRec(TreeNode& n, std::int64_t parentId) const;
    int hoverRow_ = -1;
    bool draggingThumb_ = false;
    float dragOffset_ = 0.f;
    float lastClickTime_ = -10.f;
    std::int64_t lastClickId_ = -2;
    std::int64_t lastToggled_ = -1;

    void rebuild() const;
    void rebuildRec(TreeNode& n, int depth) const;
    int rowAt(float absY) const;
    Rect thumbRect() const;
    bool toggle(TreeNode& n, bool open);
    void selectRow(int i);
    void clampScroll() { scroll = scroll < 0.f ? 0.f : (scroll > maxScroll() ? maxScroll() : scroll); }
};

} // namespace fuhglgraphics::ui
