# Editor 2.0 + MCP overhaul — Qt-free roadmap (Qt removed 2026-12)

Decision (2026-11): the editor and the MCP tooling are rebuilt on the engine's own stack —
`fuhgl::Window` (FuhGLCore) + the G41 2D UI (`include/fuhglgraphics/ui/`) + the deferred
renderer. **All Qt bindings are removed.** This document records the inventory and the
planned order. **Status 2026-12:** steps 1-5 are done and all Qt code is removed; the "Where Qt is used today" table below is the historical inventory.

## Where Qt is used today

| Part | Qt use | Size |
|---|---|---|
| `tools/asset_creator/` (G12 asset creator = today's editor) | Qt Widgets: main window, scene tree, inspector, asset browser, chat panel, thumbnailer, MCP client, undo commands, i18n | ~2 900 lines |
| `editor/gl_viewport_widget.cpp`, `include/fuhglgraphics/editor/gl_viewport_widget.hpp` | `QOpenGLWidget` viewport | ~300 lines |
| Build | `FUHGLGRAPHICS_WITH_QT` option, `FuhGlGraphics.pro` / `asset_creator.pro` (qmake), CI Linux Qt job, Qt6 install for the glTF demo | — |

Already Qt-free: the whole core (`src/`), the MCP server (`src/mcp/`, `tools/mcp_server/`),
and — since G2b — image decoding (`io/inflate`, `io/png`, `io/jpeg`, `io/image`, which
`GltfAsset::decodeImage` now uses in every build).

## What the own stack already has

- `fuhgl::Window`: X11 / EGL / Win32 / Cocoa backends, key / mouse button / cursor / scroll /
  resize / close callbacks.
- G41 UI: `Batch2D`, fonts, theme, data binding, overlay; widgets Label, Button, Checkbox,
  RadioButton/RadioGroup, Slider, ProgressBar, LineEdit, ListBox, ComboBox, Separator, Panel,
  ScrollArea, Image.

## Gaps

- ~~FuhGLCore window: Unicode text input (char callback), clipboard, cursor shapes~~ (F52, done); DPI scale: derive from `framebufferWidth()/width()` (handled by `ui::WindowInput`).
- UI widgets: TreeView, PropertyGrid (inspector), MenuBar / context menu, Tabs, Splitter /
  docking, multi-line TextArea (chat, logs), drag & drop, in-UI file browser (no native
  dialogs).
- MCP client: child process + stdio pipes without `QProcess`.

## Planned order

1. **DONE (13a/13b/13c)** — command system + undo/redo in the core (`command/command.hpp`,
   `command/scene_commands.hpp`, `command/scene_editor.hpp`) and the MCP scene tools over
   commands (`ToolHost::commands`, `command_undo/redo/log`) — `AI → MCP → Command → Engine`
   is live; the editor and MCP use the same commands.
2. **DONE (G2b)** — PNG/JPEG decoder in the core: `io/inflate` (DEFLATE/zlib),
   `io/png`, `io/jpeg`, `io/image`; `GltfAsset::decodeImage` uses them instead of `QImage`,
   so glTF textures work without Qt. Limits kept on purpose (Adam7, progressive JPEG,
   arithmetic coding, CMYK are rejected with a message), covered by `test_io_image`
   (≈ 1 800 checks) against generated PNGs and independent-encoder JPEGs.
3. **DONE (FuhGLCore F52 + `ui::WindowInput`)** — window text input (Unicode `char` callback),
   clipboard, cursor shapes, extended key set; `ui/window_input.hpp` translates the window's
   callbacks into UI events (modifiers, text, wheel, HiDPI pointer scale, clipboard, per-widget
   cursor via `Widget::cursorKind()`, `onUnhandled` hook for the 3D view). Limits: no IME /
   dead keys on X11/Wayland, Wayland text is US-layout only, X11 clipboard without INCR.
4. **Missing UI widgets** (list above), each with unit tests + a screenshot. **Done:** TreeView
   (`ui/tree_view.hpp`, scene-tree capable: lazy children, 100k rows, shown in the G41 screenshot).
   TabView, SplitView, PropertyGrid (`ui/containers.hpp`, `ui/property_grid.hpp`; `LineEdit` commits on blur).
   MenuBar + ContextMenu (`ui/menu.hpp`), TextArea (`ui/text_area.hpp`).
   **Done in the editor (2026-12):** in-UI file browser (assets tab: folders, Up, thumbnails).
   OS file drop DONE (FuhGLCore F53 `Window::setDropCallback`, `EditorApp::dropFiles`). **Open:** sub-menus, TextArea undo/wrap.
5. **DONE - new editor `tools/editor`** on Window + UI + renderer: menus, viewport (orbit/pick/
   gizmo), scene tree, inspector, undo/redo + shortcuts, asset browser tab (`.fasset`/glTF),
   MCP console (replaces the chat panel), log, `.fasset` save/open, glTF import / glb export,
   headless smoke test (`fuhglgraphics_editor_smoke`). **Added 2026-12:** file browser + image/model
   thumbnails, animation playback tab, Profiler tab (render-graph pass timings). OS file drop. UI translations (EN/DE). **Open:** see the usability gaps below.
6. **DONE - MCP overhaul** (phase 15): scene / world / simulation / weather / terrain-brush API on the
   commands (13b-13g, `sim_*`, `weather_*`, `sim_save/load`), `render_graph_info` profiler tool, in-editor
   console against the in-process catalog (the external-process client was dropped; LLM clients use
   `fuhglgraphics_mcp_server`).
7. **DONE - Qt removed** (2026-12): `tools/asset_creator`, `editor/gl_viewport_widget`,
   `FUHGLGRAPHICS_WITH_QT`, `.pro` files, the CI Qt jobs; docs: ASSET_CREATOR.md -> ../editor/overview.md.
   The Python reference MCP server moved to `tools/mcp_reference/`.

## Usability gaps found while writing the manual (2026-12)

Not bugs in the sense of crashes, but real friction listed in the [user guide](../editor/user-guide.md#limitations-and-gotchas):

- the tab row does not scroll or wrap: with the default split only about five of eight tabs are visible,
  so Console, Log and Catalog are reachable only after widening the tab panel;
- the 3D view is rendered full-window behind the panels, so the visible viewport is not the camera
  centre once a panel is widened;
- no rename, re-parenting, duplicate, multi-selection or copy / paste in the scene tree;
- no material / effect inspector (console only);
- *New scene*, *Open* and *Quit* never ask about unsaved changes; glTF import is not an undoable command;
- *Add > shape / light* does not select the new node and places every shape at `(0, 0.6, 0)`.

Fixed during the same pass: invisible path dialogs, water tools after `water_add_to_scene`, effect
stack surviving *New scene*.

## Planned shared content authoring for FuhGameEngine

FuhGameEngine owns the complete project and gameplay editor. FuhGlGraphics
supplies reusable catalog, generation previews, parameter validation and
undoable content commands for modular dungeons and standalone historical
objects. See the [procedural game asset track](../world/procedural-game-assets.md)
and [project roadmap](roadmap.md). No gameplay runtime dependency is introduced.
