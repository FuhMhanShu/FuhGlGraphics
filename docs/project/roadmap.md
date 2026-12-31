# Roadmap

The plan is **integration, not feature count**. The engine already has more effects and generators
than most projects; what is missing is the seams between them. This roadmap lists only work that follows
from measured findings in [Architecture](../concepts/architecture.md) and the limitations noted on the
topic pages.

## Not planned

No independent second renderer or graphics API such as Vulkan/DirectX, no audio, no physics or networking engine, no
new effect "because it exists elsewhere" ([requirements](requirements.md), non-goals).
The planned WebGL 2 / optional WebGPU platform track below is a scoped exception for
browser portability through shared FuhGLCore abstractions, not a separate engine. A new feature needs a concrete use case, including authoring content for independent game projects.

## Phases

| Phase | Goal | Concrete items |
| --- | --- | --- |
| 1. Presentation (done in this restructuring) | Make the engine understandable | README, thematic docs, journey tutorials, showcase mapping, feature index |
| 2. Engine core | Fewer cycles, one place per concern | break the remaining module cycles (weather → scene, gpu → render / world, io → scene — see the baseline and `tools/check_layering.py --report`); keep the layering guard green |
| 3. World | Reproducible and streamable worlds | ~~a world-version constant next to the golden hash~~ (done 2026-12-19: `kWorldVersion`); ~~JSON round-trip for `WorldGenParams`~~ (done 2026-12-19: `worldgen_json.hpp`, [Saving a world](../concepts/procedural-worlds.md#saving-a-world)); **open:** move the creature generators onto the deterministic math layer; finish the streaming → GPU-driven draw path ([engine overview](../concepts/engine-overview.md)) |
| 4. Simulation | Simulation as a normal subsystem | one place that owns `WorldSimulation` + `SimulationRuntime` per world; simulation and weather are bound in the shipped hosts (MCP server, editor; `sim_init`, `weather_advance`, 2026-12-20) so the `sim_*` / `weather_*` MCP tools work; **open:** one place that owns `WorldSimulation` + `SimulationRuntime` per world (the editor panel owns the runtime, the document the data), assets in the shipped hosts; done: live stepping and ground tint in the editor (World > Simulation, 2026-12-20) |
| 5. AI-native | Everything a human does, a command can do | commands for terrain brush / worldgen attach / material edits in every host; material panel in the Inspector and an Effects tab on top of the same commands (done 2026-12-19; effect looks: `scene_apply_look` + dropdown in the Effects tab, 2026-12-20; textures: Inspector rows, Assets buttons, `scene_set_texture`, saved in `.fasset`, 2026-12-20); shared material block proposal ([materials](../concepts/materials.md)) |

Each item is small enough to land with a test; none changes the public API without a compatibility header.

**ARM priority (2026-12-18):** the Raspberry Pi 5 is the ARM reference for the low tier. Raspberry Pi 4 work
(measurements, Pi-4-specific tuning, acceptance) has **very low priority**, blocks nothing and may be dropped.

## Complementary game-content track (planned, 2026-12-10)

The [FuhGameEngine](https://github.com/FuhMhanShu/FuhGameEngine) M3 editor
milestone adds project/asset/level/prefab authoring. FuhGlGraphics supplies
reusable content primitives, not gameplay logic. The existing outdoor world
is one use case; independent dungeon, interior, arena and era-object
generation must also work.

| Increment | Goal | Consumer and acceptance |
| --- | --- | --- |
| PA-3a | Reusable generator/asset schema, stable IDs and versioned parameters | Standalone assets round-trip; Engine M3 project import. **Done (2026-12-19):** [generator catalog](../world/asset-catalog.md) for the 90 props and the dungeon and cave levels; cache and export follow |
| PA-1a | Connected room graph, corridors, portals and modular dungeon geometry | CPU reproducibility + connectivity checks; headless dungeon preview |
| PA-2a | Standalone object generators for Antique, Medieval and Modern profiles | Valid geometry/materials and a preview lineup; existing worlds unchanged |
| PA-3b | Catalog, shared generator UI/commands, export and overrides | Engine M3 uses the same content data, no second graphics editor. **Done (2026-12-19):** MCP `asset_catalog` / `asset_generate`, `.fgasset` importer with glb cache and export ([generated assets](../world/asset-catalog.md#generated-assets-in-a-project)); editor Catalog tab with undoable group attach (`attachSubtree`); live preview in the Catalog tab; per-room role overrides (`roomTypes`) in the dungeon definition |
| PA-4+ | Additional periods/themes, vertical dungeons, interiors and optimization | Measured reference-project requirements, Pi 5 tests, optional expansions |

See [procedural game assets](../world/procedural-game-assets.md) for precise
responsibilities, proposed data contracts and test gates. Original roadmap
phases remain valid; work is sliced to avoid destabilizing existing generators.

For M7/VFX-A, context-local particle resource reuse is available via
[`ParticleSystem::reset`](../en/tutorials/g5_particles.md#reusing-an-emitters-resources)
with bounded emission and framebuffer replay tests. Pool ownership and aggregate
budgets belong to the Engine consumer, not a process-wide graphics cache.
For M7/VFX-C, the G5 particle billboard now supports an optional bounded
[size-over-lifetime curve](../en/tutorials/g5_particles.md#size-over-particle-lifetime);
an independent [opacity curve](../en/tutorials/g5_particles.md#opacity-over-particle-lifetime)
uses the same sampler and leaves the existing blends/fades intact.
An independent [RGB color curve](../en/tutorials/g5_particles.md#rgb-color-over-particle-lifetime)
multiplies the shaded color per channel, with the same bounded age keys.
A bounded [one-shot birth count](../en/tutorials/g5_particles.md#one-shot-spawn-bursts)
can be added to a normal simulation step without changing the configured rate.
[Optional billboard textures](../en/tutorials/g5_particles.md#optional-billboard-texture)
use standard RGBA modulation in the same forward/deferred pass, with caller-owned
texture lifetime and sampler-free untextured fallback.
[Bounded ribbons and beams](../en/tutorials/g5_particles.md#trails-and-beams-ribbons)
provide a CPU triangle strip and context-local unlit alpha/additive drawing
primitive for existing color/depth targets. Deferred HDR integration uses
borrowed paths in the existing transparent pass, with opaque depth sampling
and the same jittered projection. Recipe history, scheduling, authoring,
transparency sorting are separate responsibilities. Optional RGBA8 textures
use the existing normalized arc-length/across-width UVs and the same pass.

## Complementary web-platform track (planned, 2026-12-15)

**Status 2026-12-18:** first browser spike (W3b) done — the G3 demo scene renders in Chromium with WebGL 2 on FuhGLCore's web SDK, incl. TAA, IBL and CSM ([web demo](../en/tutorials/web-demo.md)). This covers parts of WG1/WG2 for one scene; WG1 itself is complete (below), the other increments stay open.
**WG1a done (2026-12-18):** G-buffer fallback for four draw buffers (two geometry passes, identical image), float-target check (`EXT_color_buffer_float`), decals without WebGL feedback loops; browser smoke runs both paths. **WG1b done (2026-12-19):** reference terrain (LOD, CPU-culled instances), dungeon, animated character (CPU skinning) and props render in Chromium on both G-buffer paths (`examples/web_scenes`, `tests/web/scenes-smoke.mjs`). WG1 is complete. G8 follow-up: the same feedback-free decal source copies now serve full desktop G-buffers and resolved MSAA, lazily allocated and tracked per renderer allocation.
**WG2a done (2026-12-19):** the native `gl_smoke` effect tests run in Chromium on WebGL 2 (`tests/web_gl_smoke`, `tests/web/gl-smoke-suite.mjs`): 48 of 52 pass, 4 skip (GL 4.3 compute). Fixed on the way: MSAA off on GLES/WebGL, a cooperative single-thread path for asset loading, streaming and generator thread pools ([web demo](../en/tutorials/web-demo.md#wg2a-the-native-effect-tests-in-the-browser)). Next in WG2: frame-time/memory/download budgets per effect and browser screenshots.

Support the browser as an additional target, from the existing C++17 code via
Emscripten/WebAssembly and the shared [FuhGLCore web roadmap](https://github.com/FuhMhanShu/FuhGLCore/blob/main/docs/ROADMAP.md).
This is a parallel portability track, not a replacement for the integration, world,
simulation or AI phases above. Continue the existing content work; start a small
graphics/browser spike after Core W0–W2; keep native builds and Pi support intact.
FuhGlGraphics owns scene/generator/render/editor integration, not the browser
window or GPU loader and not gameplay. No second scene graph or JavaScript rewrite.

| Increment | Planned goal | Acceptance |
| --- | --- | --- |
| WG0 | Build pure CPU generators, scene data, serialization and commands for WASM; reuse deterministic math and platform-independent tests | Browser and native reference seeds reproduce the pinned world hash where covered by the existing determinism contract; validate mesh data, JSON/glTF round-trips and command undo |
| WG1 | WebGL 2 forward baseline; compact/capability-gated deferred G-buffer (current renderer has six color attachments; only four are guaranteed by the baseline), texture/float-target checks, CPU culling/skinning/particles where necessary. Forward particle billboard pass implemented (native GPU/CPU and GLES smoke; WebGL CI pending); direct depth-tested render target, no soft intersections/HDR post yet. | Lit reference terrain, dungeon, animated character and props rendered in-browser; fallback paths tested with missing features; native tests unchanged |
| WG2 | Port effects incrementally (PBR, shadows, water, sky, fire, weather, post-processing, then hair/cloth/volumetrics); budgeted streaming and generation | Browser screenshots and per-effect tests, frame-time/memory/download budgets and responsive UI; scalable quality, no claim of full parity before measurements |
| WG3 | Reuse Qt-free editor, viewport, shared undoable commands and file formats; browser-backed project/asset I/O, touch and keyboard, secure MCP transport integration via validated commands | Create/edit scene → save/export → reopen in native and web editors; undo/redo and resize/HiDPI tests; no API secrets in browser assets |
| WG4 (after WG1 and Core W4 feasibility) | Evaluate WebGPU high-end path for compute, GPU culling/indirect draws, particles, skinning and voxel GI | Matching reference scenes and capability-gated advanced effects; feature matrix and automatic or explicit fallback to WebGL 2 |

Start with a cooperative single-thread path for streaming; subsequently evaluate
Web Workers/pthreads with the necessary cross-origin isolation, bounded queues and
no blocking browser main thread. A browser cannot directly run the existing
stdio MCP server or native Python tooling: use browser adapters/explicit services
rather than bypassing the sandbox. Server-side AI/geo services are optional;
offline authoring of local assets and ordinary play remain feasible targets.
Both editors must retain user-facing state, data and Commands across platforms.
WG1 is done and measured (see the status above: Chromium with SwiftShader, both G-buffer paths); WG0 (browser reproduction of the pinned world hash) and WG2–WG4 are still planned, and no claim of full browser parity is made. Deliver small PRs,
unit and browser integration tests, updated tutorials and real screenshots.

Downstream coordination: [FuhGameEngine roadmap](https://github.com/FuhMhanShu/FuhGameEngine/blob/main/docs/roadmap.md).

## Asset-pipeline maintenance

- Mesh-pack geometry decoding checks allocation lengths and index ranges, preserves the previous result on failure, and keeps glTF extras compatible. Unit coverage includes oversized counts, every truncated prefix of a small two-primitive pack and valid roundtrips. This is a prerequisite for consumers of immutable imported mesh snapshots, not a new importer or rendering path. The separate FGGX extras reader now bounds trailer lengths, nested counts, strings and arrays before allocation, validates material/image indices and preserves the previous result on failure; tested with truncated trailers, oversized counts and valid roundtrips.

## Source of truth

The findings behind this list: [Architecture](../concepts/architecture.md) (dependencies, cycles),
[Materials](../concepts/materials.md) (duplicated material concepts), [Automation](../editor/automation.md)
(host bindings), [Procedural worlds](../concepts/procedural-worlds.md#determinism) (determinism limits).
Editor-specific plans: [editor-roadmap](editor-roadmap.md).
