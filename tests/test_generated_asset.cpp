// PA-3b: generated assets in the asset pipeline (`.fgasset` importer, GLB cache and export).
#include "test_framework.hpp"

#include <fuhglgraphics/assets/asset_database.hpp>
#include <fuhglgraphics/content/generated_asset.hpp>
#include <fuhglgraphics/io/gltf.hpp>
#include <fuhglgraphics/procedural/medieval_props.hpp>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

using namespace fuhglgraphics;
namespace fs = std::filesystem;
namespace pg = fuhglgraphics::procedural;

namespace {

void put(const fs::path& root, const std::string& rel, const std::string& text) {
    fs::create_directories((root / rel).parent_path());
    std::ofstream f(root / rel, std::ios::binary | std::ios::trunc);
    f << text;
}

pg::AssetDefinition propDef(unsigned seed) {
    pg::AssetDefinition d;
    d.generator = "prop.medieval";
    d.kind = "chest";
    d.seed = seed;
    return d;
}

void glbFromDefinition() {
    std::vector<unsigned char> glb;
    content::GeneratedAssetInfo info;
    std::string err;
    CHECK(content::buildGeneratedAssetGlb(propDef(7), glb, &info, &err));
    CHECK(glb.size() > 1000);
    CHECK(info.typeId == "prop.medieval:chest" && info.instanceKey == pg::assetInstanceKey(propDef(7)));
    CHECK(info.contentHash.size() == 16 && !info.stale);

    // identity comes back out of the bytes
    content::GeneratedAssetInfo back;
    CHECK(content::readGeneratedAssetInfo(glb.data(), glb.size(), back, &err));
    CHECK(back.typeId == info.typeId && back.instanceKey == info.instanceKey && back.contentHash == info.contentHash);
    CHECK(back.generatorVersion == pg::kMedievalPropGeneratorVersion && back.generator == "prop.medieval");
    pg::AssetDefinition fromFile;
    CHECK(pg::assetDefinitionFromJson(back.definition, fromFile, &err));
    CHECK(pg::assetInstanceKey(fromFile) == info.instanceKey); // the stored definition reproduces the asset

    // it is an ordinary glb for the engine's loader
    const fs::path tmp = fs::temp_directory_path() / "fgg-test-generated";
    fs::create_directories(tmp);
    const std::string path = (tmp / "chest.glb").string();
    {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(glb.data()), static_cast<std::streamsize>(glb.size()));
    }
    io::GltfAsset asset;
    CHECK(io::loadGltf(path, asset, &err));
    CHECK(asset.meshes.size() == 1 && asset.meshes[0].primitives.size() == 1 &&
          asset.meshes[0].primitives[0].vertexCount() > 100);
    fs::remove_all(tmp);

    // determinism: same definition, same bytes; another seed or parameter, other identity
    std::vector<unsigned char> again, other;
    CHECK(content::buildGeneratedAssetGlb(propDef(7), again, nullptr, &err) && again == glb);
    CHECK(content::buildGeneratedAssetGlb(propDef(8), other, nullptr, &err));
    content::GeneratedAssetInfo otherInfo;
    CHECK(content::readGeneratedAssetInfo(other.data(), other.size(), otherInfo, &err));
    CHECK(otherInfo.instanceKey != info.instanceKey);

    // levels: one mesh node per part
    pg::AssetDefinition dg;
    dg.generator = "level.dungeon";
    dg.kind = "level";
    dg.params.type = io::Json::Type::Object;
    io::Json rc;
    rc.type = io::Json::Type::Number;
    rc.number = 4;
    dg.params.obj["roomCount"] = rc;
    std::vector<unsigned char> lvl;
    CHECK(content::buildGeneratedAssetGlb(dg, lvl, &info, &err));
    CHECK(info.typeId == "level.dungeon:level" && lvl.size() > glb.size());
    pg::AssetDefinition cave;
    cave.generator = "level.cave";
    cave.kind = "level";
    cave.params.type = io::Json::Type::Object;
    rc.number = 3;
    cave.params.obj["chamberCount"] = rc;
    rc.number = 0.6;
    cave.params.obj["voxelSize"] = rc;
    std::vector<unsigned char> cv;
    CHECK(content::buildGeneratedAssetGlb(cave, cv, &info, &err));
    CHECK(info.typeId == "level.cave:level" && cv.size() > 1000);

    // errors: invalid definitions never produce bytes
    pg::AssetDefinition bad = propDef(1);
    bad.kind = "spaceship";
    std::vector<unsigned char> keep{1, 2, 3};
    CHECK(!content::buildGeneratedAssetGlb(bad, keep, nullptr, &err) && err.find("kind: 'spaceship'") != std::string::npos);
    CHECK(keep.size() == 3);

