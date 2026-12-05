#pragma once

/// @file viewport_view.hpp
/// @brief Editor 2.0 (Qt-free): the 3D viewport as a UI widget. It draws nothing itself (the
/// renderer shows the scene behind the UI); it receives the pointer input over the viewport
/// area: orbit / pan / zoom, click picking, gizmo dragging and the W/E/R/F/Delete shortcuts.

#include <fuhglgraphics/editor/document.hpp>
#include <fuhglgraphics/editor/gizmo.hpp>
#include <fuhglgraphics/ui/widget.hpp>

#include <fuhgl/cam/first_person.hpp>

#include <functional>
#include <string>

namespace fuhglgraphics::editor {

class ViewportView : public ui::Container {
public:
    struct Orbit {
        fuhgl::math::Vec3 target{0.f, 1.f, 0.f};
        float distance = 8.f;
        float yaw = 0.6f;
        float pitch = 0.45f;
    } orbit;
    fuhgl::FirstPersonCamera camera;

    EditorDocument* doc = nullptr;
    GizmoOverlay* gizmo = nullptr;
    /// @brief Renderer frame size in pixels and the UI -> frame pixel factor (HiDPI).
    int frameW = 0, frameH = 0;
    float pixelScale = 1.f;

    /// @brief A click picked a node (nullptr = empty space).
    std::function<void(scene::Node*)> onPicked;
    /// @brief A gizmo drag finished: node + start/end TRS (the app turns it into one undo step).
    struct Trs {
        fuhgl::math::Vec3 t;
        fuhgl::math::Quat r;
        fuhgl::math::Vec3 s;
    };
    std::function<void(scene::Node*, const Trs& start, const Trs& end)> onGizmoCommitted;
    std::function<void(const std::string&)> onStatus;
    std::function<void()> onDeleteRequested;
    std::function<void()> onFocusRequested;

    ViewportView();
    void applyOrbit();
    /// @brief Frames the orbit on `center` at `radius` (clamps the distance).
    void frame(const fuhgl::math::Vec3& center, float radius);

    bool onEvent(const ui::Event& e) override;
    ui::CursorKind cursorKind() const override { return ui::CursorKind::Arrow; }
    void render(ui::Batch2D&, const ui::Theme&, float, float) const override {} ///< transparent

private:
    float lastX_ = 0.f, lastY_ = 0.f, pressX_ = 0.f, pressY_ = 0.f;
    bool orbiting_ = false, panning_ = false, moved_ = false, gizmoDrag_ = false;
};

} // namespace fuhglgraphics::editor
