# FuhGlGraphics — Architecture & Engine Roadmap

Status document for the engine consolidation (master plan, phases 0–18). It records the
current architecture, the measured baseline and the order in which the infrastructure is
built. Feature docs stay in [user-guide.md](../concepts/user-guide.md) / [development.md](development.md).

Guiding rule: **no new isolated features** — first make what exists faster, measurable,
composable. Every step is incremental, backwards compatible, built and tested.

## 0. System status matrix

Consolidated audit of the whole engine against the code (audit 2026-11, rows for
13a/13b/13c/P3 verified against the `vibe/status-matrix-4daba5` branch head). The
sections below tell the *story* per milestone; this table is the at-a-glance state. A
system counts as DONE only when it ships with tests and a measurement.

| System | Status | Evidence / remaining gap |
|---|---|---|
| Deferred renderer, G-buffer, PBR lighting, IBL | DONE | G3 + 16a (`gl_smoke_render`, `gl_smoke_lighting`) |
| SSAO/HBAO, SSR, Bloom, TAA, upscaling, tonemap, DoF, decals, glass, fire, parallax, SSS | DONE | `gl_smoke_ssao`/`_hbao`/`_ssr`/`_bloom`/`_tonemap`/`_g10`/`_decals`/`_fx`/`_parallax`/`_sss` |
| Water, wetness, volumetric fog, weather, GPU particles, GPU skinning, light probes | DONE | `gl_smoke_water`/`_wetness`/`_volumetric`/`_weather`/`_particles`/`_gpu_skin`/`_probes` |
| Frame profiler + graph introspection (A1) | DONE | `test_profiler`, `gl_smoke_profiler` |
| Post-graph pass-through routing (A2) | DONE | `test_postpass` |
| Transient aliasing + read validation (A3) | DONE (whole graph) | G-buffer (MSAA + depth), shadow maps and the reflection target stay dedicated external resources |
| Full frame render graph (A5) | DONE (`reflection`, `shadows`, `gbuffer` are self-targeted passes of the one graph, executed + culled + timed with the post chain; FuhGLCore F50 + stable pass order; 7 reference scenes byte-identical) | HUD/UI overlay is still drawn after the graph (TODO); G-buffer/shadow maps are not aliasing candidates |
| GPU resource registry (A4) | DONE for renderer-owned resources | scene-owned systems (meshes, particle/probe/skin buffers) migrate as touched |
| Shader library (B1) | DONE | all GLSL (renderer, particles, character) lives in `shaders/**`, embedded at build by `cmake/EmbedShaders.cmake`; material permutations: DONE (`materialPermutations`, opt-in) |
| Material blocks/instances (B2a) | DONE | special materials (water/glass/fire/terrain) not yet mapped onto blocks |
| Scene runtime hot paths (B3a) | DONE (−56 % instructions) | — |
| Runtime scene view (B3b/B3c/B3d) | DONE (flat pre-order records, linear update, flat fill; opt-in incremental update via revision stamp; MCP scene queries directly on the records, B3d) | GPU-culling-consumable draw-record arrays + persistent SoA draw data: next step (C) |
| Asset database (B4a) | DONE (source → derived, ids, dependency graph, incremental import) | — |
| GPU asset pipeline (B4b/B4c) | DONE for meshes + textures incl. PNG/JPEG import (`GpuAssets`: dedup by derived key, async load, GL-thread creation, reload, registry) | glTF materials + GLB-embedded images + animation clips as derived data (`GpuMaterialAsset`/`GpuAnimationAsset`, B4e): DONE; shader library reading through the database (B4f): DONE (asset browser: MCP tools done, B4d) |
| GPU culling + indirect draws (C1) | DONE (GL 4.3 + CPU 3.3 path) | — |
| Scene instancing through batches (C2a), LOD batches (C2b) | DONE | — |
| World streaming (G42 + C3a + C4) | DONE for terrain/vegetation/props/buildings/cities (cities opt-in via `streamCities`) | upload budget, LRU region cache, telemetry (`stats()`), registry done; no async *GPU* upload (GL-thread copy only): PARTIAL |
| Instanced vegetation streaming (C3b/C3c) | DONE | city house pools (C5 `cityHouseVariants` + C5b `instancedHouses`, both opt-in): DONE incl. GPU instancing; GPU upload: worker-side bounding spheres + sliced `glBufferSubData` (F51, `uploadSliceBytes`) DONE — truly parallel upload (shared context / mapped staging) still TODO |
| World pipeline stages + parallel vegetation (11a/11b) | DONE | — |
| Coupled world simulation (12a/12b) | DONE (grid, fire, weather coupling, hash) | — |
| Simulation serialization (12c) | DONE (sim + weather, checksum-verified, bit-identical continuation; file container) | MCP `sim_*` tools exist (13d) |
| Live sim → GPU terrain (12d) | DONE (RGBA16F field atlas + G-buffer `simTint` sampling, opt-in `--live-sim`) | per-pixel rain wetness from the sim field: DONE, opt-in `wetnessFromSimField` (lighting + SSR read the surface-wetness channel on unit 29; global amount outside the grid) |
| Simulation integration (12e) | DONE (`SimulationRuntime` fixed-step driver + FireComponent pool; `WorldStreamer::setSimulation`: live terrain tint + vegetation follows `survives()`) | burnt-down trees/bushes stay as charred remnants (second instance batch per prototype, dark matte material; drought-withered ones still thin out) |
| World hash / determinism (17) | DONE (stage hashes, sort fixes, particle seeds) + deterministic math layer (P3) + **wired**: the world pipeline's ~95 `std::` transcendental sites in 15 files (worldgen, roads, cities, houses, landmarks, vegetation, clutter, life, SDF, L-systems, bridges, materials, simulation) now run on `dmath::` with `-ffp-contract=off`; golden world hash pinned in `test_worldgen_determinism` | creature asset generators (43 sites, not part of the world hash): TODO; procedural reference shots must be re-rendered by CI once (hash break documented in CHANGELOG) |
| Lighting quality (16a) | DONE | per-scene retuning of darkened foliage: TODO |
| Clustered/tiled lighting | DONE (opt-in `lighting.clusteredLights`; §9 “16b”) | CPU binning + texelFetch lists, > 64 lights; default stays the UBO loop; glass pass uses the cluster lists too (every point/spot light of its cluster instead of the first 8); water and particle passes use no scene lights (sun only); the shadow-casting light (point cube / directional) is addressed by its global light index, so lights > 64 cast shadows on the clustered path (test: `gl_smoke_clusters`); the UBO path still ends at 64 |
| Temporal framework | DONE (`render::TemporalHistory`: frame counter, prev viewProj, reset reasons, automatic camera-cut detection; §9 “16c”) | only TAA keeps history today (SSR / volumetrics / AO are stateless): they can adopt `temporal()` when a temporal accumulation is added |
| Command system + undo/redo (core) | DONE (13a core + scene CRUD with JSON replay; 13b MCP scene tools over commands; 13c `SceneEditor`; 13e undoable `GenerateWorldCommand` + `sim_save/load`; 13f `TerrainBrushCommand`; 13g material/effect command sets — all with tests + measurements) | command replay records for world generation (full-params): TODO |
| MCP: scene/render/water/procedural tools | PARTIAL (13b: scene mutation tools over commands + `command_undo/redo/log`; `AI -> MCP -> Command -> Engine` live) | no unified `world/terrain/weather/simulation` API over commands; simulation tools exist (`sim_stats/save/load`, 13d); no render-graph tool (data exists via `postGraphInfo()`) |
| Image decoding (PNG/JPEG) in the core (G2b) | DONE (`io/inflate` + `io/png` + `io/jpeg` + `io/image`; `test_io_image`, ~1 800 checks, measured 14.6–16.2 MPix/s) | Adam7 interlace, progressive JPEG, arithmetic coding and CMYK rejected by design; 16-bit PNG samples reduce to the high byte |
| Qt-free editor 2.0 | DONE (Qt removed 2026-12) | `tools/editor` (menus, tree, inspector, gizmo, undo, assets, MCP console, `.fasset`/glb); file browser + thumbnails + animation playback DONE; open: OS file drop ([overview.md](../editor/overview.md)) |
| SSGI / advanced GI, virtual shadow maps | DEFERRED | after P0/P1 infrastructure (master plan) |
| FSR-like upscaling | DONE (FSR1-style EASU+RCAS after TAA) | — |
| MCP simulation API | DONE (13d: `sim_stats`/`sim_get_cell`/`sim_set_params`/`sim_step`/`sim_ignite`/`sim_pause` + `weather_get`/`weather_set`; 13e: `sim_save`/`sim_load` with undoable load; parameter + weather edits undoable over the command stack) | render-graph tool `render_graph_info` DONE (profiler data incl. temporal/cluster stats; editor console + Profiler tab) |

### Dependencies between the open points

```
Runtime Scene View (SoA) ──► GPU-driven culling consumes it directly
        ▲
AssetDatabase → GPU assets ──► async streaming loads, editor asset browser
        ▲
Command system ──► undo/redo ──► MCP scene/world API ──► AI world generation
Simulation serialization (12c) ──► MCP simulation API; live sim → GPU texture needs the
                                     GPU asset/upload path
Full frame render graph (G-buffer/shadows/reflection in) ──► pass timing for the whole
                                     frame, clustered lighting benefits from frame structure
Deterministic math layer ──► cross-machine world references (CI vs local)
```

Recommended order (P0 first): ① full frame render graph → ② runtime scene view → ③ GPU
asset pipeline → ④ world streaming 2.0 (cities, async GPU upload) → ⑤ simulation 12c
+ live sim → GPU. Commands/undo and the MCP APIs sit on top of ② and ③.

### Known performance bottlenecks (measured)

| Bottleneck | Evidence | Planned fix |
|---|---|---|
| Scene fill pointer-chasing at 100k+ nodes (super-linear) | B3a callgrind profile | Runtime Scene View SoA arrays (P0) |
| Lighting loops all lights per pixel (≤ 64) | §8 “Next (16b+)” | Clustered lighting (P4): done as opt-in, §9 “16b” |
| City house meshes unique per house: ~190 MB CPU per 240 m `CityWorld`, ~1 GB transient in the citygen tests | this audit (see `tests/test_procedural_citygen.cpp`) | prototype/variation pooling like C3b for houses (P1) |
| Burn scars baked once at heightmap resolution; sim not live in the terrain shader | 12b “Limits” | sim fields → GPU texture (P1) |
| Cross-machine world divergence via libm | §9 finding | deterministic math layer (P1) |

### Documentation vs code discrepancies (fixed in this pass)

* `../world/streaming.md` described only static batching and the G42 defaults; the C3a/C3c
  opt-ins (`uploadBudgetMs`, `cacheBytes`, `instancedVegetation`, `stats()`, GPU registry,
  `preload()`) and the un-streamed cities were not reflected — updated.
* The citygen unit tests kept up to six `CityWorld`s alive at once (~1 GB peak on top of
  the rest of the suite) and were OOM-killed on 6 GiB machines; they now keep at most two
  alive (hash comparisons instead of full vertex-vector compares). All checks preserved.

### Technical debt (non-blocking, fix when touched)

* `render → procedural` include (only `noise.hpp` for the sky) and `weather → scene`
  (`EffectParams`) — both documented in §1 as layering smells.
* `fuhgl::Buffer::setData/setSubData` require an explicit `bind()` first (B2a finding) —
  API-level footgun in FuhGLCore.
