# Editor user guide

The complete manual for `fuhglgraphics_editor`: every panel, menu, shortcut and mouse gesture, with
the exact behaviour of the current code. New to the editor? Do
[Tutorial 7](../tutorials/07-editor.md) first, then keep this page as the reference.

Contents: [Start](#start-the-editor) · [Window layout](#window-layout) · [Viewport](#viewport) ·
[Gizmos](#gizmos) · [Scene tree](#scene-tree) · [Inspector](#inspector) · [Menus](#menus) ·
[Shortcuts](#shortcuts-at-a-glance) · [Assets](#assets-tab) · [Animation](#animation-tab) ·
[Profiler](#profiler-tab) · [Console](#console-tab) · [Log](#log-tab) · [Files](#files-and-formats) ·
[Undo / redo](#undo-and-redo) · [Language](#language) · [Headless](#headless-screenshots) ·
[Limitations](#limitations-and-gotchas)

## Why does it exist?

Code builds scenes reproducibly; the editor is where you look at them, place things, try values and
inspect what the renderer does. It is deliberately thin: **every change is a command** on the same
`CommandStack` that the MCP tools and external AI clients use (`AI -> MCP -> Command -> Engine`), so a
manual edit and a scripted edit are indistinguishable, undoable and logged.

## Start the editor

```bash
cmake -S . -B build -DFUHGLGRAPHICS_BUILD_TOOLS=ON && cmake --build build
./build/tools/editor/fuhglgraphics_editor                 # demo scene
./build/tools/editor/fuhglgraphics_editor scene.fasset    # open a project
```

| Option | Meaning |
|---|---|
| `scene.fasset` (positional) | project to open at start; a failure is shown in the Log tab (interactive) or exits 1 (headless) |
| `--width W --height H` | window size, default 1600 x 900 |
| `--lang en\|de` | UI language at start (anything else exits 2) |
| `--screenshot out.png` | headless mode: render, write a PNG, exit ([details](#headless-screenshots)) |
| `--frames N` | frames rendered before the screenshot (default 8) |
| `--select NODE` | select a node (name path) before the screenshot |

The editor needs an OpenGL 3.3 context; without one it prints a message and exits with code 2.
A new or empty start always contains a small **demo scene**: a `ground` quad, a `hero` box and a `sun`
directional light.

## Window layout

![The editor right after start](../images/editor/editor_startup.png)

| Area | What it is |
|---|---|
| **Menu bar** (top) | File, Edit, Add, View |
| **Scene** panel (left, 20 %) | the node tree |
| **Viewport** (centre) | the 3D view of the document |
| **Tab panel** (right) | Inspector, World, Assets, Animation, Profiler, Console, Log, Catalog, Effects |
| **Status bar** (bottom) | the last message: `picked hero`, `gizmo x`, `saved ...`, errors |

The window title is `<project name> - FuhGlGraphics Editor`, with a leading `* ` while there are
unsaved changes.

**Resizing the panels.** The dividers between the panels can be dragged. Do this at the start: with the
default proportions the tab row only fits about five tabs (at 1920 px wide: *Inspector, World, Assets,
Animation, Profiler* and a clipped *Console*), so **Log** and **Catalog** are hidden and **Console** is
hard to read until you drag the divider between viewport and tab panel to the left. A wider panel
shows all eight tabs.

![Wide tab panel showing all tabs](../images/editor/editor_menu_file.png)

The 3D scene is rendered over the **whole window** and the panels are drawn on top of it. A wide tab
panel therefore *covers* part of the scene; if an object ends up under a panel, pan the camera
(right mouse drag) until it is in the open area.

## Viewport

| Gesture | Action |
|---|---|
| left click (no drag) | **pick** the node under the cursor and select it; clicking empty space clears the selection |
| left drag | **orbit** around the target point (yaw / pitch; pitch is limited to about +-86 degrees) |
| right or middle drag | **pan** the target point sideways and up/down |
| mouse wheel | **zoom** (distance x 0.9 / x 1.1 per notch, between 1 and 500 units) |
| `F` | focus the selected node (distance about 5 units) |
| `Del` | delete the selected node |
| `W` / `E` / `R` | gizmo mode translate / rotate / scale |

Notes:

- Keys such as `F`, `Del`, `W`, `E`, `R` only work while the **viewport has the focus** (click into it
  once). `Ctrl+...` shortcuts work everywhere.
- A press counts as a click, not as an orbit, when the mouse moved 3 pixels or less.
- Picking uses the CPU triangles of the mesh, so only nodes with a mesh can be picked. Shapes made by
  the editor, the MCP tools and loaded `.fasset` files keep their triangles for this.
- **View > Reset camera** restores the start view (target `0,1,0`, distance 8).
- The camera is an orbit camera with a 55 degree vertical field of view; it is editor state and is not
  saved in the project.

## Gizmos

The selected node shows a manipulator that keeps a constant on-screen size. **Left-drag a part** of it
(not the empty space) to edit the node live.

![Gizmo on the selected box](../images/editor/editor_gizmo_translate.png)

| Mode | Key | Parts |
|---|---|---|
| Translate | `W` | three axis arrows and a centre cube |
| Rotate | `E` | three rings |
| Scale | `R` | axis handles |

While you drag, the node follows the mouse. When you **release**, exactly **one** `setTransform`
command is pushed with the start state captured at the beginning of the drag, so one `Ctrl+Z` undoes
the whole drag. A click on the gizmo that does not hit a part behaves like a normal viewport click.

The gizmo exists only in the editor; it is never serialized and never appears in the scene tree.

## Scene tree

The left panel lists the scene graph: the root is shown as **Scene**, children are indented, groups
fold with the small arrow.

- **Click** selects a node (the viewport gizmo and the Inspector follow); selecting a node in the
  viewport highlights it in the tree.
- The tree keeps its expansion state when the scene changes.
- Nodes are addressed by their **name path** (`parent/child`); a name that exists twice resolves to the
  first match.
- There is **no rename, no drag-and-drop re-parenting and no multi-selection** in the UI. Create nodes
  under a parent with *Add > Empty node* (it becomes a child of the current selection) or from the
  console with the `parent` argument of `scene_add_node` / `scene_add_shape`.

## Inspector

![Inspector with a light selected](../images/editor/editor_light_inspector.png)

| Section | Fields |
|---|---|
| **Node** | Name (read-only) |
| **Transform** | Position (x, y, z), Rotation (degrees: x = pitch, y = yaw, z = roll), Scale (x, y, z) |
| **Light** (light nodes only) | Color (r, g, b + swatch), Intensity (0 .. 10000), Range (0 .. 10000; not shown for directional lights) |
| **Mesh** (mesh nodes only) | Entries: number of mesh entries (read-only) |
| **Material** (mesh nodes only) | Preset (Wood, Stone, Plastic (red), Iron, Gold, Rubber, Glow), Color, Metallic (0..1), Roughness (0..1), Ambient occlusion (0..1), Emissive (r, g, b; values above 1 glow), Texture file, Normal map file (path of a PNG/JPEG; empty or `none` removes it). *Mesh entry* appears when the node has several mesh entries and picks the one the rows edit |

Editing: click a field, type a number, press **Enter** (or click elsewhere — leaving a changed field
commits it). Non-numeric input is ignored. Values show up to four decimals.

- Every commit is one command (`setTransform`, `edit light` or `setMaterial`) and shows up in the Log.
- A field you are typing in is never overwritten by live updates (for example while a gizmo or an
  animation changes the node).
- Rotation is shown as Euler angles converted from the stored quaternion (`editor/transform_math.hpp`);
  entering a rotation stores the matching quaternion. Near 90 degrees pitch the three angles are not
  unique, which is a property of Euler angles, not a bug.
- **Material** rows and presets use the same `SetMaterialCommand` as the console tool `scene_set_material`: one edit,
  one undo step; a preset sets color, metallic, roughness, occlusion and glow together. An entry that uses an explicit
  preset material (`MeshEntry::material`) ignores these values and its texture rows are hidden. **Texture file** / **Normal map file** use `SetTextureCommand` (the console tool `scene_set_texture`): one undo step, an unreadable file is refused and logged.
- **Effects** are switched in the **Effects tab** (below); the console tools `scene_set_effect` and
  `scene_set_effect_param` do the same ([cookbook](console-cookbook.md), [Materials](materials.md)).

## Menus

### File

| Item | Shortcut | Behaviour |
|---|---|---|
| New scene | `Ctrl+N` | replaces the document with the demo scene and clears the undo history. **There is no "save changes?" prompt.** |
| Open... | `Ctrl+O` | asks for a `.fasset` path in a dialog |
| Save | `Ctrl+S` | writes to the current path; an untitled document opens *Save as* first |
| Save as... | | path dialog (default `scene.fasset`, or the current path) |
| Import glTF... | | path dialog for a `.glb` / `.gltf`; the model becomes a child of the **selected node** (or of the root) |
| Export glTF (.glb)... | | writes the scene as a binary glTF; the Log reports how many mesh-less entries were skipped |
| Quit | `Ctrl+Q` | closes immediately, **without** a "save changes?" prompt |

![The File menu](../images/editor/editor_menu_file.png)

**Path dialogs** are small floating panels with a text field, **OK** and **Cancel**. `Enter` in the
field equals OK; an empty path does nothing; errors are written to the Log (`open failed: ...`).
Paths are relative to the working directory the editor was started from.

![Save-as dialog](../images/editor/editor_save_dialog.png)

### Edit

| Item | Shortcut | Behaviour |
|---|---|---|
| Undo | `Ctrl+Z` | greyed out when there is nothing to undo |
| Redo | `Ctrl+Y` or `Ctrl+Shift+Z` | greyed out when there is nothing to redo |
| Delete selected | `Del` (viewport) | greyed out without a selection |

### Add

| Item | Creates |
|---|---|
| Empty node | a node named `node` under the current selection; **selected afterwards** |
| Box / Sphere / Quad / Cylinder / Cone / Torus | a shape named like the item at position `(0, 0.6, 0)` |
| CSG shape | a node built from the recipe of the **World > CSG** tab |
| Generate world... / Weather... | opens the matching inner tab of the **World** tab |
| Asset from catalog... | opens the **Catalog** tab |
| Effects... | opens the **Effects** tab |
| Point / Directional / Spot light | a light named `point_light` / `directional_light` / `spot_light` with default parameters |

Shapes and lights added from this menu are **not selected automatically** — click them in the tree or
the viewport. A new shape appears at `(0, 0.6, 0)`, which is exactly where the demo `hero` box stands,
so move it first (see the tutorial). The `sphere` is meshed from a signed-distance field, so its
surface is visibly faceted.

### View

| Item | Shortcut |
|---|---|
| Focus selected | `F` |
| Reset camera | |
| Gizmo: translate / rotate / scale | `W` / `E` / `R` |
| English, Deutsch | switch the UI language |

## Shortcuts at a glance

| Key | Action | Works |
|---|---|---|
| `Ctrl+N` / `O` / `S` / `Q` | new / open / save / quit | everywhere |
| `Ctrl+Z` | undo | everywhere |
| `Ctrl+Y`, `Ctrl+Shift+Z` | redo | everywhere |
| `W` `E` `R` | gizmo translate / rotate / scale | viewport focused |
| `F` | focus selection | viewport focused |
| `Del` | delete selection | viewport focused |
| `Enter` | commit an inspector field / console line / dialog | in the field |
| `Tab` | move focus between fields | UI |

Undo and redo drop the keyboard focus from a text field first, so an edit you were in the middle of
typing is discarded instead of being re-applied.

## World tab

CSG recipes, world generator with humans and creatures, weather, ambient life and the live simulation: see
[World generation, CSG, weather and life](world-generation.md).

## Catalog tab

Props (medieval, antique, modern), dungeon and cave levels from the [generator catalog](../world/asset-catalog.md).
Pick the **Generator**, the **Kind** and a **Seed**; the rows below are the parameters of that generator with their
ranges and defaults (they come from the catalog itself, so new parameters appear here without editor changes).
The line under the rows says `ok: <type>` or why the values are refused (nothing is clamped silently).

| Button | Does |
|---|---|
| Live preview (checkbox) | draws the current definition in the viewport 0.2 s after the last change; it is **not** in the scene tree and has no undo step. Invalid values show no preview |
| Create | generates the asset and adds it as **one group node** (`prop_medieval_chest`, children `mesh` ...), selects it and frames the camera; **one** `Ctrl+Z` removes it |
| New seed | picks a random seed |
| Defaults | resets all parameters of the generator |
| Save .fgasset | writes the definition into the folder of the Assets tab; the [asset pipeline](../developer/asset-pipeline.md) imports it |

The preview disappears when you press *Create* (the real asset stands there) or switch to another tab; the camera frames
it when you change generator or kind.

The tab is one of the last ones (index 7 for `--tab`) so the tab numbers of the other tabs stay the same.

## Effects tab

Switches for the renderer effects of the scene (the effect stack of the root node), grouped by what they do:
**Look** (tonemap, bloom, vignette, comic look, depth of field ...), **Light and shadows**, **Air and weather**,
**World and surfaces** and **Quality and speed** (the last two are collapsed). Under each switch sit the main
parameters of that effect (for example Bloom: threshold, strength, radius). Effects that the graphics driver cannot
run (they need OpenGL 4.3) are not listed; *Msaa* is fixed when the window is created and has no switch.

The first row, **Look (preset)**, applies a ready-made combination in one step: Clean, Cinematic, Comic, Dreamy,
Rainy day, Foggy morning, Golden hour, Horror night, Retro. A look first resets everything that looks can touch (the
switches and values of the look effects: tonemap, bloom, comic, fog, wetness, atmosphere ...) and then sets its own, so
you can try one look after another without them piling up. Shadow quality, anti-aliasing, water and the other effects
stay as they are. Fine-tune with the rows below afterwards. The list comes from the engine
(`render_list_looks`), see [Looks](../world/effect-looks.md).

Every switch and every value is one undoable command, the same as `scene_set_effect` / `scene_set_effect_param`:
`Ctrl+Z` takes it back, the rows follow undo, redo and console changes. `Add > Effects...` opens the tab. It is
index 8 for `--tab`.

## Assets tab

A file browser for the folder of the current project (the working directory for an untitled one).

- Shows **folders first**, then files of the supported types: `.fasset`, `.fgasset`, `.glb`, `.gltf`, `.png`,
  `.jpg`. Hidden entries (starting with `.`) are skipped. Folders are shown as `[name]`.
- **Up** goes to the parent folder, **Refresh** rescans and clears the thumbnail cache. The current
  folder is printed next to the buttons. When the project path changes (open / save as), the browser
  jumps to the project folder.
- **Click** an entry for a 128 px **thumbnail** below the list: images are decoded, `.glb`/`.gltf`
  models, `.fasset` scenes and `.fgasset` generated assets are rendered by a small private renderer. Thumbnails are cached per
  path.
- **Double-click**: enters a folder, opens a `.fasset`, imports a `.glb`/`.gltf` (under the selection),
  adds a `.fgasset` (see below). Images do nothing on double-click.
- Under the thumbnail: **As texture** and **As normal map** put the selected image on the selected mesh (current mesh
  entry), **No texture** removes the colour texture. Each is one undo step.

![Assets tab](../images/editor/editor_assets.png)

**Drag and drop:** dropping files onto the editor window opens the first `.fasset` (one scene per
drop) and imports every `.glb` / `.gltf` under the selection; other types are ignored and noted in the
Log. A dropped `.fgasset` is added like a double-click. A dropped `.png` / `.jpg` becomes the colour texture of the selected mesh. Supported where the window backend implements file drop (Win32, X11 XDND, Cocoa).

## Animation tab

Plays the animation clips of **imported glTF assets**.

![Animation tab playing a clip](../images/editor/editor_animation.png)

- The list shows the clip names of all imported assets (sorted, unique); with none it reads *no clips
  (import a glTF with animations)*.
- **Play** (or double-click a clip) starts the selected clip on every imported asset that has it;
  assets without it stop. The label shows `playing <clip>  t = <seconds> s`.
- **Pause** toggles pause, **Stop** ends playback and **restores the rest pose** captured when playback
  started.
- The pose is runtime state: animating moves the nodes without creating undo commands, and the
  skinning data (CPU and GPU) is updated each frame. Save a project while stopped if you want the rest
  pose in the file.

## Profiler tab

![Profiler tab](../images/editor/editor_profiler.png)

A text report, refreshed twice a second:

- frame time and resolution,
- one line per render-graph pass with **CPU ms** and **GPU ms** (feedback passes such as TAA are
  marked) and a total,
- graph VRAM (owned vs. allocated with aliasing, and the number of undeclared reads),
- temporal state (frame counter, history validity, last reset, cuts) and clustered-lighting state.

The numbers come from the live renderer; the same data is available as JSON with the console tool
`render_graph_info`. Which passes appear depends on the enabled effects (enabling `bloom` adds a
`bloom` line). Treat absolute timings as machine-specific; on a software GL stack they are far above
real hardware values.

## Console tab

![Console tab](../images/editor/editor_console.png)

A command line on the **in-process MCP catalog**: the same 57 tools an external AI client sees, running
on your document.

```text
help                  short help
tools                 list all tool names
<tool> {json}         call a tool, e.g.  scene_add_shape {"shape":"box","name":"crate"}
```

- Type the line into the bottom field and press **Enter**. A leading `/` is ignored. The call and its
  JSON result (or `error: ...`) are appended to the output; the last 1000 lines are kept.
- Arguments are one JSON object; a tool without arguments can be called bare (`render_graph_info`).
- Errors are plain text: `unknown tool (try 'tools')`, `bad JSON: ...`, `error: node not found: x`.
- Edits made through scene tools are **commands**: `Ctrl+Z` and `command_undo` undo them, and they show
  in the Log.
- The console binds scene, effects, water, commands, the GL mesh resolvers, the renderer snapshot and the
  document's simulation. `sim_*` tools answer `simulation not started: call sim_init first` until **`sim_init`**
  has built the grid on a generated world (`New` / `Open` reset it). `weather_*` works on the **Weather node** of the
  scene (World tab) and says so when there is none. `asset_*` tools are **not bound** and answer
  `no open asset database in host`.
- `scene_select` keeps a *tool* selection for scripting; it is **independent** of the selection in the
  tree and viewport.
- `render_set_effect`, `render_set_param(s)` and `render_get_settings` operate on the **root effect
  stack** of the scene (saved in the `.fasset`, applied every frame) but are **not undoable**; use
  `scene_set_effect` / `scene_set_effect_param` for undoable changes.

Many ready-to-use lines are in the [console cookbook](console-cookbook.md); the full tool table is in
[Automation](automation.md).

## Log tab

![Log tab](../images/editor/editor_log.png)

Every command execution is listed as `do <command>`, `undo <command>` or `redo <command>` (failures
append `FAILED: <reason>`), mixed with editor messages (`added box`, `opened ...`, `saved ...`,
`import failed: ...`). The last 500 lines are kept. The structured version of the same data is the
console tool `command_log`.

## Files and formats

| Format | In | Out | Notes |
|---|---|---|---|
| `.fasset` | Open, drop, double-click, command line | Save, Save as | JSON: node hierarchy with TRS, mesh specs, materials, lights, per-node effect settings |
| `.glb` / `.gltf` | Import, drop, double-click | Export (`.glb` only) | import keeps skins and clips; export writes meshes that have CPU mesh data and reports skipped entries |
| `.fgasset` | Double-click, drop | Catalog tab *Save .fgasset* | a definition of the [generator catalog](../world/asset-catalog.md): the editor generates it and adds **one group node** under the scene root, named after the file (`wooden chest.fgasset` → `wooden_chest`, `_2` ... when taken), selected, **one undo step**. A broken file is refused with the catalog's message and changes nothing |
| `.png` / `.jpg` | Assets thumbnail only | | |

**What a saved project contains.** Procedural shapes (box, quad, sphere, demo scene,
`scene_add_shape`) are stored as *specs* and rebuilt on load. **glTF-imported meshes are stored as
`mesh: null`** — after reopening you must import the model again (the node transforms stay). Camera
position, selection and panel layout are not stored.

## Undo and redo

All edits go through one `CommandStack`:

- gizmo drag (one command per drag), inspector field commit, *Add* menu, delete, and the scene,
  material, effect, terrain and world-generation tools called from the console,
- **New scene** and **Open** replace the document and **clear the undo history**,
- **Import glTF is not undoable** (it is not a command; the Log shows `imported ...` but no `do`
  line). To remove an import, delete its root node — that delete is undoable,
- animation playback and the camera are not undoable.

`command_log` returns `canUndo`, `canRedo`, the stack `depth` and the latest entries. The log can be
replayed as JSON (`SceneEditor::replay`), which is how scripted edits are reproducible; see
[Scene editor](scene-editor.md) and [concepts: editor](../concepts/editor.md).

## Language

**View > English / Deutsch** (or `--lang en|de`) re-texts the UI in place. Translated: menus, menu
items, the *Scene* panel title, the tab titles *Inspector / Console / Log*, the buttons *Up / Refresh /
Play / Stop*, the dialog titles and a few messages. Inspector field labels, log lines and tool output
stay English. The table is `src/ui/i18n.cpp`; a string without an entry falls back to English.

![German UI](../images/editor/editor_german.png)

## Headless screenshots

```bash
FUHGL_BACKEND=surfaceless ./build/tools/editor/fuhglgraphics_editor scene.fasset \
    --screenshot out.png --frames 30 --select hero --width 1920 --height 1080 --lang de
```

Renders N frames of the full editor UI (so the scene tree, inspector and gizmo are in the image),
writes a PNG and exits. Without a GL context it exits with code 2. More frames let temporal effects
(TAA, bloom history) settle; 30 is a good default.

Extra flags for screenshots: `--world-tab N` shows an inner World tab (0 CSG, 1 Generate, 2 Weather, 3 Life,
4 Simulation) and `--sim-seconds S` starts the simulation on the newest generated world, sets three fires and
runs `S` simulated seconds before the picture is taken. `--focus bridge|road` aims the camera at the first bridge or road of the world node named `world`, `--orbit dist,yawDeg,pitchDeg` then sets the orbit.

## Limitations and gotchas

- Default panel proportions hide the **Console** and **Log** tabs on common window sizes — drag the
  divider ([Window layout](#window-layout)).
- No rename, re-parenting, duplicate, multi-selection, copy / paste or prefabs in the UI.
- Textures: only colour texture and normal map, one image file each (no height map, no tiling settings).
- World generation blocks the UI while it runs; worlds and their populations are not saved in `.fasset`.
- glTF import is not an undoable command.
- No confirmation before *New scene*, *Open* or *Quit* discards unsaved changes.
- glTF meshes are not embedded in `.fasset`.
- The demo scene is created on every *New scene*; there is no truly empty document in the UI (delete
  the three nodes if you need one).
- Camera and layout are not persisted.

See the [roadmap](../project/editor-roadmap.md) for planned work.

## Related systems

[Tutorial 7: the editor](../tutorials/07-editor.md) · [Console cookbook](console-cookbook.md) ·
[Extending the editor](extending.md) · [Overview](overview.md) · [Inspector](inspector.md) ·
[Automation](automation.md) · [Command system](../concepts/editor.md)

## Source / Implementation

`tools/editor/editor_app.*` (menus, panels, dialogs, console), `tools/editor/viewport_view.*` (camera,
picking, shortcuts), `tools/editor/asset_thumbnailer.*`, `tools/editor/profiler.*`,
`include/fuhglgraphics/editor/` (`EditorDocument`, `GizmoOverlay`, `transform_math`),
`src/ui/i18n.cpp`. Behaviour is covered by `tests/test_editor_document.cpp` and
`tools/editor/editor_smoke.cpp`.
