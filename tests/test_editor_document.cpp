// Unit tests for editor::EditorDocument (Qt-free editor core): revision/dirty tracking,
// undoable edits through the SceneEditor, .fasset save/open round trip. GL-free paths only
// (the demo scene needs a GL context and is covered by the editor smoke test).

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/editor/document.hpp>
#include <fuhglgraphics/editor/transform_math.hpp>
#include <fuhglgraphics/scene/node.hpp>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

using namespace fuhglgraphics;

void runEditorDocumentTests() {
    editor::EditorDocument doc;
    CHECK(doc.newDocument(false));
    CHECK(!doc.dirty() && doc.projectName() == "untitled" && doc.projectPath().empty() && doc.projectDir() == ".");
    const std::uint64_t r0 = doc.revision();

    // commands bump the revision and make the document dirty
    std::string err;
    scene::Node* a = doc.editor().createNode("", "a", &err);
    CHECK(a != nullptr && err.empty());
    CHECK(doc.revision() > r0 && doc.dirty());
    CHECK(doc.editor().setTransform("a", {1.f, 2.f, 3.f}, fuhgl::math::Quat{}, {1.f, 1.f, 1.f}));
    // a rejected command (unknown path) leaves revision untouched
    const std::uint64_t r1 = doc.revision();
    CHECK(!doc.editor().deleteNode("nope", &err) && !err.empty());
    CHECK(doc.revision() == r1);

    // markChanged covers edits outside the command stack
    doc.markChanged();
    CHECK(doc.revision() > r1);

    // save -> clean, path/name remembered
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "fuhgl_editor_doc_test";
    std::filesystem::create_directories(dir);
    const std::string file = (dir / "scene_one.fasset").string();
    CHECK(doc.save(file, &err));
    CHECK(!doc.dirty() && doc.projectPath() == file && doc.projectName() == "scene_one");
    CHECK(doc.projectDir() == dir.string());
    const std::uint64_t saved = doc.revision();

    // undo -> dirty again (the saved state is gone), redo does not restore cleanliness
    CHECK(doc.editor().undo());
    CHECK(doc.dirty() && doc.revision() > saved);

    // open the file in a fresh document: tree + transform survive
    editor::EditorDocument doc2;
    CHECK(doc2.open(file, &err));
    CHECK(!doc2.dirty() && doc2.projectName() == "scene_one");
    scene::Node* a2 = command::findNodeByPath(doc2.scene(), "a");
    CHECK(a2 != nullptr && a2->translation.x == 1.f && a2->translation.y == 2.f && a2->translation.z == 3.f);
    CHECK(!doc2.editor().canUndo()); // history starts empty after open

    // the revision stays monotonic across open()/newDocument() on the same document
    const std::uint64_t before = doc.revision();
    CHECK(doc.open(file, &err));
    CHECK(doc.revision() > before && !doc.dirty());
    const std::uint64_t mid = doc.revision();
    CHECK(doc.newDocument(false) && doc.revision() > mid && !doc.dirty() && doc.projectPath().empty());
    CHECK(command::findNodeByPath(doc.scene(), "a") == nullptr && !doc.editor().canUndo());

    // failures: missing file, garbage, wrong format; the document stays usable and clean
    CHECK(!doc.open((dir / "missing.fasset").string(), &err) && !err.empty());
    {
        std::ofstream(dir / "bad.fasset") << "{ not json";
        err.clear();
        CHECK(!doc.open((dir / "bad.fasset").string(), &err) && !err.empty());
        std::ofstream(dir / "other.fasset") << "{\"format\":\"x\"}";
        err.clear();
        CHECK(!doc.open((dir / "other.fasset").string(), &err) && err.find("scene") != std::string::npos);
    }
    CHECK(!doc.dirty());
    CHECK(!doc.save(nullptr) ); // no path yet -> false
    CHECK(!doc.save((dir / "no_such_dir" / "x.fasset").string(), &err) && !err.empty());

    std::filesystem::remove_all(dir);
}

void runEditorTransformMathTests() {
    using fuhgl::math::Quat;
    auto same = [](const Quat& a, const Quat& b) {
        const float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
        return std::fabs(std::fabs(d) - 1.f) < 1e-4f;
    };
    const float angles[][3] = {{0.f, 0.f, 0.f},     {0.5f, 0.3f, -0.7f}, {-1.2f, 0.9f, 2.f},
                               {3.f, -0.4f, 0.1f},  {0.f, 1.2f, 0.f},    {2.5f, -1.4f, -2.9f}};
    for (const auto& a : angles) {
        const Quat q = fuhgl::math::fromEuler(a[0], a[1], a[2]);
        const editor::Euler e = editor::toEuler(q);
        CHECK(same(q, fuhgl::math::fromEuler(e.yaw, e.pitch, e.roll)));
    }
    // single-axis angles are recovered exactly
    const editor::Euler y = editor::toEuler(fuhgl::math::fromEuler(0.8f, 0.f, 0.f));
    CHECK(std::fabs(y.yaw - 0.8f) < 1e-4f && std::fabs(y.pitch) < 1e-4f && std::fabs(y.roll) < 1e-4f);
    // gimbal lock (pitch = 90 deg) still reproduces the rotation
    const Quat g = fuhgl::math::fromEuler(0.6f, 1.5707963f, 0.9f);
    const editor::Euler ge = editor::toEuler(g);
    CHECK(same(g, fuhgl::math::fromEuler(ge.yaw, ge.pitch, ge.roll)));
}
