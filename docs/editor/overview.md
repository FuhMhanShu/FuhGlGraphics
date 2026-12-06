# FuhGlGraphics - Editor (Qt-free)

`fuhglgraphics_editor` (`tools/editor/`, built with `FUHGLGRAPHICS_BUILD_TOOLS=ON`) replaces the
former Qt asset creator (G12). It uses only the engine's own stack: FuhGLCore `Window` + the G41
UI (`include/fuhglgraphics/ui/`) + the G3 deferred renderer. No Qt anywhere in the repository.

```
fuhglgraphics_editor [scene.fasset] [--screenshot out.png --frames N --select NODE --width W --height H --lang en|de]
```

Headless (CI): `FUHGL_BACKEND=surfaceless`; `--screenshot` renders N frames, writes the PNG, exits.

## Layers

```
tools/editor/editor_app.*     EditorApp: menus, scene tree, inspector, assets, console, log, dialogs
tools/editor/viewport_view.*  ViewportView: orbit/pan/zoom, picking, gizmo drag, W/E/R/F/Del
include/fuhglgraphics/editor/ EditorDocument (scene + command stack + project file), GizmoOverlay,
                              transform_math (quaternion <-> Euler)
include/fuhglgraphics/command SceneEditor + commands (undo/redo, edit log) - shared with MCP
include/fuhglgraphics/mcp     JSON-RPC, tool catalog, stdio server
```

Every state change is a command (`command::Command` on the document's `CommandStack`), whether it
comes from the inspector, the gizmo, a menu, the MCP console or an external MCP client:
`AI -> MCP -> Command -> Engine`.

## UI

- **Menu bar:** File (New, Open, Save, Save as, Import glTF, Export glTF, Quit), Edit (Undo, Redo,
  Delete), Add (Empty node, Box, Sphere, Quad, point/directional/spot light), View (focus, reset
  camera, gizmo mode, English / Deutsch). Complete manual: [user guide](user-guide.md).
- **Shortcuts:** Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z, Ctrl+S / O / N / Q; viewport: W/E/R gizmo mode,
  F focus, Del delete; left drag orbit, right / middle drag pan, wheel zoom, left click pick.
- **Scene tree** (left), **viewport** (centre), tabs on the right: **Inspector** (name, position,
  rotation in degrees, scale, light parameters), **Assets** (file browser: folders first, **Up** /
  **Refresh**, `.fasset` / `.glb` / `.gltf` / `.png` / `.jpg`; selecting shows a 128 px thumbnail - images decoded,
  models/scenes rendered by a private small `DeferredRenderer` (`asset_thumbnailer.*`, cached per path);
  double-click enters a folder, opens a scene or imports a glTF), **Animation** (clips of imported glTF assets; Play / Pause / Stop, time readout; the pose is a runtime state - Stop restores the rest pose, CPU and GPU skinning are updated per frame by `EditorDocument::tickAnimation`), **Profiler** (render-graph pass timings, frame time, graph VRAM, temporal and cluster stats, refreshed twice a second; the same data as the console tool `render_graph_info`), **Console** (`help`, `tools`, `<tool> {json}` against
  the in-process MCP catalog), **Log** (command log).

## Project format

**Note (fixed 2026-12):** `.fasset` used to store `"mesh": null` for every entry, so saved scenes lost their
geometry. Procedural meshes (box / quad / sphere, demo scene, `scene_add_shape`) now keep their resolver spec
(`EditorDocument::meshSpecs_`, written through `scene::MeshSpecFn`), glTF-imported meshes still have to be
re-imported (`mesh: null`).

`.fasset` is JSON (`scene/serialize.hpp`, tutorial [G19](../en/tutorials/g19_serialization.md)):
scene graph with TRS, mesh references (shape specs or glTF), lights, effect settings.
Meshes created by the editor keep their CPU triangles (`EditorDocument::resolveShape` /
`bindPickData`) so they are pickable after creation and after loading.

## MCP

- In-process: the console tab (`mcp::callTool` on `EditorDocument::makeToolHost()`).
- External LLM clients: `fuhglgraphics_mcp_server` (`tools/mcp_server/`, stdio JSON-RPC 2.0) serves
  the same catalog (`scene_*`, `render_*`, `water_*`, `procedural_*`, `command_undo/redo/log`, ...).
- `tools/mcp_reference/mcp_server.py` is a stdlib-only Python reference server (chat tool via the
  Mistral API or an offline stub, `list_assets`, `inspect_gltf`, `render_preview`); tests:
  `python3 tools/mcp_reference/test_mcp_server.py`.

## Tests

`tests/test_editor_document.cpp` (core, label `unit`) and `fuhglgraphics_editor_smoke`
(`tools/editor/editor_smoke.cpp`, label `gl_context`): drives the whole editor with UI events -
picking, inspector edit + undo/redo, add/delete, shortcuts, console, assets, save/open.

## Open

UI translations are done (English / German, `ui/i18n.hpp`). OS file drop is done: drop `.fasset` (opens) or `.glb`/`.gltf` (imports under the selection) onto the window (Win32, X11 XDND, Cocoa).
See [editor-roadmap.md](../project/editor-roadmap.md).
