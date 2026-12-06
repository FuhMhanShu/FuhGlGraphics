// Unit tests for the FuhGLCore solid shape specs (scene/solid_shapes.hpp): cylinder / cone /
// torus / csg specs -> MeshData, validation errors, deterministic output, the shape-spec
// resolver hook (serialize.hpp) and `scene_add_shape` with csg over MCP. Pure CPU, no GL.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/command/command.hpp>
#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/mcp/tool_catalog.hpp>
#include <fuhglgraphics/scene/scene.hpp>
#include <fuhglgraphics/scene/solid_shapes.hpp>

#include <algorithm>
#include <cmath>
#include <string>

using namespace fuhglgraphics;

namespace {

io::Json parse(const char* text) {
    io::Json j;
    std::string err;
    const bool ok = io::parseJson(text, j, &err);
    CHECK(ok);
    return j;
}

struct Bounds {
    float mn[3] = {1e30f, 1e30f, 1e30f};
    float mx[3] = {-1e30f, -1e30f, -1e30f};
};

Bounds boundsOf(const fuhgl::render::MeshData& md) {
    Bounds b;
    for (std::size_t i = 0; i < md.vertexCount(); ++i) {
        const float* v = &md.vertices[i * fuhgl::render::MeshData::kFloatsPerVertex];
        for (int k = 0; k < 3; ++k) {
            b.mn[k] = std::min(b.mn[k], v[k]);
            b.mx[k] = std::max(b.mx[k], v[k]);
        }
    }
    return b;
}

void testPrimitives() {
    fuhgl::render::MeshData md;
    std::string err;
    CHECK(scene::isSolidShape("csg") && scene::isSolidShape("torus") && !scene::isSolidShape("box"));

    CHECK(scene::solidMeshDataFromSpec(parse(R"({"shape":"cylinder","radius":0.5,"height":2})"), md, &err));
    Bounds b = boundsOf(md);
    CHECK(md.indices.size() >= 3 * 100);
    CHECK_NEAR(b.mx[1] - b.mn[1], 2.0, 0.15); // height along Y
    CHECK_NEAR(b.mx[0] - b.mn[0], 1.0, 0.15); // diameter

    CHECK(scene::solidMeshDataFromSpec(parse(R"({"shape":"cone","radius":1,"height":1.5})"), md, &err));
    b = boundsOf(md);
    CHECK_NEAR(b.mx[1] - b.mn[1], 1.5, 0.15);

    CHECK(scene::solidMeshDataFromSpec(parse(R"({"shape":"torus","majorRadius":1,"minorRadius":0.3})"), md, &err));
    b = boundsOf(md);
    CHECK_NEAR(b.mx[0] - b.mn[0], 2.6, 0.2); // 2 * (R + r)
    CHECK_NEAR(b.mx[1] - b.mn[1], 0.6, 0.15); // 2 * r
}

void testCsgOps() {
    fuhgl::render::MeshData cube, cut, both, inter;
    std::string err;
    // cube [-1,1]^3 with a sphere of radius 1.3 subtracted: the corners survive, the faces are dented
    CHECK(scene::solidMeshDataFromSpec(parse(R"({"shape":"csg","resolution":32,"parts":[
        {"primitive":"cube","halfExtents":[1,1,1]}]})"), cube, &err));
    CHECK(scene::solidMeshDataFromSpec(parse(R"({"shape":"csg","resolution":32,"parts":[
        {"primitive":"cube","halfExtents":[1,1,1]},
        {"primitive":"sphere","radius":1.3,"op":"subtract"}]})"), cut, &err));
    // everything within 1.3 of the origin is gone: only the 8 cube corners remain, so no vertex
    // may be closer to the origin than (about) the sphere radius
    float minDist = 1e30f;
    for (std::size_t i = 0; i < cut.vertexCount(); ++i) {
        const float* v = &cut.vertices[i * fuhgl::render::MeshData::kFloatsPerVertex];
        minDist = std::min(minDist, std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
    }
    CHECK(minDist > 1.15f);
    CHECK(cube.vertexCount() > 0);
    CHECK_NEAR(boundsOf(cut).mx[0], 1.0, 0.12); // corners (outside the sphere) keep the cube extent

    // union with an offset sphere grows the bounds towards the sphere
    CHECK(scene::solidMeshDataFromSpec(parse(R"({"shape":"csg","resolution":32,"parts":[
        {"primitive":"cube","halfExtents":[1,1,1]},
        {"primitive":"sphere","radius":1,"offset":[2,0,0],"op":"union"}]})"), both, &err));
    CHECK(boundsOf(both).mx[0] > 2.8f);

    // intersection of cube and sphere: bounded by the smaller body in every axis
    CHECK(scene::solidMeshDataFromSpec(parse(R"({"shape":"csg","resolution":32,"parts":[
        {"primitive":"cube","halfExtents":[1,1,1]},
        {"primitive":"sphere","radius":0.8,"op":"intersect"}]})"), inter, &err));
    CHECK(boundsOf(inter).mx[0] < 0.95f);

    // deterministic
    fuhgl::render::MeshData again;
    CHECK(scene::solidMeshDataFromSpec(parse(R"({"shape":"csg","resolution":32,"parts":[
        {"primitive":"cube","halfExtents":[1,1,1]},
        {"primitive":"sphere","radius":0.8,"op":"intersect"}]})"), again, &err));
    CHECK(again.vertices == inter.vertices && again.indices == inter.indices);
}

void testErrors() {
    fuhgl::render::MeshData md;
    std::string err;
    CHECK(!scene::solidMeshDataFromSpec(parse(R"({"shape":"csg"})"), md, &err));
    CHECK(err.find("parts") != std::string::npos);

    err.clear();
    CHECK(!scene::solidMeshDataFromSpec(parse(R"({"shape":"csg","parts":[{"primitive":"pyramid"}]})"), md, &err));
    CHECK(err.find("pyramid") != std::string::npos);

    err.clear();
    CHECK(!scene::solidMeshDataFromSpec(parse(R"({"shape":"csg","parts":[
        {"primitive":"cube"},{"primitive":"sphere","op":"xor"}]})"), md, &err));
    CHECK(err.find("xor") != std::string::npos);

    // a disjoint intersection has no surface -> error, `out` untouched
    err.clear();
    md.vertices.assign(11, 7.f);
    CHECK(!scene::solidMeshDataFromSpec(parse(R"({"shape":"csg","parts":[
        {"primitive":"cube","halfExtents":[0.5,0.5,0.5]},
        {"primitive":"cube","halfExtents":[0.5,0.5,0.5],"offset":[5,0,0],"op":"intersect"}]})"), md, &err));
    CHECK(!err.empty());
    CHECK(md.vertices.size() == 11 && md.vertices[0] == 7.f);

    // too many parts
    std::string many = R"({"shape":"csg","parts":[)";
    for (int i = 0; i < scene::kMaxCsgParts + 1; ++i) many += std::string(i ? "," : "") + R"({"primitive":"sphere"})";
    many += "]}";
    err.clear();
    CHECK(!scene::solidMeshDataFromSpec(parse(many.c_str()), md, &err));
    CHECK(err.find("too many") != std::string::npos);

    err.clear();
    CHECK(!scene::solidMeshDataFromSpec(parse(R"({"shape":"box"})"), md, &err));
    CHECK(!scene::solidMeshDataFromSpec(parse(R"({"shape":"csg","uv":"fisheye","parts":[{"primitive":"cube"}]})"), md, &err));
}

void testSceneAddShapeCsg() {
    namespace mcp = fuhglgraphics::mcp;
    scene::Scene sc;
    mcp::ToolHost host;
    host.scene = &sc;
    command::CommandStack stack;
    host.commands = &stack;
    std::string err;

    // no GL host: the tool validates + reports mesh stats instead of attaching
    io::Json args = parse(R"({"shape":"csg","name":"dent","resolution":24,"parts":[
        {"primitive":"cube","halfExtents":[1,1,1]},
        {"primitive":"cylinder","radius":0.4,"height":3,"op":"subtract"}]})");
    io::Json r = mcp::callTool("scene_add_shape", args, host, &err);
    CHECK(r.isObject() && r.at("node").asString() == "dent");
    CHECK(r.at("attached").asBool(true) == false);
    CHECK(r.at("mesh").at("triangles").asNumber() > 100);
    CHECK(sc.root().childCount() == 1);
    CHECK(stack.canUndo());
    CHECK(stack.undo());
    CHECK(sc.root().childCount() == 0);

    // an invalid CSG must not leave an empty node behind
    err.clear();
    io::Json bad = mcp::callTool("scene_add_shape", parse(R"({"shape":"csg","name":"x","parts":[{"primitive":"nope"}]})"), host, &err);
    CHECK(!bad.isObject());
    CHECK(err.find("nope") != std::string::npos);
    CHECK(sc.root().childCount() == 0);

    // plain solid shape names are accepted too
    err.clear();
    r = mcp::callTool("scene_add_shape", parse(R"({"shape":"torus","name":"ring","majorRadius":1,"minorRadius":0.25})"), host, &err);
    CHECK(r.isObject() && r.at("mesh").at("triangles").asNumber() > 100);
}

} // namespace

void runSolidShapesTests() {
    testPrimitives();
    testCsgOps();
    testErrors();
    testSceneAddShapeCsg();
}
