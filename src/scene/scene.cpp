#include "fuhglgraphics/scene/scene.hpp"

#include "fuhglgraphics/scene/component.hpp"
#include "fuhglgraphics/scene/node.hpp"
#include "fuhglgraphics/weather/weather.hpp"

#include <algorithm>

namespace fuhglgraphics::scene {

Scene::Scene() = default;
void Scene::updateWorldTransforms() {
    // B3b: the flat runtime view replaces the recursion — pre-order world matrices +
    // reverse pre-order AABBs over contiguous records; bit-identical to root_.updateWorld({}).
    runtime_.sync(root_);
    runtime_.update(changeTracking_);
}

fuhgl::math::Frustum ShadowReach::widened(fuhgl::math::Frustum frustum) const {
    for (fuhgl::math::Plane& plane : frustum.planes)
        plane.d += std::max(around, 0.f) + std::max(length, 0.f) * std::max(fuhgl::math::dot(plane.n, direction), 0.f);
    return frustum;
}

void Scene::fillFrame(FrameData& frame, const fuhgl::Camera* camera, int width, int height, bool cull, const ShadowReach* shadows) {
    runtime_.sync(root_); // B3b: flatten first, so the camera search walks the flat records
    if (!camera) camera = findCameraFlat();
    updateWorldTransforms();
    // reset; tweak frame.view fields (env, fog, sun, ...) afterwards. B3: the per-item vectors
    // keep their capacity across frames (no reallocation of ~5 arrays per frame)
    auto items = std::move(frame.view.items);
    auto lights = std::move(frame.view.lights);
    auto materialIds = std::move(frame.materialIds);
    auto castShadow = std::move(frame.castShadow);
    auto skins = std::move(frame.skins);
    auto subsurface = std::move(frame.subsurface);
    auto simTint = std::move(frame.simTint);
    auto movers = std::move(frame.movers);
    auto batches = std::move(frame.instanceBatches);
    frame = FrameData{};
    batches.clear();
    frame.instanceBatches = std::move(batches);
    items.clear();
    lights.clear();
    materialIds.clear();
    castShadow.clear();
    skins.clear();
    subsurface.clear();
    simTint.clear();
    movers.clear();
    frame.view.items = std::move(items);
    frame.view.lights = std::move(lights);
    frame.materialIds = std::move(materialIds);
    frame.castShadow = std::move(castShadow);
    frame.skins = std::move(skins);
    frame.subsurface = std::move(subsurface);
    frame.simTint = std::move(simTint);
    frame.movers = std::move(movers);
    frame.view.camera = camera;
    frame.view.width = width;
    frame.view.height = height;
    frame.view.aspect = height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.f;

    fuhgl::math::Frustum frustum;
    const fuhgl::math::Frustum* frustumPtr = nullptr;
    if (cull && camera) {
        frustum = fuhgl::math::Frustum::fromViewProj(camera->viewProj(frame.view.aspect));
        if (shadows) frustum = shadows->widened(frustum);
        frustumPtr = &frustum;
    }
    fillFlat(frame, frustumPtr);

    // G38: apply the weather state of the first WeatherComponent after the traversal, so
    // it wins over the merged node effect params (volumetric/wetness/exposure mapping)
    if (frame.weather) {
        frame.weather->applyTo(frame.view);
        frame.weather->applyTo(frame.effects.params);
    }
}

void Scene::fillFlat(FrameData& frame, const fuhgl::math::Frustum* frustum) const {
    // B3b: the same pre-order walk as fillNode() — effects merged, components filled —
    // but over the flat records: a culled node skips its whole subtree by depth.
    const std::vector<RuntimeView::Record>& rec = runtime_.records();
    for (std::size_t i = 0; i < rec.size();) {
        const RuntimeView::Record& r = rec[i];
        if (frustum && !r.node->visibleIn(*frustum)) {
            const std::uint32_t depth = r.depth;
            do { ++i; } while (i < rec.size() && rec[i].depth > depth); // skip the subtree
            continue;
        }
        frame.effects.merge(r.node->effects); // union; deeper/later nodes win the params
        for (const auto& c : r.node->components()) c->fill(*r.node, frame);
        ++i;
    }
}

const fuhgl::Camera* Scene::findCameraFlat() const {
    for (const RuntimeView::Record& r : runtime_.records())
        if (const CameraComponent* cc = r.node->find<CameraComponent>())
            if (cc->camera) return cc->camera;
    return nullptr;
}

} // namespace fuhglgraphics::scene
