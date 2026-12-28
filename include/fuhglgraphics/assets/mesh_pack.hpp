#pragma once

/// @file mesh_pack.hpp
/// @brief B4b: the binary derived-asset formats of the GPU asset pipeline (pure, no GL).
///
/// Both formats are little-endian and versioned by magic:
///   mesh pack "FGGM": u32 magic, u32 version, u32 primitiveCount, then per primitive a
///                     packed MeshData ("FGMD": u32 magic, u32 vertexFloats, u32 indexCount,
///                     vertexFloats floats, indexCount u32) — 11 floats per vertex, the
///                     fuhgl::render::MeshData layout.
///   texture   "FGGT": u32 magic, u32 version, u32 width, u32 height, w*h RGBA8 pixels.
///
/// The glTF importer (version 2) emits the mesh-pack format for .gltf/.glb; the PNG/JPEG
/// importers (version 1) decode to the "FGGT" layout, raw RGBA8 "FGGT" sources pass through. Consumers: GpuAssets
/// (gpu/gpu_assets.hpp), tests, and any tool that reads derived data.

#include <fuhgl/render/mesh.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace fuhglgraphics::assets {

/// @brief Packs one MeshData (little-endian, "FGMD" layout wrapped in a 1-primitive "FGGM").
std::vector<unsigned char> packMeshData(const fuhgl::render::MeshData& mesh);
/// @brief Unpacks a one-primitive mesh pack; false + `err` on truncated/corrupt input.
/// Failure leaves out unchanged.
bool unpackMeshData(const std::vector<unsigned char>& bytes, fuhgl::render::MeshData& out,
                    std::string* err = nullptr);
/// @brief Packs several MeshData as one "FGGM" derived blob (glTF: all primitives in order).
std::vector<unsigned char> packMeshDataList(const std::vector<fuhgl::render::MeshData>& meshes);
/// @brief Unpacks a "FGGM" derived blob into its primitives.
/// Counts must fit the remaining bytes before allocation and indices must
/// address existing vertices. Failure leaves out unchanged; an optional
/// glTF extras trailer is still ignored by this geometry reader.
bool unpackMeshDataList(const std::vector<unsigned char>& bytes,
                        std::vector<fuhgl::render::MeshData>& out, std::string* err = nullptr);
/// @brief Packs a top-down RGBA8 image as an "FGGT" blob (empty on size mismatch / zero extent).
std::vector<unsigned char> packTextureRGBA8(int width, int height, const std::vector<unsigned char>& rgba);
/// @brief Validates a "FGGT" texture blob and returns its extent; false on bad format.
bool textureHeaderFromDerived(const std::vector<unsigned char>& bytes, int& widthOut, int& heightOut,
                              std::string* err = nullptr);

} // namespace fuhglgraphics::assets
