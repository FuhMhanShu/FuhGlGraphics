# 7 — Build a scene in the editor

**Goal:** use `fuhglgraphics_editor` from the first click to a saved, lit, post-processed scene — and
finish with a generated world. About 30 minutes. Every step was run against the real editor; the
screenshots are real editor output (1920 x 1080).

You learn the three ways of working in the editor and how they fit together:

1. **Mouse and panels** — viewport, tree, gizmos, inspector,
2. **Console** — the MCP tools for everything the panels do not expose,
3. **Undo and log** — every edit, from either way, is one command.

Reference for everything used here: the [editor user guide](../editor/user-guide.md).

## Before you start

Build the editor (once) and start it:

```bash
cmake -S . -B build -DFUHGLGRAPHICS_BUILD_TOOLS=ON && cmake --build build
mkdir -p /tmp/editor-tutorial && cd /tmp/editor-tutorial     # files you save end up here
/path/to/build/tools/editor/fuhglgraphics_editor
```

It needs a window and OpenGL 3.3. You see the demo scene: a grey `ground`, a yellow `hero` box and a
`sun` light.

![The editor after start](../images/editor/editor_startup.png)

## Step 1 — Make the Console and Log tabs reachable

Look at the tab row on the right: only *Inspector, World, Assets, Animation, Profiler* (and a clipped
*Console*) fit; *Log* and *Catalog* are hidden. **Drag the thin divider** between the viewport and the
tab panel to the left until all tabs are visible. The scene is drawn behind the panels, so a wide panel covers
part of the viewport — you will pan the camera in the next step to keep your objects visible.

## Step 2 — Move around the viewport

| Do | Result |
|---|---|
| **left-drag** in the viewport | orbit |
| **right-drag** | pan |
| **wheel** | zoom |
| **left-click** the yellow cube | selects `hero` (tree highlights it, status bar says `picked hero`) |
| `F` (with the viewport focused) | frames the selection |

Click the cube, press `F`, then pan a little so the cube sits in the open area between the tree and
the tab panel. **Left-click empty space** to clear the selection. (Click into the viewport once so the
keyboard shortcuts reach it.)

## Step 3 — Add a box and place it

1. Menu **Add > Box**. Nothing seems to happen — the new box appears at `(0, 0.6, 0)`, *inside* the
   `hero` cube.
2. In the **scene tree**, click `box` (new nodes are not selected automatically). The **Inspector**
   shows `Name: box` and its Transform.
3. Click the **Position X** field, type `-1.5`, press **Enter**. The box jumps out of the hero.

![Selected box with its translate gizmo](../images/editor/editor_gizmo_translate.png)

Now use the gizmo. With the viewport focused press `W` (translate), `E` (rotate), `R` (scale) and
**drag one of the handles**. When you let go, look at the **Log** tab: one line `do setTransform` per
drag or per inspector edit — a whole drag is a single undo step.

![The rotate gizmo](../images/editor/editor_gizmo_rotate.png)

Type a rotation in the Inspector too: **Rotation Y = 45** (degrees).

## Step 4 — Give it a material (console)

You can also use the **Material** section of the Inspector (pick a *Preset* or change the numbers). Here the console does the same with one line. Open the **Console** tab, click the input line
at the bottom and enter:

```text
scene_set_material {"name":"box","albedo":[0.9,0.15,0.1],"metallic":0.9,"roughness":0.25}
```

The output shows `{"mesh":0,"node":"box","undoable":true}`. The box is now a glossy, dark red metal.
(A very metallic surface looks dark without a bright environment — try `"metallic":0.3` if you prefer.)

![Console and the red box](../images/editor/editor_console.png)

Try `help` and `tools`, then inspect what you made:

```text
scene_inspect {"name":"box"}
scene_find {"component":"light"}
```

## Step 5 — Add and tune a light

1. **Add > Point light** creates `point_light` (again not selected).
2. Click `point_light` in the tree. The Inspector now has a **Light** section.
3. Set **Position** to `-1, 2.5, 2`, **Intensity** to `20` and give it a warm **Color**
   (`1 0.9 0.7`; the swatch next to the fields shows the result). **Range** limits how far it reaches.

![A point light in the Inspector](../images/editor/editor_light_inspector.png)

A light shows up in the viewport as a small marker; select it to see its gizmo and move it by dragging.

## Step 6 — Turn on bloom (console)

Effects live on the scene's root effect stack:

```text
scene_set_effect {"effect":"bloom","enabled":true}
scene_set_effect_param {"param":"bloomStrength","value":0.9}
render_set_param {"name":"exposure","value":1.2}
```

The first two are undoable commands; `render_set_param` is not. Open the **Profiler** tab: a `bloom`
pass is now listed with its CPU and GPU time. (On a software OpenGL stack the milliseconds are huge;
on a GPU they are small — the *relative* sizes are what matters.)

