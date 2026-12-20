# World generation, CSG, weather and life in the editor

The **World** tab (right panel) has six inner tabs: **CSG**, **Generate**, **Weather**, **Life**, **Simulation** and **House**.
Everything goes through the MCP tools and the command stack, so every step is undoable and the same
thing can be done from the console (`tools` lists the schemas).

## Generate

The *Generate* tab holds the settings of `procedural_worldgen`:

| Category | Settings |
|---|---|
| World | preset, mode (`landscape`, `city`, `world`), seed, era (`modern`, `medieval`, `antique`), world size |
| Terrain | heightmap grid, height scale, octaves, noise scale, domain warp, height exponent, terrace steps, erosion droplets, thermal passes |
| Water | water level, lake radius, rivers |
| Settlements | hamlets, houses per hamlet, cities, city grid, villages, houses per village, civic buildings, road surface, wet roads |
| Vegetation | trees, bushes, rocks, min tree distance, season, clutter, grass blades, life zones |
| Wind | speed, gusts, direction (the same wind drives grass, trees and ambient particles) |
| Population | humans, creatures, variants, body resolution, hair, min spacing, placement seed |

Buttons: **Generate** (attaches the world as node `world`, `world_2`, ...; one undo step per world),
**New seed**, **Populate**. *Preset* applies a starting point (quick test, medieval village, antique
region, wilderness). Generation runs on the UI thread, so the window pauses for a moment; start with
the *Quick test* preset.

### Humans and creatures in the world

With *Place on generate* on, the world comes with people and animals; **Populate** adds more to the
selected (or newest) generated world, as another undoable `<world>_life` node.

- Humans stand in settlements and on roads; creatures live in the wild by biome (savanna, forest,
  jungle, taiga, tundra, desert, mountain). Nobody stands in water, on steep ground or inside buildings.
- Every distinct body is meshed once and shared by all placements, so a few hundred figures stay cheap.
  Bodies come from the normal pipelines (human: joints, skeleton, muscles, skin, hair; creature:
  blueprint, skeleton, skin).
- The placement is deterministic per seed. Console equivalent: `world_spawn_life {"world":"world","humans":20,"creatures":40}`.

## CSG

*CSG* builds shapes from the FuhGLCore solid operators (union, subtract, intersect). A recipe is a list
of parts (box, sphere, cylinder, cone, torus, each with size and offset); the first part is the start
body and the others are folded in from left to right.

- **Create** adds the result as a node (also *Add > CSG shape*; *Add > Cylinder / Cone / Torus* make single solids).
- **Load** reads the recipe of the selected node, **Update** replaces its mesh with the edited recipe
  (undoable). An empty result (for example intersecting two far-apart bodies) is refused and nothing changes.
- Up to 16 parts, resolution 8..96, planar / spherical / cylindrical UVs. The recipe is saved in the
  `.fasset` file like every other shape.

CSG works on recipes: there is no boolean between two arbitrary existing meshes (glTF imports,
generated houses).

## Weather

*Add weather* creates a `Weather` node and switches on sky, volumetric fog, wetness and lightning.
Type (clear, partly cloudy, overcast, rain, thunderstorm) blends over a few seconds; cloud coverage and
density, fog, rain, storm, wind and sun visibility can be set directly (undoable, `weather_set`).
Time of day, day length, latitude, day of year and moon phase are plain controls; the clock only runs
with *Clock runs* on. *Auto-advance weather* lets the weather change by itself. The weather state is
saved with the project.

## Life

*Life* runs the ambient-life runtime on the newest generated world: bird flocks, fish schools,
butterflies, fireflies (glowing) and drifting leaves / snow / pollen, all in the wind of the world.
You can switch the groups on and off, scale their size and density, and make the particles follow the
camera. It needs life zones (*Generate > Vegetation > Life zones*, on by default) and disappears with
the world (undo or *New scene*). It is a viewport effect and is not saved in the project.

## Simulation

*Simulation* lets the world live: rain wets and drains the soil, sun and wind dry it out, plants grow or wither,
lightning starts fires that spread and leave burn scars. The ground of every generated world shows this live
(dry grass turns straw-yellow, burnt areas turn black).

1. Generate a world (*Generate* tab, mode *landscape* or *world*), then press **Start**. The simulation begins
   paused (it is the document's `WorldSimulation`, the same one the `sim_*` console tools use).
2. **Play** / **Pause** run it in real time times **Speed** (0.1 to 200). One simulation step is 0.5 s of
   simulated time. **Step** takes one step even while paused.
3. **Lightning** sets a fire on a random dry cell. It says so in the Log when nothing is dry enough.
4. **Weather drives it** takes rain, wind, sun and lightning from the Weather node (add one in the *Weather*
   tab); off, the sky is clear and dry.
5. **Stop** lets go of the live ground view. *New scene* / *Open* clears the simulation and stops the view.

The numbers (time, steps, burning and burnt cells, vegetation, soil moisture) update while you watch. The
simulation state is not saved in the project (use `sim_save` in the console for that).

## Limits

- The simulation shows no fire nodes or flames in the editor yet, only the ground tint and the numbers.
- Generated world meshes and populations are not saved in `.fasset` (shapes made with CSG are); open
  projects cannot be re-populated.
- Rain particles are not part of the weather tab; rain shows as wetness and sky.
- Streaming is not driven by the editor; large worlds are plain nodes.

## Related systems

[World generation](../world/world-generation.md) · [Ambient life](../world/ambient-life.md) · [Automation](automation.md) · [Tutorial 4](../tutorials/04-generate-a-world.md)

## Source / Implementation

`tools/editor/world_panels.cpp` (panels), `src/scene/solid_shapes.cpp` (CSG specs), `src/procedural/spawn.cpp` (placement and bodies), `src/mcp/tool_catalog_procedural.cpp` (`tProceduralWorldgen`, `tWorldSpawnLife`), `EditorDocument::replaceShape`.

## House

The *House* tab builds one single walkable house and lets you put doors, windows and furniture in later
(the same as the MCP tools `procedural_house` and `house_fit`).

- **Build house** attaches the house as node `house`, `house_2`, ... (seed, size, storeys, style, facade, wealth).
  The three switches *Doors / Windows / Furniture* decide what is put in right away; leave them off for a bare house.
- **Fit slot** puts one part (door, window or furniture) into the chosen slot as a child node
  (`door_N`, `window_N`, `furniture_N_kind`). For furniture you can swap the piece.
- **Fit all of part** fills every slot of the chosen part, **Fit everything** fills all slots.
- The info line shows how many slots the house has and how many are already filled.
