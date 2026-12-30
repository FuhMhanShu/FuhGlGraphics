#include "fuhglgraphics/assets/gltf_pack.hpp"

#include "fuhglgraphics/io/binary.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace fuhglgraphics::assets {

namespace {

constexpr std::uint32_t kExtrasMagic = 0x58474746u; // "FGGX"
constexpr std::uint32_t kExtrasVersion = 1u;

void writeString(io::BlobWriter& w, const std::string& s) {
    w.write(static_cast<std::uint32_t>(s.size()));
    w.writeBytes(s.data(), s.size());
}

bool readString(io::BlobReader& r, std::string& value) {
    const std::uint32_t length = r.read<std::uint32_t>();
    if (!r.ok() || length > (1u << 24) || length > r.remaining()) return false;
    value.resize(length);
    r.readBytes(value.data(), length);
    return r.ok();
}

// Every item has a fixed minimum encoded size even when its strings
// and arrays are empty. Bound counts before allocating containers.
bool fitsRemaining(const io::BlobReader& reader, std::uint32_t count,
                   std::size_t minimumItemBytes) {
    return reader.ok() && count <= reader.remaining() / minimumItemBytes;
}

template <typename V>
void writeVec(io::BlobWriter& w, const std::vector<V>& v) {
    w.write(static_cast<std::uint32_t>(v.size()));
    w.writeBytes(v.data(), v.size() * sizeof(V));
}

template <typename V>
void readVec(io::BlobReader& r, std::vector<V>& v) {
    r.readArray(v);
}

} // namespace

GltfExtras buildGltfExtras(const io::GltfAsset& asset) {
    GltfExtras ex;
    // images: only the decoded ones a material actually samples, remapped compactly
    std::vector<int> remap(asset.images.size(), -1);
    const auto imageOf = [&](int texIdx) -> int {
        if (texIdx < 0 || texIdx >= static_cast<int>(asset.textures.size())) return -1;
        const int src = asset.textures[static_cast<std::size_t>(texIdx)].source;
        if (src < 0 || src >= static_cast<int>(asset.images.size())) return -1;
        const io::GltfImage& img = asset.images[static_cast<std::size_t>(src)];
        if (!img.decoded || img.width <= 0 || img.height <= 0 ||
            img.rgba.size() != static_cast<std::size_t>(img.width) * img.height * 4u)
            return -1;
        int& slot = remap[static_cast<std::size_t>(src)];
        if (slot < 0) {
            slot = static_cast<int>(ex.images.size());
            PackedImage pi;
            pi.width = img.width;
            pi.height = img.height;
            pi.rgba = img.rgba;
            ex.images.push_back(std::move(pi));
        }
        return slot;
    };
    for (const io::GltfMaterial& gm : asset.materials) {
        PackedMaterial pm;
        pm.name = gm.name;
        pm.baseColor = gm.baseColorFactor;
        pm.emissive = gm.emissiveFactor;
        pm.metallic = gm.metallicFactor;
        pm.roughness = gm.roughnessFactor;
        pm.normalScale = gm.normalScale;
        pm.alphaCutoff = gm.alphaCutoff;
        pm.alphaMode = gm.alphaMode;
        pm.doubleSided = gm.doubleSided;
        pm.baseColorImage = imageOf(gm.baseColorTexture);
        pm.normalImage = imageOf(gm.normalTexture);
        pm.occlusionImage = imageOf(gm.occlusionTexture);
        pm.emissiveImage = imageOf(gm.emissiveTexture);
        pm.metallicRoughnessImage = imageOf(gm.metallicRoughnessTexture);
        ex.materials.push_back(std::move(pm));
    }
    for (const io::GltfMesh& mesh : asset.meshes)
        for (std::size_t i = 0; i < mesh.primitives.size(); ++i)
            ex.primitiveMaterials.push_back(i < mesh.primitiveMaterials.size() ? mesh.primitiveMaterials[i] : -1);

    // animations -> clips (same conversion as instantiateGltf: node index -> node name)
    for (const io::GltfAnimation& ga : asset.animations) {
        anim::AnimationClip clip;
        clip.name = ga.name;
        float dur = 0.f;
        for (const io::GltfAnimChannel& ch : ga.channels) {
            if (ch.node < 0 || ch.node >= static_cast<int>(asset.nodes.size())) continue;
            anim::TrsChannel tc;
            tc.nodeName = asset.nodes[static_cast<std::size_t>(ch.node)].name;
            tc.times = ch.times;
            const std::size_t comps = ch.path == 1 ? 4u : 3u;
            for (std::size_t k = 0; k + comps <= ch.values.size(); k += comps) {
                if (ch.path == 0)
                    tc.translations.push_back({ch.values[k], ch.values[k + 1], ch.values[k + 2]});
                else if (ch.path == 1)
                    tc.rotations.push_back(fuhgl::math::normalize(
                        fuhgl::math::Quat{ch.values[k], ch.values[k + 1], ch.values[k + 2], ch.values[k + 3]}));
                else
                    tc.scales.push_back({ch.values[k], ch.values[k + 1], ch.values[k + 2]});
            }
            if (!tc.times.empty()) dur = std::max(dur, tc.times.back());
            clip.channels.push_back(std::move(tc));
        }
        clip.duration = dur;
        ex.clips.push_back(std::move(clip));
    }
    return ex;
}

