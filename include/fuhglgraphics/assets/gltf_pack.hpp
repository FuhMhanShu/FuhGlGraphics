#pragma once

/// @file gltf_pack.hpp
/// @brief B4e: the non-geometry part of a glTF asset as derived data (pure, no GL).
///
/// The derived blob of a .gltf/.glb is the mesh pack ("FGGM", mesh_pack.hpp) followed by an
/// optional trailer:
///
///   [extras payload][u32 payloadSize]["FGGX" magic]
///
/// so old readers (unpackMeshDataList) keep working and the trailer is found from the end.
/// Payload (little-endian, version 1): images (decoded RGBA8, only those a material uses,
/// remapped compactly), materials (factors + image indices, glTF texture -> image already
/// resolved), the material index of every primitive (parallel to the concatenated mesh-pack
/// primitives, -1 = default) and the animation clips (node-name keyed TRS channels, as
/// anim::AnimationClip). Because everything is part of the derived bytes it is content-hash
/// keyed like the geometry: embedded GLB images and animations are re-imported, deduplicated
/// and reloaded by the same machinery.

#include "../anim/animation.hpp"
#include "../io/gltf.hpp"

#include <fuhgl/math.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::assets {

struct PackedImage {
    int width = 0, height = 0;
    std::vector<unsigned char> rgba; ///< top-down RGBA8, width*height*4 bytes
};

/// @brief glTF material subset with image indices into GltfExtras::images (-1 = none).
struct PackedMaterial {
    std::string name;
    fuhgl::math::Vec4 baseColor{1.f, 1.f, 1.f, 1.f};
    fuhgl::math::Vec3 emissive{0.f, 0.f, 0.f};
    float metallic = 1.f, roughness = 1.f, normalScale = 1.f, alphaCutoff = 0.5f;
    int baseColorImage = -1, normalImage = -1, occlusionImage = -1, emissiveImage = -1,
        metallicRoughnessImage = -1;
    int alphaMode = 0; ///< 0 opaque, 1 mask, 2 blend
    bool doubleSided = false;
};

struct GltfExtras {
    std::vector<PackedImage> images;
    std::vector<PackedMaterial> materials;
    std::vector<int> primitiveMaterials; ///< per primitive of the mesh pack, -1 = default material
    std::vector<anim::AnimationClip> clips;
    bool empty() const { return images.empty() && materials.empty() && clips.empty(); }
};

/// @brief Extracts the extras from a parsed glTF (decoded images, materials, clips).
GltfExtras buildGltfExtras(const io::GltfAsset& asset);
/// @brief Appends the trailer to a finished mesh-pack blob (no-op when `extras` is empty).
void appendGltfExtras(std::vector<unsigned char>& derived, const GltfExtras& extras);
/// @brief Reads the trailer of a derived blob. false + `err` when there is none or it is
/// corrupt (a mesh-only blob is not an error for the mesh path, only for this one).
/// Bounds are checked before allocation; failure leaves the prior output unchanged.
bool readGltfExtras(const std::vector<unsigned char>& derived, GltfExtras& out,
                    std::string* err = nullptr);

} // namespace fuhglgraphics::assets