    // reading something that is not ours
    content::GeneratedAssetInfo nope;
    CHECK(!content::readGeneratedAssetInfo(nullptr, 0, nope, &err) && err.find("not a binary glTF") != std::string::npos);
    const unsigned char junk[24] = {'g', 'l', 'T', 'F', 2, 0, 0, 0, 24, 0, 0, 0, 0, 0, 0, 0, 'J', 'S', 'O', 'N'};
    CHECK(!content::readGeneratedAssetInfo(junk, sizeof junk, nope, &err));
}

void importerAndCache() {
    CHECK(content::generatedAssetImporterVersion() > 0);
    CHECK(content::generatedAssetImporterVersion() == content::generatedAssetImporterVersion());

    const fs::path root = fs::temp_directory_path() / "fgg-test-generated-db";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root);
    put(root, "props/chest.fgasset", pg::assetDefinitionToString(propDef(7)));
    put(root, "props/broken.fgasset", R"({"generator": "prop.medieval", "kind": "chest", "params": {"scale": 9}})");
    put(root, "notes.txt", "not generated");

    assets::AssetDatabase db;
    content::registerGeneratedAssetImporter(db);
    std::string err;
    CHECK(db.open(root.string(), (root / ".cache").string(), &err));
    db.scan();
    assets::ImportResult r = db.importChanged();
    CHECK(r.failed.size() == 1 && r.failed[0] == "props/broken.fgasset");
    CHECK(std::find(r.imported.begin(), r.imported.end(), "props/chest.fgasset") != r.imported.end());

    assets::AssetRecord bad, rec;
    CHECK(db.findByPath("props/broken.fgasset", bad));
    CHECK(bad.error.find("params.scale: 9 is above the maximum 4") != std::string::npos);
    CHECK(db.findByPath("props/chest.fgasset", rec));
    CHECK(rec.type == assets::AssetType::Generated && rec.derivedKey != 0 && rec.error.empty());
    CHECK(std::string(assets::assetTypeName(rec.type)) == "generated");

    // the derived bytes are the glb with the identity inside
    std::vector<unsigned char> bytes;
    CHECK(db.load(rec.id, bytes));
    content::GeneratedAssetInfo info;
    CHECK(content::readGeneratedAssetInfo(bytes.data(), bytes.size(), info, &err));
    CHECK(info.instanceKey == pg::assetInstanceKey(propDef(7)));
    std::vector<unsigned char> direct;
    CHECK(content::buildGeneratedAssetGlb(propDef(7), direct, nullptr, &err) && direct == bytes);

    // nothing changed: nothing is generated again
    db.scan();
    const unsigned importsBefore = db.stats().imports;
    r = db.importChanged();
    CHECK(std::find(r.upToDate.begin(), r.upToDate.end(), "props/chest.fgasset") != r.upToDate.end());
    CHECK(std::find(r.imported.begin(), r.imported.end(), "props/chest.fgasset") == r.imported.end());
    CHECK(db.stats().imports == importsBefore + 1); // only the broken file is retried

    // edit the definition: re-imported, new identity
    put(root, "props/chest.fgasset", pg::assetDefinitionToString(propDef(8)));
    db.scan();
    r = db.importChanged();
    CHECK(std::find(r.imported.begin(), r.imported.end(), "props/chest.fgasset") != r.imported.end());
    CHECK(db.findByPath("props/chest.fgasset", rec) && rec.derivedKey != 0);
    CHECK(db.load(rec.id, bytes));
    CHECK(content::readGeneratedAssetInfo(bytes.data(), bytes.size(), info, &err));
    CHECK(info.instanceKey == pg::assetInstanceKey(propDef(8)));

    // fix the broken one
    put(root, "props/broken.fgasset", R"({"generator": "prop.antique", "kind": "amphora"})");
    db.scan();
    r = db.importChanged();
    CHECK(r.failed.empty());
    CHECK(db.findByPath("props/broken.fgasset", bad) && bad.error.empty() && bad.derivedKey != 0);

    // a new session reuses the index and the cache
    {
        assets::AssetDatabase again;
        content::registerGeneratedAssetImporter(again);
        CHECK(again.open(root.string(), (root / ".cache").string(), &err));
        again.scan();
        const assets::ImportResult r2 = again.importChanged();
        CHECK(r2.imported.empty() && r2.failed.empty() && r2.upToDate.size() >= 2);
    }
    fs::remove_all(root, ec);
}

} // namespace

int main() {
    glbFromDefinition();
    importerAndCache();
    std::printf("generated_asset: %d checks, %d failures\n", fuhglgraphicstest::checks(), fuhglgraphicstest::failures());
    return fuhglgraphicstest::failures() ? 1 : 0;
}
