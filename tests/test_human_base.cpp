// Morph targets and sparse accessors of the glTF loader, and the fixed base human built on them.
// The asset is generated here (a strip with two joints): no third-party data in this repository.

#include "test_framework.hpp"
#include "gltf_fixture.hpp"

#include <fuhglgraphics/character/human_base.hpp>
#include <fuhglgraphics/character/human_look.hpp>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>

using namespace fuhglgraphics;

namespace {

template <class T> void put(std::vector<unsigned char>& to, std::initializer_list<T> values) {
    for (const T v : values) {
        unsigned char b[sizeof(T)];
        std::memcpy(b, &v, sizeof(T));
        to.insert(to.end(), b, b + sizeof(T));
    }
}

struct Options {
    std::string sparseIndexView = "6"; ///< 9 = indices out of range
    std::string coarseCount = "6";
    std::string jointView = "2";
    std::string jointDeltas = "[[0,0,0],[0,0.5,0]]";
};

/// Strip of 6 vertices from y = 0 to 2; joint "root" at 0, "top" at y = 1. Shape "Tall" lifts the upper two
/// vertices (sparse), shape "Smile" moves one vertex and its normal (dense).
std::string writeStrip(const char* name, const Options& o = {}) {
    std::vector<unsigned char> b;
    std::string views;
    const auto view = [&](auto fill) {
        while (b.size() % 4) b.push_back(0);
        const std::size_t at = b.size();
        fill();
        views += std::string(views.empty() ? "" : ",") + "{\"buffer\":0,\"byteOffset\":" + std::to_string(at) + ",\"byteLength\":" + std::to_string(b.size() - at) + "}";
    };
    view([&] { put<float>(b, {0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0, 0, 2, 0, 1, 2, 0}); });                                          // 0 positions
    view([&] { for (int i = 0; i < 6; ++i) put<float>(b, {0, 0, 1}); });                                                            // 1 normals
    view([&] { put<std::uint8_t>(b, {0,0,0,0, 0,0,0,0, 0,1,0,0, 0,1,0,0, 1,0,0,0, 1,0,0,0}); });                                    // 2 joints
    view([&] { put<std::uint8_t>(b, {255,0,0,0, 255,0,0,0, 128,127,0,0, 128,127,0,0, 255,0,0,0, 255,0,0,0}); });                    // 3 weights
    view([&] { put<std::uint16_t>(b, {0, 1, 2, 2, 1, 3, 2, 3, 4, 4, 3, 5, 0, 1, 4, 4, 1, 5, 2, 3, 5}); });                          // 4 fine, coarse, shirt
    view([&] { put<std::uint16_t>(b, {0, 1, 4, 4, 1, 5}); });                                                                       // 5 coarse
    view([&] { put<std::uint16_t>(b, {4, 5}); });                                                                                   // 6 sparse indices
    view([&] { put<float>(b, {0, 1, 0, 0, 1, 0}); });                                                                               // 7 sparse values
    view([&] { put<float>(b, {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1, 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,-1,0,1}); });                        // 8 inverse bind
    view([&] { put<std::uint16_t>(b, {4, 6}); });                                                                                   // 9 bad sparse indices
    view([&] { put<float>(b, {0.25f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}); });                                       // 10 dense delta
    view([&] { put<float>(b, {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}); });                                           // 11 dense normals
    view([&] { put<std::uint16_t>(b, {0,0,0,0, 0,0,0,0, 0,1,0,0, 0,1,0,0, 300,0,0,0, 1,0,0,0}); });                                 // 12 joint 300
    view([&] { put<float>(b, {0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0, 0, 2, 0, 1, 3, 0}); });                                           // 13 other positions
    const std::string jointType = o.jointView == "12" ? "5123" : "5121";
    const std::string levels =
        "[{\"name\":\"high\",\"parts\":[{\"piece\":\"skin\",\"material\":0,\"first\":0,\"count\":6},{\"piece\":\"skin\",\"material\":0,\"first\":6,\"count\":6,\"hiddenBy\":[\"top.shirt\"]},"
        "{\"piece\":\"top.shirt\",\"material\":1,\"first\":18,\"count\":3}]},"
        "{\"name\":\"low\",\"parts\":[{\"piece\":\"skin\",\"material\":0,\"first\":12,\"count\":" + o.coarseCount + "}]}]";
    const std::string json =
        "{\"asset\":{\"version\":\"2.0\",\"extras\":{\"bodyShapes\":1,\"jointShapes\":{\"Tall\":" + o.jointDeltas + "}}},"
        "\"buffers\":[{\"byteLength\":" + std::to_string(b.size()) + ",\"uri\":\"data:application/octet-stream;base64," + fuhglgraphicstest::base64Encode(b) + "\"}],"
        "\"bufferViews\":[" + views + "],\"accessors\":["
        "{\"bufferView\":0,\"componentType\":5126,\"count\":6,\"type\":\"VEC3\"},"
        "{\"bufferView\":1,\"componentType\":5126,\"count\":6,\"type\":\"VEC3\"},"
        "{\"bufferView\":" + o.jointView + ",\"componentType\":" + jointType + ",\"count\":6,\"type\":\"VEC4\"},"
        "{\"bufferView\":3,\"componentType\":5121,\"normalized\":true,\"count\":6,\"type\":\"VEC4\"},"
        "{\"bufferView\":4,\"componentType\":5123,\"count\":21,\"type\":\"SCALAR\"},"
        "{\"bufferView\":5,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"},"
        "{\"componentType\":5126,\"count\":6,\"type\":\"VEC3\",\"sparse\":{\"count\":2,\"indices\":{\"bufferView\":" + o.sparseIndexView + ",\"componentType\":5123},\"values\":{\"bufferView\":7}}},"
        "{\"bufferView\":8,\"componentType\":5126,\"count\":2,\"type\":\"MAT4\"},"
        "{\"bufferView\":10,\"componentType\":5126,\"count\":6,\"type\":\"VEC3\"},"
        "{\"bufferView\":11,\"componentType\":5126,\"count\":6,\"type\":\"VEC3\"},"
        "{\"bufferView\":13,\"componentType\":5126,\"count\":6,\"type\":\"VEC3\"}],"
        "\"materials\":[{\"name\":\"skin\"},{\"name\":\"cloth\"}],"
        "\"meshes\":[{\"name\":\"human\",\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"JOINTS_0\":2,\"WEIGHTS_0\":3},\"indices\":4,"
        "\"targets\":[{\"POSITION\":6},{\"POSITION\":8,\"NORMAL\":9}],\"material\":0}],\"weights\":[0,0.5],"
        "\"extras\":{\"targetNames\":[\"Tall\",\"Smile\"],\"levels\":" + levels + "}}],"
        "\"nodes\":[{\"name\":\"root\",\"children\":[1]},{\"name\":\"top\",\"translation\":[0,1,0]},{\"name\":\"human\",\"mesh\":0,\"skin\":0}],"
        "\"skins\":[{\"joints\":[0,1],\"inverseBindMatrices\":7}],\"scenes\":[{\"nodes\":[0,2]}],\"scene\":0}";
    const std::filesystem::path path = std::filesystem::temp_directory_path() / name;
    std::ofstream(path, std::ios::binary) << json;
    return path.string();
}

bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

void testMorphLoading() {
    io::GltfAsset asset;
    std::string err;
    CHECK(io::loadGltf(writeStrip("fuhgl_strip.gltf"), asset, &err));
    CHECK(asset.meshes.size() == 1 && asset.meshes[0].primitiveTargets.size() == 1);
    const io::GltfMesh& m = asset.meshes[0];
    CHECK(m.targetNames == (std::vector<std::string>{"Tall", "Smile"}));
    CHECK(m.targetWeights == (std::vector<float>{0.f, 0.5f}));
    const std::vector<float>& tall = m.primitiveTargets[0][0].positions;
    CHECK(tall.size() == 18 && tall[4 * 3 + 1] == 1.f && tall[5 * 3 + 1] == 1.f && tall[3 * 3 + 1] == 0.f); // sparse
    CHECK(m.primitiveTargets[0][0].normals.empty());

    fuhgl::render::MeshData mesh = m.primitives[0];
    CHECK(io::applyMorphTargets(mesh, m.primitiveTargets[0], {0.5f, 1.f}));
    CHECK(near(mesh.vertices[4 * 11 + 1], 2.5f) && near(mesh.vertices[0], 0.25f));
    CHECK(near(mesh.vertices[3], std::sqrt(0.5f)) && near(mesh.vertices[5], std::sqrt(0.5f))); // normal stays unit length
    io::GltfMorphTarget wrong;
    wrong.positions.resize(3);
    const std::vector<float> before = mesh.vertices;
    CHECK(!io::applyMorphTargets(mesh, {wrong}, {1.f}) && mesh.vertices == before);

    Options bad;
    bad.sparseIndexView = "9";
    io::GltfAsset broken;
    io::loadGltf(writeStrip("fuhgl_strip_bad.gltf", bad), broken, &err);
    CHECK(broken.meshes.empty() || broken.meshes[0].primitives.empty()); // index 6 of 6 vertices
    bad = {};
    bad.jointView = "12"; // joint 300 must not wrap to 44
    io::GltfAsset many;
    io::loadGltf(writeStrip("fuhgl_strip_joints.gltf", bad), many, &err);
    CHECK(many.meshes.empty() || many.meshes[0].primitives.empty());
}