* `g10_hud`, `g38_weather_rain/storm` reference shots are non-deterministic run-to-run
  (frame-time text; rain particles) — HUD text and weather particle determinism.
* GLSL as C++ literals makes shader review diff-unfriendly (B1 already virtualizes names;
  file migration pending).

## 1. Layering (target and current state)

```
FuhGLCore (separate repo)      GL loader, RAII wrappers (Texture/Buffer/Framebuffer/Program/
                               Query/Fence), debug groups, math, cameras, window/EGL,
                               forward/deferred base, RenderGraph (F31), shadow kit, LOD, culling
   │
FuhGlGraphics core (Qt-free)   render/  DeferredRenderer + post graph, GpuProfiler, effects
   │                           anim/ particles/ probes/ water/ weather/
   │                           scene/   scene graph, components, serialization, picking
   │                           io/      JSON, glTF, GLB export, content-hash asset cache
   │
Procedural world               procedural/  noise, MC, L-systems, WFC, Voronoi, SDF,
   │                           creatures, worldgen, roads, bridges, cities, houses, vegetation
   │                           world/       streaming (async region workers)
   │
Application layer              mcp/     JSON-RPC 2.0 stdio server + tool catalog (Qt-free)
                               ui/      in-engine 2D UI (Batch2D, widgets)
                               editor/  editor core (EditorDocument, gizmo, transform math)
                               tools/   MCP server, Qt-free editor
```

Measured module dependencies (`#include` scan of `src/` + `include/`):

| module | depends on |
|---|---|
| anim, particles, probes, water | — (FuhGLCore only) |
| procedural | anim, io (creature rig JSON) |
| render | anim, particles, probes, water, weather, procedural (*only* `noise.hpp` for the sky) |
| weather | particles, procedural (L-system lightning), scene (`EffectParams`) |
| scene | anim, io, particles, probes, render, water, weather |
| io | anim, scene |
| world | procedural, scene |
| ui | render, scene |
| mcp | io, scene, water |

Findings: the repository is Qt-free (the former Qt asset creator was replaced by `tools/editor`).
Two layering smells to fix when the systems are touched anyway: `render → procedural`
(noise belongs to math, i.e. FuhGLCore or a `core/` module) and `weather → scene`
(`EffectParams` coupling — weather should publish a state the scene maps).

## 2. Phase 0 — reproducible baseline (2026-11)

Build: CMake + Ninja, GCC 13, `-DFUHGL_LINUX_BACKEND=EGL`,
local FuhGLCore via `-DFUHGLGRAPHICS_FUHGLCORE_DIR`. Headless GL: Mesa llvmpipe 25.2
(GL 4.5) through surfaceless EGL.

| check | result |
|---|---|
| library + 40 examples + tools | builds; 3 compiler warnings → fixed (unused params/functions) |
| `fuhglgraphics_tests` (label `unit`) | 7.57 M checks, 0 failures |
| `gl_smoke_*` (label `gl_context`) | 32/32 pass (+1 new: `gl_smoke_profiler`) |
| CI | Linux / Windows / macOS build + unit, gl-smoke on llvmpipe, docs-screenshots PSNR gate |

### Inventory of the parts the master plan builds on

| plan phase | what exists | gap |
|---|---|---|
| 1 GPU resources | FuhGLCore RAII wrappers; every system allocates its own textures/FBOs | no central device/registry, no tracking, no transient pool |
| 2 Render graph | FuhGLCore `RenderGraph` (F31): named resources, topological order, feedback (TAA), per-pass enable; the renderer's whole post chain (20 passes) runs on it | one owned texture per name (no aliasing), no auto-skip of pass-through passes, undeclared reads (see §3), G-buffer/shadows/reflection outside the graph |
| 3 Shaders | renderer GLSL as files in `shaders/` embedded at build (`particle_glsl.hpp` and the character shaders still C++ literals); compiled at `create()`, linked lazily by the driver | no files/includes/permutations/cache/hot reload |
| 4 Materials | `fuhgl::render::Material` presets + per-item uniforms; water/glass/fire/decals have their own parameter structs | no common parameter block / instances |
| 5 Profiling | `lastFrameMs()` (CPU) + HUD; FuhGLCore has `Query` + debug-group helpers | → **done in step A1** (below) |
| 6 Scene runtime | `scene::Scene` node graph → `FrameData` → `SceneView` items per frame | no SoA runtime arrays |
| 7 Assets | content-hash `AssetCache` (G11), glTF loader | no database/UUIDs/dependency graph |
| 8–10 GPU-driven/LOD/streaming | FuhGLCore `lod.hpp`, `culling.hpp`, mesh simplification; `world/streaming` async regions | CPU culling + one draw per item |

## 3. Milestone A — GPU resources + render graph + profiling

### A1 — Frame profiler + graph introspection (done)

* `render/gpu_profiler.hpp`: `GpuProfiler` — nested scopes, CPU time + GPU time from
  `GL_TIMESTAMP` query pairs (core GL 3.3, nesting allowed), a 3-slot frame ring read back
  without stalling, KHR_debug group per scope (RenderDoc/Nsight show the same tree),
  `FrameCounters` (draw calls, triangles, instances, passes run/skipped),
  `ProfileAccumulator` (32-frame window mean + max; one-off spikes drop out),
  text/JSON formatting. CPU-only mode without GL for unit tests.
* `DeferredRenderer::profiler()`: scopes `reflection`, `shadows`, `gbuffer`, `post` (one
  child per executed graph pass), `hud`. On by default; `setEnabled(false)` = no-op.
* `render/render_graph_info.hpp` + `DeferredRenderer::postGraphInfo()`: declared
  resources (size, format, VRAM estimate), passes (inputs/outputs, ran last frame,
  averaged CPU/GPU ms), compiled order; `renderGraphToDot()` (Graphviz, skipped passes
  grey) and `renderGraphToJson()` — the data source for the editor's RenderGraph panel
  and a future MCP `render_graph` tool.
* Tests: `tests/test_profiler.cpp` (unit), `tests/gl_smoke_profiler.cpp` (GL: scopes,
  GPU timing, counters, graph order/ran flags/VRAM, profiler does not change the image).

**Baseline measured with it** (320×180, llvmpipe, SSAO + bloom on, 2 draw items; llvmpipe
times are CPU rasterizer times — only relative numbers matter):

* the post graph declares 20 passes, 14 ran, 6 were skipped (gi, fire, haze, glass, ca, comic);
* **7 of the 14 executed passes do no visible work** in that frame — `hbao`, `ssr`,
  `water`, `particles`, `volumetric`, `flare`, `dof` run as full-screen copies/constant
  writes because their effect is off or has no content: ≈ 1.9 ms of ≈ 7 ms post GPU time;
* the graph owns 17 full-resolution RGBA16F targets (one per chain step) — at 1920×1080
  that is ≈ 270 MiB for the HDR chain alone, while at most 2–3 are live at any time;
* first frame: ≈ 0.5 s in `lighting` = driver shader compile/link on first use (phase 3:
  warm-up / program binary cache).

### A2 — Pass-through elimination (done)

The hand-written bypass ternaries (`effectEnabled(Effect::Gi) ? "hdrG" : "hdr"`,
`transparentsOutput()`, …) are replaced by one generic routing step:

* every post pass has a rule (`PassRule`: *active?* + *pass-through?*), declared next to the
  graph in `buildPostGraph()`; `updatePassRouting()` evaluates them once per frame in
  execution order, enables/disables the passes and builds an alias table
  (bypassed output → resolved first input);
* all chain reads go through `chainSource(name)` (also custom `PostPass` inputs), so a
  consumer reads whatever really holds the data — no pass knows its neighbours any more;
* only passes whose *off* path is an exact copy of input 0 are pass-through (checked per
  shader: gi, ssr, water/particles/fire/haze/glass without content, volumetric, bloom,
  flare, taa, upscale at scale 1, ca, dof). Alpha differs (copies keep it, the old off
  paths wrote 1) but no pass before the tonemap reads it and the tonemap writes 1;
* `ssao`/`hbao` are not pass-through (they write a constant): they run once after being
  switched off (target = 1.0, `texSsao()` contract kept), then are skipped;
* introspection: `RenderGraphInfo::Pass::passthrough`, `Resource::aliasOf`, dotted alias
  edges in the DOT export; `DeferredRenderer::chainResource()` for external readers.

Result (same 320×180 scene as `gl_smoke_profiler`, llvmpipe, 3 runs each, A1 vs A2 build):
6 instead of 14 post passes run, frame GPU time ≈ 8.0 ms → ≈ 5.2 ms (−35 %).

Image check: the 76 CI reference commands (112 shots, 480×270) rendered with both builds.
All deterministic shots stay ≥ 52 dB PSNR to the A1 build (gate: 28 dB); nearly all differ
by at most 1 LSB. Cause verified: the old off-path "copies" sample with `texture()` +
linear filtering and are *not* lossless on llvmpipe (≈ 1 fp16 ULP per copy) — bypassing is
the more exact result. Larger local differences: comic-look edge pixels flipping at the
threshold (≤ 14 px), and `g10_hud` / `g38_weather_rain` / `g38_weather_storm`, which are
already non-deterministic run-to-run in the A1 build (frame-time text, rain streaks) —
a determinism finding for the weather particles to fix later.
Behaviour change: a bypassed pass's output texture is no longer written —
external code that read e.g. `postGraph().texture("hdrB")` must use `chainResource()`.

### A3 — Declared reads + transient aliasing (done; FuhGLCore F48)

In FuhGLCore (`render/graph.hpp`, all opt-in, F31 default behavior unchanged):

* `setPassThrough()` — the graph itself knows bypassable passes: a disabled pass-through
  pass aliases its first output to its resolved first input; `resolve()`, `texture()` and
  `PassContext` follow the alias;
* read validation — a `PassContext` read of an owned resource the pass did not declare
  (directly or via an alias) is reported once and counted (`undeclaredReadCount()`);
* transient aliasing — pure, unit-tested planner `planTransientAliasing()`: live interval =
  first write .. last read in the *effective* frame graph (enabled passes, aliases resolved),
  greedy slot reuse per size/format, a pass never reads and writes one texture; persistent,
  feedback and read-before-write resources stay dedicated. Pool textures are re-planned when
  the set of enabled passes changes (rare: effect toggles), FBOs re-attached;
* fix: `compile()` duplicated the feedback scratch textures on every resize.

In FuhGlGraphics: the renderer declares its pass-through passes to the graph, marks `hdr`,
`ssao`, `hbao` persistent (read via `hdrTexture()`/`texSsao()` or kept across frames) and
enables aliasing by default (`DeferredRenderer::setTransientAliasing()`). Guarded by
`FUHGL_RENDER_GRAPH_F48`: against a FuhGLCore without F48 it builds and behaves like A2.
`RenderGraphInfo` reports `aliasing`, `allocatedTextures`, `allocatedBytes`, `undeclaredReads`.

Results:

* undeclared reads: 0 in all 33 FuhGlGraphics and 31 FuhGLCore GL smoke tests;
* post-graph VRAM at 1920×1080 (default effects): 20 textures / 300.6 MiB → 7 textures /
  94.9 MiB (−68 %); with SSR, fog, DoF, flare and HBAO on: 8 textures / 110.7 MiB;
* images: 109/112 CI reference shots bit-identical to A2; the other 3 (`g10_hud`,
  `g38_weather_rain`, `g38_weather_storm`) are non-deterministic run-to-run already;
