# Console cookbook

Copy-paste recipes for the editor's **Console** tab. Every line on this page was executed against the
real editor (`EditorApp::runCommand`) and the shown results are real output (long results are
shortened with `...`). For the console itself see the [user guide](user-guide.md#console-tab); for the
complete tool table see [Automation](automation.md).

Syntax: `<tool> {json}` — one JSON object, strict JSON (double quotes, no trailing commas). Vectors are
arrays: `[x,y,z]`; rotations are **quaternions** `[x,y,z,w]`; colours are `[r,g,b]` in 0..1.

> Console edits are commands: `Ctrl+Z` (or `command_undo`) takes them back. Exceptions are called out
> as *not undoable*.

## Build a scene

```text
scene_add_shape {"shape":"box","name":"crate","translation":[-2,0.5,0],"color":[0.6,0.4,0.2],"halfExtents":[0.5,0.5,0.5]}
  -> {"attached":true,"node":"crate"}
scene_add_shape {"shape":"sphere","name":"ball","radius":0.5,"translation":[0,0.5,2]}
scene_add_shape {"shape":"quad","name":"floor2","halfSize":3,"translation":[0,0.01,6]}
scene_add_node {"name":"group","translation":[5,0,0]}
scene_add_shape {"shape":"box","name":"child","parent":"group"}
```

- `shape` is `box`, `quad` or `sphere`; anything else answers `error: unknown shape: cone (box|quad|sphere)`.
- `parent` is a node name; omit it for the root. Shapes added from the console are **not selected**.
- A `sphere` is meshed from a signed-distance field and looks faceted ([limitation](user-guide.md#menus)).

## Lights

```text
scene_add_light {"type":"spot","name":"spot","translation":[0,4,0],"direction":[0,-1,0],"coneOuterDeg":35,"intensity":60}
  -> {"node":"spot","type":"spot"}
scene_add_light {"type":"point","name":"lamp","translation":[-2,1.5,1],"color":[0.3,0.5,1.0],"intensity":40,"range":8}
```

`type` is `directional`, `point` or `spot`. Afterwards select the light in the tree to tweak colour,
intensity and range in the Inspector.

## Transform and material

```text
scene_set_trs {"name":"box","translation":[1.5,0.6,0],"rotation":[0,0.3826834,0,0.9238795]}
  -> {"node":"box","rotation":[0,0.38268...,0,0.92387...],"scale":[1,1,1],"translation":[1.5,0.6...,0]}
scene_set_material {"name":"box","albedo":[0.9,0.15,0.1],"metallic":0.9,"roughness":0.25}
  -> {"mesh":0,"node":"box","undoable":true}
scene_set_material {"name":"crate","emissive":[0.2,0.0,0.0]}
scene_set_texture {"name":"crate","path":"textures/wood.png"}
```

The rotation above is 45 degrees about Y. `scene_set_material` takes any subset of `albedo`, `metallic`,
`roughness`, `ao`, `emissive`; `mesh` (index) selects one entry of a multi-mesh node (default 0). More in
[Materials](materials.md).

## Find, inspect, delete

```text
scene_list_nodes {}                       the whole tree with TRS
scene_find {"component":"light"}
  -> {"count":2,"nodes":[{"components":["light"],"depth":1,"name":"sun","path":"root/sun","position":[0,0,0]}, ...],"total":2}
scene_find {"nameContains":"c"}           substring match, includes bounds
scene_inspect {"name":"box"}              TRS, world bounds, components, material values
scene_query {}                            node count, depth, component counts, world bounds
scene_remove_node {"name":"ball"}         removes the node and its subtree (undoable)
```

`scene_find` also filters by `under`, `minDepth` / `maxDepth`, `center` + `radius`, `boxMin` /
`boxMax` and takes a `limit`.

> `scene_select` keeps a *tool* selection (paths such as `root/crate`) for scripting. It does **not**
> change the selection in the tree and viewport.

## Undo, redo, audit

```text
command_log {"limit":3}
  -> {"canRedo":false,"canUndo":true,"depth":11,"entries":[{"action":"execute","command":"setMaterial","err":"","ok":true,"sequence":8}, ...]}
command_undo {}      -> {"canRedo":true,"depth":10,"undone":true}
command_redo {}      -> {"canUndo":true,"depth":11,"redone":true}
```

## Effects and render settings

```text
render_list_effects {}                    all effects with enabled / supported (34 names, e.g. "bloom", "SSAO", "TAA")
scene_set_effect {"effect":"bloom","enabled":true}
  -> {"effect":"bloom","enabled":true,"node":"root","undoable":true}
scene_set_effect_param {"param":"bloomStrength","value":0.9}
  -> {"node":"root","param":"bloomStrength","undoable":true}
scene_set_effect {"effect":"nonsense"}    -> error: unknown effect: nonsense
render_list_looks {}                      the looks (presets) with title, description, effects and values
scene_apply_look {"look":"comic"}         one undo step; resets what looks touch, then sets the look
  -> {"look":"comic","node":"root","undoable":true}
scene_apply_look {"look":"nope"}          -> error: applyLook: unknown look 'nope'
```

The `render_*` tools write to the same root effect stack, but are **not undoable**:

```text
render_set_param {"name":"exposure","value":1.2}
render_set_params {"params":{"exposure":1.0,"bloomThreshold":0.8}}
render_get_settings {}                    effect list + every parameter (long)
render_graph_info {}                      passes, order, VRAM, timings (same data as the Profiler tab)
```

Effect names are case-sensitive as listed by `render_list_effects` (`bloom`, `SSAO`, `CSM shadows`).
Effect settings are saved in the `.fasset` of the node that carries them, usually the root.

## Procedural content

These tools generate meshes; `"attach":true` adds the result to the scene as a node.

```text
procedural_house {"seed":4,"name":"hh","fitDoors":false,"fitWindows":false,"furnish":false,"attach":true}   # empty shell + slot list
house_fit {"house":"hh","part":"window","index":0}                                                       # put a window into slot 0
procedural_sdf {"primitive":"mandelbulb","attach":true,"name":"fractal","resolution":48,"size":2,"translation":[0,1.5,-3]}
  -> {"attached":true,"boundsMax":[1,1,1],"boundsMin":[-1,-1,-1],"node":"fractal","primitive":"mandelbulb","triangles":34282,"vertices":17522}
procedural_lsystem {"preset":"tree","attach":true,"name":"tree1","translation":[4,0,0]}
  -> {"attached":true,...,"node":"tree1","stringLength":4922,"triangles":17624,"vertices":19696}
procedural_voronoi {"attach":true,"name":"cells","count":12,"seed":3}
procedural_noise {"kind":"fbm2","x":1.5,"y":2.5,"seed":4}
  -> {"kind":"fbm2","seed":4,"values":[-0.0666...]}
procedural_marching_cubes {"field":"blob","attach":true,"name":"blob"}
```

The `tree` L-system preset is large (about 36 units tall) — scale the node down or place it far from
the origin.

A whole world:

```text
procedural_worldgen {"mode":"landscape","attach":true,"name":"world","seed":7,"terrainGrid":96,"worldSize":120,"treeCount":120,"rockCount":30}
  -> {"attachedNodes":207,"buildings":15,"bushes":60,"cities":0,...,"settlements":3,"stages":[{"ms":7.1,"stage":"terrain"}, ...],"trees":85,"worldHash":"88e7d69b48b0c041"}
```

`mode` is `landscape`, `city` or `world`. The result lists the time of each stage, a `worldHash`
(same seed and parameters give the same hash — see [world generation](world-generation.md)) and the
`worldVersion`. The generation is one undoable `generateWorld` command.

To keep a world, add `"returnParams":true`: the result then carries `params`, the complete world in the
saved format ([Saving a world](../concepts/procedural-worlds.md#saving-a-world)). Sending that object
back as `params` generates the same world; it replaces the individual arguments (mixing them is an
error, only `attach`, `name`, `parent` and the human/creature arguments still apply):

```text
procedural_worldgen {"params":{"params":{"seed":7,"mode":"world","era":"medieval"}},"attach":true,"name":"world"}
```

A partial `params` object works as well: members left out get the engine defaults of `WorldGenParams`
(not the defaults of the individual arguments), and a typo such as `"wrldSize"` is an error that names
the key (`params.wrldSize: unknown parameter`).

![A generated landscape in the editor](../images/editor/editor_world.png)

### Props and levels from the generator catalog

`asset_catalog` lists the generators with their kinds and parameters (type, range, default); `asset_generate`
takes a definition made from it, checks it strictly and returns the cache key, the content hash and the complete
definition to store.

```text
asset_catalog {"generator":"prop.medieval"}
  -> {"formatVersion":1,"generators":[{"id":"prop.medieval","kinds":["trestle_table",...,"chest",...],"params":[{"key":"wear","min":0,"max":1,"default":0.25,...},...],...}]}
asset_generate {"definition":{"generator":"prop.medieval","kind":"chest","seed":7,"params":{"wear":0.6}},"attach":true,"name":"crate"}
  -> {"attached":true,"contentHash":"...","instanceKey":"prop.medieval:chest@v1#...","typeId":"prop.medieval:chest","lods":3,...}
asset_generate {"definition":{"generator":"level.dungeon","kind":"level","params":{"roomCount":40}}}
  -> error: params.roomCount: 40 is more than gridWidth * gridDepth (36)
```

`attach: true` adds **one group node** named `name` with one mesh child per part, as **one undo step** (`attachSubtree`
in `command_log`; `undoable: true` in the answer; without a command stack in the host the nodes are added directly and
`undoable` is `false`). A prop has the child `mesh` (LOD 0); a dungeon `floors`, `walls`, `trim`, `ceilings`; a cave
`rock`, `floor`, `stones`, `formations`, `water`, `flow`, `crystals`, `fungi` (empty parts are left out), e.g. `dg/walls`.
Details: [generator catalog](../world/asset-catalog.md).

## Water

```text
water_add_to_scene {}
  -> {"node":"water4","note":"GL surface created","ready":true,"resolution":96,"size":120}
water_get_params {}                       wave list, colours, foam, reflection settings
water_set_sea_state {"state":3}           Douglas sea state 3 -> {"douglas":4,"douglasName":"moderate",...}
```

`water_add_to_scene` creates the surface, adds a node (named `water<N>` by default) and enables the
`water` effect. The following `water_*` calls act on the first water surface in the scene. Before one
exists, `water_get_params` answers `error: no water surface in host (use water_add_to_scene first)`.
Removing the node removes the surface. `water_add_to_scene` is **not undoable**.

## What the editor console does not provide

| Tool family | Console answer |
|---|---|
| `sim_*` before `sim_init` | `error: simulation not started: call sim_init first ...` |
| `weather_*` without a Weather node | `error: no weather system in host (editor: add a Weather node in the World tab)` |
| `asset_*` | `error: no open asset database in host` |

These tools work in hosts that bind a simulation, weather system or asset database, for example your
own application with `mcp::ToolHost`; the stock `fuhglgraphics_mcp_server` binds none of them either.
See [Automation](automation.md) and [tutorial 5](../tutorials/05-simulate-the-world.md).

## Errors you will see

| Output | Cause |
|---|---|
| `unknown tool (try 'tools')` | misspelled tool name |
| `bad JSON: expected object key string` | invalid JSON after the tool name |
| `error: node not found: x` | no node with that name |
| `error: unknown effect: x` | effect not in `render_list_effects` |

## Related systems

[User guide](user-guide.md) · [Automation](automation.md) · [Materials](materials.md) ·
[World generation](world-generation.md) · [Tutorial 6: AI and MCP](../tutorials/06-control-with-ai.md)

## Source / Implementation

`src/mcp/tool_catalog.cpp` (the tools), `tools/editor/editor_app.cpp` (`EditorApp::runCommand`,
`EditorDocument::makeToolHost()` in `src/editor/document.cpp`).