void testHumanBase() {
    character::HumanBase human;
    std::string err;
    CHECK(character::loadHumanBase(writeStrip("fuhgl_strip.gltf"), human, &err));
    CHECK(human.levels.size() == 2 && human.levels[0].name == "high" && human.levels[0].triangles == 5 && human.levels[1].triangles == 2);
    CHECK(human.mesh.vertexCount() == 6 && human.mesh.indices.size() == 21 && human.levels[1].parts[0].first == 12);
    CHECK(human.joint("top") == 1 && human.parents[1] == 0 && near(human.joints[1].y, 1.f) && human.joint("tail") == -1);

    character::HumanShape a, b;
    CHECK(character::shapeHuman(human, {{"Tall", 1.f}}, a) && character::shapeHuman(human, {{"Tall", 1.f}}, b));
    CHECK(a.mesh.vertices == b.mesh.vertices && near(a.joints[1].y, 1.5f) && near(a.mesh.vertices[4 * 11 + 1], 3.f));
    CHECK(!character::shapeHuman(human, {{"Talll", 1.f}}, a, &err) && err.find("Talll") != std::string::npos);
    CHECK(!character::shapeHuman(human, {{"Tall", std::numeric_limits<float>::quiet_NaN()}}, a));
    CHECK(near(a.joints[1].y, 1.5f)); // a refused shape changes nothing

    // dressed: the shirt hides the upper patch of skin, other vertices are dropped, expressions follow the new order
    character::HumanFigure nude, dressed;
    CHECK(character::buildHumanFigure(human, {}, {}, 0, nude, &err) && nude.levels[0].triangles == 4 && nude.levels[0].parts.size() == 1 && nude.levels.size() == 2);
    CHECK(character::buildHumanFigure(human, {{"Tall", 1.f}}, {"top.shirt"}, 0, dressed, &err) && dressed.levels[0].triangles == 3 && dressed.levels[0].parts.size() == 2);
    CHECK(dressed.mesh.indices.size() == 15 && dressed.skin.joints.size() == dressed.mesh.vertexCount() * 4 && near(dressed.joints[1].y, 1.5f));
    CHECK(character::buildHumanFigure(human, {}, {}, 1, nude, &err) && nude.mesh.vertexCount() == 4 && nude.levels.size() == 1);
    CHECK(nude.expressionNames == std::vector<std::string>{"Smile"} && nude.expressions[0].positions.size() == 12 && near(nude.expressions[0].positions[0], 0.25f));
    CHECK(!character::buildHumanFigure(human, {}, {"hat"}, 0, nude, &err) && err.find("hat") != std::string::npos && nude.levels.size() == 1);
    CHECK(!character::buildHumanFigure(human, {}, {}, 2, nude, &err) && !character::buildHumanFigure(human, {}, {}, -1, nude, &err));

    // rest pose = identity; a turned joint moves only what hangs on it, around the joint of the shaped figure
    std::vector<fuhgl::math::Mat4> palette;
    character::humanPalette(human, a.joints, {}, palette);
    const auto moved = [&](int joint, fuhgl::math::Vec3 p) { const auto q = palette[static_cast<std::size_t>(joint)] * fuhgl::math::Vec4{p.x, p.y, p.z, 1.f}; return fuhgl::math::Vec3{q.x, q.y, q.z}; };
    CHECK(near(moved(1, {0, 3, 0}).y, 3.f));
    character::humanPalette(human, a.joints, {{}, fuhgl::math::fromAxisAngle(fuhgl::math::kPi / 2.f, {0, 0, 1})}, palette);
    CHECK(near(moved(1, {0, 3, 0}).x, -1.5f) && near(moved(1, {0, 3, 0}).y, 1.5f) && near(moved(0, {0, 3, 0}).y, 3.f));

    Options bad;
    bad.coarseCount = "12"; // reaches past the last index
    character::HumanBase other;
    CHECK(!character::loadHumanBase(writeStrip("fuhgl_strip_own.gltf", bad), other, &err) && other.levels.empty());
    bad = {};
    bad.jointDeltas = "[[0,0,0]]";
    CHECK(!character::loadHumanBase(writeStrip("fuhgl_strip_delta.gltf", bad), other, &err));
}

