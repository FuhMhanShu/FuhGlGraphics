# Tech demos

**Every system of the engine, each with a demo you can run.** 63 demos from 58 example programs in [`examples/`](../examples/) (plus the editor), grouped by system. Every picture is real engine output; click it for the full image. Under each: what it shows, the engine systems it uses, the exact command and how long the run took.

> **Timings** are wall-clock seconds for the whole process — scene/world generation, baking, rendering all of its shots and writing the PNGs — measured by [`tools/render_demos.sh`](../tools/render_demos.sh) with **software rendering (Mesa llvmpipe) on a 4-core cloud VM without a GPU** ([raw data](demo_timings.tsv)). On a real GPU the rendering part is much faster; the CPU generation part is the same. Every demo prints its own line, e.g. `[demo] wrote g17_bloom_on.png  1280x720  59 KB  after 2.80 s`.

Build first ([installation](getting-started/installation.md)); headless on Linux: `-DFUHGL_LINUX_BACKEND=EGL` and `FUHGL_BACKEND=surfaceless`. Render all of them: `tools/render_demos.sh build demo_out` (about 22.3 min in total on that VM).

## Contents

- [Renderer: lighting, shadows, global illumination](#renderer-lighting-shadows-global-illumination) — [Deferred PBR renderer](#deferred), [Scene graph](#scene-graph), [Landscape, sky, god rays, shadow kit](#landscape), [Light probes (SH GI)](#light-probes), [Voxel cone traced GI](#voxel-gi), [Screen-space GI, subsurface, chromatic aberration](#screen-space-gi), [SSAO](#ssao), [Screen-space reflections](#ssr), [Deferred decals](#decals), [Physical atmosphere + cloud shadows](#atmosphere), [Terrain layers + surface wear](#surface-layers), [Parallax occlusion mapping](#parallax)
- [Post-processing](#post-processing) — [Bloom](#bloom), [Lens flare, anamorphic streaks, HBAO](#lens-flare), [Depth of field + debug HUD](#dof), [Tonemapping operators](#tonemap), [Custom post passes: comic look](#comic)
- [Atmosphere, weather, water, fire, glass](#atmosphere-weather-water-fire-glass) — [Volumetric fog and clouds](#volumetric-fog), [Weather system](#weather), [Wetness and puddles](#wetness), [GPU particles](#particles), [Water](#water), [Sea state (Beaufort)](#sea-state), [Rivers and waterfalls](#rivers), [Fire, heat haze and glass](#fire-glass), [Ice cave](#ice-cave), [Sunrise: every effect at once](#sunrise)
- [Scene, assets, animation, UI](#scene-assets-animation-ui) — [glTF 2.0 loader](#gltf), [Animation and skinning](#animation), [GPU skinning](#gpu-skinning), [Picking](#picking), [Scene serialisation](#serialization), [2D UI layer](#ui), [Photogrammetry-style scan assets](#scan-assets)
- [Procedural building blocks](#procedural-building-blocks) — [Procedural noise](#noise), [Terrain + LOD](#terrain), [Marching cubes](#marching-cubes), [L-systems](#l-systems), [Wave function collapse](#wfc), [Voronoi](#voronoi), [SDF and fractals](#mandelbulb), [Ecophysiological vegetation](#vegetation), [Vegetation wind + impostors](#impostors)
- [Worlds](#worlds) — [A whole world from a seed](#world), [The six generator stages](#world-stages), [Simulation: a storm becomes a wildfire](#wildfire), [Day cycle and rain over the world](#day-cycle), [Grown village](#grown-village), [Cave with a stream and its fauna](#grown-cave)
- [Game content: levels and props](#game-content-levels-and-props) — [Furnished dungeon levels](#dungeon-levels), [Grown cave levels](#cave-levels), [Modular dungeon + era objects](#modular-dungeon), [Period props (medieval, antique, modern)](#props)
- [Characters and creatures](#characters-and-creatures) — [Character pipeline](#characters), [Strand hair + simulated garments](#hair-cloth), [Procedural creatures](#creatures), [Creature showcase](#creature-showcase), [Humans, zombies, creatures: line-ups](#lineups)
- [Everything at once](#everything-at-once) — [The end of the valley](#apocalypse), ["Am Milmesgrund" (Plauen): a day with zombies](#milmesgrund)
- [Browser with WebGL 2](#browser-with-webgl-2) — [G3 demo scene in the browser](#web-demo), [Reference scenes in the browser](#web-scenes)
- [Editor and AI control](#editor-and-ai-control) — [Editor console = MCP tool calls](#editor-console)

## Renderer: lighting, shadows, global illumination

<a id="deferred"></a>

### Deferred PBR renderer

[![Deferred PBR renderer](images/demos/deferred.png)](images/g3_deferred_1280x720.png)

The reference frame: extended G-buffer, PBR lighting, IBL, shadows, TAA, upscaling, ACES.  
**Systems:** `render::DeferredRenderer`, render graph, `Effect::Taa/Upscale/Tonemap`  
**Time:** 8.2 s · **Read:** [Deferred renderer](rendering/deferred-renderer.md) · [G3 tutorial](en/tutorials/g3_deferred_renderer.md)

```sh
./build/examples/fuhglgraphics_screenshot --out shot.png --width 1280 --height 720 --frames 24
```

<a id="scene-graph"></a>

### Scene graph

[![Scene graph](images/demos/scene-graph.png)](images/g9_scene_graph.png)

Nodes with components, instancing, three lamps, cascaded sun shadows.  
**Systems:** `scene::Scene`, `Scene::fillFrame()`, instancing, per-node effects  
**Time:** 3.1 s · **Read:** [Scene system](concepts/scene-system.md) · [G9 tutorial](en/tutorials/g9_scene_graph.md)

```sh
./build/examples/fuhglgraphics_scene_screenshot --out scene.png --width 1280 --height 720 --frames 24
```

<a id="landscape"></a>

### Landscape, sky, god rays, shadow kit

[![Landscape, sky, god rays, shadow kit](images/demos/landscape.png)](images/g9_landscape_shadowkit_lamp.png)

Terrain with a cloud sky, sun, fog and god rays; PCSS/VSM/PCF shadows, point and contact shadows.  
**Systems:** `setSkyCubemap`, `godRays`, CSM, `--shadow-filter pcss|vsm|pcf3x3`  
**Time:** 8.3 s · **Read:** [Shadows](rendering/shadows.md) · [Lighting](rendering/lighting.md)

```sh
./build/examples/fuhglgraphics_landscape_screenshot --out landscape.png --width 1280 --height 720 --frames 24 --shadow-filter pcss --light-size 0.8 --point-shadows --contact-shadows
```

<a id="light-probes"></a>

### Light probes (SH GI)

[![Light probes (SH GI)](images/demos/light-probes.png)](images/g7_probes_on.png)

Colour bleeding from coloured walls into the shadows, baked into an SH probe grid.  
**Systems:** `probes::LightProbeGrid`, `LightProbeComponent`  
**Time:** 7.8 s · **Read:** [Lighting](rendering/lighting.md) · [G7 tutorial](en/tutorials/g7_light_probes.md)

```sh
./build/examples/fuhglgraphics_probes_screenshot --out probes.png --width 1280 --height 720 --frames 16
```

<a id="voxel-gi"></a>

### Voxel cone traced GI

[![Voxel cone traced GI](images/demos/voxel-gi.png)](images/p7_voxel_gi_compare.png)

Off vs on: occlusion under the roof, sunlight bouncing off the floor and coloured walls.  
**Systems:** `Effect::VoxelGi`  
**Time:** 8.9 s · **Read:** [Voxel GI](rendering/voxel-gi.md)

```sh
./build/examples/fuhglgraphics_voxel_gi_screenshot --prefix p7_voxel_gi
```

<a id="screen-space-gi"></a>

### Screen-space GI, subsurface, chromatic aberration

[![Screen-space GI, subsurface, chromatic aberration](images/demos/screen-space-gi.png)](images/postfx2_gi.png)

Red bounce light on a white box; also a backlit translucent panel and a radial R/B split (6 shots).  
**Systems:** `Effect::Gi`, `Effect::Subsurface`, `Effect::ChromaticAberration`  
**Time:** 7.6 s · **Read:** [Lighting](rendering/lighting.md) · [Post-processing](rendering/post-processing.md)

```sh
./build/examples/fuhglgraphics_postfx2_screenshot --prefix postfx2
```

<a id="ssao"></a>

### SSAO

[![SSAO](images/demos/ssao.png)](images/g15_ssao_on.png)

Contact corners and edges darken in a courtyard of crates.  
**Systems:** `Effect::Ssao`  
**Time:** 1.5 s · **Read:** [Lighting](rendering/lighting.md) · [G15 tutorial](en/tutorials/g15_ssao.md)

```sh
./build/examples/fuhglgraphics_ssao_screenshot --out ssao.png --width 1280 --height 720 --frames 16
```

<a id="ssr"></a>

### Screen-space reflections

[![Screen-space reflections](images/demos/ssr.png)](images/g16_ssr_on.png)

A mirror floor reflects an emissive pillar and crates.  
**Systems:** `Effect::Ssr`  
**Time:** 1.9 s · **Read:** [Reflections](rendering/reflections.md) · [G16 tutorial](en/tutorials/g16_ssr.md)

```sh
./build/examples/fuhglgraphics_ssr_screenshot --out ssr.png --width 1280 --height 720 --frames 16
```

<a id="decals"></a>

### Deferred decals

[![Deferred decals](images/demos/decals.png)](images/g8_decals_on.png)

Bullet holes and a ground marking projected into the G-buffer.  
**Systems:** `render::Decal`, `DecalComponent`  
**Time:** 7.6 s · **Read:** [Deferred renderer](rendering/deferred-renderer.md) · [G8 tutorial](en/tutorials/g8_decals.md)

```sh
./build/examples/fuhglgraphics_decals_screenshot --out decals.png --width 1280 --height 720 --frames 16
```

<a id="atmosphere"></a>

### Physical atmosphere + cloud shadows

[![Physical atmosphere + cloud shadows](images/demos/atmosphere.png)](images/p3_atmosphere_compare.png)

Gradient sky vs physical atmosphere at noon and in the evening, clouds cast shadows.  
**Systems:** `Effect::Atmosphere`, `Effect::CloudShadows`  
**Time:** 7.6 s · **Read:** [Lighting](rendering/lighting.md)

```sh
./build/examples/fuhglgraphics_atmosphere_screenshot --prefix p3_atmosphere
```

<a id="surface-layers"></a>

### Terrain layers + surface wear

[![Terrain layers + surface wear](images/demos/surface-layers.png)](images/p2_surface_compare.png)

Plain, layered terrain, and layers plus wear on props.  
**Systems:** `Effect::TerrainLayers`, `Effect::SurfaceWear`  
**Time:** 5.2 s · **Read:** [Lighting](rendering/lighting.md)

```sh
./build/examples/fuhglgraphics_surface_layers_screenshot --prefix p2_surface
```

<a id="parallax"></a>

### Parallax occlusion mapping

[![Parallax occlusion mapping](images/demos/parallax.png)](images/parallax_house_wide.png)

A procedural brick house; the mortar grooves shift at grazing angles (wide, wall, wall without POM).  
**Systems:** `MeshEntry::heightMap/parallaxScale/parallaxLayers`  
**Time:** 11 s · **Read:** [Buildings](world/buildings.md) · [PBR](rendering/pbr.md)

```sh
./build/examples/fuhglgraphics_parallax_house_screenshot --prefix parallax_house
```

## Post-processing

<a id="bloom"></a>

### Bloom

[![Bloom](images/demos/bloom.png)](images/g17_bloom_on.png)

A dusk plaza with HDR lamps and the sun disk.  
**Systems:** `Effect::Bloom`, `bloomThreshold`  
**Time:** 2.8 s · **Read:** [Post-processing](rendering/post-processing.md) · [G17 tutorial](en/tutorials/g17_bloom.md)

```sh
./build/examples/fuhglgraphics_bloom_screenshot --out bloom.png --width 1280 --height 720 --frames 16
```

<a id="lens-flare"></a>

### Lens flare, anamorphic streaks, HBAO

[![Lens flare, anamorphic streaks, HBAO](images/demos/lens-flare.png)](images/postfx_flare.png)

Camera into a low sun: glow, ghosts, diffraction and anamorphic streaks; HBAO vs SSAO (4 shots).  
**Systems:** `Effect::LensFlare`, `Effect::Anamorphic`, `Effect::Hbao`  
**Time:** 9.7 s · **Read:** [Post-processing](rendering/post-processing.md) · [Lighting](rendering/lighting.md)

```sh
./build/examples/fuhglgraphics_postfx_screenshot --prefix postfx
```

<a id="dof"></a>

### Depth of field + debug HUD

[![Depth of field + debug HUD](images/demos/dof.png)](images/g10_dof_on.png)

Hexagonal bokeh; `--hud` adds the frame-time overlay.  
**Systems:** `Effect::Dof`, `Effect::DebugHud`  
**Time:** 3.7 s · **Read:** [Post-processing](rendering/post-processing.md) · [G10 tutorial](en/tutorials/g10_upgrades.md)

```sh
./build/examples/fuhglgraphics_dof_screenshot --out dof.png --width 1280 --height 720 --frames 16 --focus 9
```

<a id="tonemap"></a>

### Tonemapping operators

[![Tonemapping operators](images/demos/tonemap.png)](images/g23_tonemap_uncharted2.png)

ACES, Reinhard, Uncharted 2 and linear on the same HDR frame (5 shots).  
**Systems:** `render::TonemapOperator`  
**Time:** 8.4 s · **Read:** [Post-processing](rendering/post-processing.md) · [G23 tutorial](en/tutorials/g23_tonemap.md)

```sh
./build/examples/fuhglgraphics_tonemap_screenshot --prefix g23_tonemap
```

<a id="comic"></a>

### Custom post passes: comic look

[![Custom post passes: comic look](images/demos/comic.png)](images/g40_comic_on.png)

Posterized colours and Sobel ink edges as a user post pass after the tonemap.  
**Systems:** `DeferredRenderer::addPostPass`, `Effect::ComicLook`  
**Time:** 1.7 s · **Read:** [Post-processing](rendering/post-processing.md) · [G40 tutorial](en/tutorials/g40_custom_post_passes.md)

```sh
./build/examples/fuhglgraphics_comic_screenshot --out comic.png --width 1280 --height 720 --frames 16
```

## Atmosphere, weather, water, fire, glass

<a id="volumetric-fog"></a>

### Volumetric fog and clouds

[![Volumetric fog and clouds](images/demos/volumetric-fog.png)](images/g21_volumetric_on.png)

A raymarched noise volume with height falloff fogs geometry and sky (off, on, dense).  
**Systems:** `Effect::VolumetricFog`  
**Time:** 5.7 s · **Read:** [Volumetrics](rendering/volumetrics.md) · [G21 tutorial](en/tutorials/g21_volumetric_fog.md)

```sh
./build/examples/fuhglgraphics_volumetric_screenshot --prefix g21_volumetric
```

<a id="weather"></a>

### Weather system

[![Weather system](images/demos/weather.png)](images/g38_weather_storm.png)

One weather state per run: clear, overcast, rain, storm with lightning, night, moonrise.  
**Systems:** `weather::WeatherSystem`, `Effect::Sky`, `Effect::Lightning`, rain particles  
**Time:** 4.5 s · **Read:** [Weather](world/weather.md) · [G38 tutorial](en/tutorials/g38_weather.md)

```sh
./build/examples/fuhglgraphics_weather_screenshot --out storm.png --weather storm
```

<a id="wetness"></a>

### Wetness and puddles

[![Wetness and puddles](images/demos/wetness.png)](images/g22_wetness_puddles.png)

Dry, wet and puddled PBR surfaces with an SSR boost.  
**Systems:** `Effect::Wetness`  
**Time:** 3.7 s · **Read:** [Weather](world/weather.md) · [G22 tutorial](en/tutorials/g22_wetness.md)

```sh
./build/examples/fuhglgraphics_wetness_screenshot --prefix g22_wetness
```

<a id="particles"></a>

### GPU particles

[![GPU particles](images/demos/particles.png)](images/g5_particles_fire.png)

Campfire embers, smoke plume or pollen; compute on GL 4.3, CPU fallback below.  
**Systems:** `particles::ParticleSystem`, `ParticleEmitterComponent`  
**Time:** 1.9 s · **Read:** [Renderer](concepts/renderer.md) · [G5 tutorial](en/tutorials/g5_particles.md)

```sh
./build/examples/fuhglgraphics_particles_screenshot --out fire.png --kind fire --width 1280 --height 720 --frames 24
```

<a id="water"></a>

### Water

[![Water](images/demos/water.png)](images/showcase/water.png)

Gerstner waves with planar reflection, refraction, foam and sun glint.  
**Systems:** `water::WaterSurface`, `WaterComponent`, `Effect::Water`  
**Time:** 4.0 s · **Read:** [Water](rendering/water.md) · [G13 tutorial](en/tutorials/g13_water.md)

```sh
./build/examples/fuhglgraphics_water_screenshot --out water.png --width 1280 --height 720
```

<a id="sea-state"></a>

### Sea state (Beaufort)

[![Sea state (Beaufort)](images/demos/sea-state.png)](images/g43_sea_beaufort9.png)

Waves derived from wind speed, fetch and depth — Beaufort 3, 6 or 9.  
**Systems:** `water::SeaState`, `generateSeaWaves`  
**Time:** 2.7 s · **Read:** [Water](rendering/water.md) · [G43–G45 tutorial](en/tutorials/g43_g45_sea_fire_glass.md)

```sh
./build/examples/fuhglgraphics_sea_state_screenshot --out sea9.png --beaufort 9 --width 1280 --height 720
```

<a id="rivers"></a>

### Rivers and waterfalls

[![Rivers and waterfalls](images/demos/rivers.png)](images/water2/river_wide.png)

A river traced down the valley (Manning hydraulics, rapids), two waterfalls into a lake.  
**Systems:** river tracer, terrain carver, flow-water pass  
**Time:** 48 s · **Read:** [Rivers](world/rivers.md) · [Water](rendering/water.md)

```sh
./build/examples/fuhglgraphics_river_screenshot --prefix river --shot all
```

<a id="fire-glass"></a>

### Fire, heat haze and glass

[![Fire, heat haze and glass](images/demos/fire-glass.png)](images/g44_zombie_cave_fire.png)

A cave lit only by a blackbody campfire, seen through heat haze; lantern, bottle, crystal ball.  
**Systems:** fire pass, heat haze, glass pass  
**Time:** 23 s · **Read:** [Fire](rendering/fire.md) · [Glass](rendering/glass.md) · [G43–G45 tutorial](en/tutorials/g43_g45_sea_fire_glass.md)

```sh
./build/examples/fuhglgraphics_zombie_cave_screenshot --prefix zombie_cave
```

<a id="ice-cave"></a>

### Ice cave

[![Ice cave](images/demos/ice-cave.png)](images/g36_cave.png)

SDF + marching-cubes rock, a campfire inside, ice crystals with SSR and subsurface, a reflecting puddle.  
**Systems:** SDF, marching cubes, flame particles, SSR, water, HBAO, volumetric fog  
**Time:** 5.9 s · **Read:** [Fire](rendering/fire.md) · [Volumetrics](rendering/volumetrics.md)

```sh
./build/examples/fuhglgraphics_cave_screenshot --prefix g36_cave
```

<a id="sunrise"></a>

### Sunrise: every effect at once

[![Sunrise: every effect at once](images/demos/sunrise.png)](images/sunrise_wide.png)

Terrain + LOD, lake water, dock with a waving flag, decals, particles, dew, mist, god rays (2 shots).  
**Systems:** G3 + G9 feature set in one frame  
**Time:** 8.8 s · **Read:** [Deferred renderer](rendering/deferred-renderer.md)

```sh
./build/examples/fuhglgraphics_sunrise_screenshot --prefix sunrise
```

## Scene, assets, animation, UI

<a id="gltf"></a>

### glTF 2.0 loader

[![glTF 2.0 loader](images/demos/gltf.png)](images/g4_gltf_ship.png)

An imported .glb staged on a plaza with sun, sky and IBL (model not bundled: Kenney CC0).  
**Systems:** `io::loadGltf`, `io::instantiateGltf`  
**Time:** — · **Read:** [Asset pipeline](developer/asset-pipeline.md) · [G4 tutorial](en/tutorials/g4_gltf_loader.md)

```sh
./build/examples/fuhglgraphics_gltf_demo --model ship.glb --out ship.png --width 1280 --height 720 --frames 24
```

<a id="animation"></a>

### Animation and skinning

[![Animation and skinning](images/demos/animation.png)](images/g6_animation_bend.png)

A skeletal arm (CPU skinning) and a waving flag (TRS clip).  
**Systems:** `anim::AnimationPlayer`, `anim::Skeleton`  
**Time:** 1.0 s · **Read:** [Animation](concepts/animation.md) · [G6 tutorial](en/tutorials/g6_animation.md)

```sh
./build/examples/fuhglgraphics_animation_screenshot --out arm.png --time 0.55 --width 1280 --height 720 --frames 16
```

<a id="gpu-skinning"></a>

### GPU skinning

[![GPU skinning](images/demos/gpu-skinning.png)](images/g14_gpu_skinning_on.png)

The same arm skinned in the G-buffer vertex shader (GL 4.3), `--cpu` for the fallback.  
**Systems:** `anim::GpuSkinner`, `Effect::GpuSkinning`  
**Time:** 1.3 s · **Read:** [Animation](concepts/animation.md) · [G14 tutorial](en/tutorials/g14_gpu_skinning.md)

```sh
./build/examples/fuhglgraphics_gpu_skinning_screenshot --out skin.png --width 1280 --height 720 --frames 16 --bend 1.05
```

<a id="picking"></a>

### Picking

[![Picking](images/demos/picking.png)](images/g18_picking_marker.png)

A pixel is ray-cast into the scene; a marker sits at the hit point.  
**Systems:** `scene::pick()`  
**Time:** 1.1 s · **Read:** [Scene system](concepts/scene-system.md) · [G18 tutorial](en/tutorials/g18_picking.md)

```sh
./build/examples/fuhglgraphics_picking_screenshot --out pick.png --width 1280 --height 720
```

<a id="serialization"></a>

### Scene serialisation

[![Scene serialisation](images/demos/serialization.png)](images/g19_serialization_loaded.png)

A scene saved to JSON and loaded again renders identically.  
**Systems:** `scene::saveScene/loadScene`, `io::Json`  
**Time:** 2.0 s · **Read:** [Scene editor](editor/scene-editor.md) · [G19 tutorial](en/tutorials/g19_serialization.md)

```sh
./build/examples/fuhglgraphics_serialization_screenshot --prefix g19_serialization
```

<a id="ui"></a>

### 2D UI layer

[![2D UI layer](images/demos/ui.png)](images/g41_ui.png)

A menu on a 3D monitor (world-space UI) plus a screen-space HUD bound to the exposure.  
**Systems:** `ui::UiRoot`, `ui::WorldSurface`, `ui::makeOverlayPass`  
**Time:** 1.9 s · **Read:** [Editor overview](editor/overview.md) · [G41 tutorial](en/tutorials/g41_ui_2d.md)

```sh
./build/examples/fuhglgraphics_ui_screenshot --out ui.png --width 1280 --height 720
```

<a id="scan-assets"></a>

### Photogrammetry-style scan assets

[![Photogrammetry-style scan assets](images/demos/scan-assets.png)](images/p8_scan_compare.png)

High poly → QEM low poly + LODs → unwrap → normal/ORM/albedo bake → de-lighting.  
**Systems:** `procedural/scan_asset.hpp`, `Effect::ScanMaterials`  
**Time:** 6.7 s · **Read:** [Photogrammetry](rendering/photogrammetry.md)

```sh
./build/examples/fuhglgraphics_scan_asset_screenshot --prefix p8_scan
```

## Procedural building blocks

<a id="noise"></a>

### Procedural noise

[![Procedural noise](images/demos/noise.png)](images/g24_noise_wide.png)

Value/Perlin/Simplex, fBm, ridged and domain-warped height fields.  
**Systems:** `math::Noise` (`procedural::Noise`)  
**Time:** 11 s · **Read:** [World generation](world/world-generation.md) · [G24 tutorial](en/tutorials/g24_procedural_noise.md)

```sh
./build/examples/fuhglgraphics_noise_screenshot --prefix g24_noise
```

<a id="terrain"></a>

### Terrain + LOD

[![Terrain + LOD](images/demos/terrain.png)](images/g20_terrain_far.png)

A noise terrain whose LOD level follows the camera distance.  
**Systems:** `scene::TerrainComponent`, `terrainLods`  
**Time:** 1.5 s · **Read:** [Terrain](world/terrain.md) · [G20 tutorial](en/tutorials/g20_terrain_lod.md)

```sh
./build/examples/fuhglgraphics_terrain_screenshot --prefix g20_terrain
```

<a id="marching-cubes"></a>

### Marching cubes

[![Marching cubes](images/demos/marching-cubes.png)](images/g25_marching_cubes_cave.png)

Watertight meshes from noise volumes: a blob and a cave.  
**Systems:** `procedural::marchingCubes`  
**Time:** 11 s · **Read:** [World generation](world/world-generation.md) · [G25 tutorial](en/tutorials/g25_marching_cubes.md)

```sh
./build/examples/fuhglgraphics_marching_cubes_screenshot --prefix g25_marching_cubes
```

<a id="l-systems"></a>

### L-systems

[![L-systems](images/demos/l-systems.png)](images/g26_lsystem_forest.png)

Rule rewriting and a 3D turtle grow trees, ferns and bushes.  
**Systems:** `procedural::LSystem`  
**Time:** 11 s · **Read:** [World generation](world/world-generation.md) · [G26 tutorial](en/tutorials/g26_lsystem.md)

```sh
./build/examples/fuhglgraphics_lsystem_screenshot --prefix g26_lsystem
```

<a id="wfc"></a>

### Wave function collapse

[![Wave function collapse](images/demos/wfc.png)](images/g27_wfc_overview.png)

Edge-tagged tiles collapse into a dungeon layout.  
**Systems:** `procedural::Wfc`  
**Time:** 5.5 s · **Read:** [World generation](world/world-generation.md) · [G27 tutorial](en/tutorials/g27_wfc.md)

```sh
./build/examples/fuhglgraphics_wfc_screenshot --prefix g27_wfc
```

<a id="voronoi"></a>

### Voronoi

[![Voronoi](images/demos/voronoi.png)](images/g28_voronoi_shattered.png)

A shattered plate with glowing cracks and crystals from extruded cells.  
**Systems:** `procedural::voronoi2d`, `extrudeCells`  
**Time:** 11 s · **Read:** [World generation](world/world-generation.md) · [G28 tutorial](en/tutorials/g28_voronoi.md)

```sh
./build/examples/fuhglgraphics_voronoi_screenshot --prefix g28_voronoi
```

<a id="mandelbulb"></a>

### SDF and fractals

[![SDF and fractals](images/demos/mandelbulb.png)](images/g29_mandelbulb_wide.png)

Any SDF meshed by marching cubes: an emissive Mandelbulb with bloom.  
**Systems:** `procedural::sdf`, `meshFromSdf`  
**Time:** 11 s · **Read:** [World generation](world/world-generation.md) · [G29 tutorial](en/tutorials/g29_mandelbulb.md)

```sh
./build/examples/fuhglgraphics_mandelbulb_screenshot --prefix g29_mandelbulb
```

<a id="vegetation"></a>

### Ecophysiological vegetation

[![Ecophysiological vegetation](images/demos/vegetation.png)](images/g37_vegetation_wide.png)

Six climates side by side: growth form from temperature, humidity, wind and season.  
**Systems:** `procedural::VegetationGenerator`  
**Time:** 8.5 s · **Read:** [Vegetation](world/vegetation.md) · [G37 tutorial](en/tutorials/g37_vegetation.md)

```sh
./build/examples/fuhglgraphics_vegetation_showcase --prefix g37_vegetation
```

<a id="impostors"></a>

### Vegetation wind + impostors

[![Vegetation wind + impostors](images/demos/impostors.png)](images/p4_vegetation_compare.png)

A meadow and forest: culled batches with wind, far trees as baked impostor quads.  
**Systems:** `Effect::Impostors`, instance batches  
**Time:** 18 s · **Read:** [Vegetation](world/vegetation.md) · [GPU culling](rendering/gpu-culling.md)

```sh
./build/examples/fuhglgraphics_vegetation_screenshot --prefix p4_vegetation
```

## Worlds

<a id="world"></a>

### A whole world from a seed

[![A whole world from a seed](images/demos/world.png)](images/showcase/hero.png)

Terrain, rivers, a city with castle and wall, villages, roads, vegetation and life — map, panorama and five views.  
**Systems:** `procedural::generateWorld`, `worldPresetParams`, eras  
**Time:** 2.6 min · **Read:** [World generation](world/world-generation.md) · [Tutorial 4](tutorials/04-generate-a-world.md)

```sh
./build/examples/fuhglgraphics_worldgen_screenshot --prefix world --mode world --seed 1337 --era medieval
```

<a id="world-stages"></a>

### The six generator stages

[![The six generator stages](images/demos/world-stages.png)](images/showcase/stage_4_settlements.png)

The same seed after Terrain → Hydrology → Climate → Settlements → Vegetation → Life, with stage hashes.  
**Systems:** `WorldGenParams::stopAfter`, `worldHash`  
**Time:** 1.6 min · **Read:** [Procedural worlds](concepts/procedural-worlds.md)

```sh
./build/examples/fuhglgraphics_worldgen_screenshot --prefix stages --mode stages --seed 1337 --era medieval
```

<a id="wildfire"></a>

### Simulation: a storm becomes a wildfire

[![Simulation: a storm becomes a wildfire](images/demos/wildfire.png)](images/showcase/fire_4_wildfire.png)

A dry thunderstorm's lightning ignites dry fuel; wind spreads the fire; burn scars remain.  
**Systems:** `world::WorldSimulation`, `SimInputs::lightningFlash`  
**Time:** 1.2 min · **Read:** [Simulation](concepts/simulation.md) · [Tutorial 5](tutorials/05-simulate-the-world.md)

```sh
./build/examples/fuhglgraphics_worldgen_screenshot --prefix fire --mode firestory --seed 1337
```

<a id="day-cycle"></a>

### Day cycle and rain over the world

[![Day cycle and rain over the world](images/demos/day-cycle.png)](images/showcase/day_sunset.png)

Dawn, noon, sunset and night; `--mode rain` for a storm over the town.  
**Systems:** `weather::WeatherSystem`, sky, wetness  
**Time:** — · **Read:** [Weather](world/weather.md)

```sh
./build/examples/fuhglgraphics_worldgen_screenshot --prefix day --mode daycycle --seed 1337 --era medieval
```

<a id="grown-village"></a>

### Grown village

[![Grown village](images/demos/grown-village.png)](images/pa3_village_street.png)

A village grows around its well: roads follow the terrain, houses age, ivy climbs.  
**Systems:** `procedural::generateVillage`, `HouseGenerator`, weathering, overgrowth  
**Time:** 1.9 s · **Read:** [Villages](world/villages.md) · [Tutorial 8](tutorials/08-grow-a-world.md)

```sh
./build/examples/fuhglgraphics_grown_world_screenshot --scene village --view street --out street.png
```

<a id="grown-cave"></a>

### Cave with a stream and its fauna

[![Cave with a stream and its fauna](images/demos/grown-cave.png)](images/pa3_cave_river.png)

A stream runs through a cave of crystals and glowing fungi; bats, spiders, olms and blind fish.  
**Systems:** `generateCaveLevel` (stream), `populateCave`  
**Time:** 3.6 s · **Read:** [Cave levels](world/cave-levels.md) · [Cave fauna](world/cave-fauna.md)

```sh
./build/examples/fuhglgraphics_grown_world_screenshot --scene cave --out cave.png
```

## Game content: levels and props

<a id="dungeon-levels"></a>

### Furnished dungeon levels

[![Furnished dungeon levels](images/demos/dungeon-levels.png)](images/pa1b_medieval_level.png)

Rooms with roles, era architecture, stairs, doors, period props and lights (medieval, antique, modern).  
**Systems:** `generateDungeonLevel`  
**Time:** 0.7 s · **Read:** [Dungeon levels](world/dungeon-levels.md)

```sh
./build/examples/fuhglgraphics_dungeon_level_screenshot --era medieval --out level.png
```

<a id="cave-levels"></a>

### Grown cave levels

[![Grown cave levels](images/demos/cave-levels.png)](images/pa1c_medieval_level.png)

SDF chambers and winding tunnels, ledges, pools, dripstones, wet shading.  
**Systems:** `generateCaveLevel`  
**Time:** 1.6 s · **Read:** [Cave levels](world/cave-levels.md)

```sh
./build/examples/fuhglgraphics_cave_level_screenshot --era medieval --out cave_level.png
```

<a id="modular-dungeon"></a>

### Modular dungeon + era objects

[![Modular dungeon + era objects](images/demos/modular-dungeon.png)](images/pa_game_assets.png)

The CPU dungeon generator (room graph, portals, sockets) previewed with the GL 3.1 forward renderer.  
**Systems:** `generateDungeon`, `procedural/game_assets.hpp`  
**Time:** 0.1 s · **Read:** [Game assets](world/game-assets.md)

```sh
./build/examples/fuhglgraphics_game_assets_screenshot --out game_assets.png
```

<a id="props"></a>

### Period props (medieval, antique, modern)

[![Period props (medieval, antique, modern)](images/demos/props.png)](images/pa2b_medieval_lineup.png)

30 kinds per era: furniture, doors, tools, containers, lighting — with LODs, hinges, sockets.  
**Systems:** `generateMedievalProp`, `generateAntiqueProp`, `generateModernProp`  
**Time:** 0.3 s · **Read:** [Medieval props](world/medieval-props.md) · [Period props](world/period-props.md)

```sh
./build/examples/fuhglgraphics_medieval_props_screenshot --mode lineup --era medieval --out props.png
```

## Characters and creatures

<a id="characters"></a>

### Character pipeline

[![Character pipeline](images/demos/characters.png)](images/character_lineup.png)

Humans, a zombie and a creature through morph, PSD, DQS skinning, skin/eye shaders and SSSS.  
**Systems:** `character/` module, layered anatomy (joints → bones → muscles → skin → hair)  
**Time:** 4.5 min · **Read:** [Characters](world/characters.md)

```sh
./build/examples/fuhglgraphics_character_screenshot character
```

<a id="hair-cloth"></a>

### Strand hair + simulated garments

[![Strand hair + simulated garments](images/demos/hair-cloth.png)](images/p6_character_compare.png)

Strand hair and cloth draped against the skin SDF; hair/cloth shading off vs on.  
**Systems:** `anim::ClothSim`, `Effect::HairShading`, `Effect::ClothShading`  
**Time:** 6.2 s · **Read:** [Hair and cloth](rendering/characters.md)

```sh
./build/examples/fuhglgraphics_character_cloth_screenshot --prefix p6_character
```

<a id="creatures"></a>

### Procedural creatures

[![Procedural creatures](images/demos/creatures.png)](images/g30_creature_wide.png)

A skeleton graph becomes an SDF body, a marching-cubes mesh and baked maps.  
**Systems:** `creatureSdf`, `meshCreature`, `bakeCreatureMaps`  
**Time:** 9.3 s · **Read:** [Creatures](world/creatures.md) · [G30 tutorial](en/tutorials/g30_creature.md)

```sh
./build/examples/fuhglgraphics_creature_screenshot --prefix g30_creature
```

<a id="creature-showcase"></a>

### Creature showcase

[![Creature showcase](images/demos/creature-showcase.png)](images/g32_creature_showcase_wide.png)

Generated creatures staged in a lit scene, wide and close-up.  
**Systems:** creature generators, skinning  
**Time:** 13 s · **Read:** [Creatures](world/creatures.md)

```sh
./build/examples/fuhglgraphics_creature_showcase --prefix g32_creature_showcase
```

<a id="lineups"></a>

### Humans, zombies, creatures: line-ups

[![Humans, zombies, creatures: line-ups](images/demos/lineups.png)](images/g32_lineup_humans.png)

Line-ups of generated humans, faces, zombies, wounds, walk poses and creatures.  
**Systems:** humangen, zombify, creaturegen  
**Time:** 2.7 min · **Read:** [Creatures](world/creatures.md) · [Characters](world/characters.md)

```sh
./build/examples/fuhglgraphics_creature_lineup --prefix g32_lineup
```

## Everything at once

<a id="apocalypse"></a>

### The end of the valley

[![The end of the valley](images/demos/apocalypse.png)](images/showcase/apocalypse.png)

Sun in a mountain notch, volumetric light, cumulus sky, a lake, 60 000 grass tufts, a burning village, 90 zombies.  
**Systems:** atmosphere, vegetation, fire, particles, characters, volumetrics  
**Time:** 1.4 min · **Read:** [Showcase](showcase.md#the-end-of-the-valley)

```sh
./build/examples/fuhglgraphics_apocalypse_showcase --out apocalypse.png --width 1920 --height 1080
```

<a id="milmesgrund"></a>

### "Am Milmesgrund" (Plauen): a day with zombies

[!["Am Milmesgrund" (Plauen): a day with zombies](images/demos/milmesgrund.png)](images/milmesgrund/milmesgrund_nacht.png)

A street in Plauen over a whole day: weather, sunrise/sunset, night lights, allotment gardens, cars, 60 walking and shuffling zombies (rigged, skinned every frame); POM asphalt, setts, slabs, pavers, gravel, facades.  
**Systems:** `weather::WeatherSystem`, `procedural/street_assets`, `procedural/street_materials` (POM), fire, rain, wetness, humangen + zombify, `creature_rig` + CPU skinning  
**Time:** 2.2 min · **Read:** [Tech-Demo (de)](de/tutorials/techdemo_milmesgrund.md)

```sh
./build/examples/fuhglgraphics_milmesgrund_demo --prefix milmesgrund --only nacht --width 1280 --height 720 --frames 10
```

## Browser with WebGL 2

<a id="web-demo"></a>

### G3 demo scene in the browser

[![G3 demo scene in the browser](images/demos/web-demo.png)](images/web_demo_webgl2.png)

The G3 demo scene (terrain, PBR props, sunset sky + IBL, CSM sun, point lights, TAA) in Chromium via Emscripten and WebGL 2.  
**Systems:** `render::DeferredRenderer` on FuhGLCore's web SDK, shared `demo_scene.hpp`  
**Time:** — · **Read:** [Web demo](en/tutorials/web-demo.md) · [Roadmap: web track](project/roadmap.md)

```sh
emcmake cmake -S . -B build-web -DCMAKE_BUILD_TYPE=Release && cmake --build build-web --parallel
python3 -m http.server 8000 --directory build-web/examples/web_demo
# open http://127.0.0.1:8000/fuhglgraphics_web_demo.html
```

<a id="web-scenes"></a>

### Reference scenes in the browser

[![Reference scenes in the browser](images/demos/web-scenes.png)](images/web_scenes_webgl2.png)

Four scenes in WebGL 2: LOD terrain with 600 CPU-culled rocks, a generated dungeon, a human walking with CPU skinning, medieval props; also on the four-draw-buffer G-buffer fallback.  
**Systems:** `TerrainComponent`, `InstanceBatch`, `generateDungeonLevel`, `humangen` + `anim::skinMeshCpu`, `medieval_props`  
**Time:** — · **Read:** [Web demo and reference scenes](en/tutorials/web-demo.md#wg1b-reference-scenes)

```sh
# same Emscripten build as above, then serve this demo's folder
python3 -m http.server 8000 --directory build-web/examples/web_scenes
# open http://127.0.0.1:8000/fuhglgraphics_web_scenes.html?scene=terrain  (dungeon | character | props, add &gbuffer=4 for the fallback)
```

## Editor and AI control

<a id="editor-console"></a>

### Editor console = MCP tool calls

[![Editor console = MCP tool calls](images/demos/editor-console.png)](images/showcase/editor_console.png)

Console lines are the same `tools/call` requests an MCP client sends; every edit is an undoable command.  
**Systems:** `fuhglgraphics_editor`, `mcp::callTool`, `CommandStack`  
**Time:** 1.2 s · **Read:** [Automation](editor/automation.md) · [Tutorial 6](tutorials/06-control-with-ai.md) · [Editor guide](editor/user-guide.md)

```sh
./build/tools/editor/fuhglgraphics_editor --screenshot editor.png --tab 5 --console 'scene_add_shape {"shape":"sphere","name":"ball"}'
```

## Keeping this page true

This page is generated by [`tools/make_demo_gallery.py`](../tools/make_demo_gallery.py) from one catalog; `--check` fails when a picture, a thumbnail or a linked page is missing. After changing a demo: run it, compress the PNG (`python3 docs/compress_png.py --lossy <png>`), copy it into `docs/images/`, re-measure (`tools/render_demos.sh`) and regenerate this page. The per-feature comparison images (effect on/off) stay with the pages that explain the effect; the [showcase](showcase.md) tells the one-seed story.
