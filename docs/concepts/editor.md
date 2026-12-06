# Editor and commands

The editor is a thin UI over the **command system**; the same commands serve the console and MCP.

## Why does it exist?

Undo, an edit log and automation need one place where state changes happen. Putting every mutation
behind a `Command` makes UI actions, console input and AI tool calls equivalent.

## How it works

```
Inspector / gizmo / menu / console / MCP client
                    │
        command::SceneEditor  (builds commands)
                    │
        command::CommandStack (execute / undo / redo / log)
                    │
             scene::Scene / terrain / …
```

- `command::Command` objects (`command/command.hpp`) know how to apply and revert themselves;
  `scene_commands.hpp` has the scene edits, `terrain_commands.hpp` the terrain brush.
- `editor::EditorDocument` owns the scene, the command stack and the project file (`.fasset`).
- The editor application (`tools/editor/`) is built on FuhGLCore's window, the G41 2D UI and the normal
  deferred renderer — no Qt.
- MCP tools run through the same stack when the host binds it ([Automation](../editor/automation.md)).

Full UI description: [Editor overview](../editor/overview.md).

## Limitations

State changes that bypass commands (for example direct component edits in application code) are not
undoable. See [Editor overview](../editor/overview.md) for UI limits.

## Related

[Scene editor](../editor/scene-editor.md) · [Engine overview: editor lifecycle](engine-overview.md)

## Source / Implementation

`include/fuhglgraphics/command/`, `include/fuhglgraphics/editor/`, `tools/editor/`.