void appendGltfExtras(std::vector<unsigned char>& derived, const GltfExtras& ex) {
    if (ex.empty() && ex.primitiveMaterials.empty()) return;
    std::vector<unsigned char> payload;
    io::BlobWriter w(&payload);
    w.write(kExtrasVersion);
    w.write(static_cast<std::uint32_t>(ex.images.size()));
    for (const PackedImage& im : ex.images) {
        w.write(static_cast<std::int32_t>(im.width));
        w.write(static_cast<std::int32_t>(im.height));
        w.writeU8Array(im.rgba);
    }
    w.write(static_cast<std::uint32_t>(ex.materials.size()));
    for (const PackedMaterial& m : ex.materials) {
        writeString(w, m.name);
        const float f[] = {m.baseColor.x, m.baseColor.y, m.baseColor.z, m.baseColor.w,
                           m.emissive.x,  m.emissive.y,  m.emissive.z,  m.metallic,
                           m.roughness,   m.normalScale, m.alphaCutoff};
        w.writeBytes(f, sizeof(f));
        const std::int32_t i[] = {m.baseColorImage, m.normalImage, m.occlusionImage, m.emissiveImage,
                                  m.metallicRoughnessImage, m.alphaMode, m.doubleSided ? 1 : 0};
        w.writeBytes(i, sizeof(i));
    }
    w.writeI32Array(ex.primitiveMaterials);
    w.write(static_cast<std::uint32_t>(ex.clips.size()));
    for (const anim::AnimationClip& c : ex.clips) {
        writeString(w, c.name);
        w.write(c.duration);
        w.write(static_cast<std::uint32_t>(c.channels.size()));
        for (const anim::TrsChannel& ch : c.channels) {
            writeString(w, ch.nodeName);
            w.writeF32Array(ch.times);
            writeVec(w, ch.translations);
            writeVec(w, ch.rotations);
            writeVec(w, ch.scales);
        }
    }
    derived.insert(derived.end(), payload.begin(), payload.end());
    io::BlobWriter tail(&derived);
    tail.write(static_cast<std::uint32_t>(payload.size()));
    tail.write(kExtrasMagic);
}

