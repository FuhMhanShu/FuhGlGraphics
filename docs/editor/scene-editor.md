# Scene editor

Edit a scene visually: scene tree, viewport, gizmos, undo/redo and project files. This page covers
the day-to-day workflow; the [overview](overview.md) has the full UI and layer description.

## Why does it exist?

Code builds scenes reproducibly; the editor is for looking at them, placing things and trying values
quickly — and it is the first host of the command system that MCP also uses.

## How it works

- **Start**: `fuhglgraphics_editor [scene.fasset]` (built with `FUHGLGRAPHICS_BUILD_TOOLS=ON`).
- **Scene tree** (left) shows the node hierarchy; clicking a node selects it, as does left click in the
  viewport (picking uses CPU triangles kept for editor-created meshes).
- **Viewport**: right mouse orbit, middle mouse pan, wheel zoom, `W` / `E` / `R` move / rotate / scale gizmo,
  `F` focus, `Del` delete.
- **Add** menu: box, sphere, quad, point / directional / spot light. **File**: New, Open, Save, Save as,
  Import glTF.
- **Undo / redo**: `Ctrl+Z`, `Ctrl+Y` / `Ctrl+Shift+Z`. Every edit — gizmo drag, inspector change, menu
  action, console or MCP tool call — is a `command::Command` on one `CommandStack`; the **Log** tab
  shows it.
- **Project file**: `.fasset` JSON (scene graph, TRS, lights, effect settings, mesh specs). glTF meshes
  are references and are re-imported on load.

## Usage

```bash
./build/tools/editor/fuhglgraphics_editor                       # demo scene
./build/tools/editor/fuhglgraphics_editor scene.fasset --screenshot out.png --frames 30 --select Cube
FUHGL_BACKEND=surfaceless ./build/tools/editor/fuhglgraphics_editor --screenshot out.png   # headless
```

## Example

`docs/images` screenshots of the editor are produced with `--screenshot` (see [Showcase](../showcase.md)).

## Performance considerations

The viewport uses the normal deferred renderer; the **Profiler** tab shows pass timings and VRAM.

## Limitations

glTF-imported meshes are not embedded in `.fasset`. There is no multi-selection and no prefab system
(see [roadmap](../project/editor-roadmap.md) for what is planned).

## Related systems

[Inspector](inspector.md) · [Automation](automation.md) · [Scene system](../concepts/scene-system.md)

## Source / Implementation

`tools/editor/` (`editor_app.*`, `viewport_view.*`), `include/fuhglgraphics/editor/`, `command/`.
