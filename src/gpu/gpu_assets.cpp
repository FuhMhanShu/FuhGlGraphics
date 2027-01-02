#include "fuhglgraphics/gpu/gpu_assets.hpp"

#include <fuhgl/render/procedural.hpp>

#include <map>
#include <unordered_map>

namespace fuhglgraphics::gpu {

namespace {

std::size_t meshBytesOf(const GpuMeshAsset& asset) {
    std::size_t bytes = 0;
    for (const std::shared_ptr<fuhgl::render::Mesh>& mesh : asset.primitives)
        if (mesh)
            bytes += static_cast<std::size_t>(mesh->vertexCount()) * fuhgl::render::MeshData::kVertexBytes +
                     static_cast<std::size_t>(mesh->indexCount()) * 4u;
    return bytes;
}

} // namespace

// --- GpuAssets -----------------------------------------------------------------------------

struct GpuAssets::Impl {
    struct Pending {
        std::future<std::vector<unsigned char>> load;
        assets::AssetId id;
        enum class Kind { Mesh, Texture, Material, Animation };
        Kind kind = Kind::Mesh; ///< mesh-pack ("FGGM"), texture ("FGGT"), glTF extras ("FGGX")
    };

    std::map<assets::AssetId, GpuMeshAsset> meshes;
    std::map<assets::AssetId, GpuTextureAsset> textures;
    std::map<assets::AssetId, std::shared_ptr<GpuMaterialAsset>> materials;
    std::map<assets::AssetId, std::shared_ptr<GpuAnimationAsset>> animations;
    std::unordered_map<std::uint64_t, assets::AssetId> materialByKey;  ///< derived key -> owner id
    std::unordered_map<std::uint64_t, assets::AssetId> animationByKey;
    std::vector<Pending> pending;
    std::unordered_map<std::uint64_t, assets::AssetId> meshByKey;    ///< derived key -> owner id
    std::unordered_map<std::uint64_t, assets::AssetId> textureByKey; ///< derived key -> owner id
    /// @brief A4 registry records for the mesh vertex/index bytes (one per owner id; the
    /// TrackedResource must outlive the call, otherwise it unregisters immediately).
    std::map<assets::AssetId, TrackedResource> meshTracking;
    GpuAssets::Stats stats;
};

GpuAssets::GpuAssets() : impl_(std::make_unique<Impl>()) {}
GpuAssets::~GpuAssets() = default;

const GpuMeshAsset* GpuAssets::findMeshes(const assets::AssetId& id) const {
    const auto it = impl_->meshes.find(id);
    return it == impl_->meshes.end() ? nullptr : &it->second;
}

const GpuTextureAsset* GpuAssets::findTexture(const assets::AssetId& id) const {
    const auto it = impl_->textures.find(id);
    return it == impl_->textures.end() ? nullptr : &it->second;
}

const GpuMaterialAsset* GpuAssets::findMaterials(const assets::AssetId& id) const {
    const auto it = impl_->materials.find(id);
    return it == impl_->materials.end() ? nullptr : it->second.get();
}

const GpuAnimationAsset* GpuAssets::findAnimations(const assets::AssetId& id) const {
    const auto it = impl_->animations.find(id);
    return it == impl_->animations.end() ? nullptr : it->second.get();
}

GpuAssets::Stats GpuAssets::stats() const {
    Stats s = impl_->stats;
    s.pending = static_cast<std::uint32_t>(impl_->pending.size());
    return s;
}

const GpuMeshAsset* GpuAssets::requestMeshes(const assets::AssetId& id) {
    if (!db_ || !id.valid()) return nullptr;
    if (const GpuMeshAsset* existing = findMeshes(id)) return existing;
    assets::AssetRecord record;
    if (!db_->find(id, record) || record.derivedKey == 0) return nullptr;
    const auto twin = impl_->meshByKey.find(record.derivedKey);
    if (twin != impl_->meshByKey.end())
        if (const GpuMeshAsset* shared = findMeshes(twin->second)) {
            ++impl_->stats.deduped; // identical derived data -> the twin's GL objects
            return shared;
        }
    for (const Impl::Pending& p : impl_->pending)
        if (p.id == id && p.kind == Impl::Pending::Kind::Mesh) return nullptr; // already in flight
    Impl::Pending p;
    p.load = db_->loadAsync(id);
    p.id = id;
    p.kind = Impl::Pending::Kind::Mesh;
    impl_->pending.push_back(std::move(p));
    return nullptr;
}

const GpuMaterialAsset* GpuAssets::requestMaterials(const assets::AssetId& id) {
    if (!db_ || !id.valid()) return nullptr;
    if (const GpuMaterialAsset* existing = findMaterials(id)) return existing;
    assets::AssetRecord record;
    if (!db_->find(id, record) || record.derivedKey == 0) return nullptr;
    const auto twin = impl_->materialByKey.find(record.derivedKey);
    if (twin != impl_->materialByKey.end())
        if (const GpuMaterialAsset* shared = findMaterials(twin->second)) {
            ++impl_->stats.deduped;
            impl_->materials[id] = impl_->materials[twin->second];
            return shared;
        }
    for (const Impl::Pending& p : impl_->pending)
        if (p.id == id && p.kind == Impl::Pending::Kind::Material) return nullptr;
    Impl::Pending p;
    p.load = db_->loadAsync(id);
    p.id = id;
    p.kind = Impl::Pending::Kind::Material;
    impl_->pending.push_back(std::move(p));
    return nullptr;
}

const GpuAnimationAsset* GpuAssets::requestAnimations(const assets::AssetId& id) {
    if (!db_ || !id.valid()) return nullptr;
    if (const GpuAnimationAsset* existing = findAnimations(id)) return existing;
    assets::AssetRecord record;
    if (!db_->find(id, record) || record.derivedKey == 0) return nullptr;
    const auto twin = impl_->animationByKey.find(record.derivedKey);
    if (twin != impl_->animationByKey.end())
        if (const GpuAnimationAsset* shared = findAnimations(twin->second)) {
            ++impl_->stats.deduped;
            impl_->animations[id] = impl_->animations[twin->second];
            return shared;
        }
    for (const Impl::Pending& p : impl_->pending)
        if (p.id == id && p.kind == Impl::Pending::Kind::Animation) return nullptr;
    Impl::Pending p;
    p.load = db_->loadAsync(id);
    p.id = id;
    p.kind = Impl::Pending::Kind::Animation;
    impl_->pending.push_back(std::move(p));
    return nullptr;
}

const GpuTextureAsset* GpuAssets::requestTexture(const assets::AssetId& id) {
    if (!db_ || !id.valid()) return nullptr;
    if (const GpuTextureAsset* existing = findTexture(id)) return existing;
    assets::AssetRecord record;
    if (!db_->find(id, record) || record.derivedKey == 0) return nullptr;
    const auto twin = impl_->textureByKey.find(record.derivedKey);
    if (twin != impl_->textureByKey.end())
        if (const GpuTextureAsset* shared = findTexture(twin->second)) {
            ++impl_->stats.deduped;
            return shared;
        }
    for (const Impl::Pending& p : impl_->pending)
        if (p.id == id && p.kind == Impl::Pending::Kind::Texture) return nullptr;
    Impl::Pending p;
    p.load = db_->loadAsync(id);
    p.id = id;
    p.kind = Impl::Pending::Kind::Texture;
    impl_->pending.push_back(std::move(p));
    return nullptr;
}

int GpuAssets::update() {
    int created = 0;
    std::vector<Impl::Pending> stillPending;
    for (Impl::Pending& p : impl_->pending) {
        if (!p.load.valid() ||
            p.load.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            stillPending.push_back(std::move(p));
            continue;
        }
        const std::vector<unsigned char> derived = p.load.get();
        assets::AssetRecord record;
        const std::uint64_t key = db_ && db_->find(p.id, record) ? record.derivedKey : 0;
        if (p.kind == Impl::Pending::Kind::Mesh) {
            std::vector<fuhgl::render::MeshData> primitives;
            if (!assets::unpackMeshDataList(derived, primitives)) {
                ++impl_->stats.failed; // corrupt derived data: dropped, visible in stats
                continue;
            }
            GpuMeshAsset asset;
            asset.derivedKey = key;
            for (const fuhgl::render::MeshData& data : primitives) {
                auto mesh = std::make_shared<fuhgl::render::Mesh>();
                if (!mesh->create()) continue; // no/lost GL context: retry on the next update()
                mesh->setMeshData(data);
                asset.primitives.push_back(std::move(mesh));
            }
            if (asset.primitives.size() != primitives.size()) {
                ++impl_->stats.failed;
                continue;
            }
            if (key != 0) {
                const auto twin = impl_->meshByKey.find(key);
                if (twin != impl_->meshByKey.end() && findMeshes(twin->second)) {
                    ++impl_->stats.deduped; // a twin with the same key finished first
                    impl_->meshes[p.id] = *findMeshes(twin->second); // share the objects
                    continue;
                }
                impl_->meshByKey[key] = p.id; // we become the key's owner
            }
            if (registry_)
                impl_->meshTracking[p.id] = trackBytes(*registry_, "FGG.gpu.mesh",
                                                       ResourceCategory::Geometry, meshBytesOf(asset));
            impl_->stats.meshBytes += meshBytesOf(asset);
            ++impl_->stats.created;
            ++created;
            impl_->meshes[p.id] = std::move(asset);
        } else if (p.kind == Impl::Pending::Kind::Material) {
            assets::GltfExtras extras;
            if (!assets::readGltfExtras(derived, extras)) {
                // a mesh-only derived blob (no materials/images/clips) is a valid, empty result
                extras = assets::GltfExtras{};
                if (derived.size() < 12) {
                    ++impl_->stats.failed;
                    continue;
                }
            }
            if (key != 0) {
                const auto twin = impl_->materialByKey.find(key);
                if (twin != impl_->materialByKey.end()) {
                    const auto shared = impl_->materials.find(twin->second);
                    if (shared != impl_->materials.end()) {
                        ++impl_->stats.deduped;
                        impl_->materials[p.id] = shared->second;
                        continue;
                    }
                }
            }
            auto asset = std::make_shared<GpuMaterialAsset>();
            asset->derivedKey = key;
            asset->primitiveMaterials = extras.primitiveMaterials;
            std::vector<const fuhgl::Texture*> texPtr;
            const auto upload = [&](const fuhgl::render::procedural::Image& im) {
                auto tex = std::make_unique<fuhgl::Texture>(fuhgl::render::procedural::makeTexture(im, true));
                if (registry_)
                    asset->tracked.push_back(trackTexture(*registry_, *tex, "FGG.gpu.material.texture",
                                                          ResourceCategory::Texture, fuhgl::gl::GL_RGBA8,
                                                          im.width, im.height));
                asset->textureBytes += im.rgba.size();
                asset->textures.push_back(std::move(tex));
                return static_cast<const fuhgl::Texture*>(asset->textures.back().get());
            };
            // occlusion and metallic-roughness images are combined into one map per material below
            std::vector<char> sampled(extras.images.size(), 0), surfaceOnly(extras.images.size(), 0);
            const auto mark = [](std::vector<char>& list, int i) {
                if (i >= 0 && i < static_cast<int>(list.size())) list[static_cast<std::size_t>(i)] = 1;
            };
            for (const assets::PackedMaterial& pm : extras.materials) {
                for (const int i : {pm.baseColorImage, pm.normalImage, pm.emissiveImage}) mark(sampled, i);
                for (const int i : {pm.occlusionImage, pm.metallicRoughnessImage}) mark(surfaceOnly, i);
            }
            for (std::size_t i = 0; i < extras.images.size(); ++i) {
                const assets::PackedImage& im = extras.images[i];
                fuhgl::render::procedural::Image pimg;
                pimg.width = im.width;
                pimg.height = im.height;
                pimg.rgba = im.rgba;
                texPtr.push_back(surfaceOnly[i] && !sampled[i] ? nullptr : upload(pimg));
            }
            const auto pixels = [&](int i) -> io::PixelView {
                if (i < 0 || i >= static_cast<int>(extras.images.size())) return {};
                const assets::PackedImage& im = extras.images[static_cast<std::size_t>(i)];
                return {im.width, im.height, im.rgba.data()};
            };
            const auto tex = [&](int idx) -> const fuhgl::Texture* {
                return idx >= 0 && idx < static_cast<int>(texPtr.size()) ? texPtr[static_cast<std::size_t>(idx)] : nullptr;
            };
            asset->materials.reserve(extras.materials.size());
            for (const assets::PackedMaterial& pm : extras.materials) {
                asset->materials.emplace_back();
                fuhgl::render::Material& m = asset->materials.back();
                m.builtinShader = true;
                m.albedo = {pm.baseColor.x, pm.baseColor.y, pm.baseColor.z};
                m.emissive = pm.emissive;
                m.metallic = pm.metallic;
                m.roughness = pm.roughness;
                m.ao = 1.f;
                m.albedoTexture = tex(pm.baseColorImage);
                m.normalMap = tex(pm.normalImage);
                m.emissiveMap = tex(pm.emissiveImage);
                m.alphaCutoff = pm.alphaMode == 1 ? pm.alphaCutoff : 0.f;
                fuhgl::render::procedural::Image surface;
                surface.rgba = io::surfaceMapPixels(pixels(pm.occlusionImage), pixels(pm.metallicRoughnessImage), surface.width, surface.height);
                if (!surface.rgba.empty()) m.surfaceMap = upload(surface);
            }
            impl_->stats.textureBytes += asset->textureBytes;
            if (key != 0) impl_->materialByKey[key] = p.id;
            ++impl_->stats.created;
            ++created;
            impl_->materials[p.id] = std::move(asset);
        } else if (p.kind == Impl::Pending::Kind::Animation) {
            assets::GltfExtras extras;
            if (!assets::readGltfExtras(derived, extras)) {
                extras = assets::GltfExtras{};
                if (derived.size() < 12) {
                    ++impl_->stats.failed;
                    continue;
                }
            }
            if (key != 0) {
                const auto twin = impl_->animationByKey.find(key);
                if (twin != impl_->animationByKey.end()) {
                    const auto shared = impl_->animations.find(twin->second);
                    if (shared != impl_->animations.end()) {
                        ++impl_->stats.deduped;
                        impl_->animations[p.id] = shared->second;
                        continue;
                    }
                }
            }
            auto asset = std::make_shared<GpuAnimationAsset>();
            asset->derivedKey = key;
            asset->clips = std::move(extras.clips);
            if (key != 0) impl_->animationByKey[key] = p.id;
            ++impl_->stats.created;
            ++created;
            impl_->animations[p.id] = std::move(asset);
        } else {
            int w = 0, h = 0;
            if (!assets::textureHeaderFromDerived(derived, w, h)) {
                ++impl_->stats.failed;
                continue;
            }
            GpuTextureAsset asset;
            asset.derivedKey = key;
            asset.width = w;
            asset.height = h;
            asset.texture = std::make_unique<fuhgl::Texture>();
            if (!asset.texture->create(fuhgl::Texture::Target::Tex2D)) {
                ++impl_->stats.failed;
                continue;
            }
            asset.texture->bind();
            asset.texture->setImage2D(0, fuhgl::gl::GL_RGBA8, w, h, fuhgl::gl::GL_RGBA,
                                      fuhgl::gl::GL_UNSIGNED_BYTE, derived.data() + 16);
            asset.texture->setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR);
            asset.texture->setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
            asset.texture->setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_CLAMP_TO_EDGE);
            asset.texture->setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
            if (registry_)
                asset.tracked = trackTexture(*registry_, *asset.texture, "FGG.gpu.texture",
                                             ResourceCategory::Texture, fuhgl::gl::GL_RGBA8, w, h);
            impl_->stats.textureBytes += static_cast<std::size_t>(w) * h * 4u;
            if (key != 0) {
                const auto twin = impl_->textureByKey.find(key);
                if (twin == impl_->textureByKey.end()) impl_->textureByKey[key] = p.id;
            }
            ++impl_->stats.created;
            ++created;
            impl_->textures[p.id] = std::move(asset);
        }
    }
    impl_->pending = std::move(stillPending);
    return created;
}

