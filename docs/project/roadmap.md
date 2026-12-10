# Roadmap

The plan is **integration, not feature count**. The engine already has more effects and generators
than most projects; what is missing is the seams between them. This roadmap lists only work that follows
from measured findings in [Architecture](../concepts/architecture.md) and the limitations noted on the
topic pages.

## Not planned

No second renderer or graphics API (Vulkan, DirectX), no audio, no physics or networking engine, no
new effect "because it exists elsewhere" ([requirements](requirements.md), non-goals). A new feature needs a concrete use case, including authoring content for independent game projects.

## Phases

| Phase | Goal | Concrete items |
| --- | --- | --- |
| 1. Presentation (done in this restructuring) | Make the engine understandable | README, thematic docs, journey tutorials, showcase mapping, feature index |
| 2. Engine core | Fewer cycles, one place per concern | break the remaining module cycles (weather → scene, gpu → render / world, io → scene — see the baseline and `tools/check_layering.py --report`); keep the layering guard green |
| 3. World | Reproducible and streamable worlds | a world-version constant next to the golden hash; JSON round-trip for `WorldGenParams`; move the creature generators onto the deterministic math layer; finish the streaming → GPU-driven draw path ([engine overview](../concepts/engine-overview.md)) |
| 4. Simulation | Simulation as a normal subsystem | one place that owns `WorldSimulation` + `SimulationRuntime` per world; bind simulation, weather and assets in the shipped hosts so the existing `sim_*`, `weather_*`, `asset_*` MCP tools work |
| 5. AI-native | Everything a human does, a command can do | commands for terrain brush / worldgen attach / material edits in every host; material and effect panels in the editor on top of the same commands; shared material block proposal ([materials](../concepts/materials.md)) |

Each item is small enough to land with a test; none changes the public API without a compatibility header.

## Complementary game-content track (planned, 2026-12-10)

The [FuhGameEngine](https://github.com/FuhMhanShu/FuhGameEngine) M3 editor
milestone adds project/asset/level/prefab authoring. FuhGlGraphics supplies
reusable content primitives, not gameplay logic. The existing outdoor world
is one use case; independent dungeon, interior, arena and era-object
generation must also work.

| Increment | Goal | Consumer and acceptance |
| --- | --- | --- |
| PA-3a | Reusable generator/asset schema, stable IDs and versioned parameters | Standalone assets round-trip; Engine M3 project import |
| PA-1a | Connected room graph, corridors, portals and modular dungeon geometry | CPU reproducibility + connectivity checks; headless dungeon preview |
| PA-2a | Standalone object generators for Antique, Medieval and Modern profiles | Valid geometry/materials and a preview lineup; existing worlds unchanged |
| PA-3b | Catalog, shared generator UI/commands, export and overrides | Engine M3 uses the same content data, no second graphics editor |
| PA-4+ | Additional periods/themes, vertical dungeons, interiors and optimization | Measured reference-project requirements, Pi 5 tests, optional expansions |

See [procedural game assets](../world/procedural-game-assets.md) for precise
responsibilities, proposed data contracts and test gates. Original roadmap
phases remain valid; work is sliced to avoid destabilizing existing generators.

## Source of truth

The findings behind this list: [Architecture](../concepts/architecture.md) (dependencies, cycles),
[Materials](../concepts/materials.md) (duplicated material concepts), [Automation](../editor/automation.md)
(host bindings), [Procedural worlds](../concepts/procedural-worlds.md#determinism) (determinism limits).
Editor-specific plans: [editor-roadmap](editor-roadmap.md).
