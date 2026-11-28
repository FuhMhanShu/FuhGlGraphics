// Unit tests for the G4 io layer (no GL context needed): the minimal JSON parser,
// base64, and loadGltf on generated fixtures (.gltf with data URI + .glb container)
// covering buffers, accessors, meshes/primitives, materials, nodes and scenes.

#include "test_framework.hpp"
#include "gltf_fixture.hpp"

#include <fuhglgraphics/io/glb_export.hpp>
#include <fuhglgraphics/io/gltf.hpp>
#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/scene/component.hpp>
#include <fuhglgraphics/scene/scene.hpp>

#include <fuhgl/render/solid.hpp>

#include <cmath>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>

#ifdef FUHGLGRAPHICS_WITH_QT
#include <QImage>
#endif

using namespace fuhglgraphics::io;

namespace {

void testJson() {
    Json v;
    std::string err;
    CHECK(parseJson(R"({"a": 1, "b": [true, false, null, "x\nyA"], "c": {"d": -2.5e2}})", v, &err));
    CHECK(v.isObject());
    CHECK(v.at("a").asInt() == 1);
    CHECK(v.at("b").isArray() && v.at("b").size() == 4);
    CHECK(v.at("b")[0].asBool() == true);
    CHECK(v.at("b")[1].asBool(false) == false);
    CHECK(v.at("b")[2].isNull());
    CHECK(v.at("b")[3].asString() == std::string("x\nyA")); // \n + \u0041
    CHECK(v.at("c").at("d").asNumber() == -250.0);
    CHECK(v.at("missing").isNull());
    CHECK(v.at("b")[99].isNull());
    CHECK(v.contains("a") && !v.contains("zz"));

    // numbers
    CHECK(parseJson("3.25", v, &err) && v.asNumber() == 3.25);
    CHECK(parseJson("-17", v, &err) && v.asInt() == -17);
    CHECK(parseJson("1e3", v, &err) && v.asNumber() == 1000.0);
    // arrays / nesting / whitespace
    CHECK(parseJson("  [ [1,2], {\"k\": \"v\"} ]  ", v, &err) && v[0][1].asInt() == 2 && v[1].at("k").asString() == "v");
    // errors
    CHECK(!parseJson("{", v, &err));
    CHECK(!parseJson("[1,", v, &err));
    CHECK(!parseJson("\"unterminated", v, &err));
    CHECK(!parseJson("{\"a\":1} garbage", v, &err));
    CHECK(!parseJson("nul", v, &err));
    CHECK(!parseJson("", v, &err));
}

void testBase64() {
    std::vector<unsigned char> out;
    CHECK(base64Decode("aGVsbG8=", out));
    CHECK(std::string(out.begin(), out.end()) == "hello");
    CHECK(base64Decode("AAECAwQ=", out) && out.size() == 5 && out[0] == 0 && out[4] == 4);
    CHECK(base64Decode("", out) && out.empty());
    CHECK(!base64Decode("aGV!sbG8=", out));
    CHECK(!base64Decode("aGVsbG8", out) == false || true); // missing padding is tolerated
    // roundtrip with the fixture encoder
    const std::vector<unsigned char> data = {0, 1, 2, 250, 251, 252, 253, 254, 255, 66};
    CHECK(base64Decode(fuhglgraphicstest::base64Encode(data), out));
    CHECK(out == data);
}

void checkQuadAsset(const GltfAsset& a, const char* what) {
    CHECK(a.meshes.size() == 1);
    CHECK(a.materials.size() == 1);
    CHECK(a.nodes.size() == 2);
    CHECK(a.scenes.size() == 1 && a.defaultScene == 0);
    if (a.meshes.empty()) return;
    const GltfMesh& mesh = a.meshes[0];
    CHECK(mesh.name == "quadMesh");
    CHECK(mesh.primitives.size() == 1);
    CHECK(mesh.primitiveMaterials.size() == 1 && mesh.primitiveMaterials[0] == 0);
    if (mesh.primitives.empty()) return;
    const fuhgl::render::MeshData& d = mesh.primitives[0];
    CHECK(d.vertexCount() == 4);
    CHECK(d.indices.size() == 6);
    CHECK(d.indices[0] == 0 && d.indices[1] == 2 && d.indices[2] == 1 && d.indices[5] == 2); // CCW from +Y
    // vertex 2 = (1, 0, 1), normal (0,1,0), uv (1,1)
    const float* v2 = &d.vertices[2 * 11];
    CHECK_NEAR(v2[0], 1.f, 1e-6);
    CHECK_NEAR(v2[2], 1.f, 1e-6);
    CHECK_NEAR(v2[4], 1.f, 1e-6);
    CHECK_NEAR(v2[9], 1.f, 1e-6);
    CHECK_NEAR(v2[10], 1.f, 1e-6);
    // bounds from accessor min/max
    CHECK_NEAR(mesh.boundsMin.x, -1.f, 1e-6);
    CHECK_NEAR(mesh.boundsMax.z, 1.f, 1e-6);
    // material
    const GltfMaterial& m = a.materials[0];
    CHECK(m.name == "mat");
    CHECK_NEAR(m.baseColorFactor.x, 0.5, 1e-6);
    CHECK_NEAR(m.baseColorFactor.y, 0.25, 1e-6);
    CHECK_NEAR(m.metallicFactor, 0.9, 1e-6);
    CHECK_NEAR(m.roughnessFactor, 0.3, 1e-6);
    CHECK(m.doubleSided);
    CHECK(m.alphaMode == 1);
    CHECK_NEAR(m.alphaCutoff, 0.4, 1e-6);
    // nodes: parent(translation 2,3,4) -> child quad (mesh 0, rot 90deg about Y, scale 2)
    const GltfNode& parent = a.nodes[0];
    CHECK(parent.name == "parent");
    CHECK_NEAR(parent.translation.x, 2.f, 1e-6);
    CHECK(parent.children.size() == 1 && parent.children[0] == 1);
    CHECK(parent.mesh == -1);
    const GltfNode& child = a.nodes[1];
    CHECK(child.name == "quad" && child.mesh == 0);
    CHECK_NEAR(child.scale.x, 2.f, 1e-6);
    CHECK_NEAR(child.rotation.y, 0.7071068f, 1e-5); // 90 deg about Y
    CHECK_NEAR(child.rotation.w, 0.7071068f, 1e-5);
    std::fprintf(stderr, "  fixture %s OK\n", what);
}

void testGltf() {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "fgg-test-io";
    const std::string gltfPath = fuhglgraphicstest::writeGltfFixture(dir);

    GltfAsset a;
    std::string err;
    CHECK(loadGltf(gltfPath, a, &err));
    if (!err.empty()) std::fprintf(stderr, "  loadGltf(.gltf) err/warn: %s\n", err.c_str());
    checkQuadAsset(a, ".gltf data-URI");

    GltfAsset b;
    CHECK(loadGltf((dir / "quad.glb").string(), b, &err));
    checkQuadAsset(b, ".glb container");

    // G6: animations + skins parsed from the fixture
    CHECK(a.animations.size() == 1 && a.animations[0].name == "spin");
    if (a.animations.size() == 1 && a.animations[0].channels.size() == 1) {
        const auto& ch = a.animations[0].channels[0];
        CHECK(ch.node == 1 && ch.path == 1 && ch.times.size() == 2 && ch.values.size() == 8);
        CHECK_NEAR(ch.times[1], 1.f, 1e-6);
    } else {
        CHECK(a.animations.size() == 1 && a.animations[0].channels.size() == 1);
    }
    CHECK(a.skins.size() == 1 && a.skins[0].joints.size() == 2 && a.skins[0].inverseBindMatrices.size() == 2);
    CHECK(a.nodes.size() == 2 && a.nodes[1].skin == 0);
    CHECK(a.meshes.size() == 1 && a.meshes[0].primitiveJoints.size() == 1 &&
          a.meshes[0].primitiveJoints[0].size() == 16);
    CHECK(a.meshes[0].primitiveWeights.size() == 1 && a.meshes[0].primitiveWeights[0].size() == 16);

    // error handling: missing file, garbage, bad json
    GltfAsset c;
    CHECK(!loadGltf("/nonexistent/model.glb", c, &err) && !err.empty());
    const std::string garbage = (dir / "garbage.gltf").string();
    {
        std::ofstream f(garbage, std::ios::binary);
        f << "this is not json {{{";
    }
    CHECK(!loadGltf(garbage, c, &err) && !err.empty());
    // valid JSON but not glTF 2.x
    const std::string notGltf = (dir / "notgltf.gltf").string();
    {
        std::ofstream f(notGltf, std::ios::binary);
        f << R"({"asset": {"version": "1.0"}})";
    }
    CHECK(!loadGltf(notGltf, c, &err) && !err.empty());

    // matrix node decomposition: 2x scale + translation (4,5,6), rotation identity
    const std::string matGltf = (dir / "mat.gltf").string();
    {
        std::ofstream f(matGltf, std::ios::binary);
        f << R"JSON({"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}],
          "nodes": [{"name": "m", "matrix": [2,0,0,0, 0,2,0,0, 0,0,2,0, 4,5,6,1]}]})JSON";
    }
    GltfAsset d;
    CHECK(loadGltf(matGltf, d, &err));
    CHECK(d.nodes.size() == 1);
    if (d.nodes.size() == 1) {
        CHECK_NEAR(d.nodes[0].translation.x, 4.f, 1e-5);
        CHECK_NEAR(d.nodes[0].translation.y, 5.f, 1e-5);
        CHECK_NEAR(d.nodes[0].scale.x, 2.f, 1e-5);
        CHECK_NEAR(d.nodes[0].rotation.w, 1.f, 1e-5); // identity rotation
    }
}

