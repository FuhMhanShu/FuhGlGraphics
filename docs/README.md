# FuhGlGraphics — Documentation

🇩🇪 Die Tutorials gibt es auch auf Deutsch: [de/tutorials](de/tutorials/README.md) · [README.de.md](../README.de.md).
All other pages are English.

## Start here

| I want to … | Read |
| --- | --- |
| see **what I can build and how fast** | [README: what you get, and how fast](../README.md#what-you-get-and-how-fast) |
| see **everything the engine can do** | [Tech demos](demos.md) — every system with a picture, the command and its run time |
| see one seed become a living world | [Showcase](showcase.md) |
| install and see something | [Installation](getting-started/installation.md) → [First render](getting-started/first-render.md) |
| follow a guided path | [Journey tutorials](tutorials/README.md): scene → glTF → living scene → world → simulation → AI → editor → grown world |
| understand how it fits together | [Engine overview](concepts/engine-overview.md) → [Architecture](concepts/architecture.md) |
| look up a historical G/P/PA number | [Feature index](project/feature-index.md) |

## Sections

| Section | Contents |
| --- | --- |
| [demos.md](demos.md) | the tech-demo gallery: renderer, post-processing, atmosphere/weather/water/fire/glass, scene and assets, procedural building blocks, worlds, game content, characters, editor and AI |
| [showcase.md](showcase.md) | one seed from generation to AI control, with the command behind every image |
| [getting-started/](getting-started/installation.md) | [installation](getting-started/installation.md), [first render](getting-started/first-render.md), [first scene](getting-started/first-scene.md), [first world](getting-started/first-world.md) |
| [concepts/](concepts/engine-overview.md) | [engine overview](concepts/engine-overview.md) (frame / world / editor / MCP lifecycles), [architecture](concepts/architecture.md), [renderer](concepts/renderer.md), [scene system](concepts/scene-system.md), [procedural worlds](concepts/procedural-worlds.md) (incl. determinism), [simulation](concepts/simulation.md), [materials](concepts/materials.md) (analysis + proposal), [relief materials](concepts/relief-materials.md) (relief instead of triangles), [assets](concepts/assets.md), [animation](concepts/animation.md), [editor](concepts/editor.md), [feature reference by G-number](concepts/user-guide.md) (the long-form API notes per feature) |
| [rendering/](rendering/deferred-renderer.md) | [deferred renderer](rendering/deferred-renderer.md), [PBR](rendering/pbr.md), [lighting](rendering/lighting.md), [shadows](rendering/shadows.md), [reflections](rendering/reflections.md), [temporal effects](rendering/temporal-effects.md), [volumetrics](rendering/volumetrics.md), [water](rendering/water.md), [fire](rendering/fire.md), [glass](rendering/glass.md), [post-processing](rendering/post-processing.md), [GPU culling](rendering/gpu-culling.md), [characters: hair and cloth](rendering/characters.md), [voxel GI](rendering/voxel-gi.md), [algorithm baselines](rendering/algorithm-baselines.md), [photogrammetry assets](rendering/photogrammetry.md) |
| [world/](world/world-generation.md) | **worlds:** [world generation](world/world-generation.md), [terrain](world/terrain.md), [geo import (real terrain)](world/geo-import.md), [rivers and waterfalls](world/rivers.md), [roads](world/roads.md), [cities](world/cities.md), [buildings](world/buildings.md), [villages](world/villages.md), [vegetation](world/vegetation.md), [eras](world/eras.md), [weather](world/weather.md), [ambient life](world/ambient-life.md), [streaming](world/streaming.md) · **game content:** [modular game assets](world/game-assets.md), [dungeon levels](world/dungeon-levels.md), [cave levels](world/cave-levels.md), [medieval props](world/medieval-props.md), [period props](world/period-props.md), [generator catalog](world/asset-catalog.md), [weathering](world/weathering.md), [effect looks](world/effect-looks.md), [overgrowth](world/overgrowth.md), [ruins](world/ruins.md), [content-track plan and status](world/procedural-game-assets.md) · **characters:** [characters](world/characters.md), [base human](world/human-base.md), [creatures](world/creatures.md), [cave fauna](world/cave-fauna.md) |
| [editor/](editor/overview.md) | [overview](editor/overview.md), [**user guide**](editor/user-guide.md), [console cookbook](editor/console-cookbook.md), [extending](editor/extending.md), [scene editor](editor/scene-editor.md), [inspector](editor/inspector.md), [materials](editor/materials.md), [world generation](editor/world-generation.md), [automation (MCP)](editor/automation.md) |
| [tutorials/](tutorials/README.md) | the eight journey tutorials (step 7 is the [editor tutorial](tutorials/07-editor.md), step 8 [grows a world](tutorials/08-grow-a-world.md)); the 35 feature tutorials live in [en/tutorials](en/tutorials/README.md) and [de/tutorials](de/tutorials/README.md) |
| [developer/](developer/development.md) | [development](developer/development.md), [architecture and status](developer/architecture.md), [testing](developer/testing.md), [CI](developer/ci.md), [render graph](developer/render-graph.md), [GPU resources](developer/gpu-resources.md), [asset pipeline](developer/asset-pipeline.md), [profiling](developer/profiling.md), [coding guidelines](developer/coding-guidelines.md) |
| [project/](project/roadmap.md) | [roadmap](project/roadmap.md), [requirements](project/requirements.md), [editor roadmap](project/editor-roadmap.md), [feature index (G-numbers)](project/feature-index.md), [changelog](project/changelog.md), [design decisions](project/design-decisions/README.md), [improvement report](project/improvement-report.md) (a dated snapshot) |

## Page template

Reference pages (rendering, world) follow one structure: what it is → why → how it works → usage →
example → performance → limitations → related systems → source files. The history of a feature
(its G-number) is noted under the title and resolved in the [feature index](project/feature-index.md).

## Images and demos

- Every image is real engine output, rendered headless by the programs in `examples/` (and the editor).
- `tools/render_demos.sh build demo_out` renders every demo once and measures it (`demo_out/timings.tsv`);
  the measured table is [demo_timings.tsv](demo_timings.tsv).
- `python3 tools/make_demo_gallery.py` regenerates [demos.md](demos.md) and its thumbnails from one catalog;
  `--check` fails when a picture, thumbnail or linked page is missing or an example has no entry.
- The screenshot writer (`examples/screenshot/png_writer.hpp`) writes compressed PNGs. Before an image is
  checked in: `python3 docs/compress_png.py --lossy <files>` — CI reference images (the ones the
  `docs-screenshots` job renders into `docs/images/ci/`) stay lossless automatically, illustrations get a
  256-colour palette.
- The showcase images: [Showcase → run the complete showcase](showcase.md#run-the-complete-showcase).

## Maintenance

- `python3 tools/check_doc_links.py` — checks every relative link and anchor in all markdown files.
- `python3 tools/check_layering.py` — module dependency guard (CI).
- `python3 tools/make_demo_gallery.py --check` — the demo gallery is complete.
- API reference: Doxygen, `cd docs && doxygen Doxyfile`.