bool readGltfExtras(const std::vector<unsigned char>& derived, GltfExtras& out, std::string* err) {
    const auto fail = [&](const char* msg) {
        if (err) *err = msg;
        return false;
    };
    GltfExtras candidate;
    if (derived.size() < 8) return fail("no glTF extras trailer");
    std::uint32_t magic = 0, size = 0;
    std::memcpy(&magic, derived.data() + derived.size() - 4, 4);
    std::memcpy(&size, derived.data() + derived.size() - 8, 4);
    if (magic != kExtrasMagic) return fail("no glTF extras trailer");
    if (size > derived.size() - 8) return fail("corrupt glTF extras trailer");
    const std::vector<unsigned char> payload(derived.end() - 8 - size, derived.end() - 8);
    io::BlobReader r(payload);
    if (r.read<std::uint32_t>() != kExtrasVersion) return fail("unsupported glTF extras version");
    const std::uint32_t nImages = r.read<std::uint32_t>();
    if (!fitsRemaining(r, nImages, 12) || nImages > (1u << 16)) return fail("corrupt glTF extras (images)");
    candidate.images.resize(nImages);
    for (PackedImage& im : candidate.images) {
        im.width = r.read<std::int32_t>();
        im.height = r.read<std::int32_t>();
        r.readArray(im.rgba);
        if (!r.ok() || im.width <= 0 || im.height <= 0 ||
            im.rgba.size() != static_cast<std::uint64_t>(im.width) * im.height * 4u)
            return fail("corrupt glTF extras (image)");
    }
    const std::uint32_t nMat = r.read<std::uint32_t>();
    if (!fitsRemaining(r, nMat, 76) || nMat > (1u << 20)) return fail("corrupt glTF extras (materials)");
    candidate.materials.resize(nMat);
    for (PackedMaterial& m : candidate.materials) {
        if (!readString(r, m.name)) return fail("corrupt glTF extras (material name)");
        float f[11] = {};
        r.readBytes(f, sizeof(f));
        std::int32_t i[7] = {};
        r.readBytes(i, sizeof(i));
        m.baseColor = {f[0], f[1], f[2], f[3]};
        m.emissive = {f[4], f[5], f[6]};
        m.metallic = f[7];
        m.roughness = f[8];
        m.normalScale = f[9];
        m.alphaCutoff = f[10];
        m.baseColorImage = i[0];
        m.normalImage = i[1];
        m.occlusionImage = i[2];
        m.emissiveImage = i[3];
        m.metallicRoughnessImage = i[4];
        m.alphaMode = i[5];
        m.doubleSided = i[6] != 0;
        for (int idx : {m.baseColorImage, m.normalImage, m.occlusionImage, m.emissiveImage, m.metallicRoughnessImage})
            if (idx < -1 || idx >= static_cast<int>(nImages)) return fail("glTF extras: image index out of range");
    }
    r.readArray(candidate.primitiveMaterials);
    for (int index : candidate.primitiveMaterials)
        if (index < -1 || index >= static_cast<int>(nMat))
            return fail("glTF extras: material index out of range");
    const std::uint32_t nClips = r.read<std::uint32_t>();
    if (!fitsRemaining(r, nClips, 12) || nClips > (1u << 20)) return fail("corrupt glTF extras (clips)");
    candidate.clips.resize(nClips);
    for (anim::AnimationClip& c : candidate.clips) {
        if (!readString(r, c.name)) return fail("corrupt glTF extras (clip name)");
        c.duration = r.read<float>();
        const std::uint32_t nCh = r.read<std::uint32_t>();
        if (!fitsRemaining(r, nCh, 20) || nCh > (1u << 20)) return fail("corrupt glTF extras (channels)");
        c.channels.resize(nCh);
        for (anim::TrsChannel& ch : c.channels) {
            if (!readString(r, ch.nodeName)) return fail("corrupt glTF extras (node name)");
            r.readArray(ch.times);
            readVec(r, ch.translations);
            readVec(r, ch.rotations);
            readVec(r, ch.scales);
        }
    }
    if (!r.ok() || r.remaining() != 0) return fail("invalid glTF extras payload size");
    out = std::move(candidate);
    if (err) err->clear();
    return true;
}

} // namespace fuhglgraphics::assets
