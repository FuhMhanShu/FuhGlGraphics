#include "fuhglgraphics/gpu/gpu_assets.hpp"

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
        bool wantsMesh = true; ///< mesh-pack ("FGGM") vs. texture ("FGGT")
    };

    std::map<assets::AssetId, GpuMeshAsset> meshes;
    std::map<assets::AssetId, GpuTextureAsset> textures;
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
        if (p.id == id && p.wantsMesh) return nullptr; // already in flight
    Impl::Pending p;
    p.load = db_->loadAsync(id);
    p.id = id;
    p.wantsMesh = true;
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
        if (p.id == id && !p.wantsMesh) return nullptr;
    Impl::Pending p;
    p.load = db_->loadAsync(id);
    p.id = id;
    p.wantsMesh = false;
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
        if (p.wantsMesh) {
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
    const bool hadMesh = findMeshes(id) != nullptr;
    const bool hadTexture = findTexture(id) != nullptr;
    const std::uint64_t current = findMeshes(id) ? findMeshes(id)->derivedKey
                                 : findTexture(id) ? findTexture(id)->derivedKey : 0;
    if (current == record.derivedKey) return hadMesh || hadTexture; // up to date
    release(id);
    if (hadMesh) requestMeshes(id);   // resident again after the next update()
    else if (hadTexture) requestTexture(id);
    return false;
}

} // namespace fuhglgraphics::gpu
