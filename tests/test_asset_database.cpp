// Unit tests for the Milestone B4 asset database (pure CPU, temporary project directory):
// stable ids in sidecars, scan (added/modified/removed), incremental import with include and
// glTF dependencies, import settings, index reload in a new session, rename/copy semantics,
// custom importers, async loading, import errors.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/assets/asset_database.hpp>
#include <fuhglgraphics/assets/mesh_pack.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>

using namespace fuhglgraphics::assets;
namespace fs = std::filesystem;

namespace {
void put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
    // bump the mtime so size+mtime change detection sees edits made within one clock tick
    static int tick = 0;
    fs::last_write_time(p, fs::file_time_type::clock::now() + std::chrono::seconds(++tick));
}
bool has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }
std::string str(const std::vector<unsigned char>& b) { return std::string(b.begin(), b.end()); }
} // namespace

void runAssetDatabaseTests() {
    // --- ids / types / helpers ---
    const AssetId a = AssetId::generate(), b = AssetId::generate();
    CHECK(a.valid() && a != b && AssetId::parse(a.str()) == a && a.str().size() == 32);
    CHECK(!AssetId::parse("xyz").valid());
    CHECK(assetTypeFromPath("x/Y.FRAG") == AssetType::Shader && assetTypeFromPath("m.glb") == AssetType::Gltf);
    CHECK(assetTypeFromPath("t.png") == AssetType::Texture && assetTypeFromPath("n.foo") == AssetType::Unknown);
    CHECK((shaderIncludes("#include \"a.glsl\"\n  #include \"b.glsl\"\n#include \"a.glsl\"\nvoid f();") ==
           std::vector<std::string>{"a.glsl", "b.glsl"}));

    const fs::path root = fs::temp_directory_path() / "fgg_assetdb_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    const fs::path proj = root / "project", cache = root / "project" / ".cache";
    put(proj / "shaders/common.glsl", "#pragma once\nfloat common() { return 1.0; }\n");
    put(proj / "shaders/a.frag", "#version 330 core\n#include \"common.glsl\"\nvoid main() {}\n");
    put(proj / "shaders/b.frag", "#version 330 core\nvoid main() {}\n");
    put(proj / "models/box.gltf", R"({"asset":{"version":"2.0"},"buffers":[{"uri":"box.bin","byteLength":4}]})");
    put(proj / "models/box.bin", "abcd");
    static const char kPng[] = "\x89\x50\x4e\x47\x0d\x0a\x1a\x0a\x00\x00\x00\x0d\x49\x48\x44\x52\x00\x00\x00\x02\x00\x00\x00\x02\x08\x06\x00\x00\x00\x72\xb6\x0d\x24\x00\x00\x00\x10\x49\x44\x41\x54\x78\x9c\x63\xf8\xcf\xc0\xf0\x1f\x0a\x21\x14\x00\x45\xcc\x07\xf9\x66\xcb\xff\x39\x00\x00\x00\x00\x49\x45\x4e\x44\xae\x42\x60\x82"; // real 2x2 RGBA PNG (B4c: the importer decodes it)
    put(proj / "textures/t.png", std::string(kPng, sizeof(kPng) - 1));

    AssetDatabase db;
    std::string err;
    CHECK(db.open(proj.string(), cache.string(), &err));
    ScanResult s1 = db.scan();
    CHECK(s1.added.size() == 6 && s1.modified.empty() && s1.removed.empty());
    CHECK(fs::exists(proj / "shaders/a.frag.fggmeta")); // sidecar written, cache dir skipped
    AssetRecord ra;
    CHECK(db.findByPath("shaders/a.frag", ra) && ra.id.valid() && ra.type == AssetType::Shader);
    const AssetId idA = ra.id;

    ImportResult i1 = db.importChanged();
    CHECK(i1.imported.size() == 6 && i1.failed.empty());
    { // B4c: the PNG importer decodes to the "FGGT" layout (2x2: red, green / red, green)
        AssetRecord rp;
        std::vector<unsigned char> tex;
        int tw = 0, th = 0;
        CHECK(db.findByPath("textures/t.png", rp) && rp.derivedKey != 0 && db.load(rp.id, tex));
        CHECK(textureHeaderFromDerived(tex, tw, th) && tw == 2 && th == 2);
        CHECK(tex.size() == 16u + 16u && tex[16] == 255 && tex[17] == 0 && tex[21] == 255 && tex[20] == 0);
    }
    CHECK(fs::exists(db.indexPath()));
    std::vector<unsigned char> bytes;
    CHECK(db.load(idA, bytes));
    CHECK(str(bytes).find("float common()") != std::string::npos && str(bytes).find("#include") == std::string::npos);
    CHECK(db.dependents("shaders/common.glsl") == std::vector<std::string>{"shaders/a.frag"});
    CHECK(db.dependents("models/box.bin") == std::vector<std::string>{"models/box.gltf"});

    // nothing changed -> nothing imported
    db.scan();
    ImportResult i2 = db.importChanged();
    CHECK(i2.imported.empty() && i2.upToDate.size() == 6);

    // an include changes -> the including shader (and the include itself) re-import, b does not
    put(proj / "shaders/common.glsl", "#pragma once\nfloat common() { return 2.0; }\n");
    ScanResult s3 = db.scan();
    CHECK(s3.modified == std::vector<std::string>{"shaders/common.glsl"});
    ImportResult i3 = db.importChanged();
    CHECK(has(i3.imported, "shaders/a.frag") && has(i3.imported, "shaders/common.glsl") && !has(i3.imported, "shaders/b.frag"));
    CHECK(db.load(idA, bytes) && str(bytes).find("return 2.0") != std::string::npos);

    // a glTF buffer changes -> the glTF re-imports
    put(proj / "models/box.bin", "wxyz");
    db.scan();
    CHECK(has(db.importChanged().imported, "models/box.gltf"));

    // import settings -> written to the sidecar, re-import of that asset only
    ImportSettings st{{"optimize", "1"}};
    CHECK(db.setImportSettings("shaders/b.frag", st));
    db.scan();
    ImportResult i5 = db.importChanged();
    CHECK(i5.imported == std::vector<std::string>{"shaders/b.frag"});
    {
        std::ifstream in(proj / "shaders/b.frag.fggmeta");
        const std::string meta((std::istreambuf_iterator<char>(in)), {});
        CHECK(meta.find("\"optimize\"") != std::string::npos);
    }

    // async loading
    CHECK(str(db.loadAsync(idA).get()).find("return 2.0") != std::string::npos);

    // --- new session: index reload, no re-hash, everything up to date, same ids ---
    {
        AssetDatabase db2;
        CHECK(db2.open(proj.string(), cache.string()));
        ScanResult s = db2.scan();
        CHECK(s.unchanged.size() == 6 && db2.stats().hashed == 0);
        CHECK(db2.importChanged().imported.empty());
        AssetRecord r2;
        CHECK(db2.findByPath("shaders/a.frag", r2) && r2.id == idA);
        CHECK(db2.findByPath("shaders/b.frag", r2) && r2.settings.at("optimize") == "1");
    }

    // rename file + sidecar: same id under the new path
    fs::rename(proj / "shaders/b.frag", proj / "shaders/b2.frag");
    fs::rename(proj / "shaders/b.frag.fggmeta", proj / "shaders/b2.frag.fggmeta");
    AssetRecord rb;
    CHECK(db.findByPath("shaders/b.frag", rb));
    const AssetId idB = rb.id;
    ScanResult s6 = db.scan();
    CHECK(has(s6.removed, "shaders/b.frag") && has(s6.added, "shaders/b2.frag"));
    CHECK(db.findByPath("shaders/b2.frag", rb) && rb.id == idB);
    // copy file + sidecar: the copy gets a fresh id
    fs::copy_file(proj / "shaders/b2.frag", proj / "shaders/b3.frag");
    fs::copy_file(proj / "shaders/b2.frag.fggmeta", proj / "shaders/b3.frag.fggmeta");
    db.scan();
    AssetRecord rc, rd;
    CHECK(db.findByPath("shaders/b3.frag", rc) && db.findByPath("shaders/b2.frag", rd) && rc.id != rd.id);
    CHECK(db.find(idB, rd) && rd.path == "shaders/b2.frag");

    // custom importer + import error
    db.registerImporter(".TXT", Importer{"upper", 1, [](ImportContext& ctx) {
                                             ctx.derived = ctx.source;
                                             for (unsigned char& c : ctx.derived) c = static_cast<unsigned char>(std::toupper(c));
                                             return true;
                                         }});
    put(proj / "notes/readme.txt", "hello");
    put(proj / "shaders/broken.frag", "#include \"missing.glsl\"\n");
    db.scan();
    ImportResult i7 = db.importChanged();
    CHECK(has(i7.imported, "notes/readme.txt") && i7.failed == std::vector<std::string>{"shaders/broken.frag"});
    AssetRecord rt, rbk;
    CHECK(db.findByPath("notes/readme.txt", rt) && db.load(rt.id, bytes) && str(bytes) == "HELLO");
    CHECK(db.findByPath("shaders/broken.frag", rbk) && rbk.error.find("missing.glsl") != std::string::npos);
    // deleting a file removes it
    fs::remove(proj / "notes/readme.txt");
    CHECK(has(db.scan().removed, "notes/readme.txt"));
    fs::remove_all(root, ec);
}
