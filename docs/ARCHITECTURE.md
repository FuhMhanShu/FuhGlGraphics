# FuhGlGraphics — Architecture & Engine Roadmap

Status document for the engine consolidation (master plan, phases 0–18). It records the
current architecture, the measured baseline and the order in which the infrastructure is
built. Feature docs stay in [USER_GUIDE.md](USER_GUIDE.md) / [DEVELOPMENT.md](DEVELOPMENT.md).

Guiding rule: **no new isolated features** — first make what exists faster, measurable,
composable. Every step is incremental, backwards compatible, built and tested.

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
                               editor/  Qt6 viewport widget (WITH_QT only)
                               tools/   MCP server, Qt asset creator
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

Findings: the core is Qt-free as required (Qt only in `editor/` and `tools/`).
Two layering smells to fix when the systems are touched anyway: `render → procedural`
(noise belongs to math, i.e. FuhGLCore or a `core/` module) and `weather → scene`
(`EffectParams` coupling — weather should publish a state the scene maps).

## 2. Phase 0 — reproducible baseline (2026-11)

Build: CMake + Ninja, GCC 13, `-DFUHGLGRAPHICS_WITH_QT=OFF -DFUHGL_LINUX_BACKEND=EGL`,
local FuhGLCore via `-DFUHGLGRAPHICS_FUHGLCORE_DIR`. Headless GL: Mesa llvmpipe 25.2
(GL 4.5) through surfaceless EGL.

| check | result |
|---|---|
| library + 40 examples + tools | builds; 3 compiler warnings → fixed (unused params/functions) |
| `fuhglgraphics_tests` (label `unit`) | 7.57 M checks, 0 failures |
| `gl_smoke_*` (label `gl_context`) | 32/32 pass (+1 new: `gl_smoke_profiler`) |
| CI | Linux (Qt) / Windows / macOS core build + unit, gl-smoke on llvmpipe, docs-screenshots PSNR gate |

### Inventory of the parts the master plan builds on

| plan phase | what exists | gap |
|---|---|---|
| 1 GPU resources | FuhGLCore RAII wrappers; every system allocates its own textures/FBOs | no central device/registry, no tracking, no transient pool |
| 2 Render graph | FuhGLCore `RenderGraph` (F31): named resources, topological order, feedback (TAA), per-pass enable; the renderer's whole post chain (20 passes) runs on it | one owned texture per name (no aliasing), no auto-skip of pass-through passes, undeclared reads (see §3), G-buffer/shadows/reflection outside the graph |
| 3 Shaders | GLSL as C++ string literals (`deferred_glsl.hpp` 2.1 k lines, `fx_glsl.hpp`, `particle_glsl.hpp`); compiled at `create()`, linked lazily by the driver | no files/includes/permutations/cache/hot reload |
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

### A2 — Pass-through elimination (next)

Make "effect off ⇒ pass skipped" generic instead of the hand-written ternaries
(`effectEnabled(Effect::Gi) ? "hdrG" : "hdr"`, `transparentsOutput()`, …):

1. a pass may declare itself *pass-through* (output = input 0 when inactive); the
   renderer resolves every chain input through an alias table rebuilt per frame;
2. passes that write constants when off (`ssao`/`hbao` → 1.0) get a shared 1×1 default
   texture instead of a full-screen write;
3. verify image equality per effect combination with the existing gl smoke tests + the
   docs-screenshots PSNR gate, and the saving with `gl_smoke_profiler`.

### A3 — Declared reads + transient aliasing (FuhGLCore `RenderGraph`)

* validate that a pass binds only declared inputs (today e.g. `ssr` reads `hdr` while it
  declares only `hdrG`) — prerequisite for any lifetime analysis;
* lifetime-based aliasing of owned textures with equal size/format (greedy interval
  coloring over the compiled order; feedback/history resources excluded) → the HDR chain
  needs ~3 physical targets instead of 17;
* pass `outputs` beyond FBO creation: clear/load intent, debug labels (`glObjectLabel`).

This touches FuhGLCore (separate repo, consumed via FetchContent `main`), so it lands there
first behind backwards-compatible API, then FuhGlGraphics switches over.

### A4 — GPU resource registry

`GpuDevice`-style registry layered on the FuhGLCore RAII types (no rewrite): handles with
debug names, persistent vs. transient (frame-scoped) resources, VRAM tracking per category
(G-buffer, post graph, shadows, probes, meshes, textures) reported through the profiler.
The render graph's transient pool (A3) is its first client.

## 4. Order after Milestone A

* **B** shader system (GLSL out of C++ literals into assets with `#include`, defines/
  permutations, program cache + binary cache, hot reload, readable errors) → material
  parameter blocks/instances → SoA scene runtime → asset database.
* **C** GPU culling + indirect draws (GL 4.3 path, CPU fallback at 3.3) → unified LOD
  (world → region → cell) → streaming with async upload queue.
* Then world pipeline, simulation coupling, editor 2.0, command system/undo, MCP scene/world
  API (`AI → MCP → Command → Engine`), rendering 2.0 (clustered lighting, temporal
  framework), docs/SDK.

Rules that hold for every step: OpenGL 3.3 baseline with 4.3+ paths encapsulated, core
stays Qt-free, determinism of procedural generation (same seed ⇒ same world hash), each
step ships with tests and a measurement.
