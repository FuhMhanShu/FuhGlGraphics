# Roadmap

The plan is **integration, not feature count**. The engine already has more effects and generators
than most projects; what is missing is the seams between them. This roadmap lists only work that follows
from measured findings in [Architecture](../concepts/architecture.md) and the limitations noted on the
topic pages.

## Not planned

No second renderer or graphics API (Vulkan, DirectX), no audio, no physics or networking engine, no
new effect "because it exists elsewhere" ([requirements](requirements.md), non-goals). A new feature needs a
use case in one of the five pillars.

## Phases

| Phase | Goal | Concrete items |
| --- | --- | --- |
| 1. Presentation (done in this restructuring) | Make the engine understandable | README, thematic docs, journey tutorials, showcase mapping, feature index |
| 2. Engine core | Fewer cycles, one place per concern | break the remaining module cycles (weather → scene, gpu → render / world, io → scene — see the baseline and `tools/check_layering.py --report`); keep the layering guard green |
| 3. World | Reproducible and streamable worlds | a world-version constant next to the golden hash; JSON round-trip for `WorldGenParams`; move the creature generators onto the deterministic math layer; finish the streaming → GPU-driven draw path ([engine overview](../concepts/engine-overview.md)) |
| 4. Simulation | Simulation as a normal subsystem | one place that owns `WorldSimulation` + `SimulationRuntime` per world; bind simulation, weather and assets in the shipped hosts so the existing `sim_*`, `weather_*`, `asset_*` MCP tools work |
| 5. AI-native | Everything a human does, a command can do | commands for terrain brush / worldgen attach / material edits in every host; material and effect panels in the editor on top of the same commands; shared material block proposal ([materials](../concepts/materials.md)) |

Each item is small enough to land with a test; none changes the public API without a compatibility header.

## Source of truth

The findings behind this list: [Architecture](../concepts/architecture.md) (dependencies, cycles),
[Materials](../concepts/materials.md) (duplicated material concepts), [Automation](../editor/automation.md)
(host bindings), [Procedural worlds](../concepts/procedural-worlds.md#determinism) (determinism limits).
Editor-specific plans: [editor-roadmap](editor-roadmap.md).