* contract: with aliasing on, only `hdrTexture()`, `texSsao()` and the `hbao` target stay
  valid after `render()`; other chain textures are reused within the frame.

Not done yet (follow-ups): G-buffer, shadow maps and the water reflection still live outside
the graph (own FBOs); moving them in lets the planner see the whole frame (A4/B).

### A4 — GPU resource registry (done)

New Qt-free module `gpu/` (`include/fuhglgraphics/gpu/gpu_resources.hpp`):

* `GpuResourceRegistry` — thread-safe record of every GPU allocation: debug name,
  category (gbuffer, postgraph, shadow, reflection, output, probe, particle, skinning,
  geometry, texture, ui, internal, other), kind (texture / renderbuffer / buffer /
  aggregate), lifetime (persistent / transient), GL name, extent, format, samples, bytes;
  live and peak bytes per category and in total; `shared()` = process-wide default;
* `TrackedResource` — move-only RAII registration: lives next to the FuhGLCore object it
  describes and unregisters with it, so ownership/lifetime of the record follow the
  resource (no rewrite of the RAII wrappers); `trackTexture()` / `trackRenderbuffer()` also
  set the KHR_debug object label (RenderDoc/Nsight show `FGG.gbuffer.albedo` etc.),
  `trackBytes()` covers memory owned elsewhere (FuhGLCore shadow maps, graph pool);
* `textureBytes()` (mips, layers/cube faces, MSAA samples), `formatGpuMemory()` (text table
  + largest resources), `gpuMemoryToJson()` (editor/MCP).

`DeferredRenderer` registers all 30 textures/renderbuffers it creates (re-registered on
resize/scale/MSAA change, removed on destruction) plus four size-tracked aggregates
(post-graph allocation from F48, single/cascade/cube shadow maps incl. VSM moments),
refreshed once per frame. `setGpuRegistry()` / `gpuRegistry()`.

Baseline at 320×180, 512² shadow map: 5.99 MiB in 23 records (post graph 2.64, G-buffer
1.76, shadow 1.00, reflection 0.37, output 0.22). Rule from here on: new GPU allocations come
with a `TrackedResource`; the systems the scene hands to the renderer (particles, probes,
skinning, water, UI, meshes/material textures) are migrated as they are touched.

**Bug found by the registry tests**: with MSAA the multisampled G-buffer textures were
attached via `glFramebufferTexture2D(GL_TEXTURE_2D, …)` → `GL_INVALID_OPERATION`; the MSAA
G-buffer had no colour attachments and every MSAA frame was dark/unlit (PSNR 8 dB to the
non-MSAA frame; `gl_smoke_render` excused it as a software-rasterizer quirk). Now attached
with `glFramebufferTexture` (GL 3.2 core): 41 dB, anti-aliased; the smoke test asserts no GL
error and a matching centre pixel on every driver.

Milestone A (A1–A4) complete: profiling, generic pass bypass, transient aliasing with read
validation, resource registry. Images unchanged except the MSAA fix.

### A5 — Full frame render graph (P0; done)

The G-buffer, the shadow maps and the water reflection are passes of the render graph, so
the planner sees, orders, culls and times the *whole* frame:

```
reflection -> shadows -> gbuffer -> ssao/hbao -> lighting -> gi -> ssr -> water -> particles
  -> fire -> haze -> glass -> volumetric -> bloom -> flare -> taa -> upscale -> ca -> dof
  -> tonemap -> [custom passes] -> comic -> present          (HUD: drawn after the graph)
```

Implementation (no pass rewrite, bodies unchanged):

1. **FuhGLCore F50** — `RenderGraph::setPassSelfTargeted()`: the pass is ordered / culled /
   introspected through its declared inputs/outputs, but the graph creates and binds no FBO;
   outputs may be declare-only externals (`addExternal(name, nullptr, w, h)`), which is what
   the raw-handle shadow kit (`shadowMaps`) needs. Plus a stable `resolvePassOrder()` (lowest
   declaration index first among ready passes) so independent passes keep their order —
   with LIFO the reflection slipped behind the shadows → gbuffer chain and ran mid post chain.
2. **Renderer** — `buildPostGraph()` declares `reflection` (→ `refl`), `shadows`
   (→ `shadowMaps`) and `gbuffer` (reads `shadowMaps`, writes the G-buffer textures) first.
   Their bodies are the former `render()` blocks (`renderReflection`, `renderShadows()`,
   `renderGBufferPass()`); the per-frame inputs reach them through `frame_` (filled by
   `render()`, cleared afterwards). Culling uses the same rule mechanism as the post passes
   (`reflection` only with a water surface, `shadows` only when a shadow mode is on).
3. **Introspection / timing** — `postGraphInfo()` and `frameGraphInfo()` are the same
   snapshot now (whole frame, one execution order, per-pass CPU/GPU time). The profiler tree
   is unchanged: `reflection`, `shadows`, `gbuffer`, `post` are top-level scopes, the post
   passes are children of `post` (opened lazily by the first post pass).
4. **Order-sensitive state kept exactly**: the sky sun disk and the TAA jitter are applied at
   the start of the `gbuffer` pass (after the reflection, as before), `prevViewProj_` is
   updated at its end.

Verification: identical images — 7 scenes (G3 deferred ×3 incl. upscale/no-fx, scene graph,
landscape with CSM, landscape with PCSS + point shadows, sea state with planar reflection)
are byte-identical to the pre-change renderer (PSNR 99 dB, `cmp` equal); all 41 unit + GL
smoke tests pass, `gl_smoke_profiler` asserts the self-targeted frame passes, the leading
order `reflection → shadows → gbuffer` and one-graph consistency. No new VRAM: the frame
targets stay the renderer's own (external) resources.

Measured (llvmpipe, 320x180 `gl_smoke_profiler`, frame 40, 9 runs each): median CPU frame
10.5 ms before vs 10.5 / 12.6 ms after (two series) — no difference beyond the run-to-run
noise of the software rasterizer (min..max 10..16 ms); draw calls, triangles and output are
identical, the structural cost is three more graph passes (a few `std::function` calls per
frame), far below the noise floor.

Remaining (not part of A5): the HUD/UI pass stays outside the graph (a no-output pass must
run last); G-buffer/shadow/reflection targets are dedicated, not aliasing candidates.

## 4. Milestone B — shaders, materials, scene runtime, assets

### B1 — Shader library (done)

New Qt-free module `shader/` (`include/fuhglgraphics/shader/shader_library.hpp`):

* **named sources** — the renderer's 40 GLSL blocks are registered under virtual names
  (`deferred/gbuffer.frag`, `deferred/lighting/pbr.glsl`, `fx/fire.frag`,
  `fuhgl/shadow_kit_funcs.glsl`, …). The former C++ string concatenation of the lighting
  shader is now a composer source with 11 `#include`s (`deferred/lighting.frag`), SSR
  includes the wetness block the same way. `exportSources(dir)` writes them as files,
  `setSourceDirectory(dir)` lets edited files override the embedded text;
* **preprocessor** (pure, unit-tested) — `#include` relative to the including file, then from
  the root; `#pragma once`; cycle/depth/missing-file errors with `file:line`; `#version`
  hoisted, defines (permutations) right after it; a per-line origin table maps driver logs
  (Mesa `0:12(5)`, NVIDIA `0(12)`, generic `ERROR: 0:12:`) back to `file:line:col` — no
  reliance on driver `#line` semantics;
* **program-binary cache** — key = hash of the preprocessed stage texts + driver id
  (content-addressed, edits never hit stale entries); in memory by default, on disk with
  `setBinaryCacheDirectory()`; a binary the driver rejects falls back to compiling;
* **hot reload** — `pollChanges()` watches the override files a program used;
  `DeferredRenderer::reloadShadersIfChanged()` rebuilds; a broken edit keeps the previous
  programs and reports the mapped error (`lastError()`);
* **stats** — builds, compiles, memory/disk hits, rejects, failures, compile/load ms;
  `dependenciesOf(program)`; reflection stays on `fuhgl::Program::activeUniforms()`.

The renderer builds all 24 programs through `DeferredRenderer::shaderLibrary()` (default
`ShaderLibrary::shared()`) and takes them over from the previous Impl when only sizes changed.

