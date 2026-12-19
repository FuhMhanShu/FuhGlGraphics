// Headless smoke test (label "gl_context") for the B4b GPU asset pipeline: a project with
// a .gltf (quad fixture) + a raw RGBA8 texture is imported through the AssetDatabase, then
// GpuAssets creates the GL objects from the derived bytes: async request -> update(),
// dedup by derived key (a copy of the model shares the GL meshes), reload after an edit,
// release/clear and the registry accounting. Skips (77) without GL >= 3.3.

#include <fuhglgraphics/assets/mesh_pack.hpp>
#include "gl_smoke_support.hpp"
#include <fuhglgraphics/assets/asset_database.hpp>
#include <fuhglgraphics/gpu/gpu_assets.hpp>
#include <fuhgl/gl/debug.hpp>

#include "gltf_fixture.hpp"

#include <fuhgl/fuhgl.hpp>
#include <fuhgl/gl/info.hpp>
#include <fuhgl/render.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

constexpr int kSkip = 77;
namespace fs = std::filesystem;
using namespace fuhglgraphics;
using fuhglgraphicstest::writeGltfFixture;

bool headlessContext(fuhgl::Window& window) {
#ifndef _WIN32
    if (!std::getenv("FUHGL_BACKEND")) setenv("FUHGL_BACKEND", "surfaceless", 0);
#else
    if (!std::getenv("FUHGL_BACKEND")) _putenv_s("FUHGL_BACKEND", "surfaceless");
#endif
    if (!window.create("gl_smoke_gpu_assets", 64, 64)) {
        std::fprintf(stderr, "gl_smoke_gpu_assets: no GL context — SKIP\n");
        return false;
    }
    if (!fuhglgraphics::test::glAtLeast33()) {
        std::fprintf(stderr, "gl_smoke_gpu_assets: context below GL 3.3 — SKIP\n");
        return false;
    }
    return true;
}

void expect(bool ok, const char* what) {
    std::fprintf(stderr, "%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) std::exit(1);
}

std::vector<unsigned char> readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::vector<unsigned char>((std::istreambuf_iterator<char>(in)), {});
}

void writeFile(const fs::path& p, const std::vector<unsigned char>& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

std::vector<unsigned char> rgbaTextureBlob(int w, int h, unsigned char shade) {
    std::vector<unsigned char> blob(16u + static_cast<std::size_t>(w) * h * 4u, shade);
    const std::uint32_t magic = 0x54474746u, version = 1u, cw = static_cast<std::uint32_t>(w),
                        ch = static_cast<std::uint32_t>(h);
    std::memcpy(blob.data(), &magic, 4);
    std::memcpy(blob.data() + 4, &version, 4);
    std::memcpy(blob.data() + 8, &cw, 4);
    std::memcpy(blob.data() + 12, &ch, 4);
    return blob;
}

// real 2x2 RGBA PNG (B4c: the PNG importer decodes it to the texture layout)
const char kPng2x2[] = "\x89\x50\x4e\x47\x0d\x0a\x1a\x0a\x00\x00\x00\x0d\x49\x48\x44\x52\x00\x00\x00\x02\x00\x00\x00\x02\x08\x06\x00\x00\x00\x72\xb6\x0d\x24\x00\x00\x00\x10\x49\x44\x41\x54\x78\x9c\x63\xf8\xcf\xc0\xf0\x1f\x0a\x21\x14\x00\x45\xcc\x07\xf9\x66\xcb\xff\x39\x00\x00\x00\x00\x49\x45\x4e\x44\xae\x42\x60\x82";

} // namespace

