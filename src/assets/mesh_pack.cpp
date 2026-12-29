#include "fuhglgraphics/assets/mesh_pack.hpp"

#include "fuhglgraphics/io/binary.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace fuhglgraphics::assets {

namespace {

constexpr std::uint32_t kMeshPackMagic = 0x4D474746u; // "FGGM" (little-endian read)
constexpr std::uint32_t kMeshDataMagic = 0x444D4746u; // "FGMD"
constexpr std::uint32_t kTextureMagic = 0x54474746u;  // "FGGT"
constexpr std::uint32_t kFormatVersion = 1u;

void writeMeshData(io::BlobWriter& w, const fuhgl::render::MeshData& mesh) {
    w.write(kMeshDataMagic);
    w.write(static_cast<std::uint32_t>(mesh.vertices.size()));
    w.write(static_cast<std::uint32_t>(mesh.indices.size()));
    w.writeBytes(mesh.vertices.data(), mesh.vertices.size() * sizeof(float));
    w.writeBytes(mesh.indices.data(), mesh.indices.size() * sizeof(std::uint32_t));
}

bool readMeshData(io::BlobReader& r, fuhgl::render::MeshData& out) {
    if (r.read<std::uint32_t>() != kMeshDataMagic) return false;
    const std::uint32_t vertexFloats = r.read<std::uint32_t>();
    const std::uint32_t indexCount = r.read<std::uint32_t>();
    if (!r.ok() || vertexFloats % fuhgl::render::MeshData::kFloatsPerVertex != 0) return false;
    // Check both payload lengths before allocating. Division/subtraction
    // also avoids overflow on 32-bit Web builds when counts are corrupt.
    if (vertexFloats > r.remaining() / sizeof(float)) return false;
    const auto vertexBytes = static_cast<std::size_t>(vertexFloats) * sizeof(float);
    if (indexCount > (r.remaining() - vertexBytes) / sizeof(std::uint32_t)) return false;
    out.vertices.resize(vertexFloats);
    out.indices.resize(indexCount);
    if (vertexFloats) r.readBytes(out.vertices.data(), vertexBytes);
    if (indexCount) r.readBytes(out.indices.data(), static_cast<std::size_t>(indexCount) * sizeof(std::uint32_t));
    // A corrupt index must not reach a GPU draw. Empty index arrays remain valid.
    return r.ok() && std::all_of(out.indices.begin(), out.indices.end(),
        [&](std::uint32_t index) { return index < vertexFloats / fuhgl::render::MeshData::kFloatsPerVertex; });
}

} // namespace

std::vector<unsigned char> packMeshData(const fuhgl::render::MeshData& mesh) {
    return packMeshDataList({mesh});
}

bool unpackMeshData(const std::vector<unsigned char>& bytes, fuhgl::render::MeshData& out, std::string* err) {
    std::vector<fuhgl::render::MeshData> meshes;
    if (!unpackMeshDataList(bytes, meshes, err)) return false;
    if (meshes.size() != 1) {
        if (err) *err = "expected one primitive, got " + std::to_string(meshes.size());
        return false;
    }
    out = std::move(meshes.front());
    return true;
}

std::vector<unsigned char> packMeshDataList(const std::vector<fuhgl::render::MeshData>& meshes) {
    io::BlobWriter w;
    w.write(kMeshPackMagic);
    w.write(kFormatVersion);
    w.write(static_cast<std::uint32_t>(meshes.size()));
    for (const fuhgl::render::MeshData& mesh : meshes) writeMeshData(w, mesh);
    return w.bytes();
}

bool unpackMeshDataList(const std::vector<unsigned char>& bytes,
                        std::vector<fuhgl::render::MeshData>& out, std::string* err) {
    io::BlobReader r(bytes);
    if (r.read<std::uint32_t>() != kMeshPackMagic) {
        if (err) *err = "bad mesh-pack magic";
        return false;
    }
    if (r.read<std::uint32_t>() != kFormatVersion) {
        if (err) *err = "unsupported mesh-pack version";
        return false;
    }
    const std::uint32_t count = r.read<std::uint32_t>();
    // Every primitive begins with three u32 fields, even an empty one.
    if (!r.ok() || count > r.remaining() / (3 * sizeof(std::uint32_t))) {
        if (err) *err = "truncated/corrupt primitive count";
        return false;
    }
    // Build a candidate incrementally; failure never publishes a partial list.
    std::vector<fuhgl::render::MeshData> candidate;
    for (std::uint32_t i = 0; i < count; ++i) {
        fuhgl::render::MeshData primitive;
        if (!readMeshData(r, primitive)) {
            if (err) *err = "truncated/corrupt primitive " + std::to_string(i);
            return false;
        }
        candidate.push_back(std::move(primitive));
    }
    // The optional glTF extras trailer is deliberately left to its own reader.
    out = std::move(candidate);
    return true;
}

std::vector<unsigned char> packTextureRGBA8(int width, int height, const std::vector<unsigned char>& rgba) {
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384 ||
        rgba.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u)
        return {};
    io::BlobWriter w;
    w.write(kTextureMagic);
    w.write(kFormatVersion);
    w.write(static_cast<std::uint32_t>(width));
    w.write(static_cast<std::uint32_t>(height));
    w.writeBytes(rgba.data(), rgba.size());
    return w.take();
}

bool textureHeaderFromDerived(const std::vector<unsigned char>& bytes, int& widthOut, int& heightOut,
                              std::string* err) {
    io::BlobReader r(bytes);
    if (r.read<std::uint32_t>() != kTextureMagic || r.read<std::uint32_t>() != kFormatVersion) {
        if (err) *err = "bad texture magic/version";
        return false;
    }
    const std::uint32_t w = r.read<std::uint32_t>();
    const std::uint32_t h = r.read<std::uint32_t>();
    if (w == 0 || h == 0 || w > 16384u || h > 16384u ||
        bytes.size() != 16u + static_cast<std::size_t>(w) * h * 4u) {
        if (err) *err = "texture size/extent mismatch";
        return false;
    }
    widthOut = static_cast<int>(w);
    heightOut = static_cast<int>(h);
    return true;
}

} // namespace fuhglgraphics::assets