Measured (llvmpipe, Mesa's own shader cache disabled — the situation on drivers without one):

| | before | B1 |
|---|---|---|
| `resize()` / render-scale change | 240 ms (all 24 programs recompiled) | **2.8 ms** (programs reused) |
| `create()`, cold | 289 ms | 253–262 ms |
| `create()`, second process with disk cache | 289 ms | 74–104 ms (0 compiles, 24 disk hits) |

Images: 109/112 CI reference shots bit-identical (the other 3 are non-deterministic already).

**Shader files.** The renderer's 38 GLSL blocks are plain files under `shaders/`
(`shaders/deferred/...`, `shaders/fx/...`; virtual name = path relative to `shaders/`).
`cmake/EmbedShaders.cmake` turns them into one generated source at build time (byte arrays,
so no MSVC string-literal limit; re-run on every edit through the custom command's
dependencies). `registerDeferredShaderSources()` adds the embedded set to the library; the two
composer programs (`lighting.frag`, `ssr.frag`), `material/block.glsl` and FuhGLCore's shadow
kit stay in C++. Files are ASCII-only (a test checks it). Rendering is bit-identical to the
literal version (reference shots 99 dB, all GL tests pass).

The particle (billboard, emit, integrate) and character (morph, pose driver, skinning, skin/eye pixel, SSSS) shaders
live in `shaders/particles/` and `shaders/character/` the same way (`shader::embeddedSource(name)`; `.comp` is embedded
too). Material permutations (opt-in `DeferredRenderer::materialPermutations`): the G-buffer fragment shader
keeps its four per-material features (albedo texture, normal map, height map/POM, sim tint) as runtime
branches by default; with `MAT_STATIC` + `MAT_TEX/NORMAL/HEIGHT/SIMTINT` defines the library compiles one
variant per feature set (max 16, lazily on first use, program-binary cached), so a material without a
height map never runs the parallax march. Output is bit-identical (`gl_smoke_material_permutations`).
Skinned items keep the single skinning program. Next in B: the material system (B2).

### B2a — Material blocks (done)

`render/material_block.hpp`:

* `MaterialBlock` — one std140 block per material (96 B): base color + opacity, emission,
  metallic / roughness / AO / parallax scale, texture flags + parallax layers, transmission
  + IOR, four custom parameters — the common parameter set the special materials (glass,
  water, terrain, vegetation, …) will map onto;
* `materialBlockFrom(const fuhgl::render::Material*)` maps the FuhGLCore preset materials;
* `MaterialInstance` — overrides selected parameters of a base material (or of the item's
  material) without copying textures/programs; `DeferredRenderer::setMaterialInstances()`
  (parallel to `SceneView::items`, like `materialIds`);
* `MaterialBlockBuffer` — per frame all used materials are deduplicated into slots and
  uploaded in **one** orphaned UBO update; per draw one `glBindBufferRange` (binding 2);
* GLSL: `material/block.glsl` (`kMaterialBlockGlsl`) declares the block and aliases the old
  uniform names (`uAlbedo`, `uMetallic`, …), so the G-buffer shader body is unchanged.

G-buffer pass per draw: before 14 `glUniform*` calls with 14 name lookups; now 4
`glUniform*` through locations looked up once per frame + 1 `glBindBufferRange`, textures only
re-bound when they change. On llvmpipe this is not measurable (2000 draws ≈ 13 ms both ways —
the driver's ≈ 6.5 µs per draw dominates); the point is the data layout: material parameters
now live in a GPU buffer indexed per draw, which GPU-driven rendering (C, indirect draws with a
material index) needs. Profiler counter `FrameCounters::materialSlots`. Images: 109/112
bit-identical (the 3 others non-deterministic already).

Found on the way: `fuhgl::Buffer::setData/setSubData` act on whatever buffer is bound to the
target — callers must `bind()` first (the material upload initially overwrote the lights UBO).

### B3a — Scene runtime hot paths (done)

Measured first (callgrind, 20k nodes with one mesh each, 40 fills): `computeAabb` 27 %,
`localMatrix` 10 %, `MeshComponent::fill` 10 %, `dynamic_cast` ≈ 15 %, malloc/free ≈ 10 %
(the inline preset materials were destroyed and re-created every frame). Fixes, no API change:

* inline presets persist per mesh entry and are synced in place (stable pointers);
* `FrameData` keeps the capacity of its per-item vectors across frames;
* world AABB of a mesh box via the exact centre/|M|·extent transform instead of 8 corners;
* `Component::asMesh()/asWater()/asTerrain()` virtual queries instead of `dynamic_cast` in
  the per-frame paths;
* `Node::localMatrix()` composes TRS directly instead of three 4×4 products.

Result: **2.20 G → 0.96 G instructions (−56 %)**; wall time (min of 3, noisy shared machine)
10k nodes 2.5 → 1.9 ms, 100k nodes 42.5 → 30.6 ms. Images: 109/112 bit-identical.
Tried and dropped: an identity fast path for `world * localOffset` (−1.5 %, not worth the code).

Still pointer-chasing (100k nodes scale super-linearly): the next step is the flat runtime
view of the plan — transforms/AABBs/draw records in contiguous arrays, rebuilt on structural
change, updated linearly — which GPU-driven culling (C) will consume directly.

### B3b — Runtime scene view (done)

`scene/runtime_view.hpp`: `RuntimeView` — the flat pre-order linearization of the graph:

* `sync(root)` rebuilds the record array (`Node*`, parent index, depth) when the global
  structure stamp changed — every node/component add/remove bumps it (`graphStamp()`),
  structural edits are edit-time events, so the rebuild is O(n) at edit time only;
* `update()` runs two linear passes over the contiguous records: pre-order world-matrix
  composition (parents first), reverse pre-order world AABBs (children first) — the same
  values as the former recursive `Node::updateWorld()` (removed; the flat view is the
  single implementation now, `computeAabb()` stayed on Node);
* `Scene::fillFrame()` walks the flat records (`fillFlat`): identical pre-order effects
  merge + component fill, culled subtrees skipped by depth (the depth field replaces the
  recursion); camera search is a flat pre-order scan (`Scene::runtimeView()` exposes the
  records for tests and future GPU-culling consumers);
* no API change: `fillFrame()`/`updateWorldTransforms()` signatures and output are
  unchanged.

Measured (this container, Release): 100 000 nodes, 10-wide tree — update 5.9–7.9 ms,
fill 9.1–14.8 ms. B3a had measured 30.6 ms fill wall time on a different (noisier shared)
machine — the numbers are directional, the structure is what matters: one contiguous
record per node, no unique_ptr chasing, no recursion in the per-frame path.

Tests: `test_scene_runtime.cpp` extends the B3a checks with a 32-deep chain (world matrix ==
composed local matrices, AABB propagated to the root), structure-stamp invalidation (a new
child appears in the next fill without a manual rebuild), frustum-culling parity (culled
subtree skipped by depth) and the printed 100k-node measurement.

### B3c — Opt-in change tracking (done)

`Scene::setChangeTracking(true)` makes `RuntimeView::update()` incremental; default is **off**
(full recompute, bit-identical to before — `Node` fields are public, so edits can't be
detected automatically):

* writers report edits with `Node::touch()` (sets the node's dirty flag, bumps the global
  `contentStamp()`); `markContentChanged()` bumps the stamp only. Already wired: scene
  commands (create/set transform + undo), `AnimationPlayer::applyTo` (only on changed
  values), scene deserialization, terrain commands (+ undo);
* idle frame (stamp unchanged, no structure change): O(1), zero recomputation;
* otherwise pass 1 (pre-order) recomputes world matrices of dirty nodes and their subtrees,
  pass 2 (reverse) recomputes AABBs of changed nodes and propagates to ancestors;
  structure change → full update;
* contract: with tracking on, an edit without `touch()` is not picked up (tested).

Measured (Release, llvmpipe container, 100 000 mesh nodes): idle 0.0000 ms, one moving leaf
0.66 ms, full recompute 31.8 ms. Tests: incremental result == full result bit-for-bit
(world matrices + AABBs) after leaf/inner/mesh-entry/structure edits, update counters.

### B3d — Scene queries on the runtime view (done)

`scene/scene_query.hpp` (pure CPU): `findNodes(RuntimeView, SceneQuery)` is one linear pass over
the flat pre-order records — filters for exact/substring name, component kind (`mesh`, `light`,
`camera`, …), depth range, subtree (`under`), world-AABB box or sphere, optional nearest-first
sort, `limit` with an exact `total`; `nodePath` / `resolveNode` / `subtreeEnd` give "root/a/b"
addressing (a bare name resolves to the first pre-order match, like the older scene_* tools).
No database in between (InMemDB was evaluated and dropped): the structure the renderer traverses
is the structure that is queried, so answers cannot drift from what is drawn.

MCP tools (`tool_catalog_scene_query.cpp`, all call `updateWorldTransforms()` first so bounds are
current): **`scene_find`** (the filters above, hits with path/components/position/bounds),
**`scene_select`** (`set|add|remove|clear|get` by `paths` and/or the same filters; the selection
is `ToolHost::selection`, paths resolved lazily — removed nodes stay listed with `exists:false`),
**`scene_inspect`** (one node: TRS, world position, bounds, parent/children, components with key
fields; default target = first selected node), **`scene_query`** (statistics: node count, max
depth, component counts, world bounds, optionally for a subtree). Read-only apart from the
selection, so they need no command-stack routing.

Measured (Release, llvmpipe container, 101 000 nodes): name substring 3.3 ms, component filter
2.1 ms, box 0.9 ms, sphere + distance sort 1.1 ms, subtree 0.24 ms. Tests: `test_mcp.cpp`
(`testSceneQueryTools`: filters, spatial queries, limit/total, selection modes, inspect, edit
→ next query follows, path/subtree helpers).

### B4a — Asset database (done)

New Qt-free module `assets/` (`include/fuhglgraphics/assets/asset_database.hpp`), the
pipeline *source → import settings → dependency graph → derived asset*:

* **stable ids** — 128-bit random id per source in a sidecar `<file>.fggmeta` (JSON: id +
  import settings); moving a file with its sidecar keeps the id, a copied file+sidecar gets a
  fresh id (the previous owner keeps it — deterministic), a deleted sidecar is restored;
* **change detection** — size + mtime fast path, FNV-1a content hash otherwise; the index
  (`<cache>/assetdb.json`) lets a new session skip hashing unchanged files (0 hashes);
* **importers** per extension report dependencies through `ImportContext::readDependency()`:
  shaders inline their `#include` graph (transitive, `#pragma once`, cycle errors), `.gltf`
  tracks external buffer/image URIs, everything else passes through; custom importers via
  `registerImporter()` (with a version that invalidates their derived data);
* **incremental import** — derived key = hash(importer + version, content, settings, content
  of every dependency) → `<cache>/derived/<key>.bin`; only assets whose key changed are
  re-imported (an edited include re-imports exactly its includers), identical inputs share an
  entry;
* `load()` / `loadAsync()` (std::future), `dependents()`, `records()`, `setImportSettings()`.

Not yet: GPU-side asset objects (textures/meshes created from derived data), the editor asset
browser, wiring the shader library to read through the database — next steps once the world
streaming (C) needs asynchronous asset loads.

### B4b — GPU asset pipeline (done for meshes + raw textures)

The missing *derived → GPU* stage of the plan (`source → importer → derived → GPU asset`):

* `assets/mesh_pack.hpp` — the binary derived formats (pure, unit-tested): a mesh pack
  `"FGGM"` (all glTF primitives in order) and the raw texture layout `"FGGT"` (RGBA8);
* the glTF importer (version **2**, its old derived data is invalidated) now emits the
  packed geometry instead of passing the source through — GPU assets are created from
  content-hash keyed, incrementally re-imported bytes; external buffer/image URIs stay
  tracked dependencies; glTF-embedded **images** are not part of the mesh pack yet (the
  decoder exists since G2b, the per-image derived blobs are the open step);
* `gpu/gpu_assets.hpp`: `GpuAssets` — the cache of GL assets over the database:
  `requestMeshes(id)` / `requestTexture(id)` return resident objects or start an async
  load (`loadAsync`); `update()` completes finished loads on the GL thread (unpack →
  `Mesh::create` + `setMeshData`, texture upload); assets with identical derived data
  **share their GL objects** (dedup by derived key); `release()`/`clear()` evict;
  `reloadIfChanged(id)` recreates when the derived key changed (source or dependency
  edited) and keeps identical objects; `stats()` (created/deduped/pending/evicted/failed,
  resident mesh + texture bytes); meshes are size-tracked in the A4 registry (category
  Geometry), textures are registered as `TrackedResource` records that die with the asset;
* no Qt, no exceptions, GL 3.3 baseline (no compute needed for the upload path).

Tests: `test_gpu_assets.cpp` (formats: roundtrip single/multi-primitive, bad magic,
truncation, broken stride, texture extent checks; GpuAssets bookkeeping without GL) and
`gl_smoke_gpu_assets.cpp` (project with the quad glTF + a copy + a raw texture: async
create, exact vertex/index counts, dedup shares the GL meshes, registry bytes, reload
after an edit creates new objects with the new key, release/clear empties everything).

**B4c — PNG/JPEG textures through the database (done):** `.png`/`.jpg`/`.jpeg` now have an
importer (version 1) that decodes with `io::decodeImage` (Qt-free, size-limited) into the
`"FGGT"` RGBA8 layout (`packTextureRGBA8`); `GpuAssets::requestTexture(id)` uploads it like a
raw texture, derived bytes are content-hash keyed (dedup, incremental re-import). A source
that already is an `"FGGT"` blob passes through; undecodable files fail the import with the
decoder's message. Tests: `test_asset_database` (real 2×2 PNG → FGGT pixels),
`gl_smoke_gpu_assets` (PNG → GL texture 2×2, release).

**B4d — asset browser as MCP tools (done):** `ToolHost::assets` + `asset_list` (type/path
filter, limit), `asset_info` (by path or id: derived key, settings, dependencies, dependents)
and `asset_import` (scan + incremental import). Qt-free, so the Qt-free editor (Editor 2.0)
and LLMs share one view of the project; the edit → dependent re-import loop is tested
(`test_mcp.cpp::testAssetTools`).

**B4e — glTF materials, embedded images, animations as derived data (done):** the glTF
importer is now version 3. The derived blob stays the mesh pack ("FGGM"), followed by an
optional trailer `[payload][u32 size]["FGGX"]` (`assets/gltf_pack.hpp`): the decoded images the
materials use (GLB-embedded ones included, remapped compactly), the material subset (factors +
image indices, glTF texture → image already resolved), the material of every primitive and the
animation clips (`anim::AnimationClip`, node-name keyed). Old readers (`unpackMeshDataList`) ignore
the trailer, so the mesh path is untouched; everything is content-hash keyed, i.e. an edited
embedded image or clip re-imports, dedups and reloads like geometry. `GpuAssets` gets
`requestMaterials(id)` → `GpuMaterialAsset` (mipmapped GL textures tracked in the registry,
preset `Material`s pointing into them, `materialOfPrimitive(i)`) and `requestAnimations(id)` →
`GpuAnimationAsset` (clips for `AnimationPlayer`, no GL objects); same async protocol, dedup by
derived key (sharers keep one texture set; the last owner frees it), `release/clear/reloadIfChanged`
cover all four kinds. Tests: `test_gpu_assets.cpp` (trailer roundtrip/corruption, mesh path
unchanged) and `gl_smoke_gpu_assets.cpp` (embedded PNG → GL texture, dedup, registry, release).

### B4f — shader library through the asset database (done)

`ShaderLibrary::attachAssets(db, "shaders/")` adds the project database as a source layer:
lookup order **override directory > database > embedded**. Names map to `<prefix><name>`;
the library reads the *source* file (`AssetDatabase::readSource`), not the include-flattened
derived data, so its own preprocessor keeps the `file:line` origin mapping of compiler logs.
Change tracking uses the database content hash (a stamp next to the override mtime):
`pollChanges()` rescans the project (`autoScan`) and bumps `generation()`, so
`DeferredRenderer::reloadShadersIfChanged()` hot-reloads project shaders exactly like override
files; a database file shadows an embedded source of the same name, `sourceNames()` lists both.
Nothing changes without `attachAssets` (embedded stays the default). Tests: unit
(`test_shader_library`: precedence, includes via db, hash change detection, detach) and
`gl_smoke_shader_library` (renderer hot reload from the database incl. restore/detach).
Open: `.glsl` derived data (flattened) is still unused by the library.

## 5. Milestone C — GPU culling, indirect rendering, LOD, streaming

### C1 — Culled instance batches (done)

FuhGLCore already had a GPU culler (F34: compute frustum test, compaction, indirect draw) —
unused by FuhGlGraphics. `render/instance_batch.hpp` puts it to work:

* `InstanceBatch` — one mesh × many world transforms (vegetation, rocks, props, buildings);
  GL ≥ 4.3: `fuhgl::render::GpuCuller` (one compute dispatch + one `glDraw*Indirect`);
  GL 3.3: the same sphere test on the CPU (`cullSpheres()`, pure) + a compacted divisor-1
  instance buffer on its own VAO over the mesh buffers;
* `DeferredRenderer::setInstanceBatches()` — batches are culled once per frame and drawn
  into the G-buffer through the material block path (B2); shadow passes draw all instances
  (the mesh's own instance data), so off-screen casters still cast;
* profiler counter `instanceBatches`.

Measured (llvmpipe, 192×108, boxes on a ground plane, shadows on):

| instances | per-item draw items | batch GPU path | batch CPU path |
|---|---|---|---|
| 10 000 (8 064 visible) | 10 001 draws, 14.8 ms | 2 draws, 10.9 ms | 2 draws, 9.3 ms |
| 40 000 (31 164 visible) | 40 001 draws, 62.8 ms | 2 draws, 40.6 ms | 2 draws, 39.3 ms |

Frames are pixel-identical to the per-item reference on both paths; the visible count equals
the CPU reference exactly. On llvmpipe the vertex work of the culled instances is the saving;
on hardware the 20 000× fewer draw calls dominate.

### C2a — Scene instancing through culled batches (done)

* `scene::Instancing::culled` (opt-in, serialized): a `MeshComponent` on such a node keeps one
  persistent `InstanceBatch` per mesh entry and emits it in `FrameData::instanceBatches`
  (→ `DeferredRenderer::setInstanceBatches()`) instead of an instanced draw item;
* the world transforms are re-uploaded only when the node transform or the local instances
  change (`InstanceBatch::uploads()`); with the explicit layout the transforms are compared in
  place (no per-frame copy);
* `worldgen_screenshot` and `vegetation_showcase` grass layers use it: CI shots ≥ 79 dB to
  before (≤ 76 differing pixels — draw order of the grass vs. the other items).

Measured (llvmpipe, 50 000 explicit grass instances, camera inside the field, 5 858 visible):
G-buffer 24.1 → 7.4 ms (−69 %), frame CPU 25.5 → 8.7 ms, fill + upload 1.6 → 1.1 ms. With the
camera seeing ~80 % of the field the batch path is only on par (nothing to cull).

### C2b — LOD inside instance batches (done; GPU path needs FuhGLCore F49)

* FuhGLCore F49: `GpuCuller::cull(viewProj, cameraPos)` + `setDistanceRange()` — the compute
  test also checks the camera distance of the sphere centre; adjacent bands partition the
  instances exactly; `setBoundingSphere()` shares level 0's sphere between the levels;
* `InstanceBatch::create(LodMesh&)` — one culler (GPU) or one bucket + VAO (CPU) per level;
  every visible instance is drawn with the level its distance selects (`lodLevel()`, the
  `LodMesh::selectLevel` semantics); shadows use level 0; without F49 LOD batches fall back to
  the CPU path (`FUHGL_GPU_CULLER_F49`);
* scene: a `culled` mesh entry with `MeshEntry::lod` becomes a LOD batch automatically.

Test: 10 000 boxes, level 1 (flat box) beyond 18 m — GPU and CPU paths both draw 95 / 7 969
instances per level = the CPU reference, identical frames.

### C3a — World streaming: upload budget, region cache, registry (done)

G42 already streamed chunks of a generated world (worker builds, nearest first, count-limited
uploads, unload hysteresis, LOD chains). Measured on a 400 m world (8×8 chunks): build 170 ms
per chunk on a worker, 11.6 MiB CPU data, upload 5–9 ms per chunk *at once* on the GL thread
(worst frame 19 ms), and returning to an area rebuilt every chunk. New, opt-in in `StreamParams`:

* `uploadBudgetMs` — chunks are uploaded one LOD level per step until the GL-thread budget is
  spent and attached to the scene only when complete (no partial pop-in);
* `uploadSliceBytes` (F51, needs FuhGLCore `FUHGL_MESH_UPLOAD_F51`) — with a budget, copy at
  most N bytes of one buffer per step (`Mesh::beginMeshData/continueMeshData`) instead of a
  whole LOD level; the bounding spheres of all levels are always computed on the workers
  (`ChunkMeshData::spheres`), so the GL thread no longer scans vertices. Measured (llvmpipe,
  194 meshes / 113 MiB, largest level 7 MiB): `setMeshData` 21.2 ms total / 1.65 ms worst →
  15.5 ms / 1.06 ms with the precomputed sphere; sliced 256 KiB: worst single step 0.06 ms.
  The resident set is identical with and without slices (gl_smoke_streaming);
* `cacheBytes` — the CPU data of resident chunks is kept and moved (no copy) into an LRU
  region cache on unload; re-entering a cached chunk skips the worker rebuild;
* resident chunk geometry is reported to the GPU registry (A4, category geometry;
  `WorldStreamer::setGpuRegistry()`), `WorldStreamer::stats()` (builds, uploads, cache hits /
  evictions / bytes, build ms, last / max upload ms, resident bytes); `ChunkData::buildMs`,
  `byteSize()`.

Result (2 ms budget, 512 MiB cache, A → B → A): mean update with uploads 5.4–7.9 → 0.8–1.7 ms,
worst frame 19 → 9 ms (one large terrain level-0 buffer), returning to A 883 → 195 ms
(8 of 10 chunks from the cache). Defaults unchanged (budget 0, cache off).

### C3b — Vegetation prototype pools (done)

Measured on the same 400 m world: every tree and bush was a unique generated mesh — 600 bushes
= 339 MiB, 600 trees = 123 MiB of CPU data inside `GeneratedWorld`, ~0.9 s of generation;
nothing could be instanced. `WorldGenParams::vegetationVariants` (opt-in, default 0 = unchanged)
generates one mesh per (habit, temperature × humidity × stand density / shade bucket, seed
variant) and reuses it: `PlacedMesh::prototype` → `GeneratedWorld::vegetationPrototypes`,
the size difference moves into `PlacedMesh::scale`, `GeneratedWorld::meshOf()` resolves either
form (streaming, MCP and the worldgen example use it). The RNG stream is untouched, so the
placement is identical; results stay deterministic.

| variants | prototypes | vegetation data | generateWorld |
|---|---|---|---|
| 0 (unique, default) | — | 462 MiB | 907 ms |
| 4 | 120 | 56 MiB | 245 ms |
| 8 | 205 | 91 MiB | 304 ms |

`worldgen_screenshot --vegetation-variants N`. Static chunk batching still merged every plant
(`buildChunk` unchanged) — solved by C3c.

### C3c — Instanced vegetation streaming (done)

`StreamParams::instancedVegetation` (opt-in): prototype plants are no longer baked into the
chunk meshes; `buildChunk` only records their world transforms (`ChunkData::instances`). The
streamer keeps one shared LOD chain per prototype (same policy as the batched objects,
simplified on a background thread — doing it on the GL thread stalled the first frame by up to
215 ms) and one culled LOD `InstanceBatch` per prototype over all resident chunks
(`WorldStreamer::instanceBatches()` → `DeferredRenderer::setInstanceBatches()`,
`setBatchSetup()` for materials). Batches follow loads/unloads; `preload()` also waits for
the prototype LOD chains. `InstanceBatch::setTransforms(nullptr, 0)` now empties a batch.

400 m world, 8 vegetation variants (llvmpipe):

| | baked chunks (C3a) | instanced vegetation (C3c) |
|---|---|---|
| `buildChunk` | 395 ms, 25.8 MiB | **2 ms, 0.3 MiB** |
| resident chunk geometry | 82–147 MiB | 2–3 MiB (+ shared prototypes) |
| settle after a camera jump | 869–892 ms | **21–35 ms** |
| worst `update()` | 6.8 ms | 5.3 ms |

Plants appear once their prototype's LOD chain is ready (background thread); trees and
bushes cast shadows as before.

### C4 — streaming cities (done)

Cities (`PlacedCity`: slabs + buildings/bushes/landmarks as city-local meshes) joined the
chunk pipeline — opt-in, `StreamParams::streamCities` (default off: they attach as before):

* `prepareCityChunks(world, params)` cuts all cities into chunk parts **once** at streamer
  setup (slabs by triangle centroid over the chunk rectangle, buildings/bushes/landmarks by
  world position); the result is read-only afterwards and shared with the workers via
  `shared_ptr` (`ChunkScheduler` takes it, `WorldStreamer` prepares it itself);
* `ChunkMeshKind` 12 → 17 (`CityGround`, `CityRoads`, `CityPavements`, `CityDistricts`,
  `CityWalls`) with draw-distance presets; `ChunkMeshData` carries `city`/`cityBuilding`
  tags for placed objects;
* `buildChunk(..., &cityParts)` consumes the parts: flats become world-space City* meshes,
  buildings/landmarks become tagged `Building*` LOD chains, bushes join the chunk's batched
  `Bushes` mesh; without the map no city meshes are built (the opt-in is the caller's);
* `EntrySetup` signature grew to `(entry, kind, building, city, cityBuilding)`.

Tests: `testCityStreaming` (preservation — every slab triangle exactly once over the chunks,
all placed objects accounted, second preparation bit-identical, build produces the tagged
City*/Building* meshes) + the updated `gl_smoke_streaming`. Determinism verified (world
hashes unchanged).

### C5 — City house pools (done, opt-in)

Measured on a 240 m city (30×30 cells, 507 houses): every house was a unique mesh set —
462 MiB of CPU geometry and ~5.3 s generation. `WorldGenParams::cityHouseVariants` (default
**0**: nothing changes, hashes unchanged) pools them like C3b pools vegetation:

* a house is keyed by (style, floors, footprint rounded **down** to cellSize/4 so it never
  outgrows its lot, biome, wealth/temperature/humidity in 3 levels, seed slot `< N`); the
  prototype is generated from that quantized key only (canonical context + key-derived seed),
  so it does not depend on which lot asks first;
* `GeneratedWorld::housePrototypes` holds the shared mesh sets, `PlacedMesh::housePrototype`
  the index (the house's own meshes are then empty), `GeneratedWorld::houseOf(pm)` resolves
  either case; placement, rotation and facade/roof material stay per house, a small
  deterministic tint (±6 %) keeps neighbours from looking identical;
* embedded cities append their prototypes to the world pool (indices shifted); the world hash
  includes the prototypes only when present; `buildChunk`, MCP `procedural_worldgen`
  (`cityHouseVariants`) and `worldgen_screenshot` (`--city-house-variants N`) resolve through
  `houseOf()`.

| 240 m city, seed 7 | unique (0) | `cityHouseVariants = 1` | `= 3` |
|---|---|---|---|
| prototypes | – | 76 | 150 |
| house geometry | 462 MiB | **108 MiB** | 171 MiB |
| world generation | 5.3 s | **1.7 s** | 2.1 s |

Tests: `testHousePooling` (placement unchanged, meshes live in prototypes, deterministic
hash, bytes shrink, every house still streams its wall mesh).

### C5b — Instanced house prototypes (done, opt-in)

`StreamParams::instancedHouses` (needs a pooled world): houses with a `housePrototype` are no
longer baked into the chunk meshes; `buildChunk` records one world transform per house and
mesh part (walls / roof / details / glass, + interior and doors with
`includeBuildingInteriors`) in `ChunkData::instances`. The C3c machinery is generalized:
batch keys `>= kHouseProtoKeyBase` address (house prototype, part) — `houseProtoKey()` /
`housePrototypeOfKey()` / `housePartOfKey()` — the prototype LOD chains are simplified on the
prototype worker, one culled LOD `InstanceBatch` per key follows loads/unloads, and
`BatchSetup(batch, kind, key)` sets the material (the app maps the key to
`housePrototypes[i].facade/roofMaterial`; glass defaults to no shadow). Unpooled houses and
the landmarks stay baked; the per-house tint does not apply to instances.

Small test world (200 m, 98 houses, 53 prototypes, `gl_smoke_streaming`):

| | baked | instanced |
|---|---|---|
| resident chunk meshes | 525 | **133** |
| chunk GPU geometry | 87.8 MiB | **28.9 MiB** (+ 212 shared prototype-part batches) |

The batch count is prototypes × parts (53 × 4), the instance count equals the resident
house parts exactly (asserted). Tests: `testHousePooling` (instances == non-empty parts, no baked
house walls, unpooled worlds untouched), `gl_smoke_streaming` (batches, setup once per batch,
draw, baked comparison).

## 6. Phase 11 — procedural world pipeline

### 11a — Explicit pipeline stages (done)

`generateLandscape` already ran as a pipeline over one shared `GeneratedWorld` (terrain →
erosion/rivers → splat/climate/biomes → settlements/roads/houses → vegetation → life), but as
one 1 200-line function: not observable, not measurable, not extensible. Without rewriting it:

* `procedural::WorldStage` {Terrain, Hydrology, Climate, Settlements, Vegetation, Life; City for
  Mode::City} marks the stage boundaries;
* `generateWorld(params, &report)` → `WorldGenReport` with per-stage time and the cumulative
  world hash after each stage; `firstDivergence()` names the first stage where two runs differ
  (determinism debugging across platforms / after code changes);
* `WorldGenParams::stopAfter` — previews (terrain only, terrain + climate, …) for the editor and
  MCP; `WorldGenParams::stageHooks` — custom stages that read/modify the shared world data
  right after a stage (visible to all later stages; stages are not re-run);
* MCP `procedural_worldgen`: `stopAfter`, `vegetationVariants`, and the result carries
  `stages` (name + ms) and `worldHash`.

Worlds are bit-identical to before (all stage hashes equal). The first profile already points
at the next target — 400 m world: terrain 52 ms, hydrology 7, climate 17, settlements 44,
**vegetation 836**, life 28 (with 8 vegetation variants: vegetation 143, total 984 → 281 ms).

### 11b — Parallel vegetation stage (done)

Profiled (callgrind): 80 % of the whole world generation was `VegetationGenerator::generate`
(space colonization + leaf geometry), one plant after the other. The generator is stateless, so
the stage now runs in three phases: placement + parameters sequentially (the RNG stream is
unchanged), mesh generation as jobs on a small thread pool (`WorldGenParams::workerThreads`,
0 = auto ≤ 8, 1 = sequential; every job owns its output slot), assignment sequentially.
Worlds are bit-identical for any thread count (test: 1 / 3 / 8 threads, unique and pooled).

400 m world, 4 cores: vegetation 836 → 202 ms, **total 984 → 398 ms**; with 8 vegetation
variants: vegetation 143 → 76 ms, total 281 → 224 ms.

## 7. Phase 12 — coupled world simulation

### 12a — Shared world state (done)

**Finding:** climate, weather, wetness, water, vegetation and fire existed side by side.
Rain changed only the renderer's global G22 wetness; fire (G44) was a hand-placed visual;
the generated climate/flow/biome maps were not read after generation. Nothing fed back.

`world::WorldSimulation` (`world/simulation.hpp`) is one coarse grid over the generated
terrain (default 128 cells on the long axis, initialized from heights, flowmap, temperature,
humidity, biomes, lake level and pond mask). Per cell: soil moisture, surface wetness,
biomass, fire intensity, char. Fixed internal step (`fixedDt` 0.5 s), driven by
`SimInputs::fromWeather(WeatherSystem)`:

| Cause → effect | Rule |
|---|---|
| rain → surface / soil | surface wets in ~3 s, soil soaks slowly |
| sun, heat, wind → surface / soil | evaporation; surface dries ~45 s, soil much slower |
| terrain → soil | water above field capacity runs off downhill (D8), river beds keep a moisture floor |
| vegetation → soil | canopy shades the soil (less evaporation) |
| soil + temperature → vegetation | logistic growth towards the biome capacity; drought wilts |
| vegetation + soil → fire | fuel = biomass, only dry fuel ignites (`ignitionMoisture`) |
| wind → fire | spread probability × exp(`windSpread` · wind · alignment) |
| lightning → fire | one strike per flash (rising edge), seeded cell |
| rain → fire | wet ground/surface extinguishes |
| fire → vegetation / soil | burns biomass, leaves char, dries the neighbourhood |
| water → fire | lake/pond cells never burn (firebreaks) |
| world → renderer | `fireSources()` → `render::FireSource`; `applyTo(EffectParams, camera)` = local surface wetness |

All updates are "pull" (each cell reads its neighbours' previous state, writes only itself,
double buffered); randomness is a hash of (seed, step, cell). `hash()` fingerprints the state:
same world + inputs ⇒ same hash, independent of the frame-time split.

Measured: 128×128 cells, 0.31 ms per step (Release, this container) — 0.6 ms per second of
simulated time at the default step.

Tests (`tests/test_world_simulation.cpp`) change one driver at a time: rain/drying, canopy
shade, vegetation vs moisture, dry vs wet fuel, wind asymmetry (downwind burns ≥ 3× upwind),
rain extinguishing, water firebreak, lightning on dry vs wet ground, weather mapping + G22
wetness, fire sources, determinism, a generated world (lake cells, drainage channels stay
wetter after drought).

### 12b — Simulation in the picture (done)

* `vegetationHealth(x, z)` — biomass relative to the state at init (1 untouched/regrown,
  0 burnt/withered).
* `survives(x, z, id)` — seeded per placement: a cell at health h keeps about h of its
  trees/bushes (none below 0.15, all above 0.75), so burnt areas thin out without hard edges.
* `surfaceTint(albedo, x, z)` — burn scars darken to ash, drought turns green-dominant ground
  to straw (rock/sand unchanged); bake into the terrain albedo or mirror in a terrain shader.
* `fireSources()` → `scene::FireComponent` (G44 flame volume, heat haze, flickering light).
  The worldgen screenshot loop now passes `FrameData::fires` to the renderer.
* `worldgen_screenshot --mode wildfire` (`docs/images/g46_wildfire.png`): landscape → 5 min
  hot dry summer → three ignitions upwind → 80 s of wind-driven fire. ~1 600 burnt cells,
  435 burning, 24 fire blocks, 203 of the trees survive; the run is deterministic
  (sim hash printed). CI renders it into `manual/` (volumetric flames are llvmpipe-sensitive,
  not PSNR-gated).

Limits: the terrain albedo is baked at heightmap resolution (129² over 200 m), so scars are
soft; the scar/drought state is baked once per shot (a live terrain would re-upload the
tint or sample the sim fields in its shader).

### 12c — simulation serialization (done)

`World + Simulation + Weather` are now reproducible save/load states:

* `io/binary.hpp`: `BlobWriter`/`BlobReader` — the little-endian, bounds-checked blob I/O
  shared by the engine's versioned formats (sim state, weather state, B4b mesh packs;
  mesh_pack now uses it too);
* `WorldSimulation::serialize()/deserialize()` ("FGSIM"): params, grid geometry, static
  fields (re-derivable from the world, stored anyway — load never needs the world),
  dynamic fields, step/counters, trailing FNV-1a checksum over every byte; randomness is
  derived from (seed, step, cell), so the restored simulation evolves **bit-identically**
  given the same inputs (tested: 120 steps → save → restore into a differently initialized
  simulation → identical hash/queries/stats → 60 more steps → identical hashes);
* `WeatherSystem::serialize()/deserialize()` ("FGWX"): params + blend, sky time, auto-advance
  schedule, lightning state and the **splitmix RNG state** — the restored weather continues
  bit-identically (tested: 200 further updates, identical params + flash envelope);
* `saveWorldState()/loadWorldState()` ("FGWS" container, `world/simulation.hpp`): sim +
  weather in one file; corrupt files are rejected by the checksums and modify neither
  object. The world itself is not stored — it regenerates from seed + params and is
  verified by the world hash (Phase 17);
* the state hash (`WorldSimulation::hash()`) stays the determinism fingerprint on top.

Open (12d+): MCP simulation query/control on top of this (P3).

### 12e — simulation integration (done)

The simulation now runs inside the frame loop and drives the world instead of a bake step:

* `world::SimulationRuntime` (`world/sim_runtime.hpp`): **frame dt → fixed-step accumulator →
  `WorldSimulation::step()`**. Drivers come from the `WeatherSystem` (`SimInputs::fromWeather`)
  or manual `SimInputs`. A long frame is clamped (`maxFrameDt` 0.25 s) and a backlog beyond
  `maxStepsPerUpdate` is dropped (counted), so the loop cannot spiral; the same total time yields the same
  whole steps independent of the frame split (tested), pause accumulates nothing. After stepping
  it uploads the field atlas (`gpu::SimFieldTexture::update`, once per changed step count) and
  syncs a **node pool of `FireComponent`s** (fires = merged burning blocks, strongest N also as lights;
  nodes are reused, the count changes only when needed);
* `WorldStreamer::setSimulation(sim)`: terrain chunk entries opt into `simTint`
  (live drought/ash tint, no per-chunk rebake); vegetation instances carry their placement id
  and are **re-filtered through `WorldSimulation::survives()` every `simVegetationInterval`
  fixed steps** (0 = off, default). Only the affected batches are marked dirty; the rebuild uses
  the existing sliced upload (F51), so the re-filter costs no extra frame spike
  (`StreamStats::vegetationRefilters`);
* GL smoke: 6 ignitions on the 160 m test world burn instances 65 → 26; the batch counts equal the
  placements that survive the current state; interval 0 draws every plant.

Determinism: nothing here adds randomness — same seed + params + inputs + step count = same world and same
visible plants.

### 12d — live sim → GPU (done)

The simulation surface fields now reach the terrain **live** — `surfaceTint()` stays as the
CPU/reference path (tests, non-GL consumers), the renderer no longer needs a per-shot bake:

* `gpu::SimFieldTexture` (`gpu/sim_fields.hpp`): one **RGBA16F atlas over the sim cell grid**
  (R = soil moisture, G = surface wetness, B = vegetation, A = char) with a half-float packer
  (`packHalfFloat`, round-to-nearest-even) and `packSimFields()` (pure CPU, unit-tested,
  deterministic like the fields). `update()` re-uploads one whole-image sub-image when
  `stepCount()`/geometry changed — **90 µs CPU per upload for the 128² reference grid
  (128 KiB)**, measured over 2 000 uploads;
* the G-buffer pass samples the atlas for the items that opt in
  (`MeshEntry::simTint`, unit `kTextureUnitSimFields` = 2 — free in that pass) and applies
  the **same drought/ash math as `surfaceTint()`**, in the same stage (authored sRGB space,
  before the sRGB decode), so the live path renders identically to the baked one for an
  identical field state. Fire stays on the G44 FireSource volumes; per-pixel wetness
  darkening via the G22 post effect is still camera-sampled (global) — TODO;
* `worldgen_screenshot --live-sim`: the wildfire shot bakes the splat albedo untinted,
  binds the atlas and steps the simulation during the warmup frames (deterministically —
  the fire front keeps moving); without the flag everything is as before.

Tests: `test_sim_fields` (packing + interleaving + determinism) and
`gl_smoke_sim_fields` (GL: pristine vs. burnt frame measurably darker at the scar,
no GL error, upload counter verified).

## 8. Phase 13 — command system + undo/redo (P2 core)

### 13a — command system core (done)

The engine state changes through **commands** — the same ones for the editor, MCP and AI
(`AI → MCP → Command → Engine`, phases 14/15 build on this):

* `command::Command` (`command/command.hpp`): `name()` (stable id for log/replay/MCP),
  `validate()` (cheap precondition gate), `execute()` (bool + err, repo convention),
  `undo()`, `redo()` (defaults to execute()), `toJson()` (replay records; false = not
  serializable). No exceptions; Qt-free core;
* `command::LambdaCommand`: the generic two-lambda command (port of the asset creator's
  pattern) for quick edits;
* `command::CommandStack`: validate → execute → push (the redo tail drops on a new
  execute), undo/redo, bounded undo depth (`setLimit`), bounded **log**
  (`LogEntry` sequence/command/action/ok/err, default 1024 entries — the audit trail for
  the MCP layer), `clear()`;
* scene command set (`command/scene_commands.hpp`): `CreateNodeCommand` /
  `DeleteNodeCommand` (the deleted subtree stays alive inside the command — undo
  re-attaches it **unchanged**) / `SetTransformCommand` (captures the before state at
  construction; a second constructor carries an explicit drag-start state for the
  gizmo-drag flow — mutate live, then push);
* **JSON replay**: the commands serialize their records (`toJson`);
  `createSceneCommand()` rebuilds a command from a record (node addressing by name path,
  `nodePath()`/`findNodeByPath()`, first match) and `replaySceneCommands()` applies a
  record list through the stack — the record list IS the reproducible edit log
  (determinism test: replay into two fresh scenes → identical state).

Measurements (1M ops, Release, GCC): stack `execute`+push **3.3 µs/command**, undo 3.3,
redo 3.2 (LambdaCommand worst case, one heap allocation each) — no per-frame render cost,
edit-time only.

### 13b — MCP scene tools over the command system (done)

The `AI -> MCP -> Command -> Engine` seam is live: `ToolHost::commands` (opt-in
`CommandStack*`) routes the scene mutation tools (`scene_add_node`, `scene_remove_node`,
`scene_set_trs`, `scene_add_shape`, `scene_add_light`) through undoable commands; the new
`command_undo` / `command_redo` / `command_log` tools expose the history to the AI
(the log IS the audit trail of every AI-made edit). Null stack = direct mutation
(backwards compatible). Measured: `scene_add_node` via `callTool` 0.59 µs direct vs
3.62 µs with the stack (the stack's own cost, edit-time only).

### 13c — SceneEditor, the Qt-free editor core layer (done)

`command/scene_editor.hpp`: one editing session over a scene graph — selection (by lazy
name path, undo-safe) + create/delete/transform operations, ALL through the command
stack, plus `replayLog()` (the applied commands as JSON records; non-serializable ones
skipped) and `replay()`. The Qt widgets and the later editor 2.0 sit on this layer;
the core stays Qt-free. `CreateNodeCommand` grew an initial-TRS variant (creation +
transform as ONE undoable command, serialized in the replay record). Selection semantics:
deleting a subtree clears the selection when it points inside it; a cleared selection is
the scene root. Measured: 3.69 µs createNode / 3.21 µs setTransform through the editor
(the stack's own cost dominates; path resolution + selection bookkeeping are noise).

Open (13h+): generate/regenerate with the world hash as the undo state is DONE: 13e's
`GenerateWorldCommand` undoes an O(subtree) detach/attach at ~0.001 ms vs 63 ms
generation; terrain modify is DONE: 13f's `TerrainBrushCommand` +
`terrain_brush`/`terrain_query` (4 µs/brush); materials + effects are DONE: 13g's
`SetMaterialCommand`/`SetEffectEnabledCommand`/`SetEffectParamCommand` + the matching
MCP tools (all three JSON-serializable for the replay). Remaining: world edit
commands beyond generation (climate/weather-region sets already exist as
`weather_set`/`sim_set_params`), editor/Qt port (EDITOR_ROADMAP step 1 — command
system DONE there, next: PNG/JPEG decoder), **async GPU upload** — sliced upload + worker-side spheres DONE (F51); a real
shared-context/mapped-staging upload stays blocked on the FuhCore API (same dependency as A5 steps 1–2).

## 9. Phase 16 — rendering 2.0

### 16a — Lighting quality (done)

**Finding (why scenes looked flat and washed out):** authored colors (material constants,
vertex colors, 8-bit textures) are sRGB values, but the G-buffer stored them unchanged, the
lighting pass treated them as linear and the tonemap pass gamma-encoded once more — every
color was lifted towards white (mid grey 0.5 displayed as ~0.73), contrast and saturation
dropped. Second, G-buffer normals were RGBA8 (8 bit per axis → banded highlights on smooth
surfaces). The BRDF lost energy on rough metals and ignored AO for reflections; without IBL
a flat ambient lit every normal the same.

`DeferredRenderer::lighting` (`LightingParams`, all on by default, each switchable):

| Term | What changes |
|---|---|
| `srgbAlbedo` | G-buffer pass decodes albedo (constant × vertex color × texture) from sRGB to linear |
| G-buffer normals `GL_RGB10_A2` | 10 bit per axis (same memory as RGBA8), no shader change |
| `specularAA` | geometric specular AA (Tokuyoshi/Kaplanyan): screen-space normal variance widens α² (capped) — no sparkling of sub-pixel normal detail |
| `multiScatter` | energy compensation 1 + F0 (1/E_ss − 1) (Fdez-Agüera) for direct lights and IBL; analytic DFG fit, so it works without the BRDF LUT |
| `specularOcclusion` | Lagarde's AO → specular occlusion for IBL / ambient specular |
| `hemisphereAmbient` | without IBL: sky/ground hemisphere around the scene ambient (mean preserved) + hemisphere specular |
| `minRoughness` | shading roughness ≥ 0.045 (no GGX singularity / fireflies) |

Measured (`tests/gl_smoke_lighting.cpp`, each term on/off on the same scene): albedo 0.5 →
G-buffer 128 → 55 (= 0.22 linear); corrugated plate roughness 38 → 166 with spec AA; rough
metal (F0 0.95, roughness 0.9) +53 % brighter with multi-scatter; ambient top/bottom face
277/277 (flat) → 354/219 (hemisphere). Cost: `scene_screenshot` 1280×720, 60 frames —
6.0–6.2 s before, 5.8–6.7 s after (llvmpipe, 3 runs each): within run-to-run noise.

All screenshot references were re-rendered (the sRGB decode changes every image: more
contrast/saturation, darker mid tones). Scenes whose colors had been tuned against the
washed-out look (some dark foliage) render darker now; per-scene retuning is follow-up work.
`gl_smoke_procedural`'s brightness threshold was lowered (orange blob centre is darker after the
decode; its visibility check is unchanged).

Next: per-scene light/exposure retuning (clustered light culling: 16b, temporal framework: 16c below).

### 16b — clustered lighting (opt-in)

`render::LightClusters` (`render/light_clusters.hpp`, CPU, GL-free, deterministic) cuts the view
frustum into screen tiles (64 px) x 16 exponential depth slices and bins every bounded light
(point/spot with `range > 0`, bounding sphere vs cluster AABB, 0.2 % padding against float
rounding at the borders). Unbounded lights (directional, range 0) are "global" and applied to
every pixel. The lists are packed into three RGBA32F textures (light data in the LightBlock
layout, cluster table, index list; units 26..28) and the lighting pass reads them with
`texelFetch` (GL 3.3, no compute). `DeferredRenderer::lighting.clusteredLights` (default **off**)
switches the pass from "loop the 64 UBO lights" to "loop globals + the pixel's cluster list";
`maxClusteredLights` (1024) replaces the 64-light limit; shadow / point-shadow / contact-shadow
light indices stay the original light indices. `clusterStats()` reports lights / clusters /
entries / average and maximum list length and the CPU build time. The per-light shading was moved
into one function shared by both loops, so the default path is unchanged: the G9 scene screenshot
is bit-identical to its reference (PSNR 99 dB) and all 42 gl_context tests pass.

Measured (`tests/gl_smoke_clusters.cpp`, 320x180, llvmpipe, 25 pillars + ground, TAA off): clustered
vs UBO loop on 48 lights: max pixel difference 0 (bit-identical); tile 64/16 vs 16/32 slices: 0;
300 lights: average list length 9.9 per cluster (max 139, 240 clusters, 2 368 entries), CPU build
0.6-0.8 ms; frame time (3 noisy llvmpipe runs) UBO/64 lights 27-30 ms, clustered/64 lights 11-21 ms,
clustered/300 lights 13-55 ms (a loop over 300 lights per pixel is not possible on the UBO path).
Unit test `tests/test_light_clusters.cpp`: 4 000 sampled points x 301 lights against a brute-force
reference - never a missing light (conservative), lists far shorter than the light count,
determinism, packing layout, depth slices, caps.

Limits: glass / water / particle / fx passes still use the 64-light UBO (the first 64 lights);
needs 29 fragment texture units (falls back to the UBO path with a log line); the binning is
CPU-side per frame (thousands of lights x ~3 000 clusters is fine, 100k lights would need a
hierarchical or GPU build).

### 16c - temporal framework

Audit: only the TAA pass keeps frame-to-frame state (render-graph feedback resource `taa`,
`prevViewProj` for the motion vectors, the frame counter that drives the Halton jitter and the
noise rotation of SSAO/HBAO/shadows); SSR, volumetrics, bloom etc. are stateless. That state was
spread over `frameIndex_` / `prevViewProj_` and ~12 hand-written resets. `render::TemporalHistory`
(`render/temporal.hpp`, CPU, GL-free) now owns it: `frameIndex()`, `valid()`, `prevViewProj()`,
`reset(reason)` (Manual / Resize / CameraCut / Disabled, counted: `resetCount`, `lastReset`) and
`observeCamera()`, an **automatic camera-cut detection** (eye jump > `temporalConfig.cutDistance`
= 100 units or view turn > `cutAngleDeg` = 75 degrees between two frames drops the history). Before,
a teleport ghosted the old image into the new one for about a second unless the application
called `resetTemporalHistory()`. `DeferredRenderer::temporal()` exposes the state, so an effect with
a feedback resource only has to ask `valid()` / `prevViewProj()`.

Measured (`tests/gl_smoke_temporal.cpp`): the first frame after a 400-unit teleport is identical
to the first frame of a fresh renderer (mean difference 0.0000) while with `detectCuts = false`
the previous image bleeds in (mean difference 0.72 on a 160x90 frame); a static camera never
triggers a cut. The default render path is unchanged: the G9 scene screenshot is bit-identical
to its reference (PSNR 99 dB), all 43 gl_context tests pass. `tests/test_temporal.cpp` covers the
thresholds, the baseline restart after a cut, manual/resize bookkeeping.

## 10. Phase 17 groundwork — determinism

The master plan requires: same seed + parameters ⇒ same world. Findings and fixes:

* **No fingerprint existed.** `procedural::worldHash(world, quantum)` → `WorldHash`
  {`exact` (bit patterns, same platform), `quantized` (floats rounded to `quantum` — tolerant
  to last-bit libm/compiler differences, catches any real divergence), `parts` per pipeline
  stage: terrain, climate, hydrology, surface, roads, settlements, buildings, city, vegetation,
  rocks, clutter}. A mismatch names the stage that diverged. Values within one ulp of a
  rounding boundary can still flip the quantized hash (inherent to quantization).
* **Standard-library dependent ordering** — a likely source of "same seed, different world under
  another GCC": four `std::sort` calls with possible ties (road sites of equal importance, river
  sources of equal height, house rooms/openings; the room comparator was not even a strict weak
  ordering). Now deterministic tie-breaks / `stable_sort`. On this platform the generated
  worlds are bit-identical before/after (all stage hashes equal) — the fix only removes the
  dependence on the `std::sort` implementation.
* **GPU particles were not reproducible.** The emit compute shader seeded each particle with the
  slot index (from `atomicAdd`) *and* the invocation index — which invocation gets which slot
  varies run to run. Now seeded by the slot only (the slots of one emit call are always the same
  contiguous range): rain/storm frames are bit-identical across runs (they differed in up to
  18 000 pixels). The `g38_weather_rain/storm` references were re-rendered (deterministic now;
  local renders match the CI renders of the other weather shots at ~64 dB).
* Tests: `testWorldHash` (concurrent generation, seed change, vegetation pooling changes only the
  vegetation stage, quantization tolerance), `gl_smoke_particles` replay (60k particles/s, 3
  replays bit-identical — fails with the old shader).

### Finding (2026-11): CI ≠ local worlds come from the C math library

`worldgen_screenshot` logs a *libm probe* (FNV hash of 20 000 results of `sinf`, `cosf`,
`expf`, `powf`, `logf`, `atan2f`, `sin`, `exp`, `pow`) and the per-stage world hashes. The
GitHub runner and the local container (same Ubuntu 24.04, GCC 13.3, glibc 2.39, same
binary flags) disagree in **every** probe — glibc dispatches CPU-specific implementations at
run time, which differ in the last bits — and the worlds diverge from the very first stage
(terrain). Consequence today: world-generator screenshot references must come from the CI
artifact.

**Layer in place (P3/P3b) and WIRED:** `math/deterministic.hpp` provides the libm-free
replacements (`dmath::sin/cos/tan/asin/acos/atan/atan2/exp/log/pow/sqrt/hypot/cosh` —
argument reduction + fixed-order Horner polynomials in float, IEEE-exact reconstruction;
accuracy ~2e-7, tests `test_math_deterministic` + `test_worldgen_determinism`). The world
pipeline (worldgen + the stage generators + the simulation + weather, 16 files) calls
`dmath::` exclusively; the whole CMake tree compiles with `-ffp-contract=off` and the two
deterministic headers also carry `#pragma fp_contract(off)` for MSVC, which *does* contract
under its default `/fp:precise`. A **golden world hash** is pinned in
`testWorldgenDeterminism.testGoldenWorldHash` (quantized `9777cdc95ce294fa` + exact
`226d377ce411262f` for the fixed landscape params): on any machine where the worlds would
diverge this test fails, prints its own hash plus the exact hash after every stage, and that
first differing entry names the stage to look at. Measured: worldgen 65x65 landscape
65.9 -> 62.3 ms/run (the libm dispatch cost disappears; transcendentals are not the
generation bottleneck).

**P3b - two holes, and the second one was the real one:**

1. *Incomplete wiring:* the first pass left `std::hypot` (64 sites in the generator
   sources) and `std::cosh` (3 sites, the bridge catenary) in place. `hypot` is *not*
   correctly rounded and its last bits differ per libm (glibc rewrote the implementation,
   macOS differs). `dmath::hypot` (scaled sqrt, overflow-safe) + `dmath::cosh` (on
   `dmath::exp`) close it; `weather.cpp` (sun/moon path, wetness lag) is converted too, so
   the 12c bit-identical continuation also holds across machines.
2. *The per-file `-ffp-contract=off` list could not work:* `dmath` and the noise live in
   **headers**, so every TU that includes them emits its own inline/weak copy and the
   **linker** picks one per program. TUs outside the flag list (`mcp/tool_catalog_procedural`,
   `world/streaming`, `scene/*`, `render/*` ...) were still contracted, and on an FMA-capable
   target (Apple arm64, Ubuntu's x86-64-v3, `-march=native`) the picked copy kept one
   rounding per multiply-add: the terrain's `simplex2` came out 1 ulp different, the
   hydraulic/thermal erosion amplified that into a completely different layout (different
   rock/clutter counts, worldgen shots at 8-23 dB PSNR), while the *quantized* terrain hash
   still matched - exactly what the CI logs showed. Fixed by
   `add_compile_options(-ffp-contract=off)` **before** the first target plus
   `#pragma fp_contract(off)` in `deterministic.hpp` **and** `procedural/noise.hpp`.

**Verified, not assumed:** GCC 14 (x86-64 baseline, no FMA) and clang 22 with an FMA-capable
native target - the second compiler reproduces the macOS CI hash before the fix - now
produce *identical* exact hashes for every one of the six stages and the same golden hash.
The golden value did not change with this fix (the deterministic instances and the road gate
land inside the quantization, so the *content* is identical, only last bits moved against the
pre-P3 build); Release and Debug binaries agree as well. The vegetation/rock scatter refuses
carriageway cells outright (`GeneratedWorld::kVegetationRoadMaskLimit`) instead of only
thinning the density, which makes the "no plant on the road" invariant structural instead of
luck.

Remaining: the creature asset generators (43 sites - asset-level, not part of the world
hash) wire in the same mechanical way; the procedural reference shots are re-rendered from
the CI artifact of this change, because the vegetation layout is chaotic by design.

## 11. G2b — image decoding without Qt (done)

glTF references textures as PNG or JPEG, and until now the core delegated that to
`QImage` — so a Qt-free build logged "image not decoded" and every textured asset fell
back to its material's color factor. Three decoders close the gap, each a class with a
`bool` + `error()` API and no exception, no GL context and no dependency outside C++17:

| File | Job | Notes |
|---|---|---|
| `io/inflate.hpp` | DEFLATE + zlib (RFC 1951/1950) | stored/fixed/dynamic blocks, overlapping copies, FCHECK + Adler-32, FDICT rejected, `setOutputLimit()` as the bomb guard |
| `io/png.hpp` | PNG → RGBA8 | colour types 0/2/3/4/6 at 1/2/4/8/16 bit, all five filters, tRNS (palette alpha *and* gray/RGB colour key), CRC-checked chunks; Adam7 + unknown critical chunks rejected |
| `io/jpeg.hpp` | baseline JPEG → RGBA8 | SOF0/SOF1, any H/V sampling (4:4:4 … 4:1:1), restarts, 8/16-bit quant tables, APP14 transform; IDCT basis via `dmath::cos` ⇒ decoded pixels are bit-identical across platforms |
| `io/image.hpp` | dispatch | `ImageData` (RGBA8 top-down), `sniffImageFormat()` on magic bytes (not the file name or `mimeType`), `decodeImage()` |

`GltfAsset::decodeImage` now calls `io::decodeImage()` in every build, so the glTF texture
path no longer depends on `FUHGLGRAPHICS_WITH_QT`; a failed decode still logs the decoder's
reason and the material keeps its factors.

Verification: `tests/test_io_image.cpp` runs the inflate edge cases, the full PNG
colour-type/bit-depth/filter matrix against a generated writer (`tests/png_fixture.hpp`,
stored DEFLATE blocks — no vendored assets, REQUIREMENTS N7) and the JPEG path against
fixtures from independent encoders (libjpeg via Pillow, zlib level 9) with a ±3 LSB
tolerance on reference sample tables; progressive, interlaced and damaged input must fail
*with a reason* instead of decoding to garbage. Measured (sandbox x86-64, GCC 14, `-O2`,
1024×1024, 20 runs): PNG RGB8 64.8 ms / 16.2 MPix/s, PNG RGBA8 71.9 ms / 14.6 MPix/s,
JPEG 4:2:0 q85 65.1 ms / 16.1 MPix/s — load time per texture, not per frame.

## 12. Order after Milestone C

* **B** shader system (GLSL out of C++ literals into assets with `#include`, defines/
  permutations, program cache + binary cache, hot reload, readable errors) → material
  parameter blocks/instances → SoA scene runtime → asset database.
* **C** GPU culling + indirect draws (GL 4.3 path, CPU fallback at 3.3) → unified LOD
  (world → region → cell) → streaming with async upload queue.
* **Editor 2.0 + MCP overhaul without Qt** (decided 2026-11, planned after the lighting /
  roads / world-era work): see [editor-roadmap.md](../project/editor-roadmap.md) — inventory of all Qt
  uses, gaps of the own window/UI stack, order (commands/undo → PNG/JPEG decoder **done** →
  window text input → widgets → `tools/editor` → MCP → remove Qt).
* Then world pipeline, simulation coupling, editor 2.0, command system/undo, MCP scene/world
  API (`AI → MCP → Command → Engine`), rendering 2.0 (clustered lighting, temporal
  framework), docs/SDK.

Rules that hold for every step: OpenGL 3.3 baseline with 4.3+ paths encapsulated, core
stays Qt-free, determinism of procedural generation (same seed ⇒ same world hash), each
step ships with tests and a measurement.
