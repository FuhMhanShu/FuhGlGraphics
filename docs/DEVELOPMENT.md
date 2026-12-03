# FuhGlGraphics — Development (technical)

FuhGLCore must be `main` at commit `9fc991c` or newer (F45 shadow kit — the G3
renderer's shadows use `ShadowTarget`/`CubeShadowMap` and the `shadow_glsl.hpp`
snippets; `FUHGLGRAPHICS_FUHGLCORE_GIT_TAG` defaults to `main`).
Optional: FuhGLCore with **F48** (render graph pass-through / aliasing, feature macro
`FUHGL_RENDER_GRAPH_F48`) enables the post-graph transient aliasing (Milestone A3); without
it the renderer builds and runs unchanged.

This is the *development-technical* part: layout, conventions, build, tests, CI.
The descriptive part is the [README](../README.md) and [USER_GUIDE.md](USER_GUIDE.md);
the agreed requirements are in [REQUIREMENTS.md](REQUIREMENTS.md).

## Repository layout

```
include/fuhglgraphics/   public API (headers)
  version.hpp             version constants + versionString()
  graphics.hpp            umbrella header (module map)
  gpu/                    A4 GPU resource registry (gpu_resources.hpp: registry, TrackedResource,
                          trackTexture/trackBytes, memory reports)
  render/                 G3 deferred renderer + G8 decals + G10 (DoF bokeh, debug HUD)
                          (implemented: deferred_renderer.hpp, effects.hpp, gbuffer.hpp,
                          decals.hpp, debug_hud.hpp)
  io/                     G4 glTF 2.0 loader (implemented: json.hpp, gltf.hpp) +
                          G11 asset_cache.hpp (content-hash on-disk cache)
  mcp/                    G12 MCP layer (Qt-free, implemented: jsonrpc.hpp JSON-RPC 2.0,
                          tool_catalog.hpp = tools incl. procedural G24-G31 + deferred-render
                          settings + G13 water, mcp_server.hpp = stdio server)
  particles/              G5 GPU particle system (implemented: particle_system.hpp;
                          compute on GL >= 4.3, CPU fallback below)
  anim/                   G6 animation/skinning (implemented: animation.hpp;
                          AnimationPlayer + Skeleton + CPU skinning)
  probes/                 G7 light probes (implemented: light_probes.hpp; SH L2 grid,
                          CPU bake + RGBA16F 3D textures, units 17..23)
  scene/                  G9 scene graph (implemented: component.hpp, effects.hpp,
                          node.hpp, scene.hpp)
  editor/                 G2+G11 Qt6 editor code (WITH_QT only): gl_viewport_widget.hpp =
                          GL viewport widget (fps limiter, frame stats, screenshots)
  tools/                  G12 executables (FUHGLGRAPHICS_BUILD_TOOLS=ON):
                          tools/mcp_server/ = fuhglgraphics_mcp_server (Qt-free stdio MCP server),
                          tools/asset_creator/ = fuhglgraphics_asset_creator (Qt6, WITH_QT only;
                          design in docs/ASSET_CREATOR.md)
src/                      implementations (PIMPL targets)
  version.cpp
  render/                 G3 implementation + GLSL (deferred_renderer.cpp, deferred_glsl.hpp)
  io/                     G4 implementation (json.cpp, gltf.cpp)
  particles/              G5 implementation (particle_system.cpp, particle_glsl.hpp)
  anim/                   G6 implementation (animation.cpp)
  probes/                 G7 implementation (light_probes.cpp)
  render/debug_hud.cpp    G10 HUD implementation
  scene/                  G9 implementation (component.cpp, effects.cpp, node.cpp, scene.cpp)
  mcp/                    G12 MCP implementation (jsonrpc.cpp, tool_catalog*.cpp, mcp_server.cpp)
  io/asset_cache.cpp      G11 asset cache
editor/                   G2 editor Qt code (WITH_QT only): gl_viewport_widget.cpp (impl of
                          include/fuhglgraphics/editor/gl_viewport_widget.hpp)
examples/                 screenshot tools (render demo scenes headless to PNG):
                          screenshot/ = G3 demo (flat SceneView), scene_screenshot/ = G9
                          demo (scene graph + per-node effects), landscape_screenshot/ =
                          G9 landscape (terrain + trees, cloud sky cubemap, sun, fog,
                          god rays), gltf_demo/ = G4 glTF model demo (--model x.glb
                          --out shot.png, headless PNG via the G3 renderer),
                          animation_screenshot/ = G6 demo (skinned robot arm + waving
                          flag, --time 0.7 --frames 16 --no-shadows --no-rays),
                          probes_screenshot/ = G7 demo (colored-wall courtyard, SH probe
                          grid baked on the CPU, --no-probes/--no-shadows/--no-rays),
                          decals_screenshot/ = G8 demo (plaza with bullet-hole/marking
                          decals, --no-decals/--no-shadows/--no-rays),
                          dof_screenshot/ = G10 demo (DoF bokeh + debug HUD,
                          --focus 9 --no-dof --hud)
tests/                    unit tests + gl smoke tests (own mini runner, no framework)
cmake/                    package config template
FuhGlGraphics.pro         qmake project (static library, alternative to CMake)
README.md / README.de.md  project readme (English / German)
SECURITY.md               vulnerability reporting policy
docs/                     README.md (language picker), USER_GUIDE.md, DEVELOPMENT.md,
                          REQUIREMENTS.md (English-only), en/tutorials/, de/tutorials/
                          (tutorials in English and German), Doxyfile,
                          images/ (screenshots), doxygen/ (gitignored)
.github/workflows/ci.yml
```

