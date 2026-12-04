# Editor 2.0 + MCP overhaul — Qt-free roadmap (in progress: commands/MCP + image decoding done; window/UI/editor not started)

Decision (2026-11): the editor and the MCP tooling are rebuilt on the engine's own stack —
`fuhgl::Window` (FuhGLCore) + the G41 2D UI (`include/fuhglgraphics/ui/`) + the deferred
renderer. **All Qt bindings are removed.** This document records the inventory and the
planned order; the infrastructure steps (1, 2, partly 6) are done, the window/UI/editor steps (3–5, 7) are open.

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

- FuhGLCore window: Unicode text input (char callback), clipboard, cursor shapes, DPI scale.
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
3. **FuhGLCore window**: text input, clipboard, cursor shapes (FuhGLCore PR first, feature macro
   in FuhGlGraphics like F48/F49).
4. **Missing UI widgets** (list above), each with unit tests + a screenshot.
5. **New editor `tools/editor`** on Window + UI + renderer: viewport, scene tree, inspector,
   asset browser (AssetDatabase), chat/MCP panel, profiler/graph views (A1).
6. **MCP overhaul** (phase 15) — **PARTIAL**: scene / simulation / terrain / weather API on
   the commands is done (13b–13g: `scene_*`, `command_*`, `sim_*` incl. save/load,
   `terrain_query/brush`, `weather_get/set`, 41 tools). Open: `world_*` namespace,
   `scene_find/select/inspect/query`, `editor_*`, render-graph tool, MCP client inside the
   editor.
7. **Remove Qt**: asset creator, Qt viewport, `FUHGLGRAPHICS_WITH_QT`, `.pro` files, CI Qt job;
   docs (ASSET_CREATOR.md → editor docs).