![Profiler tab with the bloom pass](../images/editor/editor_profiler.png)

## Step 7 — Undo, redo and the log

Press **Ctrl+Z** a few times: first the bloom parameter, then the bloom effect, then your light edits
and the light itself, then the material... each press shows `undo <command>` in the **Log** tab and the scene steps backwards.
**Ctrl+Y** (or Ctrl+Shift+Z) brings it forward again. **Edit > Undo / Redo** do the same and are
greyed out at the ends of the history.

The console sees the same history:

```text
command_log {"limit":5}
command_undo {}
command_redo {}
```

![The Log tab](../images/editor/editor_log.png)

> Not everything is undoable: `render_set_param`, camera moves and animation playback are not
> commands, and **New scene / Open** wipe the history.

## Step 8 — Save, close, reopen

1. Press **Ctrl+S**. The scene is untitled, so the **Save as** dialog appears. Type `tutorial.fasset`
   and press **Enter**. The window title loses the `*` and the Log says `saved ...` with the path.

   ![The save dialog](../images/editor/editor_save_dialog.png)

2. Press **Ctrl+N** (no confirmation — the document is already saved). You get the demo scene again,
   without your box, light and bloom: a new scene also resets the effect settings.
3. Press **Ctrl+O**, type `tutorial.fasset`, press **Enter**. Your box, light and effects are back.
4. Open the **Assets** tab: it lists the folder of the project — `tutorial.fasset` is there; select it
   to see a thumbnail rendered from the scene, double-click it to open it.

![Assets tab](../images/editor/editor_assets.png)

`tutorial.fasset` is plain JSON. The procedural box and the lights are stored as specs, so the file is
self-contained. (Imported glTF meshes are *not* — see Step 9.)

## Step 9 — Export to glTF and import again

1. **File > Export glTF (.glb)...**, type `scene.glb`, **Enter**. The Log reports
   `exported scene.glb (0 mesh-less entries skipped)`.
2. **Ctrl+N**, then **File > Import glTF...**, type `scene.glb`, Enter. The exported scene appears as
   an extra subtree under the root (select a node first to import below it).
3. The same works by double-clicking a `.glb` in the **Assets** tab or by **dropping the file onto the
   editor window**.

Imports are not an undoable command — delete the imported root node instead. If you have a model with
animation clips (any `.glb`), import it and open the **Animation** tab: pick a clip and press
**Play**; **Pause** and **Stop** (Stop restores the rest pose).

![Animation tab](../images/editor/editor_animation.png)

> A saved `.fasset` stores imported glTF meshes only as `mesh: null`; after reopening such a project,
> import the model again.

## Step 10 — Generate a world

Press **Ctrl+N** and run in the console:

```text
procedural_worldgen {"mode":"landscape","attach":true,"name":"world","seed":7,"terrainGrid":96,"worldSize":120,"treeCount":120,"rockCount":30}
```

After a moment the result shows the generated counts and `"worldHash":"88e7d69b48b0c041"` — the same
seed and parameters always give the same world. Click `world` in the tree, then **scroll the wheel
outwards** (the camera starts 8 units away) and orbit with the left mouse button until you see the
landscape.

![A generated world in the editor](../images/editor/editor_world.png)

Generation is one undoable command: **Ctrl+Z** removes the whole world again. Details of the
parameters: [Tutorial 4](04-generate-a-world.md) and [World generation](../editor/world-generation.md).

## Step 11 — Screenshots from the command line

The same editor renders headless; handy for documentation and CI:

```bash
FUHGL_BACKEND=surfaceless /path/to/fuhglgraphics_editor tutorial.fasset \
    --screenshot out.png --frames 30 --select box --width 1920 --height 1080 --lang de
```

`--lang de` gives the German UI (menus *Datei, Bearbeiten, Hinzufügen, Ansicht*); you can also switch
at any time under **View > English / Deutsch**.

![German UI](../images/editor/editor_german.png)

## What you learned

- navigation (left orbit, right/middle pan, wheel zoom, click to pick, `F`),
- creating and editing nodes by mouse, inspector and console — all as undoable commands,
- materials and effects through the console,
- saving and reopening `.fasset`, exporting and importing `.glb`,
- generating a world,
- the gotchas: new nodes are not selected, imported meshes are not saved, New/Open/Quit do not ask.

## Where next

- [Editor user guide](../editor/user-guide.md) — every menu, shortcut and panel
- [Console cookbook](../editor/console-cookbook.md) — more recipes
- [Tutorial 6: control the engine with AI](06-control-with-ai.md) — the same tools from an AI client
- [Extending the editor](../editor/extending.md) — add your own menu item, field or tool
