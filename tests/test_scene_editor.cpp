// P3/13c — unit tests for the Qt-free SceneEditor (label "unit", no GL): the editor
// core layer that routes every mutation through the command system. Selection by lazy
// name path, create/delete/transform with subtree preservation, the reproducible
// replayLog (non-serializable commands skipped) and replay into a fresh scene.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/command/command.hpp>
#include <fuhglgraphics/command/scene_commands.hpp>
#include <fuhglgraphics/command/scene_editor.hpp>
#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/scene/scene.hpp>

#include <cmath>
#include <string>
#include <vector>

namespace {

using namespace fuhglgraphics;
using command::CommandStack;
using command::CreateNodeCommand;
using command::LambdaCommand;
using command::SceneEditor;

scene::Node* findByName(scene::Node& n, const std::string& name) {
    if (n.name() == name) return &n;
    for (const auto& c : n.children())
        if (scene::Node* f = findByName(*c, name)) return f;
    return nullptr;
}

void testCreateSelectUndoRedo() {
    scene::Scene scene;
    SceneEditor editor(scene);
    std::string err;

    scene::Node* hero = editor.createNode("", "hero", {1.f, 2.f, 3.f}, {0.f, 0.f, 0.f, 1.f},
                                          {1.f, 1.f, 1.f}, &err);
    CHECK(hero != nullptr);
    CHECK(editor.selected() == hero);              // editors select what they add
    CHECK(editor.selectedPath() == "hero");
    CHECK(editor.depth() == 1);                    // creation + TRS = ONE command

    CHECK(editor.undo(&err));
    CHECK(editor.selected() == nullptr);           // the selected node is detached
    CHECK(findByName(scene.root(), "hero") == nullptr);
    CHECK(editor.canRedo());

    CHECK(editor.redo(&err));
    scene::Node* back = findByName(scene.root(), "hero");
    CHECK(back == hero);                           // the SAME node object is re-attached
    CHECK_NEAR(back->translation.y, 2.f, 1e-6f);   // ... with its TRS intact
    CHECK(editor.selected() == hero);              // the path resolves again
}

void testDeleteSelectionSemantics() {
    scene::Scene scene;
    SceneEditor editor(scene);
    std::string err;

    scene::Node* house = editor.createNode("", "house", &err);
    CHECK(editor.createNode("house", "door", &err) != nullptr);
    CHECK(editor.createNode("", "tree", &err) != nullptr);
    editor.select("house/door");

    // deleting an ANCESTOR of the selection clears it (empty path = the scene root)
    CHECK(editor.deleteNode("house", &err));
    CHECK(editor.selected() == &scene.root());
    CHECK(editor.selectedPath().empty());
    CHECK(findByName(scene.root(), "door") == nullptr); // the subtree went with it

    // undo restores the whole subtree; the selection stays cleared (documented)
    CHECK(editor.undo(&err));
    CHECK(findByName(scene.root(), "door") != nullptr);
    CHECK(editor.selected() == &scene.root());

    // deleting a SIBLING keeps the selection
    editor.select("tree");
    CHECK(editor.deleteNode("house", &err));
    CHECK(editor.selected() == findByName(scene.root(), "tree"));

    // deleting a nonexistent path fails and keeps the selection
    CHECK(!editor.deleteNode("ghost", &err));
    CHECK(editor.selected() == findByName(scene.root(), "tree"));
}

void testReplayLogRoundTrip() {
    scene::Scene scene;
    SceneEditor editor(scene);
    std::string err;

    CHECK(editor.createNode("", "a", {5.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 1.f}, {1.f, 1.f, 1.f}, &err));
    CHECK(editor.createNode("a", "b", &err));
    CHECK(editor.setTransform("a/b", {0.f, 1.f, 0.f}, {0.f, 0.f, 0.f, 1.f}, {2.f, 2.f, 2.f}, &err));
    CHECK(editor.deleteNode("a/b", &err));
    CHECK(findByName(scene.root(), "b") == nullptr);
    CHECK(editor.undo(&err));                      // -> b is back; the delete is NOT applied anymore
    CHECK(findByName(scene.root(), "b") != nullptr);

    // replayLog = the currently APPLIED commands: after the undo the delete is not part
    // of it — replaying reproduces the state WITH b
    const std::vector<io::Json> records = editor.replayLog();
    CHECK(records.size() == 3);                    // create a(+TRS), create b, setTransform
    CHECK(records[0].at("cmd").asString() == "createNode");
    CHECK_NEAR(records[0].at("t").arr[0].asNumber(), 5.0, 1e-9); // the TRS is in the record
    CHECK(records[2].at("cmd").asString() == "setTransform");

    // replay into a fresh scene -> identical tree
    scene::Scene copy;
    SceneEditor replayEditor(copy);
    CHECK(replayEditor.replay(records, &err));
    scene::Node* a = findByName(copy.root(), "a");
    CHECK(a != nullptr);
    scene::Node* b = findByName(copy.root(), "b");
    CHECK(b != nullptr);
    CHECK_NEAR(a->translation.x, 5.f, 1e-6f);
    CHECK_NEAR(b->scale.x, 2.f, 1e-6f);
    CHECK_NEAR(b->translation.y, 1.f, 1e-6f);

    // replay is deterministic: two fresh scenes -> identical logs and trees
    scene::Scene copy2;
    SceneEditor replayEditor2(copy2);
    CHECK(replayEditor2.replay(records, &err));
    scene::Node* a2 = findByName(copy2.root(), "a");
    CHECK(a2 != nullptr);
    CHECK_NEAR(a2->translation.x, a->translation.x, 0.f);
    CHECK(copy.root().childCount() == copy2.root().childCount());
}

void testNonSerializableCommandsAreSkipped() {
    scene::Scene scene;
    SceneEditor editor(scene);
    std::string err;

    CHECK(editor.createNode("", "kept", &err));
    int state = 0;
    LambdaCommand adHoc("adHoc", [&state](std::string*) { ++state; return true; },
                        [&state]() { --state; });
    CHECK(editor.executeCommand(std::make_unique<LambdaCommand>(adHoc), &err));
    CHECK(state == 1);
    CHECK(editor.depth() == 2);
    CHECK(editor.replayLog().size() == 1); // only the serializable createNode record
    CHECK(editor.replayLog()[0].at("cmd").asString() == "createNode");
}

void testReplayErrorPath() {
    scene::Scene scene;
    SceneEditor editor(scene);
    std::string err;

    io::Json bad = io::Json{};
    bad.type = io::Json::Type::Object;
    bad.obj["cmd"] = io::Json{};
    bad.obj["cmd"].type = io::Json::Type::String;
    bad.obj["cmd"].str = "nope";
    CHECK(!editor.replay({bad}, &err));            // unknown command -> false + err
    CHECK(!err.empty());

    // a failing middle record leaves the successfully replayed prefix on the stack
    scene::Scene fresh;
    SceneEditor e2(fresh);
    CHECK(e2.createNode("", "a", &err));
    const std::vector<io::Json> prefix = e2.replayLog();
    CHECK(prefix.size() == 1);
    std::vector<io::Json> mixed = prefix;
    mixed.push_back(bad);
    scene::Scene target;
    SceneEditor e3(target);
    CHECK(!e3.replay(mixed, &err));
    CHECK(findByName(target.root(), "a") != nullptr); // the prefix applied
    CHECK(e3.depth() == 1);
}

} // namespace

void runSceneEditorTests() {
    testCreateSelectUndoRedo();
    testDeleteSelectionSemantics();
    testReplayLogRoundTrip();
    testNonSerializableCommandsAreSkipped();
    testReplayErrorPath();
}