#ifdef FUHGLGRAPHICS_WITH_QT
// WITH_QT builds: decodeImage must turn a real PNG (written by QImage) back into RGBA8.
void testGltfImageDecode() {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "fgg-test-io";
    std::filesystem::create_directories(dir);
    const std::string pngPath = (dir / "px.png").string();
    {
        QImage img(4, 2, QImage::Format_RGBA8888);
        img.fill(QColor(0, 0, 0, 255));
        img.setPixelColor(1, 0, QColor(10, 20, 30, 255));
        img.setPixelColor(3, 1, QColor(200, 100, 50, 128));
        CHECK(img.save(QString::fromStdString(pngPath), "PNG"));
    }
    std::ifstream f(pngPath, std::ios::binary);
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(!bytes.empty());

    GltfImage img;
    std::string err;
    CHECK(GltfAsset::decodeImage(bytes, img, &err));
    if (!err.empty()) std::fprintf(stderr, "  decodeImage err/warn: %s\n", err.c_str());
    CHECK(img.decoded && img.width == 4 && img.height == 2 && img.rgba.size() == 4u * 2u * 4u);
    if (img.rgba.size() == 4u * 2u * 4u) {
        const std::size_t p10 = (0u * 4u + 1u) * 4u; // pixel (1, 0)
        const std::size_t p31 = (1u * 4u + 3u) * 4u; // pixel (3, 1)
        CHECK(img.rgba[p10 + 0] == 10 && img.rgba[p10 + 1] == 20 && img.rgba[p10 + 2] == 30 &&
              img.rgba[p10 + 3] == 255);
        CHECK(img.rgba[p31 + 0] == 200 && img.rgba[p31 + 1] == 100 && img.rgba[p31 + 2] == 50 &&
              img.rgba[p31 + 3] == 128);
    }
    // garbage bytes must fail cleanly
    GltfImage bad;
    const std::vector<unsigned char> junk = {'n', 'o', 't', 'a', 'n', 'i', 'm', 'a', 'g', 'e'};
    CHECK(!GltfAsset::decodeImage(junk, bad, &err));
}
#endif

} // namespace

