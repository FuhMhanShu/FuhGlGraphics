// Unit tests for the Phase 7 command system (label "unit"): the CommandStack semantics
// (validate/execute/undo/redo, redo-tail truncation, depth limit, log), the LambdaCommand
// and the scene-graph command set (create/delete/transform, subtree preservation,
// JSON replay round-trip, replay determinism). No GL.

#include "test_framework.hpp"
#include "tests.hpp"

#include <fuhglgraphics/command/command.hpp>
#include <fuhglgraphics/command/scene_commands.hpp>
#include <fuhglgraphics/command/terrain_commands.hpp>

#include <memory>
#include <string>
#include <vector>

namespace {

using namespace fuhglgraphics;
using fuhglgraphics::command::Command;
using fuhglgraphics::command::CommandStack;
using fuhglgraphics::command::LambdaCommand;

/// Counter edit: execute() increments, undo() decrements (validates against `max`).
class CounterCommand : public Command {
public:
    CounterCommand(int& value, int by, int max) : value_(value), by_(by), max_(max) {}
    std::string name() const override { return "counter"; }
    bool execute(std::string* err) override {
        if (value_ + by_ > max_) {
            if (err) *err = "counter: would exceed the max";
            return false;
        }
        value_ += by_;
        return true;
    }
    void undo() override { value_ -= by_; }

private:
    int& value_;
    int by_;
    int max_;
};

const command::LogEntry* lastLog(const CommandStack& stack) {
    return stack.log().empty() ? nullptr : &stack.log().back();
}

} // namespace

void runCommandTests() {
    // --- stack semantics: execute / undo / redo -------------------------------------------
    {
        CommandStack stack;
        int value = 0;
        CHECK(stack.undo() == false); // empty stack: nothing to undo
        CHECK(stack.execute(std::make_unique<CounterCommand>(value, 2, 10)));
        CHECK(stack.execute(std::make_unique<CounterCommand>(value, 3, 10)));
        CHECK(value == 5);
        CHECK(stack.canUndo() && !stack.canRedo());
        CHECK(stack.undo() && value == 2); // undo removes the last execute (+3)
        CHECK(stack.canRedo());
        CHECK(stack.redo() && value == 5);
        CHECK(stack.undo() && stack.undo() && value == 0 && !stack.canUndo());
        CHECK(stack.redo() && stack.redo() && value == 5);
        CHECK(stack.undo() && stack.undo() && value == 0);
        CHECK(stack.execute(std::make_unique<CounterCommand>(value, 1, 10))); // truncates the redo tail
        CHECK(value == 1 && !stack.canRedo() && stack.depth() == 1);
    }

    // --- validation failure: nothing executes, nothing is pushed --------------------------
    {
        CommandStack stack;
        int value = 9;
        std::string err;
        CHECK(!stack.execute(std::make_unique<CounterCommand>(value, 5, 10), &err));
        CHECK(err == "counter: would exceed the max");
        CHECK(value == 9 && stack.depth() == 0 && !stack.canUndo());
        CHECK(lastLog(stack) != nullptr && !lastLog(stack)->ok);
    }

    // --- LambdaCommand + custom validate ---------------------------------------------------
    {
        CommandStack stack;
        std::string applied, restored;
        CHECK(!stack.execute(std::make_unique<LambdaCommand>(
            "apply", [&](std::string*) { applied = "yes"; return true; },
            [&] { applied.clear(); restored = "yes"; },
            [&](std::string* err) {
                if (err) *err = "blocked";
                return false;
            })));
        CHECK(applied.empty() && restored.empty()); // validate gate runs before execute
        CHECK(stack.execute(std::make_unique<LambdaCommand>(
            "apply", [&](std::string*) { applied = "yes"; return true; },
            [&] { applied.clear(); restored = "yes"; })));
        CHECK(applied == "yes");
        CHECK(stack.undo() && applied.empty() && restored == "yes");
        CHECK(stack.redo() && applied == "yes");
        CHECK(stack.log().size() == 4); // 1 rejected + 1 executed + 1 undo + 1 redo
    }

    // --- depth limit: the oldest entries drop ------------------------------------------------
    {
        CommandStack stack;
        stack.setLimit(2);
        int value = 0;
        for (int i = 0; i < 5; ++i)
            CHECK(stack.execute(std::make_unique<CounterCommand>(value, 1, 10)));
        CHECK(value == 5 && stack.depth() == 2); // only the last two are undoable
        CHECK(stack.undo() && stack.undo() && value == 3 && !stack.canUndo());
    }

    // --- log bound + sequence monotony ---------------------------------------------------------
    {
        CommandStack stack;
        stack.setLogLimit(4);
        int value = 0;
        for (int i = 0; i < 6; ++i)
            CHECK(stack.execute(std::make_unique<CounterCommand>(value, 1, 10)));
        CHECK(stack.log().size() == 4); // the log is bounded independently of the history
        CHECK(stack.log().front().sequence < stack.log().back().sequence);
        CHECK(stack.log().back().ok);
    }

    // --- clear() drops the history but keeps the log -------------------------------------------
    {
        CommandStack stack;
        int value = 0;
        CHECK(stack.execute(std::make_unique<CounterCommand>(value, 1, 10)));
        stack.clear();
        CHECK(value == 1 && stack.depth() == 0 && !stack.canUndo() && stack.log().size() == 1);
    }
}