bool GpuAssets::release(const assets::AssetId& id) {
    bool found = false;
    if (const auto it = impl_->meshes.find(id); it != impl_->meshes.end()) {
        impl_->meshTracking.erase(id); // unregisters the registry record
        impl_->stats.meshBytes -= meshBytesOf(it->second);
        if (it->second.derivedKey != 0) {
            const auto owner = impl_->meshByKey.find(it->second.derivedKey);
            if (owner != impl_->meshByKey.end() && owner->second == id)
                impl_->meshByKey.erase(owner);
        }
        impl_->meshes.erase(it);
        ++impl_->stats.evicted;
        found = true;
    }
    if (const auto it = impl_->materials.find(id); it != impl_->materials.end()) {
        const std::shared_ptr<GpuMaterialAsset> asset = it->second;
        if (asset->derivedKey != 0) {
            const auto owner = impl_->materialByKey.find(asset->derivedKey);
            if (owner != impl_->materialByKey.end() && owner->second == id) impl_->materialByKey.erase(owner);
        }
        impl_->materials.erase(it);
        // use_count: this local + remaining sharers; the bytes go away with the last owner
        if (asset.use_count() == 1) impl_->stats.textureBytes -= asset->textureBytes;
        ++impl_->stats.evicted;
        found = true;
    }
    if (const auto it = impl_->animations.find(id); it != impl_->animations.end()) {
        if (it->second->derivedKey != 0) {
            const auto owner = impl_->animationByKey.find(it->second->derivedKey);
            if (owner != impl_->animationByKey.end() && owner->second == id) impl_->animationByKey.erase(owner);
        }
        impl_->animations.erase(it);
        ++impl_->stats.evicted;
        found = true;
    }
    if (const auto it = impl_->textures.find(id); it != impl_->textures.end()) {
        impl_->stats.textureBytes -=
            static_cast<std::size_t>(it->second.width) * it->second.height * 4u;
        if (it->second.derivedKey != 0) {
            const auto owner = impl_->textureByKey.find(it->second.derivedKey);
            if (owner != impl_->textureByKey.end() && owner->second == id)
                impl_->textureByKey.erase(owner);
        }
        impl_->textures.erase(it);
        ++impl_->stats.evicted;
        found = true;
    }
    return found;
}

