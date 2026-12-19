# FuhGlGraphics Improvement Report

Result of the restructuring: analysis of the whole repository, a new presentation (README, docs, tutorials,
showcase) and a small number of justified code changes. Everything below was checked against the code;
statements that could not be verified were removed from the docs rather than softened.

## Current Architecture

One static library (`fuhglgraphics`, 19 modules) on top of FuhGLCore; five pillars: RENDER, GENERATE,
SIMULATE, BUILD, CONTROL. A frame flows `Scene::updateWorldTransforms → fillFrame → effects.applyTo →
renderer.render`; world generation is a deterministic CPU pipeline (terrain → hydrology → climate →
settlements → vegetation → life); the simulation couples weather, soil moisture, vegetation and fire on
one grid; editor, console and MCP share one undoable command stack. Details:
[Engine overview](../concepts/engine-overview.md), [Architecture](../concepts/architecture.md).

## Main Findings

| Finding | Evidence | Status |
| --- | --- | --- |
| Eleven modules form one strongly connected component | measured with `tools/check_layering.py --report` | documented; guarded against growth |
| `render → procedural` (only for `Noise`) | `render/sky.hpp` included `procedural/noise.hpp` | **fixed** |
| Remaining mutual pairs: `anim↔scene`, `gpu↔render`, `gpu↔world`, `io↔scene`, `particles↔render`, `scene↔weather` | layering report | open, listed in the roadmap |
| MCP tools `sim_*`, `weather_*`, `asset_*` are in the catalogue but no shipped host binds them | run against the built server: `no simulation in host` | documented; roadmap phase 4 |
| Headless `fuhglgraphics_mcp_server` creates shape nodes without meshes (`attached:false`), so `scene_set_material` fails | run against the built server | documented |
| Determinism is real but bounded: golden hashes, `-ffp-contract=off`, `math::dmath`; creature generators are not on `dmath`; `kWorldVersion` is pinned next to the golden hash (2026-12-19) and `WorldGenParams` has a bit-exact JSON form | code + `test_worldgen_determinism`, `test_worldgen_json` | documented honestly in [Procedural worlds](../concepts/procedural-worlds.md) |
| Several overlapping material concepts, no shared `Material` | code survey | proposal only: [Materials](../concepts/materials.md) |
| Docs contradicted the code in places (CMake 3.16, Qt module map, "34 toggleable effects", renderer limitations, a dead `ASSET_CREATOR.md` reference) | cross-check | **fixed** |

## Documentation Changes

README rewritten (English and German); `docs/` rebuilt by topic with about 65 new or migrated pages in the
structure below; every reference page follows one template (what / why / how / usage / example /
performance / limitations / related / source); six journey tutorials; showcase page; feature index that keeps
the G-numbers; `docs/en|de/tutorials` stay in place with a thematic header. All internal links are checked by
`tools/check_doc_links.py` (145 markdown files, 0 broken).

## Code Changes

- `include/fuhglgraphics/procedural/noise.hpp` → `math/noise.hpp` (namespace `fuhglgraphics::math`); the old
  header forwards with `using` declarations, so `procedural::Noise` and `procedural::Spline1D` keep working.
- `render/sky.hpp` uses `math::Noise`; stale Qt module-map comment in `graphics.hpp` replaced; `tests/test_weather.cpp`
  includes the forwarding header explicitly.
- Dead doc references in `tools/CMakeLists.txt`, `mcp_server.hpp`, `jsonrpc.hpp` corrected.

## Architecture Changes

`render` no longer depends on `procedural`. New guard `tools/check_layering.py` with `tools/layering_baseline.json`
(66 edges): a new module edge fails CI, a removed one is reported.

## New Examples

No new engine features were added. The five showcase demos map to existing tools; `tools/render_showcase.sh`
runs them all headless (verified: five tools, eleven images, editor screenshot 1600×900).

## New Tutorials

[Journey 1–6](../tutorials/README.md): first scene, glTF, living scene, world generation, simulation, AI/MCP.
Code of tutorials 1, 3, 4, 5 and the MCP client was compiled and **executed**; tutorial 2 was checked against
the API only (the repository ships no model); remaining snippets in rendering / world pages were compile-checked.

## Remaining Problems

- The mutual module pairs above, and the strongly connected component.
- The MCP gaps (simulation / weather / assets not bound in any shipped host; no screenshot tool).
- Creature generators outside `dmath`. (World-version constant and `WorldGenParams` JSON: done 2026-12-19.)
- Streaming → GPU-driven draw path not closed (a draw-record array built from the runtime view is the next step).
- Editor UI has no material, effect or world-generation panels (console only).
- Doc snippets are not compiled in CI.

## Recommended Next Steps

Follow the [roadmap](roadmap.md): (2) break `scene↔weather`, `gpu→render/world`, `io↔scene`; (3) creature generators on `dmath` and
the streaming → GPU-driven draw path (world version and `WorldGenParams` JSON are done); (4) bind simulation / weather / assets in the shipped hosts; (5) editor panels on
top of the existing commands; add a CI job that compiles the tutorial programs.

## Breaking Changes

None intended. Moved documents change URLs (old root-level `docs/*.md` names); code includes and namespaces are
unchanged (`procedural::Noise` still resolves).

## Performance Impact

None: documentation and header moves only; no runtime code path changed.

## Verification

| Check | Result |
| --- | --- |
| Build (default X11 config) | green |
| Unit tests (`-L unit`) after the noise move | 100 % passed (475 s) |
| EGL build + headless GL smoke tests (`-L gl_context`, Mesa llvmpipe) | 43 / 43 passed |
| `check_layering.py` | ok, 66 edges |
| `check_doc_links.py` | 145 files, 0 broken |
| Showcase script | 5 / 5 ok |

## Before / After

**Documentation structure**

| Before | After |
| --- | --- |
| flat `docs/*.md` (ARCHITECTURE, USER_GUIDE, DEVELOPMENT, REQUIREMENTS, EDITOR, one file per world feature) + G-numbered tutorials | `docs/{getting-started,concepts,rendering,world,editor,tutorials,developer,project}` + showcase; tutorials kept |
| navigation by G-number | navigation by topic; G-numbers in the [feature index](feature-index.md) |

**README**

| Before | After |
| --- | --- |
| feature list G1…G47 as a status table | Why / Highlights / What can you build / Architecture / Quick Start / Examples / Documentation / Showcase / Development / Roadmap / License |

**Key architecture changes**

| Before | After |
| --- | --- |
| `render → procedural` via `Noise` | `Noise` lives in `math`; forwarding header for compatibility |
| no dependency guard | `check_layering.py` + baseline in CI |
| doc claims unverified | claims cross-checked; MCP host binding measured |
