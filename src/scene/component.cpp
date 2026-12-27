#include "fuhglgraphics/scene/component.hpp"

#include "fuhglgraphics/scene/node.hpp"
#include "fuhglgraphics/scene/scene.hpp"

#include <cstring>

namespace fuhglgraphics::scene {

void MeshComponent::fill(const Node& node, FrameData& frame) const {
    if (meshes.empty()) return;
    const bool instanced = node.instancing.enabled && node.instancing.instanceCount() > 0;
    // C2: the culled path with an explicit layout reads the transforms in place (no per-frame copy)
    const bool explicitCulled = instanced && node.instancing.culled && node.instancing.layout == InstanceLayout::Explicit;
    const std::vector<fuhgl::math::Mat4> generated =
        instanced && !explicitCulled ? node.instancing.makeLocalInstances() : std::vector<fuhgl::math::Mat4>{};
    const std::vector<fuhgl::math::Mat4>& instances = explicitCulled ? node.instancing.transforms : generated;
    // B3: the owned presets persist across frames (one per entry, updated in place) — before,
    // every frame destroyed and re-created them (a heap allocation per mesh and frame). Sized
    // before any pointer is taken, so the DrawItem pointers stay stable.
    if (ownedPresets_.size() != meshes.size()) {
        ownedPresets_.clear();
        ownedPresets_.resize(meshes.size());
    }
    for (std::size_t k = 0; k < meshes.size(); ++k) {
        const MeshEntry& e = meshes[k];
        fuhgl::render::Mesh* mesh = e.mesh;
        if (!mesh) continue;
        const fuhgl::render::Material* mat = e.material;
        if (!mat) {
            // no explicit preset: sync the inline entry fields into the owned preset
            fuhgl::render::Material& p = ownedPresets_[k];
            p.builtinShader = true;
            p.albedo = e.albedo;
            p.emissive = e.emissive;
            p.albedoTexture = e.albedoTexture;
            p.normalMap = e.normalMap;
            p.heightMap = e.heightMap; // POM
            p.parallaxScale = e.parallaxScale;
            p.parallaxLayers = e.parallaxLayers;
            p.metallic = e.metallic;
            p.roughness = e.roughness;
            p.ao = e.ao;
            mat = &p;
        }
        if (instanced && node.instancing.culled) {
            // C2: persistent culled batch; re-upload only when the placement changed
            if (batches_.size() != meshes.size()) batches_.resize(meshes.size());
            CulledBatch& cb = batches_[k];
            const fuhgl::math::Mat4 world = node.worldMatrix() * e.localOffset;
            const int n = static_cast<int>(instances.size());
            bool dirty = !cb.batch || cb.batch->mesh() != mesh || cb.batch->maxInstances() < n ||
                         cb.locals.size() != instances.size();
            if (!cb.batch || cb.batch->mesh() != mesh || cb.batch->maxInstances() < n) {
                cb.batch = std::make_unique<render::InstanceBatch>();
                // C2b: a LOD entry becomes a LOD batch (level per instance by camera distance)
                const bool ok = e.lod && e.lod->levelCount() > 1
                                    ? cb.batch->create(*const_cast<fuhgl::render::LodMesh*>(e.lod), n)
                                    : cb.batch->create(*mesh, n);
                if (!ok) {
                    cb.batch.reset(); // no GL: nothing to draw this frame
                    continue;
                }
            }
            for (int i = 0; !dirty && i < 16; ++i) dirty = cb.world.m[i] != world.m[i];
            if (!dirty && n > 0)
                dirty = std::memcmp(cb.locals.data(), instances.data(), sizeof(fuhgl::math::Mat4) * instances.size()) != 0;
            if (dirty) {
                std::vector<fuhgl::math::Mat4> w(instances.size());
                for (std::size_t i = 0; i < instances.size(); ++i) w[i] = world * instances[i];
                cb.batch->setTransforms(w.data(), n);
                cb.world = world;
                cb.locals = instances;
            }
            cb.batch->material = mat;
            cb.batch->materialId = e.materialId;
            cb.batch->castShadow = e.castShadow;
            cb.batch->subsurface = e.subsurface;
            cb.batch->wind = e.wind;                                    // P4
            cb.batch->setImpostor(e.impostor, e.impostorDistance);      // P4 (no-op when unchanged)
            frame.instanceBatches.push_back(cb.batch.get());
            continue;
        }
        if (instanced) {
            mesh->setInstanceData(instances.data(), static_cast<fuhgl::gl::GLsizei>(instances.size()));
        } else if (mesh->instanceCount() > 0) {
            mesh->clearInstanceData();
        }
        frame.view.items.push_back(
            fuhgl::render::DrawItem{mesh, mat, node.worldMatrix() * e.localOffset, e.lod});
        frame.materialIds.push_back(e.materialId);
        frame.castShadow.push_back(e.castShadow);
        frame.skins.push_back(e.gpuSkin);       // G14: parallel to view.items
        frame.subsurface.push_back(e.subsurface); // G33: parallel to view.items
        frame.movers.push_back(e.moves ? &e : nullptr);
        frame.simTint.push_back(e.simTint);       // 12d: parallel to view.items
    }
}

void ParticleEmitterComponent::fill(const Node& /*node*/, FrameData& frame) const {
    if (system.isReady()) frame.particleSystems.push_back(&system);
}

void LightProbeComponent::fill(const Node& /*node*/, FrameData& frame) const {
    if (grid.valid() && !frame.lightProbes) frame.lightProbes = &grid;
}

void DecalComponent::fill(const Node& node, FrameData& frame) const {
    render::Decal d = decal;
    d.world = node.worldMatrix();
    frame.decals.push_back(d);
}

void LightComponent::fill(const Node& node, FrameData& frame) const {
    fuhgl::render::Light l = light;
    const fuhgl::math::Mat4& w = node.worldMatrix();
    const fuhgl::math::Vec4 p = w * fuhgl::math::Vec4{l.position.x, l.position.y, l.position.z, 1.f};
    l.position = {p.x, p.y, p.z};
    const fuhgl::math::Vec4 d = w * fuhgl::math::Vec4{l.direction.x, l.direction.y, l.direction.z, 0.f};
    l.direction = fuhgl::math::normalize(fuhgl::math::Vec3{d.x, d.y, d.z});
    frame.view.lights.push_back(l);
}


void WeatherComponent::fill(const Node& /*node*/, FrameData& frame) const {
    if (!frame.weather) frame.weather = &system; // the first weather component in the graph wins
}

void FireComponent::fill(const Node& node, FrameData& frame) const {
    render::FireSource f = fire;
    const fuhgl::math::Mat4 m = node.worldMatrix();
    const fuhgl::math::Vec4 wp = m * fuhgl::math::Vec4{fire.position.x, fire.position.y, fire.position.z, 1.f};
    f.position = {wp.x, wp.y, wp.z};
    frame.fires.push_back(f);
    if (emitLight && frame.view.lights.size() < static_cast<std::size_t>(fuhgl::render::kMaxLights))
        frame.view.lights.push_back(render::fireLight(f, lightIntensity, lightRange));
}

void GlassComponent::fill(const Node& node, FrameData& frame) const {
    if (!mesh) return;
    frame.glass.push_back(render::GlassItem{mesh, node.worldMatrix() * localOffset, material});
}

void FlowWaterComponent::fill(const Node& node, FrameData& frame) const {
    if (!mesh) return;
    frame.flowWater.push_back(water::FlowWaterItem{mesh, node.worldMatrix() * localOffset, material, time, anim});
}

void WaterComponent::fill(const Node& node, FrameData& frame) const {
    frame.view.items.push_back(fuhgl::render::DrawItem{&surface.mesh(), nullptr, node.worldMatrix()});
    frame.materialIds.push_back(0);
    frame.movers.push_back(nullptr);
    frame.castShadow.push_back(false); // the water surface never casts a shadow
    if (!frame.water) frame.water = &surface; // the first water component in the graph wins
}

bool TerrainComponent::create(int gridWidth, int gridHeight, float sizeX_, float sizeZ_,
                              float heightScale_) {
    if (gridWidth < 2 || gridHeight < 2 || sizeX_ <= 0.f || sizeZ_ <= 0.f || heightScale_ <= 0.f)
        return false;
    const fuhgl::render::procedural::Image img =
        fuhgl::render::procedural::heightmap(gridWidth, gridHeight, seed, octaves, noiseScale);
    heights.assign(static_cast<std::size_t>(gridWidth) * gridHeight, 0.f);
    for (int j = 0; j < gridHeight; ++j)
        for (int i = 0; i < gridWidth; ++i)
            heights[static_cast<std::size_t>(j) * gridWidth + i] =
                img.at(i, j)[0] / 255.f;
    gridW = gridWidth;
    gridH = gridHeight;
    sizeX = sizeX_;
    sizeZ = sizeZ_;
    heightScale = heightScale_;
    lodMesh = fuhgl::render::terrainLods(heights.data(), gridW, gridH, sizeX, sizeZ, heightScale,
                                         levels, fovYDeg);
    if (lodMesh.levelCount() <= 0) return false;
    if (!customDistances.empty()) lodMesh.setDistances(customDistances);
    return true;
}

bool TerrainComponent::rebuildLod() {
    if (gridW < 2 || gridH < 2 || sizeX <= 0.f || sizeZ <= 0.f ||
        heights.size() != static_cast<std::size_t>(gridW) * gridH)
        return false;
    lodMesh = fuhgl::render::terrainLods(heights.data(), gridW, gridH, sizeX, sizeZ, heightScale,
                                         levels, fovYDeg);
    if (lodMesh.levelCount() <= 0) return false;
    if (!customDistances.empty()) lodMesh.setDistances(customDistances);
    return true;
}

float TerrainComponent::heightAt(float x, float z) const {
    if (heights.empty() || gridW < 2 || gridH < 2) return 0.f;
    // node-local xz -> normalized uv (the terrain grid is centered at the node origin)
    const float u = x / sizeX + 0.5f;
    const float v = z / sizeZ + 0.5f;
    return fuhgl::render::heightmapSample(heights.data(), gridW, gridH, u, v) * heightScale;
}

void TerrainComponent::fill(const Node& node, FrameData& frame) const {
    if (lodMesh.levelCount() <= 0) return;
    ownedPreset_ = fuhgl::render::Material{};
    ownedPreset_.builtinShader = true;
    ownedPreset_.albedo = albedo;
    ownedPreset_.metallic = metallic;
    ownedPreset_.roughness = roughness;
    ownedPreset_.ao = ao;
    // entry.lod set -> the renderer resolves the level from the camera distance (F41)
    frame.view.items.push_back(
        fuhgl::render::DrawItem{&lodMesh.level(0), &ownedPreset_, node.worldMatrix(), &lodMesh});
    frame.materialIds.push_back(materialId);
    frame.movers.push_back(nullptr);
    frame.castShadow.push_back(castShadow);
    frame.skins.push_back(nullptr); // G14: parallel to view.items
}

} // namespace fuhglgraphics::scene