void GpuAssets::clear() {
    impl_->meshTracking.clear(); // unregisters the registry records
    impl_->meshes.clear();
    impl_->textures.clear();
    impl_->materials.clear();
    impl_->animations.clear();
    impl_->materialByKey.clear();
    impl_->animationByKey.clear();
    impl_->pending.clear();
    impl_->meshByKey.clear();
    impl_->textureByKey.clear();
    impl_->stats.meshBytes = 0;   // nothing resident after clear()
    impl_->stats.textureBytes = 0;
}

bool GpuAssets::reloadIfChanged(const assets::AssetId& id) {
    if (!db_) return false;
    assets::AssetRecord record;
    if (!db_->find(id, record) || record.derivedKey == 0) return false;
    const GpuMeshAsset* mesh = findMeshes(id);
    const GpuTextureAsset* texture = findTexture(id);
    const GpuMaterialAsset* material = findMaterials(id);
    const GpuAnimationAsset* animation = findAnimations(id);
    const std::uint64_t current = mesh ? mesh->derivedKey : texture ? texture->derivedKey
                                  : material ? material->derivedKey : animation ? animation->derivedKey : 0;
    const bool hadMesh = mesh != nullptr, hadTexture = texture != nullptr;
    const bool hadMaterial = material != nullptr, hadAnimation = animation != nullptr;
    if (current == record.derivedKey) return hadMesh || hadTexture || hadMaterial || hadAnimation; // up to date
    release(id);
    if (hadMesh) requestMeshes(id);   // resident again after the next update()
    if (hadTexture) requestTexture(id);
    if (hadMaterial) requestMaterials(id);
    if (hadAnimation) requestAnimations(id);
    return false;
}

} // namespace fuhglgraphics::gpu
