# Extending the editor

How to add a menu item, an inspector field, a command or a console (MCP) tool — the four extension
points of the editor — without breaking its one rule: **every state change is a
`command::Command` on the document's `CommandStack`**. Readers: contributors to
`tools/editor/` and `include/fuhglgraphics/command/`. Users: see the [user guide](user-guide.md).

## Why does it exist?

The editor, the console and external AI clients share one edit path (`AI -> MCP -> Command -> Engine`).
A feature that mutates the scene directly would bypass undo, the log, the replay format and the MCP
surface at once. This page shows the short way that keeps all four.

## Where things live

| Need | File |
|---|---|
| menus, panels, dialogs, console, inspector | `tools/editor/editor_app.cpp` (`buildMenus`, `buildUi`, `rebuildInspector`) |
| camera, picking, key shortcuts of the viewport | `tools/editor/viewport_view.cpp` |
| the model of one editing session | `include/fuhglgraphics/editor/document.hpp`, `src/editor/document.cpp` |
| commands | `include/fuhglgraphics/command/` (`command.hpp`, `scene_commands.hpp`, `scene_editor.hpp`) |
| console / MCP tools | `src/mcp/tool_catalog.cpp`, `include/fuhglgraphics/mcp/tool_catalog.hpp` |
| UI strings (EN/DE) | `src/ui/i18n.cpp` |

The editor is C++17 and Qt-free; keep it that way (`tools/check_layering.py` guards the module layers).

## 1. A menu item

Menus are built in `EditorApp::buildMenus()`:

```cpp
ui::MenuList& edit = menuBar_->addMenu("Edit");
edit.add("Delete selected", [this] { actionDelete(); }, "Del");   // text, action, shortcut label
```

- The third argument is only a **label**; the key itself is handled elsewhere: global `Ctrl+...` keys in
  `EditorApp::handleShortcut`, viewport keys (`W E R F Del`) in `ViewportView::onEvent`.
- Menu items that depend on state are enabled in `EditorApp::syncMenus()`
  (`edit->items[i].enabled = ...`); that function runs when the document revision or selection changes.
- Make the action a member (`actionXyz()`) like the existing ones, so tests can call it without
  simulating a click.
- Add the German text to `kTable` in `src/ui/i18n.cpp`, otherwise the item stays English in the German
  UI. `ui::retranslate` re-texts the menus in place.

## 2. An inspector field

The inspector is a `ui::PropertyGrid` rebuilt in `EditorApp::rebuildInspector(node, path)` whenever the
selection (or the presence of a light) changes, and refreshed in place by `refreshInspectorValues`:

```cpp
if (auto* lc = n->find<scene::LightComponent>()) {
    g.beginCategory("Light");
    g.addFloat("lint", "Intensity", lc->light.intensity,
               [edit](float v) { edit([v](render::Light& l) { l.intensity = v; }); }, 0.f, 10000.f);
}
```

Rules:

1. The **key** (`"lint"`) is how `refreshInspectorValues` updates the field later (`g.setFloat("lint", v)`)
   — add the matching line there, otherwise the field goes stale after undo or a gizmo drag.
2. The **onChange callback must not write to the node.** It builds a command and runs it with
   `doc_.editor().executeCommand(std::make_unique<command::LambdaCommand>(name, redo, undo), &err)`;
   capture the node by **path**, not by pointer (`command::findNodeByPath`), because undo can move or
   destroy nodes.
3. `commitTransform(path, &t, &r, &s)` is the ready-made route for position / rotation / scale.
4. Available editors: `addFloat`, `addInt`, `addBool`, `addString`, `addEnum`, `addVec3`, `addColor`;
   `setReadOnly(key, true)` makes a row display-only.

Fields commit on Enter or on leaving a changed field, and the grid never overwrites a field that has
the focus.

## 3. A command

Prefer `command::LambdaCommand` for one-off editor edits (name + redo + undo, optional validate):

```cpp
doc_.editor().executeCommand(std::make_unique<command::LambdaCommand>(
    "edit light",
    [path, after, this](std::string*) { /* apply */ return true; },
    [path, before, this] { /* restore */ }),
    &err);
```