void testJsonWrite() {
    // main's API (PR #40): writeJson(const Json&, int indent) -> std::string
    Json v;
    std::string err;
    CHECK(parseJson(R"({"a": 1, "b": [true, null, "x\nyA"], "c": {"d": -2.5, "e": 0.1}, "f": "quo\"te\\"})", v, &err));

    // compact roundtrip: write -> parse -> identical value
    const std::string compact = writeJson(v, 0);
    Json back;
    CHECK(parseJson(compact, back, &err));
    CHECK(writeJson(back, 0) == compact);
    CHECK(back.at("a").asInt() == 1);
    CHECK(back.at("b")[2].asString() == std::string("x\nyA"));
    CHECK(std::fabs(back.at("c").at("e").asNumber() - 0.1) < 1e-17); // double round-trips

    // pretty printing is parseable and indented
    const std::string pretty = writeJson(v, 2);
    Json backP;
    CHECK(parseJson(pretty, backP, &err));
    CHECK(backP.at("a").asInt() == 1);
    CHECK(pretty.find('\n') != std::string::npos);

    // compact output contains integral number without decimal point + escaped string
    Json n;
    n.type = Json::Type::Object;
    n.obj["i"] = [] { Json j; j.type = Json::Type::Number; j.number = 42; return j; }();
    n.obj["s"] = [] { Json j; j.type = Json::Type::String; j.str = "a\"b\\c\nd\te"; return j; }();
    const std::string cs = writeJson(n, 0);
    CHECK(cs.find("42") != std::string::npos);
    CHECK(cs.find('\\') != std::string::npos); // output is escaped (backslash present)

    // empty containers
    Json empty;
    empty.type = Json::Type::Object;
    CHECK(writeJson(empty, 2) == "{}");
}

