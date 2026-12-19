# Feature index (G-numbers)

Every feature below also has a runnable demo with picture, command and measured run time in the
[tech-demo gallery](../demos.md).

The G-numbers are the historical names of requirements and tutorials (see [requirements](requirements.md) and
the [changelog](../../CHANGELOG.md)). The documentation is organised by topic; this table maps each
G-number to its topic page and its original tutorial. Where the code reuses a number for two features
(for example G30), both are listed.

## Rendering

| G | Feature | Topic page | Tutorial |
| --- | --- | --- | --- |
| G3 | Deferred renderer, G-buffer, PBR, post chain | [deferred-renderer](../rendering/deferred-renderer.md), [pbr](../rendering/pbr.md) | [en](../en/tutorials/g3_deferred_renderer.md) |
| G5 | GPU particles | [renderer](../concepts/renderer.md) | [en](../en/tutorials/g5_particles.md) |
| G7 | Light probes (SH GI) | [lighting](../rendering/lighting.md) | [en](../en/tutorials/g7_light_probes.md) |
| G8 | Deferred decals | [deferred-renderer](../rendering/deferred-renderer.md) | [en](../en/tutorials/g8_decals.md) |
| G10 | DoF, debug HUD | [post-processing](../rendering/post-processing.md) | [en](../en/tutorials/g10_upgrades.md) |
| G13 | Water | [water](../rendering/water.md) | [en](../en/tutorials/g13_water.md) |
| G15 | SSAO (and HBAO, G31) | [lighting](../rendering/lighting.md) | [en](../en/tutorials/g15_ssao.md) |
| G16 | Screen-space reflections | [reflections](../rendering/reflections.md) | [en](../en/tutorials/g16_ssr.md) |
| G17 | Bloom | [post-processing](../rendering/post-processing.md) | [en](../en/tutorials/g17_bloom.md) |
| G21 | Volumetric fog / clouds | [volumetrics](../rendering/volumetrics.md) | [en](../en/tutorials/g21_volumetric_fog.md) |
| G22 | Wetness / rain on PBR | [lighting](../rendering/lighting.md), [weather](../world/weather.md) | [en](../en/tutorials/g22_wetness.md) |
| G23 | Tonemapping operators | [post-processing](../rendering/post-processing.md) | [en](../en/tutorials/g23_tonemap.md) |
| G30 | Lens flare, anamorphic streaks | [post-processing](../rendering/post-processing.md) | — |
| G32 | Chromatic aberration | [post-processing](../rendering/post-processing.md) | — |
| G31 | HBAO (horizon-based AO) | [lighting](../rendering/lighting.md) | [demo](../demos.md#lens-flare) |
| G33 | Subsurface scattering | [lighting](../rendering/lighting.md) | [demo](../demos.md#screen-space-gi) |
| G34 | Screen-space GI | [lighting](../rendering/lighting.md) | [demo](../demos.md#screen-space-gi) |
| G35 | Realistic flame particles | [fire](../rendering/fire.md) | [demo](../demos.md#ice-cave) |
| G36 | Ice-cave showcase (SDF rock, fire, crystals, puddle) | [fire](../rendering/fire.md), [volumetrics](../rendering/volumetrics.md) | [demo](../demos.md#ice-cave) |
| G40 | Custom post passes, comic look | [post-processing](../rendering/post-processing.md) | [en](../en/tutorials/g40_custom_post_passes.md) |
| G43–G45 | Sea state, fire, glass | [water](../rendering/water.md), [fire](../rendering/fire.md), [glass](../rendering/glass.md) | [en](../en/tutorials/g43_g45_sea_fire_glass.md) |

### P-numbers (rendering and content milestones)

| P | Feature | Topic page | Demo |
| --- | --- | --- | --- |
| P1 | Auto exposure, vignette, film grain | [post-processing](../rendering/post-processing.md) | — |
| P2 | Terrain material layers + surface wear | [lighting](../rendering/lighting.md) | [demo](../demos.md#surface-layers) |
| P3 | Physical atmosphere + cloud shadows | [lighting](../rendering/lighting.md) | [demo](../demos.md#atmosphere) |
| P4 | Vegetation wind + impostors | [vegetation](../world/vegetation.md) | [demo](../demos.md#impostors) |
| P5 | GPU culling + indirect draw | [gpu-culling](../rendering/gpu-culling.md) | — |
| P6 | Strand hair + simulated garments | [characters](../rendering/characters.md) | [demo](../demos.md#hair-cloth) |
| P7 | Voxel cone traced GI | [voxel-gi](../rendering/voxel-gi.md) | [demo](../demos.md#voxel-gi) |
| P8 | Photogrammetry-style scan assets | [photogrammetry](../rendering/photogrammetry.md) | [demo](../demos.md#scan-assets) |

Shadows and temporal effects (TAA, upscaling) have no own G-tutorial: [shadows](../rendering/shadows.md),
[temporal-effects](../rendering/temporal-effects.md).

## Scene, assets, animation

| G | Feature | Topic page | Tutorial |
| --- | --- | --- | --- |
| G4 | glTF 2.0 loader | [asset-pipeline](../developer/asset-pipeline.md) | [en](../en/tutorials/g4_gltf_loader.md) |
| G6 | Animation and skinning | [scene-system](../concepts/scene-system.md) | [en](../en/tutorials/g6_animation.md) |
| G9 | Scene graph | [scene-system](../concepts/scene-system.md) | [en](../en/tutorials/g9_scene_graph.md) |
| G14 | GPU skinning | [scene-system](../concepts/scene-system.md) | [en](../en/tutorials/g14_gpu_skinning.md) |
| G18 | Picking | [scene-system](../concepts/scene-system.md) | [en](../en/tutorials/g18_picking.md) |
| G19 | Scene serialisation (`.fasset`) | [scene-editor](../editor/scene-editor.md) | [en](../en/tutorials/g19_serialization.md) |
| G41 | 2D engine / UI layer | [editor overview](../editor/overview.md) | [en](../en/tutorials/g41_ui_2d.md) |

## World generation and world systems

| G | Feature | Topic page | Tutorial |
| --- | --- | --- | --- |
| G20 | Terrain + LOD | [terrain](../world/terrain.md) | [en](../en/tutorials/g20_terrain_lod.md) |
| G24 | Procedural noise | [world-generation](../world/world-generation.md) | [en](../en/tutorials/g24_procedural_noise.md) |
| G25 | Marching cubes | [world-generation](../world/world-generation.md) | [en](../en/tutorials/g25_marching_cubes.md) |
| G26 | L-systems | [world-generation](../world/world-generation.md) | [en](../en/tutorials/g26_lsystem.md) |
| G27 | Wave function collapse | [world-generation](../world/world-generation.md) | [en](../en/tutorials/g27_wfc.md) |
| G28 | Voronoi | [world-generation](../world/world-generation.md) | [en](../en/tutorials/g28_voronoi.md) |
| G29 | SDF / Mandelbulb | [world-generation](../world/world-generation.md) | [en](../en/tutorials/g29_mandelbulb.md) |
| G30 | Procedural creatures | [creatures](../world/creatures.md) | [en](../en/tutorials/g30_creature.md) |
| G31 | World generator | [world-generation](../world/world-generation.md), [cities](../world/cities.md), [buildings](../world/buildings.md) | [en](../en/tutorials/g31_worldgen.md) |
| G37 | Vegetation | [vegetation](../world/vegetation.md) | [en](../en/tutorials/g37_vegetation.md) |
| G38 | Roads and bridges | [roads](../world/roads.md) | [en](../en/tutorials/g38_roads.md) |
| G38 | Weather system | [weather](../world/weather.md) | [en](../en/tutorials/g38_weather.md) |
| G39 | Ambient life, clutter | [ambient-life](../world/ambient-life.md) | [en](../en/tutorials/g39_ambient_life.md) |
| G46 | Wildfire (fire spread on the world) | [simulation](../concepts/simulation.md), [fire](../rendering/fire.md) | [image](../images/g46_wildfire.png) |
| G47 | Eras and landmarks in the composed world | [eras](../world/eras.md) | [image](../images/g47_medieval_world_castle.png) |
| G42 | World streaming | [streaming](../world/streaming.md) | — |
| PA-1/PA-2 | Modular dungeons and independent era objects | [game-assets](../world/game-assets.md) | — |
| PA-2b | Standalone medieval props: furniture, doors, tools, containers, lighting (material slots, LODs, hinged/sliding parts, sockets, collider and light hints) | [medieval-props](../world/medieval-props.md) | [lineup](../images/pa2b_medieval_lineup.png) |
| PA-3 catalog (roadmap PA-3a) | Generator catalog: stable asset IDs and instance keys, generator versions, validated parameters with ranges, strict JSON definitions (the 90 props and the dungeon and cave levels; MCP `asset_catalog` / `asset_generate`) | [asset-catalog](../world/asset-catalog.md) | [antique lighting](../images/pa2c_antique_lineup.png) |
| PA-3 pipeline (roadmap PA-3b) | `.fgasset` importer: generated assets in the AssetDatabase cache as `.glb`, with identity and definition inside | [asset-catalog](../world/asset-catalog.md#generated-assets-in-a-project) | — |
| PA-2c | Standalone antique and modern props (30 kinds each since PA-2d, same families and outputs as PA-2b; period material profiles, electric lamps) | [period-props](../world/period-props.md) | [antique](../images/pa2c_antique_lineup.png), [modern](../images/pa2c_modern_lineup.png) |
| PA-1b | Furnished period dungeon levels: 1×1–2×2 rooms with roles (entrance, exit, hall, chamber, storage, vault, workshop), era architecture (flagstones/masonry, marble/stucco/frescoes, tiles/plaster/concrete), stairs, door props in passages, placed period props and lights | [dungeon-levels](../world/dungeon-levels.md) | [medieval](../images/pa1b_medieval_level.png), [antique room](../images/pa1b_antique_room.png), [modern](../images/pa1b_modern_level.png) |
| PA-1c | Grown cave levels: SDF chambers and winding tunnels, floor height steps and ledges, puddles and pools, slick stones, dripstone formations, wet shading, period lights and props | [cave-levels](../world/cave-levels.md) | [medieval](../images/pa1c_medieval_level.png), [pool](../images/pa1c_pool_chamber.png), [hall](../images/pa1c_hall_chamber.png) |
| PA-3a | Weathering pass: edge wear, grime, moss and lichen, damp streaks, rust, silvering, soot, optional refinement; for any mesh or prop | [weathering](../world/weathering.md) | [props](../images/pa3_weathering.png) |
| PA-3b | Overgrowth on any geometry: climbing ivy with branches and leaves, roots, hanging vines (surface walkers) | [overgrowth](../world/overgrowth.md) | [dungeon](../images/pa3_overgrowth.png) |
| PA-3c | Overgrown ruins: broken walls, rubble, trees in rooms, decayed furnishing, meadow, grass, overgrowth, weathering, seasons | [ruins](../world/ruins.md) | [summer](../images/pa3_ruin.png), [autumn](../images/pa3_ruin_autumn.png) |
| PA-3d | Caves with a stream (spring waterfall, channel, cascades, end pool), crystal grottos, glowing fungi, drips and fog data | [cave-levels](../world/cave-levels.md) | [cave](../images/pa3_cave_river.png) |
| PA-3e | Cave fauna built joints first: bat (wing membranes, flying/roosting), spider, olm, cave fish; placement in caves | [cave-fauna](../world/cave-fauna.md) | [lineup](../images/pa3_fauna.png), [close-ups](../images/pa3_fauna_closeups.png) |
| PA-3f | Grown villages: square and well, winding roads and lanes, houses by age (HouseGenerator, eras), leveled terrain, paddocks, trees, props, aged houses with ivy | [villages](../world/villages.md) | [overview](../images/pa3_village.png), [street](../images/pa3_village_street.png), [eras](../images/pa3_village_eras.png) |
| PA-3 | Tutorial: grow a world (village → ruin → cave → fauna) | [08-grow-a-world](../tutorials/08-grow-a-world.md), [de](../de/tutorials/pa3_gewachsene_welt.md) | [hero](../images/pa3_hero.png) |
| W2 | Water 2.0: rivers traced down any terrain (meander, Manning hydraulics, rapids), waterfalls with ballistic curtains and plunge pools, a terrain carver, and a flow-water pass (flow-mapped ripples, SSR, Beer-Lambert refraction, white water); lake reflection fix | [rivers](../world/rivers.md), [water](../rendering/water.md) | [valley](../images/water2/river_wide.png), [falls](../images/water2/river_falls.png), [rapids](../images/water2/river_rapids.png) |
| — | Showcase: apocalypse in a mountain valley (sun, clouds, god rays, lake, vegetation, burning village, zombie horde) | [showcase](../showcase.md#the-end-of-the-valley) | [image](../images/showcase/apocalypse.png) |
| 12e | Coupled simulation | [simulation](../concepts/simulation.md) | — |

## Editor and automation

| G | Feature | Topic page | Tutorial |
| --- | --- | --- | --- |
| G12 | Editor + MCP | [editor overview](../editor/overview.md), [automation](../editor/automation.md) | [en](../en/tutorials/g12_asset_creator.md) |

German tutorials: the same file names under [docs/de/tutorials](../de/tutorials/README.md).
