# FuhGlGraphics — Documentation

🇩🇪 Die Tutorials gibt es auch auf Deutsch: [de/tutorials](de/tutorials/README.md) · [README.de.md](../README.de.md).
All other pages are English.

## Start here

| I want to … | Read |
| --- | --- |
| install and see something | [Installation](getting-started/installation.md) → [First render](getting-started/first-render.md) |
| follow a guided path | [Journey tutorials](tutorials/README.md): scene → glTF → living scene → world → simulation → AI |
| see what the engine does | [Showcase](showcase.md) |
| understand how it fits together | [Engine overview](concepts/engine-overview.md) → [Architecture](concepts/architecture.md) |

## Sections

| Section | Contents |
| --- | --- |
| [getting-started/](getting-started/installation.md) | installation, first render, first scene, first world |
| [concepts/](concepts/engine-overview.md) | [engine overview](concepts/engine-overview.md) (frame / world / editor / MCP lifecycles), [architecture](concepts/architecture.md), [renderer](concepts/renderer.md), [scene system](concepts/scene-system.md), [procedural worlds](concepts/procedural-worlds.md) (incl. determinism), [simulation](concepts/simulation.md), [materials](concepts/materials.md) (analysis + proposal), [assets](concepts/assets.md), [animation](concepts/animation.md), [editor](concepts/editor.md), [user guide](concepts/user-guide.md) |
| [rendering/](rendering/deferred-renderer.md) | [deferred renderer](rendering/deferred-renderer.md), [PBR](rendering/pbr.md), [lighting](rendering/lighting.md), [shadows](rendering/shadows.md), [reflections](rendering/reflections.md), [temporal effects](rendering/temporal-effects.md), [volumetrics](rendering/volumetrics.md), [water](rendering/water.md), [fire](rendering/fire.md), [glass](rendering/glass.md), [post-processing](rendering/post-processing.md), [GPU culling](rendering/gpu-culling.md), [characters: hair and cloth](rendering/characters.md), [voxel GI](rendering/voxel-gi.md), [photogrammetry assets](rendering/photogrammetry.md) |
| [world/](world/world-generation.md) | [world generation](world/world-generation.md), [planned dungeon and era assets](world/procedural-game-assets.md), [terrain](world/terrain.md), [geo import (real terrain)](world/geo-import.md), [roads](world/roads.md), [cities](world/cities.md), [buildings](world/buildings.md), [vegetation](world/vegetation.md), [eras](world/eras.md), [weather](world/weather.md), [ambient life](world/ambient-life.md), [creatures](world/creatures.md), [characters](world/characters.md), [streaming](world/streaming.md) |
| [editor/](editor/overview.md) | [overview](editor/overview.md), [**user guide**](editor/user-guide.md), [console cookbook](editor/console-cookbook.md), [extending](editor/extending.md), [scene editor](editor/scene-editor.md), [inspector](editor/inspector.md), [materials](editor/materials.md), [world generation](editor/world-generation.md), [automation (MCP)](editor/automation.md) |
| [tutorials/](tutorials/README.md) | the eight journey tutorials (step 7 is the [editor tutorial](tutorials/07-editor.md), step 8 [grows a world](tutorials/08-grow-a-world.md)); feature tutorials live in [en/tutorials](en/tutorials/README.md) and [de/tutorials](de/tutorials/README.md) |
| [developer/](developer/development.md) | [development](developer/development.md), [architecture and status](developer/architecture.md), [testing](developer/testing.md), [CI](developer/ci.md), [render graph](developer/render-graph.md), [GPU resources](developer/gpu-resources.md), [asset pipeline](developer/asset-pipeline.md), [profiling](developer/profiling.md), [coding guidelines](developer/coding-guidelines.md) |
| [project/](project/roadmap.md) | [roadmap](project/roadmap.md), [requirements](project/requirements.md), [editor roadmap](project/editor-roadmap.md), [feature index (G-numbers)](project/feature-index.md), [changelog](project/changelog.md), [design decisions](project/design-decisions/README.md), [improvement report](project/improvement-report.md) |

## Page template

Reference pages (rendering, world) follow one structure: what it is → why → how it works → usage →
example → performance → limitations → related systems → source files. The history of a feature
(its G-number) is noted under the title and resolved in the [feature index](project/feature-index.md).

## Maintenance

- `python3 tools/check_doc_links.py` — checks every relative link and anchor in all markdown files.
- `python3 tools/check_layering.py` — module dependency guard (CI).
- API reference: Doxygen, `cd docs && doxygen Doxyfile`.
- Images: `docs/images/` (regenerate: [Showcase](showcase.md#run-the-complete-showcase)).
