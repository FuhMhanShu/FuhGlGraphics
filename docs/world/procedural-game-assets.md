# Procedural game assets and dungeons (content track)

This page is the **plan** of the game-content track (PA). It supports
[FuhGameEngine](https://github.com/FuhMhanShu/FuhGameEngine) and standalone graphics
applications. Existing world generation remains supported; there is no requirement
to generate an outdoor world before creating a dungeon or a single object.

## Status (what already ships)

Large parts of the plan are implemented; the sections below keep the original plan text.

| Item | Status | Where |
| --- | --- | --- |
| PA-1 modular dungeon geometry (room graph, portals, sockets) | **implemented** | [game assets](game-assets.md) |
| PA-1b furnished period dungeon levels | **implemented** | [dungeon levels](dungeon-levels.md) |
| PA-1c grown cave levels | **implemented** | [cave levels](cave-levels.md) |
| PA-2 era objects (first families) | **implemented** | [game assets](game-assets.md) |
| PA-2b standalone medieval props | **implemented** | [medieval props](medieval-props.md) |
| PA-2c/PA-2d standalone antique and modern props (30 kinds per era) | **implemented** | [period props](period-props.md) |
| PA-3a generator catalog: stable IDs, versions, validated parameters, definition JSON (props and dungeon/cave levels) | **implemented** | [asset catalog](asset-catalog.md) |
| PA-3b generated assets in the asset pipeline: `.fgasset` importer, glb cache and export | **implemented** | [asset catalog](asset-catalog.md#generated-assets-in-a-project) |
| PA-3 rest:  export, editor/MCP commands (plan section below) | **open** | — |
| PA-4 performance, determinism and compatibility measurements | partly (GL-free tests, GL 3.1 previews) | — |

Naming note: the shipped "PA-3a … PA-3f" features (weathering, overgrowth, ruins, cave streams,
cave fauna, grown villages; see the [changelog](../../CHANGELOG.md) and
[Tutorial 8](../tutorials/08-grow-a-world.md)) reused the PA-3 number for "the grown world". They are
*not* the catalog/editing/export work that the PA-3 section of this plan describes; its first slice (the generator
catalog, roadmap increment PA-3a) is now in [asset catalog](asset-catalog.md), the rest is still open.

## Responsibilities

FuhGlGraphics generates reproducible **CPU-side content**: room and portal graphs,
mesh/material data, placement transforms, bounds, attachment sockets, semantic
surface tags and stable local identifiers. It supplies previews, serialization
and scene/asset adapters. FuhGameEngine owns runtime collision/navigation,
doors and traps, encounters, items, damage, scripts, quests and game saves.
The generator does not know about combat, inventory, enemies or an ECS.
FuhGLCore continues to provide mesh, math and GL infrastructure.

## PA-1 — Modular dungeon geometry and layout

Use existing seeded noise, deterministic math, `procedural::Wfc`, SDF and
mesh-building utilities; reuse scene/asset serializers and material descriptors.
WFC alone does not guarantee global connectivity. Start with a seeded room
graph and place room/corridor modules against compatible portals; optionally
use WFC for local tile patterns and decoration. Validate connectivity and
geometry independently before returning a result.

- Parameters: seed, generator version, bounds, room count/range, grid size,
  corridor width, ceiling height, theme, entrances/exits, connectivity/loop
  target, budget and module catalog.
- Room modules: floors, walls, ceilings, archways, pillars, stairs/ramps,
  doorframes and corridor junctions. Portal descriptors include local pose,
  width, height, orientation and compatibility tags.
- Result: stable room/portal graph, placed asset IDs/transforms, CPU mesh or
  mesh references, surface/bounds descriptors and named sockets (entry, exit,
  prop, light, generic spawn). All sockets are data, not game behavior.
- Authoring: fixed rooms and manual overrides combined with generated modules,
  deterministic numbering and a clear validation report. No hidden repair that
  changes an explicitly fixed room.
- First slice: one-floor connected dungeon, reproducible room graph, reusable
  corridor/doorway pieces, one hand-authored room; no vertical route promised
  initially. Later: multiple floors, caves, procedural interiors, modular
  station/industrial levels and room-type themes.

Acceptance: for a seed corpus, valid inputs produce connected required
portals, no illegal overlaps, compatible opening dimensions and an entrance
to exit route. Impossible constraints fail with diagnostics and bounded work.
Same seed/version/parameters/catalog yields the same topology/hash on supported
CPU paths. A headless image proves the assembled geometry renders; a separate
FuhGameEngine test checks collision/navigation and playability.

## PA-2 — Reusable objects across historical eras and styles

The existing `procedural::Era` is Modern, Medieval and Antique (see
[eras](eras.md)). Extend the **content library**, not the gameplay rules.
Start with exactly those existing presets. Broader periods (prehistoric,
early-modern/industrial, contemporary variants) and fictional fantasy/sci-fi
styles can follow as separate versioned profiles; do not silently change the
existing Era enum, serialized values or world hashes. Fictional themes are
not historical periods. Historical plausibility is a configurable authoring
goal, not a claim of archaeological precision.

| Family | Antique | Medieval | Modern |
| --- | --- | --- | --- |
| Building pieces | stone/plaster, classical columns, arches, tile roofs | timber frames, stone walls, shutters, arches | concrete, steel, glass, doors/windows |
| Furniture and containers | benches, stools, amphorae, chests | tables, benches, barrels, wooden chests | desks, chairs, lockers, crates |
| Illumination and street props | oil lamps, braziers, milestones | lanterns, torches, wells, signs | streetlights, bins, benches, signs |
| Workshop / decorative objects | vessels, tools, masonry ornaments | pottery, tools, racks, carved ornaments | workbench, machine housing, shelves |

These were the initial planned families; the shipped generators are listed in
[medieval props](medieval-props.md) and [period props](period-props.md).
Keep object generation independent of terrain and the world generator.
Inputs include size, material/style profile, seed, wear, shape variation
and quality level. Output reusable MeshData/material slots, pivot, bounds,
LOD chain or simplification metadata, sockets and optional simple collider
hints (geometry only; no physics implementation).

Reuse house/landmark/clutter/material primitives where possible instead of
copying them. Test legal parameter ranges, finite vertices, index validity,
bounds, legacy compatibility, stable IDs/hashes and era-specific admissible
materials/parts. A screenshot lineup of generated objects shows variation;
the output must be consumable through the normal scene and asset pipeline.

## PA-3 — Content catalog, editing and export

A shared graphics-side catalog describes stable asset IDs, type, tags, era/theme,
units, dimensions, allowed parameter ranges, generator/version, seed,
material variants, LODs, bounds/sockets and import/export dependencies.
Reuse AssetDatabase and its caching; include version and effective parameters
in cache keys. Stale cache entries are rebuildable. Never serialize GL handles.
Provide compatible JSON round-trip and migration; .fasset/glTF/GLB export and
standard MeshData adapters where supported.

Expose generator preview, filters, seed/parameter controls, module selection,
preview diagnostics and undoable manual overrides through shared editor
components/commands. A FuhGameEngine project can use those assets without
forking the graphics editor; native graphics applications need not depend
on FuhGameEngine. MCP mutation tools reuse validation/commands, not another
generation implementation.

Acceptance: create a room module and an era object, save/reload its definition,
preview and instantiate it in a scene, export/import a supported mesh format,
and detect a missing/invalid reference without data loss.

## PA-4 — Performance, determinism and compatibility

All generators run without GL and are bounded by explicit size/complexity
limits, can be built in jobs, and return no partial published scene on failure.
Render upload occurs on the GL thread. Reuse shared instances/batches, material
slots, CPU LODs and existing low-tier rendering mechanisms. GL 3.1 forward
and normal desktop rendering receive compatible geometry; never require
compute for the content itself. Use GL-free fixed-seed tests and headless
smoke/screenshot regression; measure generation time, triangles, memory and
draw calls on x86-64/ARM64 and actual Pi 5. Pi 4 measurements are optional (very low priority).

## Delivery order

1. PA-3a reusable schema/IDs + generator contracts (align with Engine M3).
2. PA-1a room/portal graph plus simple modular mesh pieces, validation and preview.
3. PA-2a three existing era profiles and first standalone prop families.
4. PA-3b editor/command interfaces, asset persistence, catalog and export.
5. More themes, rooms, asset families, multi-floor and performance refinements
   based on reference-project needs (not feature count).

Each increment requires a CPU test, data validation, documentation and an
observable example rather than a new isolated generator with no consumer.
See [roadmap](../project/roadmap.md), [procedural worlds](../concepts/procedural-worlds.md),
[assets](../concepts/assets.md), [eras](eras.md) and [editor roadmap](../project/editor-roadmap.md).
