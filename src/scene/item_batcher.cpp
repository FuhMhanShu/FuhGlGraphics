#include "fuhglgraphics/scene/item_batcher.hpp"

#include "fuhglgraphics/scene/scene.hpp"

#include <fuhgl/render/lod.hpp>
#include <fuhgl/render/material.hpp>
#include <fuhgl/render/mesh.hpp>

namespace fuhglgraphics::scene {
namespace {
using fuhgl::math::Vec3;
using fuhgl::render::Material;
using fuhgl::render::Mesh;

bool same(const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
bool sameLook(const Material& a, const Material& b) {
    return same(a.albedo, b.albedo) && same(a.emissive, b.emissive) && a.albedoTexture == b.albedoTexture && a.normalMap == b.normalMap &&
           a.heightMap == b.heightMap && a.parallaxScale == b.parallaxScale && a.parallaxLayers == b.parallaxLayers && a.metallic == b.metallic &&
           a.roughness == b.roughness && a.ao == b.ao && a.surfaceMap == b.surfaceMap && a.emissiveMap == b.emissiveMap &&
           a.alphaCutoff == b.alphaCutoff;
}
/// Value of a parallel array that may be shorter than the items.
template <class List, class Value> Value at(const List& list, std::size_t i, Value none) { return i < list.size() ? Value(list[i]) : none; }
} // namespace

void ItemBatcher::clear() {
    for (Mesh* mesh : used_) if (mesh->instanceCount() > 0) mesh->clearInstanceData();
    used_.clear();
}

ItemBatcher::Result ItemBatcher::merge(FrameData& frame, const Vec3& eye) {
    clear();
    groups_.clear();
    auto& items = frame.view.items;
    Result result{items.size(), items.size()};
    std::vector<const Mesh*> meshes(items.size(), nullptr); // null = stays alone
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        if (!item.mesh || !item.material || !item.material->builtinShader || at(frame.skins, i, static_cast<const anim::GpuSkinner*>(nullptr))) continue;
        const Mesh* mesh = fuhgl::render::resolveLodMesh(item, eye, frame.view.lodEnabled);
        if (!mesh || mesh->instanceCount() > 0) continue;
        meshes[i] = mesh;
        auto& group = groups_[mesh];
        if (group.count++ == 0) { group.first = i; continue; }
        const std::size_t k = group.first;
        group.mixed = group.mixed || !sameLook(*items[k].material, *item.material) ||
                      at(frame.materialIds, i, 0u) != at(frame.materialIds, k, 0u) || at(frame.castShadow, i, true) != at(frame.castShadow, k, true) ||
                      at(frame.subsurface, i, 0.f) != at(frame.subsurface, k, 0.f) || at(frame.simTint, i, false) != at(frame.simTint, k, false);
    }
    // One mesh holds one set of instances, so a mesh with two looks is drawn item by item.
    const auto merged = [&](std::size_t i) -> const Group* {
        if (!meshes[i]) return nullptr;
        const auto& group = groups_.at(meshes[i]);
        return group.count > 1 && !group.mixed ? &group : nullptr;
    };
    for (auto& [mesh, places] : places_) places.clear(); // keeps the memory
    std::size_t kept = 0;
    const auto keep = [&](auto& list, std::size_t from) { if (from < list.size() && kept < list.size()) list[kept] = list[from]; };
    for (std::size_t i = 0; i < items.size(); ++i) {
        const Group* group = merged(i);
        if (group) places_[meshes[i]].push_back(items[i].model);
        if (group && group->first != i) continue;
        items[kept] = items[i];
        if (group) {
            items[kept].mesh = meshes[i];
            items[kept].model = {};
            items[kept].lod = nullptr; // chosen above
        }
        keep(frame.materialIds, i);
        keep(frame.castShadow, i);
        keep(frame.skins, i);
        keep(frame.subsurface, i);
        keep(frame.simTint, i);
        keep(frame.movers, i);
        ++kept;
    }
    items.resize(kept);
    const auto cut = [&](auto& list) { if (list.size() > kept) list.resize(kept); };
    cut(frame.materialIds);
    cut(frame.castShadow);
    cut(frame.skins);
    cut(frame.subsurface);
    cut(frame.simTint);
    cut(frame.movers);
    for (auto it = places_.begin(); it != places_.end();) {
        if (it->second.empty()) { it = places_.erase(it); continue; }
        auto* mesh = const_cast<Mesh*>(it->first);
        mesh->setInstanceData(it->second.data(), static_cast<fuhgl::gl::GLsizei>(it->second.size()), fuhgl::Buffer::Usage::StreamDraw);
        used_.push_back(mesh);
        ++it;
    }
    result.after = kept;
    return result;
}

} // namespace fuhglgraphics::scene