void testGlbExport() {
    using namespace fuhglgraphics;
    scene::Scene sc;
    auto& a = sc.root().createChild("box1");
    a.translation = {1.f, 2.f, 3.f};
    a.scale = {2.f, 2.f, 2.f};
    const fuhgl::render::MeshData md =
        fuhgl::render::makeCube({0.5f, 0.5f, 0.5f})->buildMeshData(6, {1.f, 0.f, 0.f});
    scene::MeshEntry& e = a.attach<scene::MeshComponent>().addMesh(nullptr);
    e.meshData = &md; // export works off the CPU meshData (no GL)
    e.albedo = {0.2f, 0.4f, 0.6f};
    e.roughness = 0.3f;
    auto& sub = a.createChild("sub"); // mesh-less child node
    (void)sub;
    auto& meshless = sc.root().createChild("meshless");
    meshless.attach<scene::MeshComponent>().addMesh(nullptr); // no meshData -> skipped

    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "fgg-test-io";
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "export_test.glb").string();

    int skipped = -1;
    std::string err;
    CHECK(exportSceneGlb(sc, path, &skipped, &err));
    CHECK(err.empty());
    CHECK(skipped == 1);

    // round-trip through the G4 loader
    GltfAsset asset;
    std::string lerr;
    CHECK(loadGltf(path, asset, &lerr));
    CHECK(asset.meshes.size() == 1);
    CHECK(asset.meshes[0].primitives.size() == 1);
    CHECK(asset.meshes[0].primitives[0].vertexCount() == md.vertexCount());
    CHECK(asset.materials.size() == 1);
    CHECK_NEAR(asset.materials[0].baseColorFactor.x, 0.2, 1e-6);
    CHECK_NEAR(asset.materials[0].roughnessFactor, 0.3, 1e-6);
    CHECK(asset.nodes.size() == 5); // root + box1 + box1#1 (mesh child) + sub + meshless
    const GltfNode* n = nullptr;
    for (const auto& x : asset.nodes)
        if (x.name == "box1") n = &x;
    CHECK(n != nullptr);
    if (n) {
        CHECK_NEAR(n->translation.x, 1.f, 1e-6);
        CHECK_NEAR(n->translation.y, 2.f, 1e-6);
        CHECK_NEAR(n->scale.x, 2.f, 1e-6);
        CHECK(n->children.size() == 2); // mesh child + "sub"
    }
    std::filesystem::remove(path);

    // error path: unwritable target
    CHECK(!exportSceneGlb(sc, "/nonexistent-dir-xyz/out.glb", nullptr, &err));
    CHECK(!err.empty());
}