## Architecture & conventions

Engine layering, the measured baseline and the consolidation roadmap (render graph, GPU
resources, profiling, shaders, materials, …) are in [ARCHITECTURE.md](ARCHITECTURE.md).

- **C++17.** English comments/Doxygen, compact code, descriptive variable names.
- **MVC pattern** where it applies (editor: model = scene/asset data, view = viewport/
  panels, controller = gizmo/camera/selection input).
- **PIMPL by default** for classes that wrap GL/Qt resources (public header declares
  `struct Impl; std::unique_ptr<Impl>`, the `.cpp` defines it).
- **No exceptions** for domain errors: fallible APIs return `bool` + info-log string.
- **Namespace `fuhglgraphics`** (`fuhglgraphics::render`, `fuhglgraphics::io`, …).
- **Qt only in `editor/` and `tools/`** — the library core builds Qt-free
  (`-DFUHGLGRAPHICS_WITH_QT=OFF`).
- GL loading, windowing and math come from FuhGLCore — do not re-implement them here.

## Build options

| Option | Values | Default |
|---|---|---|
| `FUHGLGRAPHICS_WITH_QT` | ON/OFF | ON |
| `FUHGLGRAPHICS_BUILD_TOOLS` | ON/OFF | ON |
| `FUHGLGRAPHICS_BUILD_TESTS` | ON/OFF | ON |
| `FUHGLGRAPHICS_BUILD_EXAMPLES` | ON/OFF | ON |
| `FUHGLGRAPHICS_ENABLE_HARDENING` | ON/OFF | ON |
| `FUHGLGRAPHICS_FUHGLCORE_DIR` | path | empty |
| `FUHGLGRAPHICS_FUHGLCORE_GIT_TAG` | git ref | `main` |

`FUHGLGRAPHICS_ENABLE_HARDENING=ON` (GNU/Clang only) adds compiler/linker hardening
flags, each applied only when the toolchain supports it (`check_cxx_compiler_flag` /
`check_linker_flag`): `-fstack-protector-strong` everywhere, and on Linux
`-fstack-clash-protection`, `-D_FORTIFY_SOURCE=2` in optimized configs
(Release/RelWithDebInfo/MinSizeRel), plus full RELRO (`-z relro -z now`) and
`-z noexecstack` at link time (PUBLIC, so consumers inherit them).

### FuhGLCore resolution (G1)

CMake resolves the direct FuhGLCore dependency in this order:

1. `-DFUHGLGRAPHICS_FUHGLCORE_DIR=<path>` → `add_subdirectory` of the local checkout
   (its `FUHGL_BUILD_EXAMPLES`/`FUHGL_BUILD_TESTS` are forced OFF),
2. `find_package(FuhGLCore QUIET)` → an installed FuhGLCore package,
3. FetchContent fallback: clone `https://github.com/FuhMhanShu/FuhGLCore.git` at
   `FUHGLGRAPHICS_FUHGLCORE_GIT_TAG` (default `main`).

The library links `FuhGLCore::fuhglcore` PUBLIC; the installed
`FuhGlGraphicsConfig.cmake` re-resolves FuhGLCore (and Qt6 when built WITH_QT) via
`find_dependency`, so `find_package(FuhGlGraphics)` → `FuhGlGraphics::fuhglgraphics`
works for consumers.

