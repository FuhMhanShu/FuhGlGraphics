#!/usr/bin/env python3
"""Builds the tech-demo gallery: docs/demos.md and its thumbnails in docs/images/demos/.

    python3 tools/make_demo_gallery.py            # thumbnails + docs/demos.md
    python3 tools/make_demo_gallery.py --check    # fail if an image, page or timing is missing

One catalog (DEMOS below) is the single source for every tech demo in examples/: its picture,
what it shows, the engine systems it uses, the exact command line (the same one
tools/render_demos.sh runs) and the measured wall time from docs/demo_timings.tsv
(written by tools/render_demos.sh; re-measure with
`tools/render_demos.sh build demo_out && cp demo_out/timings.tsv docs/demo_timings.tsv`).

Thumbnails are 480x270, 256-colour PNGs (needs Pillow). Every picture is real engine output.
"""
import csv
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DOCS = ROOT / "docs"
IMG = DOCS / "images"
THUMBS = IMG / "demos"
TIMINGS = DOCS / "demo_timings.tsv"

# (section, [entries]); entry keys:
#   id      anchor + thumbnail name        exe   executable (without fuhglgraphics_ prefix)
#   title   heading                          img   picture under docs/images/
#   what    one sentence: what you see       sys   engine systems / API used
#   cmd     arguments after the executable   run   key in demo_timings.tsv (None: not timed)
#   raw     optional: the complete command text (browser demos, which are not native executables)
#   docs    [(label, path under docs/)]
DEMOS = [
    ("Renderer: lighting, shadows, global illumination", [
        dict(id="deferred", exe="screenshot", title="Deferred PBR renderer", img="g3_deferred_1280x720.png",
             what="The reference frame: extended G-buffer, PBR lighting, IBL, shadows, TAA, upscaling, ACES.",
             sys="`render::DeferredRenderer`, render graph, `Effect::Taa/Upscale/Tonemap`",
             cmd="--out shot.png --width 1280 --height 720 --frames 24", run="screenshot",
             docs=[("Deferred renderer", "rendering/deferred-renderer.md"), ("G3 tutorial", "en/tutorials/g3_deferred_renderer.md")]),
        dict(id="scene-graph", exe="scene_screenshot", title="Scene graph", img="g9_scene_graph.png",
             what="Nodes with components, instancing, three lamps, cascaded sun shadows.",
             sys="`scene::Scene`, `Scene::fillFrame()`, instancing, per-node effects",
             cmd="--out scene.png --width 1280 --height 720 --frames 24", run="scene",
             docs=[("Scene system", "concepts/scene-system.md"), ("G9 tutorial", "en/tutorials/g9_scene_graph.md")]),
        dict(id="landscape", exe="landscape_screenshot", title="Landscape, sky, god rays, shadow kit", img="g9_landscape_shadowkit_lamp.png",
             what="Terrain with a cloud sky, sun, fog and god rays; PCSS/VSM/PCF shadows, point and contact shadows.",
             sys="`setSkyCubemap`, `godRays`, CSM, `--shadow-filter pcss|vsm|pcf3x3`",
             cmd="--out landscape.png --width 1280 --height 720 --frames 24 --shadow-filter pcss --light-size 0.8 --point-shadows --contact-shadows",
             run="landscape_pcss", docs=[("Shadows", "rendering/shadows.md"), ("Lighting", "rendering/lighting.md")]),
        dict(id="light-probes", exe="probes_screenshot", title="Light probes (SH GI)", img="g7_probes_on.png",
             what="Colour bleeding from coloured walls into the shadows, baked into an SH probe grid.",
             sys="`probes::LightProbeGrid`, `LightProbeComponent`",
             cmd="--out probes.png --width 1280 --height 720 --frames 16", run="probes",
             docs=[("Lighting", "rendering/lighting.md"), ("G7 tutorial", "en/tutorials/g7_light_probes.md")]),
        dict(id="voxel-gi", exe="voxel_gi_screenshot", title="Voxel cone traced GI", img="p7_voxel_gi_compare.png",
             what="Off vs on: occlusion under the roof, sunlight bouncing off the floor and coloured walls.",
             sys="`Effect::VoxelGi`", cmd="--prefix p7_voxel_gi", run="voxel_gi",
             docs=[("Voxel GI", "rendering/voxel-gi.md")]),
        dict(id="screen-space-gi", exe="postfx2_screenshot", title="Screen-space GI, subsurface, chromatic aberration", img="postfx2_gi.png",
             what="Red bounce light on a white box; also a backlit translucent panel and a radial R/B split (6 shots).",
             sys="`Effect::Gi`, `Effect::Subsurface`, `Effect::ChromaticAberration`",
             cmd="--prefix postfx2", run="postfx2",
             docs=[("Lighting", "rendering/lighting.md"), ("Post-processing", "rendering/post-processing.md")]),
        dict(id="ssao", exe="ssao_screenshot", title="SSAO", img="g15_ssao_on.png",
             what="Contact corners and edges darken in a courtyard of crates.",
             sys="`Effect::Ssao`", cmd="--out ssao.png --width 1280 --height 720 --frames 16", run="ssao",
             docs=[("Lighting", "rendering/lighting.md"), ("G15 tutorial", "en/tutorials/g15_ssao.md")]),
        dict(id="ssr", exe="ssr_screenshot", title="Screen-space reflections", img="g16_ssr_on.png",
             what="A mirror floor reflects an emissive pillar and crates.",
             sys="`Effect::Ssr`", cmd="--out ssr.png --width 1280 --height 720 --frames 16", run="ssr",
             docs=[("Reflections", "rendering/reflections.md"), ("G16 tutorial", "en/tutorials/g16_ssr.md")]),
        dict(id="decals", exe="decals_screenshot", title="Deferred decals", img="g8_decals_on.png",
             what="Bullet holes and a ground marking projected into the G-buffer.",
             sys="`render::Decal`, `DecalComponent`", cmd="--out decals.png --width 1280 --height 720 --frames 16", run="decals",
             docs=[("Deferred renderer", "rendering/deferred-renderer.md"), ("G8 tutorial", "en/tutorials/g8_decals.md")]),
        dict(id="atmosphere", exe="atmosphere_screenshot", title="Physical atmosphere + cloud shadows", img="p3_atmosphere_compare.png",
             what="Gradient sky vs physical atmosphere at noon and in the evening, clouds cast shadows.",
             sys="`Effect::Atmosphere`, `Effect::CloudShadows`", cmd="--prefix p3_atmosphere", run="atmosphere",
             docs=[("Lighting", "rendering/lighting.md")]),
        dict(id="surface-layers", exe="surface_layers_screenshot", title="Terrain layers + surface wear", img="p2_surface_compare.png",
             what="Plain, layered terrain, and layers plus wear on props.",
             sys="`Effect::TerrainLayers`, `Effect::SurfaceWear`", cmd="--prefix p2_surface", run="surface_layers",
             docs=[("Lighting", "rendering/lighting.md")]),
        dict(id="parallax", exe="parallax_house_screenshot", title="Parallax occlusion mapping", img="parallax_house_wide.png",
             what="A procedural brick house; the mortar grooves shift at grazing angles (wide, wall, wall without POM).",
             sys="`MeshEntry::heightMap/parallaxScale/parallaxLayers`", cmd="--prefix parallax_house", run="parallax_house",
             docs=[("Buildings", "world/buildings.md"), ("PBR", "rendering/pbr.md")]),
    ]),
    ("Post-processing", [
        dict(id="bloom", exe="bloom_screenshot", title="Bloom", img="g17_bloom_on.png",
             what="A dusk plaza with HDR lamps and the sun disk.",
             sys="`Effect::Bloom`, `bloomThreshold`", cmd="--out bloom.png --width 1280 --height 720 --frames 16", run="bloom",
             docs=[("Post-processing", "rendering/post-processing.md"), ("G17 tutorial", "en/tutorials/g17_bloom.md")]),
        dict(id="lens-flare", exe="postfx_screenshot", title="Lens flare, anamorphic streaks, HBAO", img="postfx_flare.png",
             what="Camera into a low sun: glow, ghosts, diffraction and anamorphic streaks; HBAO vs SSAO (4 shots).",
             sys="`Effect::LensFlare`, `Effect::Anamorphic`, `Effect::Hbao`", cmd="--prefix postfx", run="postfx",
             docs=[("Post-processing", "rendering/post-processing.md"), ("Lighting", "rendering/lighting.md")]),
        dict(id="dof", exe="dof_screenshot", title="Depth of field + debug HUD", img="g10_dof_on.png",
             what="Hexagonal bokeh; `--hud` adds the frame-time overlay.",
             sys="`Effect::Dof`, `Effect::DebugHud`", cmd="--out dof.png --width 1280 --height 720 --frames 16 --focus 9", run="dof",
             docs=[("Post-processing", "rendering/post-processing.md"), ("G10 tutorial", "en/tutorials/g10_upgrades.md")]),
        dict(id="tonemap", exe="tonemap_screenshot", title="Tonemapping operators", img="g23_tonemap_uncharted2.png",
             what="ACES, Reinhard, Uncharted 2 and linear on the same HDR frame (5 shots).",
             sys="`render::TonemapOperator`", cmd="--prefix g23_tonemap", run="tonemap",
             docs=[("Post-processing", "rendering/post-processing.md"), ("G23 tutorial", "en/tutorials/g23_tonemap.md")]),
        dict(id="comic", exe="comic_screenshot", title="Custom post passes: comic look", img="g40_comic_on.png",
             what="Posterized colours and Sobel ink edges as a user post pass after the tonemap.",
             sys="`DeferredRenderer::addPostPass`, `Effect::ComicLook`", cmd="--out comic.png --width 1280 --height 720 --frames 16", run="comic",
             docs=[("Post-processing", "rendering/post-processing.md"), ("G40 tutorial", "en/tutorials/g40_custom_post_passes.md")]),
    ]),
    ("Atmosphere, weather, water, fire, glass", [
        dict(id="volumetric-fog", exe="volumetric_screenshot", title="Volumetric fog and clouds", img="g21_volumetric_on.png",
             what="A raymarched noise volume with height falloff fogs geometry and sky (off, on, dense).",
             sys="`Effect::VolumetricFog`", cmd="--prefix g21_volumetric", run="volumetric",
             docs=[("Volumetrics", "rendering/volumetrics.md"), ("G21 tutorial", "en/tutorials/g21_volumetric_fog.md")]),
        dict(id="weather", exe="weather_screenshot", title="Weather system", img="g38_weather_storm.png",
             what="One weather state per run: clear, overcast, rain, storm with lightning, night, moonrise.",
             sys="`weather::WeatherSystem`, `Effect::Sky`, `Effect::Lightning`, rain particles",
             cmd="--out storm.png --weather storm", run="weather_storm",
             docs=[("Weather", "world/weather.md"), ("G38 tutorial", "en/tutorials/g38_weather.md")]),
        dict(id="wetness", exe="wetness_screenshot", title="Wetness and puddles", img="g22_wetness_puddles.png",
             what="Dry, wet and puddled PBR surfaces with an SSR boost.",
             sys="`Effect::Wetness`", cmd="--prefix g22_wetness", run="wetness",
             docs=[("Weather", "world/weather.md"), ("G22 tutorial", "en/tutorials/g22_wetness.md")]),
        dict(id="particles", exe="particles_screenshot", title="GPU particles", img="g5_particles_fire.png",
             what="Campfire embers, smoke plume or pollen; compute on GL 4.3, CPU fallback below.",
             sys="`particles::ParticleSystem`, `ParticleEmitterComponent`", cmd="--out fire.png --kind fire --width 1280 --height 720 --frames 24", run="particles",
             docs=[("Renderer", "concepts/renderer.md"), ("G5 tutorial", "en/tutorials/g5_particles.md")]),
        dict(id="water", exe="water_screenshot", title="Water", img="showcase/water.png",
             what="Gerstner waves with planar reflection, refraction, foam and sun glint.",
             sys="`water::WaterSurface`, `WaterComponent`, `Effect::Water`", cmd="--out water.png --width 1280 --height 720", run="water",
             docs=[("Water", "rendering/water.md"), ("G13 tutorial", "en/tutorials/g13_water.md")]),
        dict(id="sea-state", exe="sea_state_screenshot", title="Sea state (Beaufort)", img="g43_sea_beaufort9.png",
             what="Waves derived from wind speed, fetch and depth — Beaufort 3, 6 or 9.",
             sys="`water::SeaState`, `generateSeaWaves`", cmd="--out sea9.png --beaufort 9 --width 1280 --height 720", run="sea_state",
             docs=[("Water", "rendering/water.md"), ("G43–G45 tutorial", "en/tutorials/g43_g45_sea_fire_glass.md")]),
        dict(id="rivers", exe="river_screenshot", title="Rivers and waterfalls", img="water2/river_wide.png",
             what="A river traced down the valley (Manning hydraulics, rapids), two waterfalls into a lake.",
             sys="river tracer, terrain carver, flow-water pass", cmd="--prefix river --shot all", run="river",
             docs=[("Rivers", "world/rivers.md"), ("Water", "rendering/water.md")]),
        dict(id="fire-glass", exe="zombie_cave_screenshot", title="Fire, heat haze and glass", img="g44_zombie_cave_fire.png",
             what="A cave lit only by a blackbody campfire, seen through heat haze; lantern, bottle, crystal ball.",
             sys="fire pass, heat haze, glass pass", cmd="--prefix zombie_cave", run="zombie_cave",
             docs=[("Fire", "rendering/fire.md"), ("Glass", "rendering/glass.md"), ("G43–G45 tutorial", "en/tutorials/g43_g45_sea_fire_glass.md")]),
        dict(id="ice-cave", exe="cave_screenshot", title="Ice cave", img="g36_cave.png",
             what="SDF + marching-cubes rock, a campfire inside, ice crystals with SSR and subsurface, a reflecting puddle.",
             sys="SDF, marching cubes, flame particles, SSR, water, HBAO, volumetric fog", cmd="--prefix g36_cave", run="cave",
             docs=[("Fire", "rendering/fire.md"), ("Volumetrics", "rendering/volumetrics.md")]),
        dict(id="sunrise", exe="sunrise_screenshot", title="Sunrise: every effect at once", img="sunrise_wide.png",
             what="Terrain + LOD, lake water, dock with a waving flag, decals, particles, dew, mist, god rays (2 shots).",
             sys="G3 + G9 feature set in one frame", cmd="--prefix sunrise", run="sunrise",
             docs=[("Deferred renderer", "rendering/deferred-renderer.md")]),
    ]),
    ("Scene, assets, animation, UI", [
        dict(id="gltf", exe="gltf_demo", title="glTF 2.0 loader", img="g4_gltf_ship.png",
             what="An imported .glb staged on a plaza with sun, sky and IBL (model not bundled: Kenney CC0).",
             sys="`io::loadGltf`, `io::instantiateGltf`", cmd="--model ship.glb --out ship.png --width 1280 --height 720 --frames 24", run=None,
             docs=[("Asset pipeline", "developer/asset-pipeline.md"), ("G4 tutorial", "en/tutorials/g4_gltf_loader.md")]),
        dict(id="animation", exe="animation_screenshot", title="Animation and skinning", img="g6_animation_bend.png",
             what="A skeletal arm (CPU skinning) and a waving flag (TRS clip).",
             sys="`anim::AnimationPlayer`, `anim::Skeleton`", cmd="--out arm.png --time 0.55 --width 1280 --height 720 --frames 16", run="animation",
             docs=[("Animation", "concepts/animation.md"), ("G6 tutorial", "en/tutorials/g6_animation.md")]),
        dict(id="gpu-skinning", exe="gpu_skinning_screenshot", title="GPU skinning", img="g14_gpu_skinning_on.png",
             what="The same arm skinned in the G-buffer vertex shader (GL 4.3), `--cpu` for the fallback.",
             sys="`anim::GpuSkinner`, `Effect::GpuSkinning`", cmd="--out skin.png --width 1280 --height 720 --frames 16 --bend 1.05", run="gpu_skinning",
             docs=[("Animation", "concepts/animation.md"), ("G14 tutorial", "en/tutorials/g14_gpu_skinning.md")]),
        dict(id="picking", exe="picking_screenshot", title="Picking", img="g18_picking_marker.png",
             what="A pixel is ray-cast into the scene; a marker sits at the hit point.",
             sys="`scene::pick()`", cmd="--out pick.png --width 1280 --height 720", run="picking",
             docs=[("Scene system", "concepts/scene-system.md"), ("G18 tutorial", "en/tutorials/g18_picking.md")]),
        dict(id="serialization", exe="serialization_screenshot", title="Scene serialisation", img="g19_serialization_loaded.png",
             what="A scene saved to JSON and loaded again renders identically.",
             sys="`scene::saveScene/loadScene`, `io::Json`", cmd="--prefix g19_serialization", run="serialization",
             docs=[("Scene editor", "editor/scene-editor.md"), ("G19 tutorial", "en/tutorials/g19_serialization.md")]),
        dict(id="ui", exe="ui_screenshot", title="2D UI layer", img="g41_ui.png",
             what="A menu on a 3D monitor (world-space UI) plus a screen-space HUD bound to the exposure.",
             sys="`ui::UiRoot`, `ui::WorldSurface`, `ui::makeOverlayPass`", cmd="--out ui.png --width 1280 --height 720", run="ui",
             docs=[("Editor overview", "editor/overview.md"), ("G41 tutorial", "en/tutorials/g41_ui_2d.md")]),
        dict(id="scan-assets", exe="scan_asset_screenshot", title="Photogrammetry-style scan assets", img="p8_scan_compare.png",
             what="High poly → QEM low poly + LODs → unwrap → normal/ORM/albedo bake → de-lighting.",
             sys="`procedural/scan_asset.hpp`, `Effect::ScanMaterials`", cmd="--prefix p8_scan", run="scan_asset",
             docs=[("Photogrammetry", "rendering/photogrammetry.md")]),
    ]),
    ("Procedural building blocks", [
        dict(id="noise", exe="noise_screenshot", title="Procedural noise", img="g24_noise_wide.png",
             what="Value/Perlin/Simplex, fBm, ridged and domain-warped height fields.",
             sys="`math::Noise` (`procedural::Noise`)", cmd="--prefix g24_noise", run="noise",
             docs=[("World generation", "world/world-generation.md"), ("G24 tutorial", "en/tutorials/g24_procedural_noise.md")]),
        dict(id="terrain", exe="terrain_screenshot", title="Terrain + LOD", img="g20_terrain_far.png",
             what="A noise terrain whose LOD level follows the camera distance.",
             sys="`scene::TerrainComponent`, `terrainLods`", cmd="--prefix g20_terrain", run="terrain",
             docs=[("Terrain", "world/terrain.md"), ("G20 tutorial", "en/tutorials/g20_terrain_lod.md")]),
        dict(id="marching-cubes", exe="marching_cubes_screenshot", title="Marching cubes", img="g25_marching_cubes_cave.png",
             what="Watertight meshes from noise volumes: a blob and a cave.",
             sys="`procedural::marchingCubes`", cmd="--prefix g25_marching_cubes", run="marching_cubes",
             docs=[("World generation", "world/world-generation.md"), ("G25 tutorial", "en/tutorials/g25_marching_cubes.md")]),
        dict(id="l-systems", exe="lsystem_screenshot", title="L-systems", img="g26_lsystem_forest.png",
             what="Rule rewriting and a 3D turtle grow trees, ferns and bushes.",
             sys="`procedural::LSystem`", cmd="--prefix g26_lsystem", run="lsystem",
             docs=[("World generation", "world/world-generation.md"), ("G26 tutorial", "en/tutorials/g26_lsystem.md")]),
        dict(id="wfc", exe="wfc_screenshot", title="Wave function collapse", img="g27_wfc_overview.png",
             what="Edge-tagged tiles collapse into a dungeon layout.",
             sys="`procedural::Wfc`", cmd="--prefix g27_wfc", run="wfc",
             docs=[("World generation", "world/world-generation.md"), ("G27 tutorial", "en/tutorials/g27_wfc.md")]),
        dict(id="voronoi", exe="voronoi_screenshot", title="Voronoi", img="g28_voronoi_shattered.png",
             what="A shattered plate with glowing cracks and crystals from extruded cells.",
             sys="`procedural::voronoi2d`, `extrudeCells`", cmd="--prefix g28_voronoi", run="voronoi",
             docs=[("World generation", "world/world-generation.md"), ("G28 tutorial", "en/tutorials/g28_voronoi.md")]),
        dict(id="mandelbulb", exe="mandelbulb_screenshot", title="SDF and fractals", img="g29_mandelbulb_wide.png",
             what="Any SDF meshed by marching cubes: an emissive Mandelbulb with bloom.",
             sys="`procedural::sdf`, `meshFromSdf`", cmd="--prefix g29_mandelbulb", run="mandelbulb",
             docs=[("World generation", "world/world-generation.md"), ("G29 tutorial", "en/tutorials/g29_mandelbulb.md")]),
        dict(id="vegetation", exe="vegetation_showcase", title="Ecophysiological vegetation", img="g37_vegetation_wide.png",
             what="Six climates side by side: growth form from temperature, humidity, wind and season.",
             sys="`procedural::VegetationGenerator`", cmd="--prefix g37_vegetation", run="vegetation_showcase",
             docs=[("Vegetation", "world/vegetation.md"), ("G37 tutorial", "en/tutorials/g37_vegetation.md")]),
        dict(id="impostors", exe="vegetation_screenshot", title="Vegetation wind + impostors", img="p4_vegetation_compare.png",
             what="A meadow and forest: culled batches with wind, far trees as baked impostor quads.",
             sys="`Effect::Impostors`, instance batches", cmd="--prefix p4_vegetation", run="vegetation",
             docs=[("Vegetation", "world/vegetation.md"), ("GPU culling", "rendering/gpu-culling.md")]),
    ]),
    ("Worlds", [
        dict(id="world", exe="worldgen_screenshot", title="A whole world from a seed", img="showcase/hero.png",
             what="Terrain, rivers, a city with castle and wall, villages, roads, vegetation and life — map, panorama and five views.",
             sys="`procedural::generateWorld`, `worldPresetParams`, eras", cmd="--prefix world --mode world --seed 1337 --era medieval",
             run="worldgen_world", docs=[("World generation", "world/world-generation.md"), ("Tutorial 4", "tutorials/04-generate-a-world.md")]),
        dict(id="world-stages", exe="worldgen_screenshot", title="The six generator stages", img="showcase/stage_4_settlements.png",
             what="The same seed after Terrain → Hydrology → Climate → Settlements → Vegetation → Life, with stage hashes.",
             sys="`WorldGenParams::stopAfter`, `worldHash`", cmd="--prefix stages --mode stages --seed 1337 --era medieval",
             run="worldgen_stages", docs=[("Procedural worlds", "concepts/procedural-worlds.md")]),
        dict(id="wildfire", exe="worldgen_screenshot", title="Simulation: a storm becomes a wildfire", img="showcase/fire_4_wildfire.png",
             what="A dry thunderstorm's lightning ignites dry fuel; wind spreads the fire; burn scars remain.",
             sys="`world::WorldSimulation`, `SimInputs::lightningFlash`", cmd="--prefix fire --mode firestory --seed 1337",
             run="worldgen_fire", docs=[("Simulation", "concepts/simulation.md"), ("Tutorial 5", "tutorials/05-simulate-the-world.md")]),
        dict(id="day-cycle", exe="worldgen_screenshot", title="Day cycle and rain over the world", img="showcase/day_sunset.png",
             what="Dawn, noon, sunset and night; `--mode rain` for a storm over the town.",
             sys="`weather::WeatherSystem`, sky, wetness", cmd="--prefix day --mode daycycle --seed 1337 --era medieval",
             run=None, docs=[("Weather", "world/weather.md")]),
        dict(id="grown-village", exe="grown_world_screenshot", title="Grown village", img="pa3_village_street.png",
             what="A village grows around its well: roads follow the terrain, houses age, ivy climbs.",
             sys="`procedural::generateVillage`, `HouseGenerator`, weathering, overgrowth",
             cmd="--scene village --view street --out street.png", run="grown_village",
             docs=[("Villages", "world/villages.md"), ("Tutorial 8", "tutorials/08-grow-a-world.md")]),
        dict(id="grown-cave", exe="grown_world_screenshot", title="Cave with a stream and its fauna", img="pa3_cave_river.png",
             what="A stream runs through a cave of crystals and glowing fungi; bats, spiders, olms and blind fish.",
             sys="`generateCaveLevel` (stream), `populateCave`", cmd="--scene cave --out cave.png", run="grown_cave",
             docs=[("Cave levels", "world/cave-levels.md"), ("Cave fauna", "world/cave-fauna.md")]),
    ]),
    ("Game content: levels and props", [
        dict(id="dungeon-levels", exe="dungeon_level_screenshot", title="Furnished dungeon levels", img="pa1b_medieval_level.png",
             what="Rooms with roles, era architecture, stairs, doors, period props and lights (medieval, antique, modern).",
             sys="`generateDungeonLevel`", cmd="--era medieval --out level.png", run="dungeon_level",
             docs=[("Dungeon levels", "world/dungeon-levels.md")]),
        dict(id="cave-levels", exe="cave_level_screenshot", title="Grown cave levels", img="pa1c_medieval_level.png",
             what="SDF chambers and winding tunnels, ledges, pools, dripstones, wet shading.",
             sys="`generateCaveLevel`", cmd="--era medieval --out cave_level.png", run="cave_level",
             docs=[("Cave levels", "world/cave-levels.md")]),
        dict(id="modular-dungeon", exe="game_assets_screenshot", title="Modular dungeon + era objects", img="pa_game_assets.png",
             what="The CPU dungeon generator (room graph, portals, sockets) previewed with the GL 3.1 forward renderer.",
             sys="`generateDungeon`, `procedural/game_assets.hpp`", cmd="--out game_assets.png", run="game_assets",
             docs=[("Game assets", "world/game-assets.md")]),
        dict(id="props", exe="medieval_props_screenshot", title="Period props (medieval, antique, modern)", img="pa2b_medieval_lineup.png",
             what="30 kinds per era: furniture, doors, tools, containers, lighting — with LODs, hinges, sockets.",
             sys="`generateMedievalProp`, `generateAntiqueProp`, `generateModernProp`",
             cmd="--mode lineup --era medieval --out props.png", run="props_lineup",
             docs=[("Medieval props", "world/medieval-props.md"), ("Period props", "world/period-props.md")]),
    ]),
    ("Characters and creatures", [
        dict(id="characters", exe="character_screenshot", title="Character pipeline", img="character_lineup.png",
             what="Humans, a zombie and a creature through morph, PSD, DQS skinning, skin/eye shaders and SSSS.",
             sys="`character/` module, layered anatomy (joints → bones → muscles → skin → hair)", cmd="character", run="character",
             docs=[("Characters", "world/characters.md")]),
        dict(id="hair-cloth", exe="character_cloth_screenshot", title="Strand hair + simulated garments", img="p6_character_compare.png",
             what="Strand hair and cloth draped against the skin SDF; hair/cloth shading off vs on.",
             sys="`anim::ClothSim`, `Effect::HairShading`, `Effect::ClothShading`", cmd="--prefix p6_character", run="character_cloth",
             docs=[("Hair and cloth", "rendering/characters.md")]),
        dict(id="creatures", exe="creature_screenshot", title="Procedural creatures", img="g30_creature_wide.png",
             what="A skeleton graph becomes an SDF body, a marching-cubes mesh and baked maps.",
             sys="`creatureSdf`, `meshCreature`, `bakeCreatureMaps`", cmd="--prefix g30_creature", run="creature",
             docs=[("Creatures", "world/creatures.md"), ("G30 tutorial", "en/tutorials/g30_creature.md")]),
        dict(id="creature-showcase", exe="creature_showcase", title="Creature showcase", img="g32_creature_showcase_wide.png",
             what="Generated creatures staged in a lit scene, wide and close-up.",
             sys="creature generators, skinning", cmd="--prefix g32_creature_showcase", run="creature_showcase",
             docs=[("Creatures", "world/creatures.md")]),
        dict(id="lineups", exe="creature_lineup", title="Humans, zombies, creatures: line-ups", img="g32_lineup_humans.png",
             what="Line-ups of generated humans, faces, zombies, wounds, walk poses and creatures.",
             sys="humangen, zombify, creaturegen", cmd="--prefix g32_lineup", run="creature_lineup",
             docs=[("Creatures", "world/creatures.md"), ("Characters", "world/characters.md")]),
    ]),
    ("Everything at once", [
        dict(id="apocalypse", exe="apocalypse_showcase", title="The end of the valley", img="showcase/apocalypse.png",
             what="Sun in a mountain notch, volumetric light, cumulus sky, a lake, 60 000 grass tufts, a burning village, 90 zombies.",
             sys="atmosphere, vegetation, fire, particles, characters, volumetrics", cmd="--out apocalypse.png --width 1920 --height 1080",
             run="apocalypse", docs=[("Showcase", "showcase.md#the-end-of-the-valley")]),
        dict(id="milmesgrund", exe="milmesgrund_demo", title="\"Am Milmesgrund\" (Plauen): a day with zombies", img="milmesgrund/milmesgrund_nacht.png",
             what="A street in Plauen over a whole day: weather, sunrise/sunset, night lights, allotment gardens, cars, 60 walking and shuffling zombies (rigged, skinned every frame); POM asphalt, setts, slabs, pavers, gravel, facades.",
             sys="`weather::WeatherSystem`, `procedural/street_assets`, `procedural/street_materials` (POM), fire, rain, wetness, humangen + zombify, `creature_rig` + CPU skinning",
             cmd="--prefix milmesgrund --only nacht --width 1280 --height 720 --frames 10", run="milmesgrund",
             docs=[("Tech-Demo (de)", "de/tutorials/techdemo_milmesgrund.md")]),
    ]),
    ("Browser with WebGL 2", [
        dict(id="web-demo", exe="web_demo", title="G3 demo scene in the browser", img="web_demo_webgl2.png",
             what="The G3 demo scene (terrain, PBR props, sunset sky + IBL, CSM sun, point lights, TAA) in Chromium via Emscripten and WebGL 2.",
             sys="`render::DeferredRenderer` on FuhGLCore's web SDK, shared `demo_scene.hpp`",
             cmd="", run=None,
             raw="emcmake cmake -S . -B build-web -DCMAKE_BUILD_TYPE=Release && cmake --build build-web --parallel\n"
                 "python3 -m http.server 8000 --directory build-web/examples/web_demo\n"
                 "# open http://127.0.0.1:8000/fuhglgraphics_web_demo.html",
             docs=[("Web demo", "en/tutorials/web-demo.md"), ("Roadmap: web track", "project/roadmap.md")]),
        dict(id="web-scenes", exe="web_scenes", title="Reference scenes in the browser", img="web_scenes_webgl2.png",
             what="Four scenes in WebGL 2: LOD terrain with 600 CPU-culled rocks, a generated dungeon, a human walking with CPU skinning, medieval props; also on the four-draw-buffer G-buffer fallback.",
             sys="`TerrainComponent`, `InstanceBatch`, `generateDungeonLevel`, `humangen` + `anim::skinMeshCpu`, `medieval_props`",
             cmd="", run=None,
             raw="# same Emscripten build as above, then serve this demo's folder\n"
                 "python3 -m http.server 8000 --directory build-web/examples/web_scenes\n"
                 "# open http://127.0.0.1:8000/fuhglgraphics_web_scenes.html?scene=terrain  (dungeon | character | props, add &gbuffer=4 for the fallback)",
             docs=[("Web demo and reference scenes", "en/tutorials/web-demo.md#wg1b-reference-scenes")]),
    ]),
    ("Editor and AI control", [
        dict(id="editor-console", exe=None, title="Editor console = MCP tool calls", img="showcase/editor_console.png",
             what="Console lines are the same `tools/call` requests an MCP client sends; every edit is an undoable command.",
             sys="`fuhglgraphics_editor`, `mcp::callTool`, `CommandStack`",
             cmd="tools/editor/fuhglgraphics_editor --screenshot editor.png --tab 5 --console 'scene_add_shape {\"shape\":\"sphere\",\"name\":\"ball\"}'",
             run="editor", docs=[("Automation", "editor/automation.md"), ("Tutorial 6", "tutorials/06-control-with-ai.md"), ("Editor guide", "editor/user-guide.md")]),
    ]),
]