void runSceneCommandTests() {
    // --- node path addressing ----------------------------------------------------------------
    {
        scene::Scene scene;
        scene::Node& a = scene.root().createChild("a");
        scene::Node& ab = a.createChild("b");
        ab.createChild("c");
        CHECK(command::nodePath(scene, &a) == "a");
        CHECK(command::nodePath(scene, &ab) == "a/b");
        CHECK(command::findNodeByPath(scene, "a/b") == &ab);
        CHECK(command::findNodeByPath(scene, "") == &scene.root());
        CHECK(command::findNodeByPath(scene, "a/b/c") != nullptr);
        CHECK(command::findNodeByPath(scene, "a/missing") == nullptr);
    }

    // --- create / delete / transform round-trips ---------------------------------------------
    {
        scene::Scene scene;
        scene::Node& world = scene.root().createChild("world");
        CommandStack stack;
        scene::Node* created = nullptr;

        {
            auto create = std::make_unique<command::CreateNodeCommand>(scene, &world, "house");
            CHECK(create->node() == nullptr); // null before execute
            CHECK(stack.execute(std::move(create)));
            created = world.children().empty() ? nullptr : world.children().front().get();
        }
        CHECK(created != nullptr && created->name() == "house");
        created->translation = {1.f, 2.f, 3.f};
        CHECK(stack.execute(std::make_unique<command::SetTransformCommand>(
            scene, created, fuhgl::math::Vec3{4.f, 5.f, 6.f}, fuhgl::math::Quat{},
            fuhgl::math::Vec3{2.f, 2.f, 2.f})));
        CHECK(created->translation.x == 4.f && created->scale.y == 2.f);

        created->createChild("door");
        CHECK(command::nodePath(scene, created->children().front().get()) == "world/house/door");

        CHECK(stack.execute(std::make_unique<command::DeleteNodeCommand>(scene, created)));
        CHECK(world.children().empty()); // the house (with the door) is gone

        // undo: delete -> transform -> create restores the whole state (the created node
        // survives the undo inside the command, so the house pointer stays valid)
        CHECK(stack.undo() && world.children().size() == 1);
        scene::Node* house = world.children().front().get();
        CHECK(house->children().size() == 1); // the deleted subtree survived the undo
        CHECK(house->translation.x == 4.f);
        CHECK(stack.undo() && house->translation.x == 1.f && house->scale.y == 1.f);
        CHECK(stack.undo() && world.children().empty());

        // redo everything in the original order (create re-attaches the SAME node)
        CHECK(stack.redo() && world.children().size() == 1);
        CHECK(house->name() == "house" && house->children().size() == 1);
        CHECK(stack.redo() && house->translation.x == 4.f && house->scale.y == 2.f);
        CHECK(stack.redo() && world.children().empty()); // the house is deleted again
    }

    // --- gizmo-drag flow: live mutation, then the command carries the drag-start state ------
    {
        scene::Scene scene;
        scene::Node& node = scene.root().createChild("prop");
        const fuhgl::math::Vec3 dragStart{1.f, 0.f, 0.f};
        node.translation = dragStart;
        CommandStack stack;
        node.translation = {7.f, 0.f, 0.f}; // live drag: mutate the node first ...
        // ... then push the command with the explicitly captured drag-start state
        CHECK(stack.execute(std::make_unique<command::SetTransformCommand>(
            scene, &node, dragStart, node.rotation, node.scale, node.translation, node.rotation,
            node.scale)));
        CHECK(stack.undo() && node.translation.x == 1.f); // back to the drag start
        CHECK(stack.redo() && node.translation.x == 7.f); // drag end again
    }

    // --- JSON replay: record -> replay -> identical state (determinism) ----------------------
    {
        scene::Scene scene;
        scene::Node& world = scene.root().createChild("world");
        std::vector<io::Json> records;

        // build the reference state through commands, recording every replay record
        CommandStack stack;
        {
            auto create = std::make_unique<command::CreateNodeCommand>(scene, &world, "town");
            io::Json record;
            CHECK(create->toJson(record));
            records.push_back(record);
            CHECK(stack.execute(std::move(create)));
        }
        scene::Node* town = world.children().front().get();
        {
            auto create = std::make_unique<command::CreateNodeCommand>(scene, town, "tower");
            io::Json record;
            CHECK(create->toJson(record));
            records.push_back(record);
            CHECK(stack.execute(std::move(create)));
        }
        scene::Node* tower = town->children().front().get();
        const fuhgl::math::Quat rot = fuhgl::math::fromAxisAngle(0.5f, {0.f, 1.f, 0.f});
        {
            auto setTrs = std::make_unique<command::SetTransformCommand>(
                scene, tower, fuhgl::math::Vec3{3.f, 4.f, 5.f}, rot, fuhgl::math::Vec3{2.f, 1.f, 1.f});
            io::Json record;
            CHECK(setTrs->toJson(record));
            records.push_back(record);
            CHECK(stack.execute(std::move(setTrs)));
        }
        CHECK(tower->translation.x == 3.f);
        {
            auto del = std::make_unique<command::DeleteNodeCommand>(scene, tower);
            io::Json record;
            CHECK(del->toJson(record));
            records.push_back(record);
            CHECK(stack.execute(std::move(del)));
        }
        CHECK(town->children().empty()); // the tower is deleted, the town remains

        // replay the records into two fresh scenes -> identical states (determinism)
        scene::Scene reference;
        reference.root().createChild("world");
        CommandStack refStack;
        CHECK(command::replaySceneCommands(refStack, reference, records));
        scene::Scene again;
        again.root().createChild("world");
        CommandStack againStack;
        CHECK(command::replaySceneCommands(againStack, again, records));
        CHECK(again.root().children().front()->name() == "world");
        CHECK(again.root().children().front()->children().size() == 1); // "town" came back
        CHECK(again.root().children().front()->children().front()->children().empty());
        CHECK(againStack.depth() == refStack.depth());
    }

    // --- replay errors are reported with the entry index -------------------------------------
    {
        scene::Scene scene;
        std::string err;
        std::vector<io::Json> records;
        CHECK(io::parseJson("{\"cmd\":\"createNode\",\"parent\":\"\",\"name\":\"a\"}",
                            records.emplace_back()));
        CHECK(io::parseJson("{\"cmd\":\"bogus\"}", records.emplace_back()));
        CommandStack stack;
        CHECK(!command::replaySceneCommands(stack, scene, records, &err));
        CHECK(err.find("replay[1]") == 0); // the second entry is the unknown command
        CHECK(stack.depth() == 1);         // the prefix stayed on the stack
    }

    // --- unknown / invalid replay records -----------------------------------------------------
    {
        scene::Scene scene;
        io::Json spec;
        CHECK(io::parseJson("{\"cmd\":\"nope\"}", spec));
        std::string err;
        CHECK(command::createSceneCommand(scene, spec, &err) == nullptr);
        CHECK(err.find("unknown command") == 0);
    }
}