void testLook() {
    character::HumanBase human;
    std::vector<std::uint8_t> a, b;
    std::string err;
    CHECK(!character::paintHumanSkin(human, {}, 64, a, &err) && !err.empty()); // no masks
    const auto picture = [](const char* name, std::uint8_t value) { io::GltfImage i; i.name = name; i.width = i.height = 4; i.decoded = true; i.rgba.assign(64, value); return i; };
    human.images = {picture("skin_masks", 0), picture("skin_surface", 255), picture("eyes", 200)};
    character::HumanLook look;
    CHECK(character::paintHumanSkin(human, look, 64, a, &err) && character::paintHumanSkin(human, look, 64, b, &err));
    CHECK(a.size() == 64u * 64u * 4u && a == b);
    CHECK(!character::paintHumanSkin(human, look, 63, b) && !character::paintHumanSkin(human, look, 8192, b));
    const auto light = character::humanSkinColor(0.f, 0.f), dark = character::humanSkinColor(1.f, 0.f);
    CHECK(light.x > dark.x && light.y > dark.y && light.z > dark.z && dark.z > 0.f);
    int w = 0, h = 0;
    CHECK(character::paintHumanEyes(human, {0.1f, 0.2f, 0.3f}, a, w, h, &err) && w == 4 && h == 4 && a.size() == 64u);
}

void testLevelChoice() {
    character::HumanBase human;
    human.levels.resize(5);
    using Q = character::HumanQuality;
    CHECK(character::selectHumanLevel(human, Q::High, 1.f) == 0 && character::selectHumanLevel(human, Q::Medium, 1.f) == 1 && character::selectHumanLevel(human, Q::Low, 1.f) == 2);
    CHECK(character::selectHumanLevel(human, Q::High, 5.f) == 1 && character::selectHumanLevel(human, Q::High, 20.f) == 2);
    for (const Q q : {Q::Low, Q::Medium, Q::High}) CHECK(character::selectHumanLevel(human, q, 40.f) == 3 && character::selectHumanLevel(human, q, 1e6f) == 4);
    human.levels.resize(2);
    CHECK(character::selectHumanLevel(human, Q::Low, 1e6f) == 1);
}

} // namespace

void runHumanBaseTests() {
    testMorphLoading();
    testHumanBase();
    testLook();
    testLevelChoice();
}
