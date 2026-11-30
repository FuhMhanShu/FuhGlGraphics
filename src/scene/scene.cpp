#include "fuhglgraphics/scene/scene.hpp"

#include "fuhglgraphics/scene/component.hpp"
#include "fuhglgraphics/scene/node.hpp"
#include "fuhglgraphics/weather/weather.hpp"

namespace fuhglgraphics::scene {

namespace {

/// @brief First CameraComponent with a camera in the subtree (depth-first).
const fuhgl::Camera* findCamera(const Node& node) {
    if (const CameraComponent* cc = node.find<CameraComponent>())
        if (cc->camera) return cc->camera;
    for (const auto& ch : node.children())
        if (const fuhgl::Camera* c = findCamera(*ch)) return c;
    return nullptr;
}

} // namespace

Scene::Scene() = default;

void Scene::updateWorldTransforms() {
    root_.updateWorld(fuhgl::math::Mat4{}); // identity root
}

void Scene::fillFrame(FrameData& frame, const fuhgl::Camera* camera, int width, int height, bool cull) {
    if (!camera) camera = findCamera(root_);
    updateWorldTransforms();
    // reset; tweak frame.view fields (env, fog, sun, ...) afterwards. B3: the per-item vectors
    // keep their capacity across frames (no reallocation of ~5 arrays per frame)
    auto items = std::move(frame.view.items);
    auto lights = std::move(frame.view.lights);
    auto materialIds = std::move(frame.materialIds);
    auto castShadow = std::move(frame.castShadow);
    auto skins = std::move(frame.skins);
    auto subsurface = std::move(frame.subsurface);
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
    frame.view.items = std::move(items);
    frame.view.lights = std::move(lights);
    frame.materialIds = std::move(materialIds);
    frame.castShadow = std::move(castShadow);
    frame.skins = std::move(skins);
    frame.subsurface = std::move(subsurface);
    frame.view.camera = camera;
    frame.view.width = width;
    frame.view.height = height;
    frame.view.aspect = height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.f;

    fuhgl::math::Frustum frustum;
    const fuhgl::math::Frustum* frustumPtr = nullptr;
    if (cull && camera) {
        frustum = fuhgl::math::Frustum::fromViewProj(camera->viewProj(frame.view.aspect));
        frustumPtr = &frustum;
    }
    fillNode(root_, frame, frustumPtr);

    // G38: apply the weather state of the first WeatherComponent after the traversal, so
    // it wins over the merged node effect params (volumetric/wetness/exposure mapping)
    if (frame.weather) {
        frame.weather->applyTo(frame.view);
        frame.weather->applyTo(frame.effects.params);
    }
}

void Scene::fillNode(const Node& node, FrameData& frame, const fuhgl::math::Frustum* frustum) const {
    if (frustum && !node.visibleIn(*frustum)) return; // subtree outside the frustum
    frame.effects.merge(node.effects);                // union; deeper/later nodes win the params
    for (const auto& c : node.components()) c->fill(node, frame);
    for (const auto& ch : node.children()) fillNode(*ch, frame, frustum);
}

} // namespace fuhglgraphics::scene
