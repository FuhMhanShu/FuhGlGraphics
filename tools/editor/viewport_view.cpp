#include "viewport_view.hpp"

#include <fuhglgraphics/scene/picking.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::editor {

using fuhgl::math::Vec3;

ViewportView::ViewportView() {
    focusable = true;
    padding = 0.f;
}

void ViewportView::applyOrbit() {
    const float cp = std::cos(orbit.pitch);
    camera.position = orbit.target + Vec3{std::sin(orbit.yaw) * cp, std::sin(orbit.pitch), -std::cos(orbit.yaw) * cp} * orbit.distance;
    const Vec3 d = fuhgl::math::normalize(orbit.target - camera.position);
    camera.yaw = std::atan2(d.x, -d.z);
    camera.pitch = std::asin(d.y);
    camera.fovY = fuhgl::math::radians(55.f);
}

void ViewportView::frame(const Vec3& center, float radius) {
    orbit.target = center;
    orbit.distance = std::max(1.5f, std::min(500.f, radius * 2.6f));
}

bool ViewportView::onEvent(const ui::Event& e) {
    if (!enabled) return false;
    const float k = pixelScale;
    switch (e.type) {
    case ui::EventType::MouseButton: {
        if (e.down) {
            pressX_ = lastX_ = e.x;
            pressY_ = lastY_ = e.y;
            moved_ = false;
            orbiting_ = e.button == ui::MouseButton::Left;
            panning_ = e.button == ui::MouseButton::Right || e.button == ui::MouseButton::Middle;
            if (e.button == ui::MouseButton::Left && gizmo && gizmo->created() && gizmo->target() && doc) {
                applyOrbit();
                const std::string part = gizmo->pickPart(camera, frameW, frameH, e.x * k, e.y * k);
                if (!part.empty()) {
                    gizmo->beginDrag(part, camera, frameW, frameH, e.x * k, e.y * k);
                    gizmoDrag_ = true;
                    orbiting_ = panning_ = false;
                    if (onStatus) onStatus("gizmo " + part);
                }
            }
            return true;
        }
        // release
        if (gizmoDrag_ && e.button == ui::MouseButton::Left) {
            gizmoDrag_ = false;
            scene::Node* n = gizmo ? gizmo->target() : nullptr;
            if (n && onGizmoCommitted)
                onGizmoCommitted(n, Trs{gizmo->dragStartT, gizmo->dragStartR, gizmo->dragStartS},
                                 Trs{n->translation, n->rotation, n->scale});
            if (gizmo) gizmo->endDrag();
            return true;
        }
        if (!moved_ && e.button == ui::MouseButton::Left && doc && frameW > 0 && frameH > 0) {
            applyOrbit();
            scene::PickHit hit;
            if (scene::pick(doc->scene(), &camera, frameW, frameH, e.x * k, e.y * k, hit) && hit.hit && hit.node) {
                if (onPicked) onPicked(const_cast<scene::Node*>(hit.node));
                if (onStatus) onStatus("picked " + hit.node->name());
            } else if (onPicked) {
                onPicked(nullptr);
            }
        }
        orbiting_ = panning_ = false;
        return true;
    }
    case ui::EventType::MouseMove: {
        const float dx = e.x - lastX_, dy = e.y - lastY_;
        lastX_ = e.x;
        lastY_ = e.y;
        if ((orbiting_ || panning_ || gizmoDrag_) && (std::fabs(e.x - pressX_) + std::fabs(e.y - pressY_)) > 3.f) moved_ = true;
        if (gizmoDrag_ && gizmo && gizmo->dragging()) {
            applyOrbit();
            gizmo->dragTo(camera, frameW, frameH, e.x * k, e.y * k);
            if (doc) doc->markChanged();
            return true;
        }
        if (orbiting_ && moved_) {
            orbit.yaw -= dx * 0.008f;
            orbit.pitch = std::max(-1.5f, std::min(1.5f, orbit.pitch + dy * 0.008f));
        } else if (panning_ && moved_) {
            const Vec3 fwd = fuhgl::math::normalize(Vec3{std::sin(orbit.yaw), 0.f, -std::cos(orbit.yaw)});
            const Vec3 right = fuhgl::math::normalize(fuhgl::math::cross(fwd, {0.f, 1.f, 0.f}));
            const float s = orbit.distance * 0.0016f * k;
            orbit.target = orbit.target - right * (dx * s) + Vec3{0.f, 1.f, 0.f} * (dy * s);
        }
        return orbiting_ || panning_ || gizmoDrag_;
    }
    case ui::EventType::Wheel:
        orbit.distance = std::max(1.f, std::min(500.f, orbit.distance * (e.wheelDelta > 0.f ? 0.9f : 1.1f)));
        return true;
    case ui::EventType::Key: {
        if (!e.keyDown || !focused) return false;
        const int c = e.key >= 'A' && e.key <= 'Z' ? e.key - 'A' + 'a' : e.key;
        if (gizmo && c == 'w') { gizmo->setMode(GizmoOverlay::Mode::Translate); return true; }
        if (gizmo && c == 'e') { gizmo->setMode(GizmoOverlay::Mode::Rotate); return true; }
        if (gizmo && c == 'r') { gizmo->setMode(GizmoOverlay::Mode::Scale); return true; }
        if (c == 'f' && onFocusRequested) { onFocusRequested(); return true; }
        if (e.key == ui::KeyDelete && onDeleteRequested) { onDeleteRequested(); return true; }
        return false;
    }
    default:
        return false;
    }
}

} // namespace fuhglgraphics::editor