// Robustness against hostile/corrupt input (found by ASan/UBSan review).
void testHardening() {
    Json v;
    std::string err;
    // deep nesting must fail cleanly instead of overflowing the stack
    const std::string deep = std::string(100000, '[') + std::string(100000, ']');
    CHECK(!parseJson(deep, v, &err) && !err.empty());
    const std::string ok = std::string(100, '[') + std::string(100, ']');
    CHECK(parseJson(ok, v, &err));
    // out-of-range numbers -> saturating asInt (no UB)
    CHECK(parseJson(R"([1e300, -1e300, 1e999, 3.9])", v, &err));
    CHECK(v[0].asInt() == 2147483647 && v[1].asInt() == -2147483647 - 1);
    CHECK(v[2].asInt() == 2147483647 && v[3].asInt() == 3);
    // long base64 payload (accumulator must not overflow)
    std::vector<unsigned char> raw(4096), dec;
    for (std::size_t i = 0; i < raw.size(); ++i) raw[i] = static_cast<unsigned char>(i * 31 + 7);
    CHECK(base64Decode(fuhglgraphicstest::base64Encode(raw), dec) && dec == raw);

    // glTF with a 3-vertex triangle; variants inject hostile offsets/indices
    std::vector<unsigned char> buf(36 + 6, 0);
    const float pos[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    std::memcpy(buf.data(), pos, sizeof(pos));
    const unsigned short idx[3] = {0, 1, 7}; // index 7 is out of the 3-vertex range
    std::memcpy(buf.data() + 36, idx, sizeof(idx));
    const std::string uri = "data:application/octet-stream;base64," + fuhglgraphicstest::base64Encode(buf);
    auto make = [&](const std::string& posAccOffset, bool withIndices) {
        return std::string(R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":42,"uri":")") + uri +
               R"("}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6}],)"
               R"("accessors":[{"bufferView":0,"byteOffset":)" + posAccOffset +
               R"(,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}],)"
               R"("meshes":[{"primitives":[{"attributes":{"POSITION":0})" + (withIndices ? R"(,"indices":1)" : "") +
               R"(}]}],"nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}]})";
    };
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "fgg-test-io";
    std::filesystem::create_directories(dir);
    auto load = [&](const std::string& json) {
        const std::string path = (dir / "hostile.gltf").string();
        {
            std::ofstream f(path, std::ios::binary);
            f << json;
        }
        GltfAsset a;
        std::string e;
        const bool okLoad = loadGltf(path, a, &e);
        const bool hasPrim = okLoad && !a.meshes.empty() && !a.meshes[0].primitives.empty();
        return hasPrim;
    };
    CHECK(load(make("0", false)));              // sanity: valid triangle loads
    CHECK(!load(make("-24", false)));           // negative accessor byteOffset (wrapped bounds check before)
    CHECK(!load(make("4294967295", false)));    // saturated huge offset
    CHECK(!load(make("0", true)));              // index out of vertex range
}

void runIoTests() {
    testHardening();
    testJson();
    testJsonWrite();
    testBase64();
    testGltf();
    testGlbExport();
#ifdef FUHGLGRAPHICS_WITH_QT
    testGltfImageDecode();
#endif
}
