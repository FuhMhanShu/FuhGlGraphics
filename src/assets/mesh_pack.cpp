#include "fuhglgraphics/assets/mesh_pack.hpp"

#include <cstring>

namespace fuhglgraphics::assets {

namespace {

constexpr std::uint32_t kMeshPackMagic = 0x4D474746u; // "FGGM" (little-endian read)
constexpr std::uint32_t kMeshDataMagic = 0x444D4746u; // "FGMD"
constexpr std::uint32_t kTextureMagic = 0x54474746u;  // "FGGT"
constexpr std::uint32_t kFormatVersion = 1u;

/// @brief Bounds-checked little-endian reader over a byte blob.
struct Cursor {
    const std::vector<unsigned char>& bytes;
    std::size_t pos = 0;
    bool ok = true;

    template <typename T>
    T read() {
        if (!ok || pos + sizeof(T) > bytes.size()) {
            ok = false;
            return T{};
        }
        T v;
        std::memcpy(&v, bytes.data() + pos, sizeof(T));
        pos += sizeof(T);
        return v;
    }
    void readBytes(unsigned char* dst, std::size_t n) {
        if (!ok || pos + n > bytes.size()) {
            ok = false;
            return;
        }
        std::memcpy(dst, bytes.data() + pos, n);
        pos += n;
    }
};

/// @brief Little-endian writer building a derived blob.
struct Writer {
    std::vector<unsigned char> out;
    template <typename T>
    void write(T v) {
        const auto* p = reinterpret_cast<const unsigned char*>(&v);
        out.insert(out.end(), p, p + sizeof(T));
    }
    void writeBytes(const void* src, std::size_t n) {
        const auto* p = reinterpret_cast<const unsigned char*>(src);
        out.insert(out.end(), p, p + n);
    }
};

void writeMeshData(Writer& w, const fuhgl::render::MeshData& mesh) {
    w.write(kMeshDataMagic);
    w.write(static_cast<std::uint32_t>(mesh.vertices.size()));
    w.write(static_cast<std::uint32_t>(mesh.indices.size()));
    w.writeBytes(mesh.vertices.data(), mesh.vertices.size() * sizeof(float));
    w.writeBytes(mesh.indices.data(), mesh.indices.size() * sizeof(std::uint32_t));
}

bool readMeshData(Cursor& c, fuhgl::render::MeshData& out) {
    if (c.read<std::uint32_t>() != kMeshDataMagic) return false;
    const std::uint32_t vertexFloats = c.read<std::uint32_t>();
    const std::uint32_t indexCount = c.read<std::uint32_t>();
    if (vertexFloats % fuhgl::render::MeshData::kFloatsPerVertex != 0) return false;
    out.vertices.resize(vertexFloats);
    out.indices.resize(indexCount);
    c.readBytes(reinterpret_cast<unsigned char*>(out.vertices.data()), vertexFloats * sizeof(float));
    c.readBytes(reinterpret_cast<unsigned char*>(out.indices.data()), indexCount * sizeof(std::uint32_t));
    return c.ok;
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
    Writer w;
    w.write(kMeshPackMagic);
    w.write(kFormatVersion);
    w.write(static_cast<std::uint32_t>(meshes.size()));
    for (const fuhgl::render::MeshData& mesh : meshes) writeMeshData(w, mesh);
    return std::move(w.out);
}

bool unpackMeshDataList(const std::vector<unsigned char>& bytes,
                        std::vector<fuhgl::render::MeshData>& out, std::string* err) {
    Cursor c{bytes};
    if (c.read<std::uint32_t>() != kMeshPackMagic) {
        if (err) *err = "bad mesh-pack magic";
        return false;
    }
    if (c.read<std::uint32_t>() != kFormatVersion) {
        if (err) *err = "unsupported mesh-pack version";
        return false;
    }
    const std::uint32_t count = c.read<std::uint32_t>();
    out.clear();
    out.resize(count);
    for (std::uint32_t i = 0; i < count; ++i)
        if (!readMeshData(c, out[i])) {
            if (err) *err = "truncated/corrupt primitive " + std::to_string(i);
            return false;
        }
    return true;
}

bool textureHeaderFromDerived(const std::vector<unsigned char>& bytes, int& widthOut, int& heightOut,
                              std::string* err) {
    Cursor c{bytes};
    if (c.read<std::uint32_t>() != kTextureMagic || c.read<std::uint32_t>() != kFormatVersion) {
        if (err) *err = "bad texture magic/version";
        return false;
    }
    const std::uint32_t w = c.read<std::uint32_t>();
    const std::uint32_t h = c.read<std::uint32_t>();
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