**qmake alternative** (same sources, Qt build system): `qmake6
"FUHGLCORE_DIR=/path/to/FuhGLCore" FuhGlGraphics.pro && make` builds the static library
`libfuhglgraphics.a`. `FuhGlGraphics.pro` includes `$$FUHGLCORE_DIR/fuhglcore.pri` (which
compiles the FuhGLCore sources into the target and `error()`s when `FUHGLCORE_DIR` is
unset — qmake var > environment variable). `FUHGLGRAPHICS_WITH_QT=1` (default) adds
`QT += widgets openglwidgets` + `automoc` + `FUHGLGRAPHICS_WITH_QT=1`; `0` builds the
Qt-free headless core. Source lists use per-directory globs (no `**` — that expands to
nothing on some Qt6 qmake versions).

## Tests

- `fuhglgraphics_tests` — headless unit tests (own mini runner, no framework), ctest
  label `unit`. Per GL feature there is also a `gl_smoke_*` binary with label
  `gl_context` (headless surfaceless EGL via `FUHGL_BACKEND=surfaceless`; skips visibly
  with exit code 77 — `SKIP_RETURN_CODE 77` — when no GL context is available).
  G3: `gl_smoke_render.cpp` (extended G-buffer, material IDs, MSAA path, render scale).
  G9: `gl_smoke_scene.cpp` (scene graph → FrameData → renderer: frame contents, instancing
  upload, material-ID readback, normal-map path, effect params changing the output).
  G4: `gl_smoke_gltf.cpp` (fixture .glb → `io::loadGltf` + `io::instantiateGltf` → renderer:
  node world transforms on draw items, material-ID readback, material presets, lit pixels).
  G5: `gl_smoke_particles.cpp` (ParticleSystem create/update on GL >= 4.3 compute or CPU
  fallback, alive count, renderer particles pass brightens the emitter region).
  G6: `gl_smoke_anim.cpp` (fixture .glb with animation + skin → player/skeletons/
  skinnedMeshes, CPU-skinned vertex check, rendered frames at t=0 vs t=1 differ).
  G7: `gl_smoke_probes.cpp` (CPU-baked SH probe grid → upload, render with
  Effect::LightProbes on vs off: frames differ, frame brighter with probes, no GL error).
  G8: `gl_smoke_decals.cpp` (red decal box on a ground quad: mark appears only with
  Effect::Decals on, material-ID mask gates it, no GL error).
  G10: `gl_smoke_g10.cpp` (Effect::Dof blurs a near crate when focused far; Effect::DebugHud
  draws the panel top-left; no GL error).
  Unit tests for the pure parts live in `tests/test_render.cpp` / `tests/test_scene.cpp` /
  `tests/test_io.cpp` (JSON, base64, glTF fixtures incl. animations/skins/JOINTS_0/
  WEIGHTS_0; PNG decode roundtrip when `WITH_QT=ON`) / `tests/test_particles.cpp`
  (CpuSim emit/integrate/determinism) / `tests/test_anim.cpp` (channel sampling lerp/
  slerp/clamp, loop modes, applyTo node map, skinMeshCpu) / `tests/test_probes.cpp`
  (SH basis/projection/irradiance, ray-triangle, grid layout, CPU bake incl. occlusion
  and color bleeding). G8 decal projection tests live in `tests/test_render.cpp`
  (`render::decalProject`: containment, dominant-axis UV, rotated boxes).