For anything that should also be **replayable from JSON** (the reproducible edit log) or exposed to MCP,
write a real class in `command/scene_commands.hpp` — derive from `command::Command`:

| Method | Contract |
|---|---|
| `name()` | stable id used by the Log tab, `command_log` and the replay format |
| `validate(err)` | cheap precondition; a failing command is not pushed |
| `execute(err)` | apply; false + `err` = nothing is pushed |
| `undo()` | restore the exact state before `execute` (keep removed subtrees alive inside the command) |
| `redo()` | defaults to `execute()` |
| `toJson(out)` | serialize for replay; return false if the command cannot be replayed |

Address nodes by name path (`nodePath` / `findNodeByPath`), never by raw pointer across undo steps.
Commands run through `SceneEditor` (`createNode`, `deleteNode`, `setTransform`, `executeCommand`), which
validates, executes, pushes and logs. Gesture-style edits (a drag) mutate the node live and push **one**
command on release — see `ViewportView::onGizmoCommitted` and `EditorApp::commitTransform`.

Edits that bypass the stack (live drag, animation playback) must call `EditorDocument::markChanged()`
so the panels refresh; everything else bumps the revision automatically.

## 4. A console (MCP) tool

Console and external MCP clients use one catalog, `src/mcp/tool_catalog.cpp`. A tool is a function and
one row in `catalog()`:

```cpp
io::Json tMyTool(const io::Json& a, ToolHost& host, std::string* err) {
    if (!host.scene) { if (err) *err = "no scene in host"; return jsonNull(); }
    // ... read arguments with argStr / argNum / argBool / argVec3 ...
    return payload({{"ok", jsonBool(true)}});
}
// in catalog():
{"my_tool", "One-line description shown by tools/list.", tMyTool,
 schema({{"name", prop("string", "node name")}}, {"name"})},
```

- Return `jsonNull()` and set `*err` on failure; the console prints `error: <text>`.
- Mutations go through `host.commands` when it is bound (`if (host.commands) ... executeCommand ...`),
  with a direct fallback only for hosts that have no stack — look at `tSceneSetTrs` for the pattern.
- What a tool can reach is whatever `ToolHost` carries. The editor fills it in
  `EditorDocument::makeToolHost()`; add a field there (and in `tools/mcp_server/`) if your tool needs a
  new subsystem. Tools whose subsystem is not bound must answer `no <x> in host`, as the existing ones.
- The console picks the tool up automatically (`tools`, `<tool> {json}`); the stdio server too.
- Update the tool table in [Automation](automation.md) and the count it quotes, and add a case to
  `tests/test_mcp.cpp`.

## Testing a change

| Level | Where | Pattern |
|---|---|---|
| core logic, no GL | `tests/test_editor_document.cpp` (label `unit`) | build an `EditorDocument`, call `editor()`, assert state, `undo()`/`redo()` |
| tools | `tests/test_mcp.cpp` | `mcp::callTool(name, args, host, &err)` against a small `ToolHost` |
| whole UI | `tools/editor/editor_smoke.cpp` (label `gl_context`) | drive `EditorApp` with UI events and assert tree / inspector / log; exits 77 without GL |

Run the editor smoke test headless:

```bash
FUHGL_BACKEND=surfaceless ./build/tools/editor/fuhglgraphics_editor_smoke
ctest --test-dir build -L gl_context
```

Then run the repository checks `python3 -I tools/check_layering.py` and
`python3 -I tools/check_doc_links.py`, and update the [user guide](user-guide.md) for anything a user
can see.

## Limitations

- The UI toolkit (G41) has no dockable windows or drag-and-drop; panels are fixed splits.
- The tab row does not scroll — a new tab makes the clipping problem of the default layout worse (see
  the [user guide](user-guide.md#window-layout)).
- A floating dialog must be a `ui::Panel` child of the root; the root layout leaves `Panel` children at
  the rect you set (`EditorRootLayout` in `editor_app.cpp`).

## Related systems

[Command system concepts](../concepts/editor.md) · [Automation](automation.md) ·
[Architecture](../concepts/architecture.md)

## Source / Implementation

`tools/editor/editor_app.cpp`, `include/fuhglgraphics/command/`, `src/mcp/tool_catalog.cpp`,
`include/fuhglgraphics/editor/document.hpp`.