def load_timings():
    t = {}
    if TIMINGS.exists():
        with open(TIMINGS, newline="", encoding="utf-8") as fh:
            for row in csv.DictReader(fh, delimiter="\t"):
                if row.get("status") == "ok":
                    t[row["demo"]] = float(row["seconds"])
    return t


def fmt_time(s):
    if s is None:
        return "—"
    if s < 60:
        return f"{s:.0f} s" if s >= 10 else f"{s:.1f} s"
    return f"{s / 60:.1f} min"


def command(d):
    if d.get("raw"):
        return d["raw"]
    if d["exe"] is None:
        return "./build/" + d["cmd"]
    return f"./build/examples/fuhglgraphics_{d['exe']} {d['cmd']}"


def make_thumbs(check):
    missing = []
    try:
        from PIL import Image
    except ImportError:
        Image = None
        if not check:
            print("Pillow not installed: thumbnails skipped (pip install pillow)")
    THUMBS.mkdir(parents=True, exist_ok=True)
    for _sec, entries in DEMOS:
        for d in entries:
            src = IMG / d["img"]
            dst = THUMBS / (d["id"] + ".png")
            if not src.exists():
                missing.append(str(src.relative_to(ROOT)))
                continue
            if check:
                if not dst.exists():
                    missing.append(str(dst.relative_to(ROOT)))
                continue
            if Image is None:
                continue
            im = Image.open(src).convert("RGB")
            # cover-crop to 16:9, then 480x270
            w, h = im.size
            tw = min(w, int(h * 16 / 9))
            th = int(tw * 9 / 16)
            im = im.crop(((w - tw) // 2, (h - th) // 2, (w - tw) // 2 + tw, (h - th) // 2 + th))
            im = im.resize((480, 270), Image.LANCZOS)
            im.quantize(256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG).save(dst, optimize=True)
    return missing


def write_page(timings):
    n = sum(len(e) for _s, e in DEMOS)
    exes = sorted({d["exe"] for _s, e in DEMOS for d in e if d["exe"]})
    out = []
    out.append("# Tech demos\n")
    out.append(
        f"**Every system of the engine, each with a demo you can run.** {n} demos from "
        f"{len(exes)} example programs in [`examples/`](../examples/) (plus the editor), grouped by system. Every "
        "picture is real engine output; click it for the full image. Under each: what it shows, the engine "
        "systems it uses, the exact command and how long the run took.\n")
    out.append(
        "> **Timings** are wall-clock seconds for the whole process — scene/world generation, baking, "
        "rendering all of its shots and writing the PNGs — measured by "
        "[`tools/render_demos.sh`](../tools/render_demos.sh) with **software rendering (Mesa llvmpipe) on a "
        "4-core cloud VM without a GPU** ([raw data](demo_timings.tsv)). On a real GPU the rendering part is "
        "much faster; the CPU generation part is the same. Every demo prints its own line, e.g. "
        "`[demo] wrote g17_bloom_on.png  1280x720  59 KB  after 2.80 s`.\n")
    out.append(
        "Build first ([installation](getting-started/installation.md)); headless on Linux: "
        "`-DFUHGL_LINUX_BACKEND=EGL` and `FUHGL_BACKEND=surfaceless`. Render all of them: "
        "`tools/render_demos.sh build demo_out` (about "
        + fmt_time(sum(timings.values()) if timings else None) + " in total on that VM).\n")
    out.append("## Contents\n")
    for sec, entries in DEMOS:
        anchor = sec.lower().replace(",", "").replace(":", "").replace(" ", "-")
        out.append(f"- [{sec}](#{anchor}) — " + ", ".join(f"[{d['title']}](#{d['id']})" for d in entries))
    out.append("")
    for sec, entries in DEMOS:
        out.append(f"## {sec}\n")
        for d in entries:
            t = timings.get(d["run"]) if d["run"] else None
            links = " · ".join(f"[{lbl}]({p})" for lbl, p in d["docs"])
            out.append(f'<a id="{d["id"]}"></a>\n')
            out.append(f"### {d['title']}\n")
            out.append(f"[![{d['title']}](images/demos/{d['id']}.png)](images/{d['img']})\n")
            out.append(f"{d['what']}  ")
            out.append(f"**Systems:** {d['sys']}  ")
            out.append(f"**Time:** {fmt_time(t)} · **Read:** {links}\n")
            out.append("```sh\n" + command(d) + "\n```\n")
    out.append("## Keeping this page true\n")
    out.append(
        "This page is generated by [`tools/make_demo_gallery.py`](../tools/make_demo_gallery.py) from one "
        "catalog; `--check` fails when a picture, a thumbnail or a linked page is missing. After changing a "
        "demo: run it, compress the PNG (`python3 docs/compress_png.py --lossy <png>`), copy it into "
        "`docs/images/`, re-measure (`tools/render_demos.sh`) and regenerate this page. The per-feature "
        "comparison images (effect on/off) stay with the pages that explain the effect; the "
        "[showcase](showcase.md) tells the one-seed story.\n")
    (DOCS / "demos.md").write_text("\n".join(out), encoding="utf-8")


def check_links():
    bad = []
    for _sec, entries in DEMOS:
        for d in entries:
            for _lbl, p in d["docs"]:
                if not (DOCS / p.split("#")[0]).exists():
                    bad.append(p)
    exes = {p.name for p in (ROOT / "examples").iterdir() if p.is_dir()}
    covered = {d["exe"] for _s, e in DEMOS for d in e if d["exe"]}
    uncovered = sorted(exes - covered)
    return bad, uncovered


def main(argv):
    check = "--check" in argv
    missing = make_thumbs(check)
    bad, uncovered = check_links()
    timings = load_timings()
    if not check:
        write_page(timings)
        print(f"docs/demos.md: {sum(len(e) for _s, e in DEMOS)} demos, {len(timings)} timings")
    problems = [f"missing image: {m}" for m in missing] + [f"missing page: {b}" for b in bad] + \
               [f"example without a gallery entry: {u}" for u in uncovered]
    for p in problems:
        print(p)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