- `examples/screenshot` — renders the G3 demo scene headless into a PNG;
  `examples/scene_screenshot` — the G9 demo scene (scene graph) with CLI effect switches;
  `examples/landscape_screenshot` — the G9 landscape (vegetation, cloud sky cubemap,
  sun disk, fog, god rays; `--no-rays/--no-fog/--no-clouds/--no-shadows/--no-ibl`);
  `examples/gltf_demo` — G4: renders any glTF 2.0 model (`--model x.glb --out shot.png`,
  `--no-shadows/--no-ibl/--no-rays/--no-sky/--no-tex`) headless into a PNG;
  `examples/particles_screenshot` — G5: campfire/smoke/pollen particle demo
  (`--kind fire|smoke|pollen|all`, `--no-particles/--no-shadows/--no-rays`) headless to PNG;
  `examples/animation_screenshot` — G6: skinned robot arm + waving flag
  (`--time 0.7`, `--frames 16`, `--no-shadows/--no-rays`) headless to PNG;
  `examples/probes_screenshot` — G7: colored-wall courtyard with a CPU-baked SH probe
  grid (`--no-probes/--no-shadows/--no-rays`) headless to PNG;
  `examples/decals_screenshot` — G8: plaza with bullet-hole/marking decals
  (`--no-decals/--no-shadows/--no-rays`) headless to PNG;
  `examples/dof_screenshot` — G10: DoF bokeh + debug HUD (`--focus 9 --no-dof --hud`)
  headless to PNG
  (all used for the reference images in `docs/images/`, locally and by the CI
  `docs-screenshots` job, which also runs `docs/screenshot_diff.py` over them).

  Milestone A: `test_profiler.cpp` (unit: CPU profiler path, windowed averages, graph
  snapshot + DOT/JSON) and `gl_smoke_profiler.cpp` (GL: profiler scopes incl. GPU
  timestamps, draw/triangle/pass counters, post-graph order/ran flags/VRAM estimate, image
  unchanged by the profiler; prints the per-pass baseline timings).
  A4: `test_gpu_resources.cpp` (unit: registry, RAII handles, peaks, thread safety) and
  `gl_smoke_gpu_resources.cpp` (GL: renderer registrations per category, labels,
  resize/MSAA, empty registry after destruction).
  B1: `test_shader_library.cpp` (unit: includes, line origins, defines, log mapping,
  overrides/export) and `gl_smoke_shader_library.cpp` (GL: renderer programs, resize reuse,
  mapped errors, disk binary cache incl. corrupted entry, hot reload incl. broken edit).
  B4b: `test_gpu_assets.cpp` (unit: mesh-pack/texture derived formats, GpuAssets
  bookkeeping) and `gl_smoke_gpu_assets.cpp` (GL: derived bytes -> GL meshes/textures over
  the AssetDatabase, dedup by derived key, reload, registry).

Shader workflow: `ShaderLibrary::shared().exportSources("shaders_dev")`, then
`setSourceDirectory("shaders_dev")` and call `DeferredRenderer::reloadShadersIfChanged()` per
frame — edits to the exported files are picked up live; errors print as `file:line:col`.

Run: `ctest --test-dir build --output-on-failure` (add `-L gl_context` where a GL
implementation is installed, e.g. `libegl1 libgl1 libgl1-mesa-dri` + Mesa llvmpipe,
with `-DFUHGL_LINUX_BACKEND=EGL` so the surfaceless backend is compiled in).

## CI (`.github/workflows/ci.yml`)

- `build-and-test` matrix: ubuntu-latest with `FUHGLGRAPHICS_WITH_QT=ON` (installs
  `qt6-base-dev`), windows-latest and macos-latest with `OFF`; configure → build →
  `ctest -L unit`. FuhGLCore is resolved via the FetchContent fallback.
- `gl-smoke` (ubuntu-latest): installs Mesa EGL (`libegl1 libgl1 libgl1-mesa-dri
  libegl-mesa0`), configures with `-DFUHGLGRAPHICS_WITH_QT=OFF -DFUHGL_LINUX_BACKEND=EGL`
  (the EGL backend provides the surfaceless headless mode) and runs `ctest -L unit` and
  `FUHGL_BACKEND=surfaceless ctest -L gl_context` on llvmpipe.
- `docs-screenshots` (ubuntu-latest): same Mesa setup, builds `fuhglgraphics_screenshot`
  + `fuhglgraphics_scene_screenshot` and renders the G3 reference images and the G9
  scene-graph effect comparisons into `docs/images/ci/`, uploaded as the artifact
  `g3-screenshots` (the reviewed copies are checked in under `docs/images/`).
- Workflow-level hardening: top-level `permissions: contents: read` (least privilege),
  `concurrency` with `cancel-in-progress`, and all third-party actions pinned to
  immutable commit SHAs (e.g. `actions/checkout@11bd71901bbe5b1630ceea73d27597364c9af683
  # v4.2.2`) so a repointed tag cannot change what CI executes.

## Adding a feature

1. Branch `vibe/<slug>-<id>` from `main`.
2. Public API in `include/fuhglgraphics/…` (Doxygen comments, English), PIMPL impl in
   `src/`, MVC in the editor where applicable.
3. Unit test (+ `gl_smoke` where a GL context helps) in `tests/`.
4. Tutorial in `docs/en/tutorials/` in English, then translate into
   `docs/de/tutorials/` (same file name; cross-links at the top of each file, see the
   `docs/README.md` language picker).
5. CI green, then PR to `main`.
6. Update `REQUIREMENTS.md` / `USER_GUIDE.md` / `README.md` / `README.de.md` /
   `CHANGELOG.md`.
