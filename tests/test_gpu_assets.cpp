// Unit tests for the B4b GPU asset pipeline pure parts (label "unit"): the mesh-pack /
// texture derived-data formats (roundtrip, corruption rejection, extent checks) and the
// GpuAssets bookkeeping up to (but not including) the GL object creation — requests,
// pending bookkeeping, dedup counters, release of unknown ids. The GL creation path is
// covered by tests/gl_smoke_gpu_assets.cpp.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/assets/asset_database.hpp>
#include <fuhglgraphics/assets/mesh_pack.hpp>
#include <fuhglgraphics/gpu/gpu_assets.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {

using namespace fuhglgraphics;
namespace fs = std::filesystem;

fuhgl::render::MeshData quadMeshData() {
    fuhgl::render::MeshData mesh;
    // 11 floats per vertex: position (3), normal (3), color (3), uv (2)
    const float v[4 * 11] = {-1, -1, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, -1, 0, 0, 0, 1, 0, 1, 0, 1, 0,
                             1,  0,  0, 0, 0, 1, 0, 0, 1, 1, 1, 1, 0, 0, 0, 1, -1, 1, 0, 0, 0, 1};
    mesh.vertices.assign(v, v + 4 * 11);
    mesh.indices = {0, 1, 2, 0, 2, 3};
    return mesh;
}

} // namespace

void runGpuAssetsTests() {
    // --- mesh pack: roundtrip, single + multi primitive ---
    {
        const fuhgl::render::MeshData quad = quadMeshData();
        const std::vector<unsigned char> packed = assets::packMeshData(quad);
        fuhgl::render::MeshData out;
        std::string err;
        CHECK(assets::unpackMeshData(packed, out, &err));
        CHECK(out.vertices == quad.vertices && out.indices == quad.indices);
        CHECK(out.vertexCount() == 4 && out.indices.size() == 6);

        fuhgl::render::MeshData second;
        second.vertices.assign(11, 0.5f);
        second.indices = {0};
        const std::vector<unsigned char> pack2 = assets::packMeshDataList({quad, second});
        std::vector<fuhgl::render::MeshData> list;
        CHECK(assets::unpackMeshDataList(pack2, list, &err));
        CHECK(list.size() == 2 && list[0].vertices == quad.vertices && list[1].vertices.size() == 11);
    }
    // --- corruption: bad magic, truncation, wrong vertex stride ---
    {
        const std::vector<unsigned char> packed = assets::packMeshData(quadMeshData());
        fuhgl::render::MeshData out;
        std::string err;
        std::vector<unsigned char> bad = packed;
        bad[0] = 'X';
        CHECK(!assets::unpackMeshData(bad, out, &err) && err.find("magic") != std::string::npos);
        bad = packed;
        bad.resize(packed.size() - 3); // truncated tail
        CHECK(!assets::unpackMeshData(bad, out, &err));
        bad = packed;
        const std::uint32_t brokenFloats = 10u; // not a multiple of kFloatsPerVertex
        std::memcpy(bad.data() + 16, &brokenFloats, 4); // offset 16: FGMD vertex count
        CHECK(!assets::unpackMeshData(bad, out, &err));
    }
    // --- texture header: valid extent, size mismatch rejected ---
    {
        int w = 0, h = 0;
        std::string err;
        std::vector<unsigned char> tex(16u + 4u * 4u * 4u, 7);
        const std::uint32_t magic = 0x54474746u, version = 1u, cw = 4, ch = 4;
        std::memcpy(tex.data(), &magic, 4);
        std::memcpy(tex.data() + 4, &version, 4);
        std::memcpy(tex.data() + 8, &cw, 4);
        std::memcpy(tex.data() + 12, &ch, 4);
        CHECK(assets::textureHeaderFromDerived(tex, w, h, &err) && w == 4 && h == 4);
        tex.resize(tex.size() - 1); // pixel data short
        CHECK(!assets::textureHeaderFromDerived(tex, w, h, &err));
    }
    // --- GpuAssets bookkeeping without GL (no update() — GL objects come in the smoke test) ---
    {
        const fs::path root = fs::temp_directory_path() / "fgg_gpu_assets_unit";
        std::error_code ec;
        fs::remove_all(root, ec);
        const fs::path proj = root / "project", cache = root / "project" / ".cache";
        fs::create_directories(proj);
        // a valid minimal .gltf: the pass-through of a data-URI quad is NOT needed — use the
        // mesh-pack importer through a real gltf fixture is GL-free for packing? The glTF
        // importer v2 parses geometry; keep the unit test to the raw-texture path instead.
        std::vector<unsigned char> tex(16u + 2u * 2u * 4u, 9);
        const std::uint32_t magic = 0x54474746u, version = 1u, cw = 2, ch = 2;
        std::memcpy(tex.data(), &magic, 4);
        std::memcpy(tex.data() + 4, &version, 4);
        std::memcpy(tex.data() + 8, &cw, 4);
        std::memcpy(tex.data() + 12, &ch, 4);
        {
            std::ofstream out(proj / "t.rgba", std::ios::binary);
            out.write(reinterpret_cast<const char*>(tex.data()),
                      static_cast<std::streamsize>(tex.size()));
        }
        assets::AssetDatabase db;
        std::string err;
        CHECK(db.open(proj.string(), cache.string(), &err));
        db.scan();
        CHECK(db.importChanged().failed.empty());
        assets::AssetRecord rec;
        CHECK(db.findByPath("t.rgba", rec) && rec.derivedKey != 0);

        gpu::GpuAssets gpuAssets;
        gpuAssets.setDatabase(&db);
        CHECK(gpuAssets.requestTexture(rec.id) == nullptr);
        CHECK(gpuAssets.stats().pending == 1);
        CHECK(gpuAssets.requestTexture(rec.id) == nullptr);
        CHECK(gpuAssets.stats().pending == 1);
        CHECK(!gpuAssets.release(rec.id)); // nothing resident yet
        CHECK(gpuAssets.stats().pending == 1);
        gpuAssets.clear();
        CHECK(gpuAssets.stats().pending == 0);
        assets::AssetId invalid;
        CHECK(gpuAssets.requestMeshes(invalid) == nullptr);
        // unknown/unimported id
        const assets::AssetId unknown = assets::AssetId::generate();
        CHECK(gpuAssets.requestMeshes(unknown) == nullptr);
        CHECK(gpuAssets.reloadIfChanged(unknown) == false);
    }
}