int main() {
    fuhgl::Window window;
    if (!headlessContext(window)) return kSkip;

    // --- project: quad .gltf (+ copy with identical geometry for the dedup check) + texture ---
    const fs::path root = fs::temp_directory_path() / "fgg_gpu_assets_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    const fs::path proj = root / "project", cache = root / "project" / ".cache";
    const std::string gltf = writeGltfFixture(proj);
    fs::copy_file(gltf, proj / "quad2.gltf", fs::copy_options::overwrite_existing);
    writeFile(proj / "textures/red.rgba", rgbaTextureBlob(4, 4, 200));
    writeFile(proj / "textures/t.png", std::vector<unsigned char>(kPng2x2, kPng2x2 + sizeof(kPng2x2) - 1));

    assets::AssetDatabase db;
    std::string err;
    expect(db.open(proj.string(), cache.string(), &err), "database open");
    db.scan();
    const assets::ImportResult imported = db.importChanged();
    expect(imported.failed.empty(), "import (gltf importer v2: packed geometry)");
    assets::AssetRecord quad, quad2, tex;
    expect(db.findByPath("quad.gltf", quad), "quad.gltf record");
    expect(db.findByPath("quad2.gltf", quad2), "quad2.gltf record");
    expect(db.findByPath("textures/red.rgba", tex), "texture record");
    expect(quad.derivedKey != 0 && tex.derivedKey != 0, "derived keys assigned");

    gpu::GpuAssets gpuAssets;
    gpu::GpuResourceRegistry registry;
    gpuAssets.setDatabase(&db);
    gpuAssets.setRegistry(&registry);

    // --- mesh: request -> pending -> update() creates the GL meshes ---
    expect(gpuAssets.requestMeshes(quad.id) == nullptr, "mesh not resident yet");
    expect(gpuAssets.stats().pending == 1, "one load in flight");
    int created = 0;
    for (int i = 0; i < 1000 && created == 0; ++i) {
        created = gpuAssets.update();
        if (!created) std::this_thread::sleep_for(std::chrono::milliseconds(1)); // load in flight
    }
    expect(created >= 1, "update() creates the GPU asset");
    const gpu::GpuMeshAsset* meshAsset = gpuAssets.findMeshes(quad.id);
    expect(meshAsset && !meshAsset->primitives.empty(), "mesh asset resident");
    const std::uint64_t oldDerivedKey = meshAsset ? meshAsset->derivedKey : 0; // the asset is freed on reload
    expect(meshAsset->primitives[0]->vertexCount() == 4, "quad vertex count");
    expect(meshAsset->primitives[0]->indexCount() == 6, "quad index count");
    expect(registry.stats(gpu::ResourceCategory::Geometry).bytes > 0, "registry tracks geometry");

    // --- dedup: the copied model has the same derived key -> same GL meshes ---
    const gpu::GpuMeshAsset* twin = gpuAssets.requestMeshes(quad2.id);
    expect(twin == meshAsset, "same derived key -> shared GL meshes (deduped)");
    expect(gpuAssets.stats().deduped == 1, "dedup counter");

    // --- texture: request -> update -> GL texture + registry record ---
    expect(gpuAssets.requestTexture(tex.id) == nullptr, "texture not resident yet");
    created = 0;
    for (int i = 0; i < 1000 && created == 0; ++i) {
        created = gpuAssets.update();
        if (!created) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const gpu::GpuTextureAsset* texAsset = gpuAssets.findTexture(tex.id);
    expect(texAsset && texAsset->texture && texAsset->texture->id() != 0, "texture created");
    expect(texAsset->width == 4 && texAsset->height == 4, "texture extent");
    expect(gpuAssets.stats().textureBytes == 4u * 4u * 4u, "texture bytes");
    expect(registry.stats(gpu::ResourceCategory::Texture).bytes == 4u * 4u * 4u, "registry tracks texture");

    // --- B4c: a PNG source is decoded by the importer and uploads like a raw texture ---
    assets::AssetRecord png;
    expect(db.findByPath("textures/t.png", png) && png.derivedKey != 0, "png record imported");
    expect(gpuAssets.requestTexture(png.id) == nullptr, "png not resident yet");
    created = 0;
    for (int i = 0; i < 1000 && created == 0; ++i) {
        created = gpuAssets.update();
        if (!created) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const gpu::GpuTextureAsset* pngAsset = gpuAssets.findTexture(png.id);
    expect(pngAsset && pngAsset->texture && pngAsset->texture->id() != 0, "png texture created");
    expect(pngAsset && pngAsset->width == 2 && pngAsset->height == 2, "png extent");
    expect(gpuAssets.release(png.id), "png released");

    // --- reload: edit the source -> importChanged -> new derived key -> recreated ---
    const std::string gltfBody = [&] {
        std::ifstream in(gltf);
        return std::string((std::istreambuf_iterator<char>(in)), {});
    }();
    { std::ofstream out(gltf); out << gltfBody << " "; } // content change -> new hash
    db.scan();
    expect(!db.importChanged().imported.empty(), "re-import after edit");
    expect(gpuAssets.reloadIfChanged(quad.id) == false, "reload starts (not resident yet)");
    created = 0;
    for (int i = 0; i < 1000 && created == 0; ++i) {
        created = gpuAssets.update();
        if (!created) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const gpu::GpuMeshAsset* reloaded = gpuAssets.findMeshes(quad.id);
    expect(reloaded && reloaded->derivedKey != oldDerivedKey, "reloaded from the new key");

    // --- B4e: materials + GLB-embedded image + animation clips from the derived extras ---
    {
        const std::string png(kPng2x2, sizeof(kPng2x2) - 1);
        fuhglgraphicstest::writeTexturedGlb(proj / "m1", png);
        fuhglgraphicstest::writeTexturedGlb(proj / "m2", png); // identical bytes -> same derived key
        db.scan();
        expect(db.importChanged().failed.empty(), "textured.glb imports");
        assets::AssetRecord a, b;
        expect(db.findByPath("m1/textured.glb", a) && db.findByPath("m2/textured.glb", b), "textured records");
        expect(a.derivedKey != 0 && a.derivedKey == b.derivedKey, "identical glb -> same derived key");
        const std::size_t texBefore = registry.stats(gpu::ResourceCategory::Texture).bytes;
        const std::size_t texCount = registry.stats(gpu::ResourceCategory::Texture).count;
        expect(gpuAssets.requestMaterials(a.id) == nullptr, "materials not resident yet");
        int made = 0;
        for (int i = 0; i < 1000 && made == 0; ++i) {
            made = gpuAssets.update();
            if (!made) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const gpu::GpuMaterialAsset* mats = gpuAssets.findMaterials(a.id);
        expect(mats && mats->materials.size() == 1 && mats->textures.size() == 1, "material asset resident");
        expect(mats && mats->textures[0] && mats->textures[0]->id() != 0, "embedded image became a GL texture");
        expect(mats && mats->materialOfPrimitive(0) == &mats->materials[0], "primitive 0 -> material 0");
        expect(mats && mats->materialOfPrimitive(1) == nullptr, "unknown primitive -> default material");
        expect(mats && mats->materials[0].builtinShader && mats->materials[0].albedoTexture == mats->textures[0].get(),
               "albedo texture wired");
        expect(mats && mats->materials[0].metallic > 0.89f && mats->materials[0].metallic < 0.91f, "factors kept");
        expect(registry.stats(gpu::ResourceCategory::Texture).bytes > texBefore &&
                   registry.stats(gpu::ResourceCategory::Texture).count == texCount + 1,
               "registry tracks the material texture");
        // the twin shares the objects (one load, no second texture)
        expect(gpuAssets.requestMaterials(b.id) == mats, "twin with the same derived key shares the material asset");
        expect(registry.stats(gpu::ResourceCategory::Texture).count == texCount + 1, "no second texture created");
        // animation clips (CPU data) come from the same trailer
        expect(gpuAssets.requestAnimations(a.id) == nullptr, "animations not resident yet");
        made = 0;
        for (int i = 0; i < 1000 && made == 0; ++i) {
            made = gpuAssets.update();
            if (!made) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const gpu::GpuAnimationAsset* anims = gpuAssets.findAnimations(a.id);
        expect(anims && anims->clips.size() == 1 && anims->clips[0].name == "spin" &&
                   anims->clips[0].channels.size() == 1,
               "animation clip resident");
        // releasing one sharer keeps the texture; the last owner frees it
        expect(gpuAssets.release(a.id), "release first material owner");
        expect(gpuAssets.findMaterials(b.id) != nullptr, "twin still resident");
        expect(gpuAssets.release(b.id), "release the twin");
        expect(registry.stats(gpu::ResourceCategory::Texture).count == texCount, "texture freed with the last owner");
    }

    // --- release / clear: registry and stats follow ---
    expect(gpuAssets.release(quad.id), "release the reloaded mesh");
    expect(gpuAssets.findMeshes(quad.id) == nullptr, "released");
    gpuAssets.clear();
    expect(gpuAssets.stats().textureBytes == 0 && gpuAssets.stats().meshBytes == 0, "clear() empties everything");
    expect(fuhgl::gl::functions().glGetError() == 0, "no GL error");
    std::fprintf(stderr, "gl_smoke_gpu_assets: created=%u deduped=%u evicted=%u\n",
                 gpuAssets.stats().created, gpuAssets.stats().deduped, gpuAssets.stats().evicted);
    return 0;
}