void runTerrainCommandTests() {
    // --- brush raise/undo/redo on a hand-filled heightmap (no GL: rebuildLod best-effort) -----
    {
        scene::Scene scene;
        scene::Node& terrainNode = scene.root().createChild("terrain");
        scene::TerrainComponent& tc = terrainNode.attach<scene::TerrainComponent>();
        tc.gridW = tc.gridH = 9;
        tc.sizeX = tc.sizeZ = 8.f;      // 1 world unit per cell, centered at the node origin
        tc.heightScale = 10.f;
        tc.heights.assign(static_cast<std::size_t>(tc.gridW) * tc.gridH, 0.5f);

        command::CommandStack stack;
        std::string err;
        auto cmd = std::make_unique<command::TerrainBrushCommand>(
            tc, 0.f, 0.f, 2.f, command::TerrainBrushMode::Raise, 0.1f); // center disc
        const std::size_t cells = cmd->changedCells();
        CHECK(cells > 0);
        CHECK(stack.execute(std::move(cmd), &err));
        CHECK_NEAR(tc.heights[40], 0.6f, 1e-6f);              // center cell: full weight
        CHECK_NEAR(tc.heightAt(0.f, 0.f), 6.f, 1e-4f);        // heightAt = sample * heightScale

        CHECK(stack.undo(&err));
        CHECK(tc.heights[40] == 0.5f);                        // bit-identical restore
        CHECK(stack.redo(&err));
        CHECK_NEAR(tc.heights[40], 0.6f, 1e-6f);

        // flatten towards an absolute target (edge weight < 1 blends partially)
        CHECK(stack.execute(std::make_unique<command::TerrainBrushCommand>(
            tc, 0.f, 0.f, 2.f, command::TerrainBrushMode::Flatten, 0.f, 0.2f), &err));
        CHECK_NEAR(tc.heights[40], 0.2f, 1e-6f);
        CHECK(stack.undo(&err));
        CHECK_NEAR(tc.heights[40], 0.6f, 1e-6f);

        // a brush fully off the heightmap is rejected (nothing pushed)
        const std::size_t before = stack.depth();
        CHECK(!stack.execute(std::make_unique<command::TerrainBrushCommand>(
            tc, 100.f, 100.f, 2.f, command::TerrainBrushMode::Raise, 0.1f), &err));
        CHECK(stack.depth() == before);

        // stacked brushes: undo undoes them in reverse order
        CHECK(stack.execute(std::make_unique<command::TerrainBrushCommand>(
            tc, 0.f, 0.f, 2.f, command::TerrainBrushMode::Lower, 0.05f), &err));
        CHECK_NEAR(tc.heights[40], 0.55f, 1e-6f);
        CHECK(stack.undo(&err));
        CHECK_NEAR(tc.heights[40], 0.6f, 1e-6f);
        CHECK(stack.undo(&err));
        CHECK(tc.heights[40] == 0.5f);
    }
}
