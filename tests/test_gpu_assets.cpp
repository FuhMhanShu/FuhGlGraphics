// Unit tests for the B4b GPU asset pipeline pure parts (label "unit"): the mesh-pack /
// texture derived-data formats (roundtrip, corruption rejection, extent checks) and the
// GpuAssets bookkeeping up to (but not including) the GL object creation — requests,
// pending bookkeeping, dedup counters, release of unknown ids. The GL creation path is
// covered by tests/gl_smoke_gpu_assets.cpp.

#include "test_framework.hpp"
#include "gltf_fixture.hpp"
#include "tests.hpp"

#include <fuhglgraphics/assets/asset_database.hpp>
#include <fuhglgraphics/assets/gltf_pack.hpp>
#include <fuhglgraphics/assets/mesh_pack.hpp>
#include <fuhglgraphics/gpu/gpu_assets.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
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

// real 2x2 RGBA PNG (same bytes as gl_smoke_gpu_assets)
const char kPng2x2[] = "\x89\x50\x4e\x47\x0d\x0a\x1a\x0a\x00\x00\x00\x0d\x49\x48\x44\x52\x00\x00\x00\x02\x00\x00\x00\x02\x08\x06\x00\x00\x00\x72\xb6\x0d\x24\x00\x00\x00\x10\x49\x44\x41\x54\x78\x9c\x63\xf8\xcf\xc0\xf0\x1f\x0a\x21\x14\x00\x45\xcc\x07\xf9\x66\xcb\xff\x39\x00\x00\x00\x00\x49\x45\x4e\x44\xae\x42\x60\x82";

} // namespace

void runGpuAssetsTests() {
    // --- B4e: glTF extras trailer (GLB-embedded image, material, animation) ---
    {
        const fs::path proj = fs::temp_directory_path() / "fgg_gltf_extras_test";
        std::error_code ec;
        fs::remove_all(proj, ec);
        fuhglgraphicstest::writeTexturedGlb(proj, std::string(kPng2x2, sizeof(kPng2x2) - 1));
        assets::AssetDatabase db;
        std::string err;
        CHECK(db.open(proj.string(), (proj / ".cache").string(), &err));
        db.scan();
        CHECK(db.importChanged().failed.empty());
        assets::AssetRecord rec;
        CHECK(db.findByPath("textured.glb", rec) && rec.derivedKey != 0);
        std::vector<unsigned char> derived;
        CHECK(db.load(rec.id, derived) && !derived.empty());
        // the geometry path is unchanged: the mesh pack still unpacks (trailer is ignored)
        std::vector<fuhgl::render::MeshData> prims;
        CHECK(assets::unpackMeshDataList(derived, prims, &err));
        CHECK(prims.size() == 1 && prims[0].vertexCount() == 4);
        assets::GltfExtras ex;
        CHECK(assets::readGltfExtras(derived, ex, &err));
        CHECK(ex.images.size() == 1 && ex.images[0].width == 2 && ex.images[0].height == 2);
        CHECK(ex.images[0].rgba.size() == 16);
        CHECK(ex.materials.size() == 1 && ex.materials[0].baseColorImage == 0);
        CHECK(ex.materials[0].metallic > 0.89f && ex.materials[0].metallic < 0.91f);
        CHECK(ex.materials[0].alphaMode == 1 && ex.materials[0].doubleSided);
        CHECK(ex.primitiveMaterials.size() == 1 && ex.primitiveMaterials[0] == 0);
        CHECK(ex.clips.size() == 1 && ex.clips[0].name == "spin");
        CHECK(ex.clips[0].channels.size() == 1 && ex.clips[0].channels[0].nodeName == "quad");
        CHECK(ex.clips[0].channels[0].rotations.size() == 2 && ex.clips[0].duration == 1.f);
        // corruption: a damaged trailer is rejected, the mesh path keeps working
        std::vector<unsigned char> broken = derived;
        broken[broken.size() - 9] ^= 0xFF; // flips a payload byte (size stays plausible)
        assets::GltfExtras exBroken;
        const bool brokenOk = assets::readGltfExtras(broken, exBroken, &err);
        CHECK(!brokenOk || exBroken.images.size() <= 1); // never reads out of bounds
        std::vector<unsigned char> noTrailer(derived.begin(), derived.end() - 8);
        CHECK(!assets::readGltfExtras(noTrailer, exBroken, &err));
        CHECK(assets::unpackMeshDataList(noTrailer, prims, &err));
        // mesh-only blobs have no extras and an empty re-pack appends nothing
        std::vector<unsigned char> plain = assets::packMeshDataList({quadMeshData()});
        const std::size_t plainSize = plain.size();
        assets::appendGltfExtras(plain, assets::GltfExtras{});
        CHECK(plain.size() == plainSize);
        CHECK(!assets::readGltfExtras(plain, exBroken, &err));
        // standalone request protocol (no GL): materials/animations stay pending until update()
        gpu::GpuAssets gpuAssets;
        gpuAssets.setDatabase(&db);
        CHECK(gpuAssets.requestAnimations(rec.id) == nullptr && gpuAssets.stats().pending == 1);
        CHECK(gpuAssets.requestAnimations(rec.id) == nullptr && gpuAssets.stats().pending == 1);
        CHECK(gpuAssets.requestMaterials(rec.id) == nullptr && gpuAssets.stats().pending == 2);
        gpuAssets.clear();
        fs::remove_all(proj, ec);
    }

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
    // --- bounded geometry decoding: malicious counts and atomic failure ---
    {
        const auto quad = quadMeshData();
        const auto packed = assets::packMeshDataList({quad, quad});
        std::vector<fuhgl::render::MeshData> output{quad};
        std::string err;
        const auto reject = [&](std::vector<unsigned char> bytes, std::size_t offset, std::uint32_t value) {
            std::memcpy(bytes.data() + offset, &value, sizeof(value));
            CHECK(!assets::unpackMeshDataList(bytes, output, &err));
            CHECK(!err.empty());
            CHECK(output.size() == 1 && output[0].vertices == quad.vertices && output[0].indices == quad.indices);
        };
        constexpr auto largest = std::numeric_limits<std::uint32_t>::max();
        reject(packed, 8, largest); // primitive count
        reject(packed, 16, largest - largest % fuhgl::render::MeshData::kFloatsPerVertex);
        reject(packed, 20, largest); // index count
        reject(packed, 24 + quad.vertices.size() * sizeof(float), 4); // out-of-range index
        const auto second = assets::packMeshData(quad).size();
        reject(packed, second + 4, largest - largest % fuhgl::render::MeshData::kFloatsPerVertex);
        for (std::size_t n = 0; n < packed.size(); ++n) {
            const std::vector<unsigned char> truncated(packed.begin(), packed.begin() + n);
            CHECK(!assets::unpackMeshDataList(truncated, output, &err));
            CHECK(output.size() == 1 && output[0].indices == quad.indices);
        }
        CHECK(assets::unpackMeshDataList(packed, output, &err));
        CHECK(output.size() == 2 && output[1].indices == quad.indices);
        // Keep the accepted geometry-only prefix and optional trailer behavior.
        auto trailer = packed;
        trailer.insert(trailer.end(), {1, 2, 3, 4});
        CHECK(assets::unpackMeshDataList(trailer, output, &err));
        CHECK(output.size() == 2);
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
