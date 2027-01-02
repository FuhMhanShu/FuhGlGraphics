# Screenshot tool: renders the G3 demo scene headless (surfaceless EGL) and writes a
# PNG — used for the reference images in docs/images/ (locally and by the CI docs job).
add_executable(fuhglgraphics_screenshot screenshot/main.cpp)
target_link_libraries(fuhglgraphics_screenshot PRIVATE fuhglgraphics)

# G9 scene-screenshot tool: same, but the demo scene is built as a scene::Scene graph
# (components, instancing, per-node effects) — produces the G9 tutorial images.
add_executable(fuhglgraphics_scene_screenshot scene_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_scene_screenshot PRIVATE fuhglgraphics)

# Landscape screenshot tool: G9 scene-graph landscape (terrain + many two-mesh tree
# nodes) with a procedural cloud sky cubemap, sun disk, fog and god rays.
add_executable(fuhglgraphics_landscape_screenshot landscape_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_landscape_screenshot PRIVATE fuhglgraphics)

# G4 glTF demo: loads a .gltf/.glb model (io::loadGltf + io::instantiateGltf into a G9
# scene graph), stages it on a plaza with sun/sky/IBL and renders a PNG headless.
add_executable(fuhglgraphics_gltf_demo gltf_demo/main.cpp)
target_link_libraries(fuhglgraphics_gltf_demo PRIVATE fuhglgraphics)

# G5 particle demo: GPU particle systems (compute on GL >= 4.3, CPU fallback) as G9
# ParticleEmitterComponents through the G3 renderer's particles pass — campfire embers,
# smoke plume, pollen motes — headless to PNG.
add_executable(fuhglgraphics_particles_screenshot particles_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_particles_screenshot PRIVATE fuhglgraphics)

# G6 animation demo: skeletal arm (CPU skinning with the joint palette) + waving flag
# (TRS clip) through the G3 renderer, headless to PNG.
add_executable(fuhglgraphics_animation_screenshot animation_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_animation_screenshot PRIVATE fuhglgraphics)

# G7 light-probe demo: colored-wall courtyard, SH probe grid baked on the CPU and sampled
# in the G3 lighting pass (Effect::LightProbes) — color bleeding in the shadows.
add_executable(fuhglgraphics_probes_screenshot probes_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_probes_screenshot PRIVATE fuhglgraphics)

# G8 decal demo: plaza with bullet-hole decals (ground + wall, material-ID gated) and a
# ground marking, projected into the G-buffer by the G3 decal pass (Effect::Decals).
add_executable(fuhglgraphics_decals_screenshot decals_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_decals_screenshot PRIVATE fuhglgraphics)

# G10 demo: DoF with a hexagonal bokeh kernel (Effect::Dof) + debug HUD (Effect::DebugHud).
add_executable(fuhglgraphics_dof_screenshot dof_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_dof_screenshot PRIVATE fuhglgraphics)

# G40 demo: custom post passes + the built-in comic/cel look (Effect::ComicLook) as the
# final post pass after the tonemap — posterized colors + Sobel ink edges from the
# G-buffer — headless to PNG (docs/images/, `--no-comic` for the comparison shot).
add_executable(fuhglgraphics_comic_screenshot comic_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_comic_screenshot PRIVATE fuhglgraphics)

# G13 water demo: lake scene (terrain basin + Gerstner-wave water surface with planar
# reflection, refraction, fresnel, crest/shore foam and sun glint) as a G9 scene graph —
# WaterComponent -> FrameData::water -> DeferredRenderer with Effect::Water — headless to PNG.
add_executable(fuhglgraphics_water_screenshot water_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_water_screenshot PRIVATE fuhglgraphics)

# G14 GPU-skinning demo: skeletal arm skinned on the GPU (anim::GpuSkinner palette SSBO in
# the G3 G-buffer pass, Effect::GpuSkinning) — headless to PNG.
add_executable(fuhglgraphics_gpu_skinning_screenshot gpu_skinning_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_gpu_skinning_screenshot PRIVATE fuhglgraphics)

# Base human (character::HumanBase) in the forward path for OpenGL 3.1: pictures or frame times.
add_executable(fuhglgraphics_human_screenshot human_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_human_screenshot PRIVATE fuhglgraphics)

# G15 SSAO demo: courtyard (crates + wall) where the G3 "ssao" post pass darkens the
# contact corners/edges (Effect::Ssao) — headless to PNG.
add_executable(fuhglgraphics_ssao_screenshot ssao_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_ssao_screenshot PRIVATE fuhglgraphics)

# G16 SSR demo: showroom with a mirror floor reflecting an emissive pillar + crates — the G3
# "ssr" post pass raymarches the G-buffer depth (Effect::Ssr) — headless to PNG.
add_executable(fuhglgraphics_ssr_screenshot ssr_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_ssr_screenshot PRIVATE fuhglgraphics)

# G17 bloom demo: dusk plaza with HDR-bright lamps + sun disk — the G3 "bloom" post pass
# (bright-pass + blur + add before TAA, Effect::Bloom, adjustable threshold) — headless to PNG.
add_executable(fuhglgraphics_bloom_screenshot bloom_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_bloom_screenshot PRIVATE fuhglgraphics)

# G18 picking demo: plaza with crates — scene::pick() ray-casts a pixel (AABB + triangle
# tests on MeshEntry::meshData) and a marker cube is rendered at the hit point — headless to PNG.
add_executable(fuhglgraphics_picking_screenshot picking_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_picking_screenshot PRIVATE fuhglgraphics)

# G19 serialization demo: builds a scene, renders it, saves it to .json, injects procedural
# mesh specs, loads it back with the default shape resolver and renders the loaded scene —
# both PNGs must match (round-trip) — headless to PNG.
add_executable(fuhglgraphics_serialization_screenshot serialization_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_serialization_screenshot PRIVATE fuhglgraphics)

# G20 terrain + LOD demo: TerrainComponent (F38/F41 heightmap terrain as a LodMesh) with crates
# placed via heightAt(), rendered near (LOD 0) and far (higher LOD level) — headless to PNG.
add_executable(fuhglgraphics_terrain_screenshot terrain_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_terrain_screenshot PRIVATE fuhglgraphics)

# P2: terrain layers + surface wear (plain / layers / layers + wear).
add_executable(fuhglgraphics_surface_layers_screenshot surface_layers_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_surface_layers_screenshot PRIVATE fuhglgraphics)

# G21 volumetric fog demo: terrain scene rendered with Effect::VolumetricFog off / on / dense
# (raymarched 3D-noise volume, height falloff + Henyey-Greenstein sun scattering) — headless to PNG.
add_executable(fuhglgraphics_volumetric_screenshot volumetric_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_volumetric_screenshot PRIVATE fuhglgraphics)

# G22 wetness demo: plaza with SSR, rendered dry / wet / puddly (Effect::Wetness modulates
# albedo+roughness in the lighting pass + puddle mask + SSR boost) — headless to PNG.
add_executable(fuhglgraphics_wetness_screenshot wetness_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_wetness_screenshot PRIVATE fuhglgraphics)

# G23 tonemap demo: dusk plaza with HDR lamps, rendered per operator (ACES/Reinhard/Uncharted2/
# linear) + one shot with bloom on and a high adjustable bloom threshold — headless to PNG.
add_executable(fuhglgraphics_tonemap_screenshot tonemap_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_tonemap_screenshot PRIVATE fuhglgraphics)

# Sunrise showcase: landscape with lake (G20 terrain+LOD, carved basin, G13 water), vegetation
# (trees/rocks/reeds/lily pads), dock with waving flag (G6), wear decal (G8), pollen+mist
# particles (G5), sunrise sky + IBL, low sun with CSM shadows + god rays, SSAO/SSR/bloom/
# volumetric mist (G21)/dew wetness (G22), TAA+upscale+ACES — two shots, headless to PNG.
add_executable(fuhglgraphics_sunrise_screenshot sunrise_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_sunrise_screenshot PRIVATE fuhglgraphics)

# Parallax-mapping (POM) showcase: brick house in sunshine with procedural brick
# albedo/height/normal textures; the G3 G-buffer pass marches the height field
# (MeshEntry::heightMap) and offsets the UVs at grazing angles 
# wide shot + wall closeup with POM vs without, headless to PNG.
add_executable(fuhglgraphics_parallax_house_screenshot parallax_house_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_parallax_house_screenshot PRIVATE fuhglgraphics)

# G24/G25 post-effect showcase: dusk plaza with lens flare + anamorphic streaks on the low sun
# (on vs off) and a daylight courtyard with HBAO vs SSAO (contact-corner occlusion) — headless to PNG.
add_executable(fuhglgraphics_postfx_screenshot postfx_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_postfx_screenshot PRIVATE fuhglgraphics)
# G24 procedural-noise showcase: terrain heightmap carved with procedural::Noise
# (domain-warped ridged fBm + simplex detail + carved lake basin), G13 lake water,
# cloud-sky cubemap from the same noise source + IBL, sun + CSM shadows + god rays,
# SSAO + volumetric fog + wetness + bloom, TAA + upscale + ACES — wide + ridge shots.
add_executable(fuhglgraphics_noise_screenshot noise_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_noise_screenshot PRIVATE fuhglgraphics)

# G25 marching-cubes showcase: cave terrain extracted from a G24-noise volume with chunked
# marching cubes (one MeshData per chunk as MeshEntries of one node), emissive crystal blobs
# with bloom, dusk sky + IBL, sun + CSM shadows + god rays, SSAO + volumetric fog,
# TAA + upscale + ACES — cave overview + crystal closeup, headless to PNG.
add_executable(fuhglgraphics_marching_cubes_screenshot marching_cubes_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_marching_cubes_screenshot PRIVATE fuhglgraphics)

# G26 L-system showcase: forest of L-system trees (3 variants) + ferns on a G24-noise terrain,
# 4000 instanced grass blades snapped via Instancing::heightFn, noon sun + CSM shadows + god
# rays, day-sky cubemap + IBL, SSAO + volumetric fog, TAA + upscale + ACES — forest overview +
# tree closeup, headless to PNG.
add_executable(fuhglgraphics_lsystem_screenshot lsystem_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_lsystem_screenshot PRIVATE fuhglgraphics)

# G27 WFC showcase: dungeon layout solved by procedural::Wfc (edge-tag tiles + rotations +
# backtracking) instantiated as merged per-(tile,rot) scene nodes, torches (emissive + point
# lights + bloom), wear decals (G8), dim directional light + CSM shadows, SSAO, volumetric
# fog, TAA + upscale + ACES — interior + top-down overview, headless to PNG.
add_executable(fuhglgraphics_wfc_screenshot wfc_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_wfc_screenshot PRIVATE fuhglgraphics)

# G28 Voronoi showcase: shattered plaza (procedural::Voronoi2D cells extruded with gaps over an
# emissive underlay -> glowing cracks + bloom) + crystal-shard cluster (height jitter, metallic,
# point light), sunset sky cubemap (G24 noise clouds) + IBL, sun + CSM shadows + god rays,
# SSAO + volumetric fog, TAA + upscale + ACES — wide shot + closeup, headless to PNG.
add_executable(fuhglgraphics_voronoi_screenshot voronoi_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_voronoi_screenshot PRIVATE fuhglgraphics)
# G29 SDF/fractal showcase: Mandelbulb (power 8 DE) meshed via meshFromSdf + G25 marching cubes
# (56^3), floating emissive sculpture + satellite bulbs, violet core light (bloom), warm sun +
# CSM + god rays, dusk sky + IBL, SSAO + volumetric fog, TAA + upscale + ACES — wide + closeup.
add_executable(fuhglgraphics_mandelbulb_screenshot mandelbulb_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_mandelbulb_screenshot PRIVATE fuhglgraphics)

# G30 procedural-creature showcase: quadruped + reptile from a skeleton graph -> SDF (smooth-min
# capsules/ellipsoids + simplex detail) -> G25 marching cubes with curvature vertex colors,
# baked albedo/normal maps from object-space 3D noise (scales, stripes, belly), emissive eyes,
# dusk sun + CSM + god rays, sky + IBL, SSAO + bloom + volumetric fog, TAA + upscale + ACES —
# wide + closeup, headless to PNG.
add_executable(fuhglgraphics_creature_screenshot creature_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_creature_screenshot PRIVATE fuhglgraphics)

# G32 creature showcase: three different G32 blueprint creatures side by side on procedural
# Corinthian columns in a pitch-dark scene, lit only by flickering torch point lights with G35
# flame particles — headless to PNG.
add_executable(fuhglgraphics_creature_showcase creature_showcase/main.cpp)
target_link_libraries(fuhglgraphics_creature_showcase PRIVATE fuhglgraphics)

# G37 ecophysiological-vegetation showcase: six G37 VegetationGenerator plants grown from
# different EcoEnvironments (open meadow / dense forest / tropics / desert / windy coast /
# autumn) side by side on a noise terrain; leaves render with G33 SSS backlighting —
# headless to PNG.
add_executable(fuhglgraphics_vegetation_showcase vegetation_showcase/main.cpp)
target_link_libraries(fuhglgraphics_vegetation_showcase PRIVATE fuhglgraphics)

# G31 world-generator showcase: procedural::generateWorld() builds a landscape (G24 noise
# heightmap + lake basin + G26 L-system trees) and a city (G27 WFC layout + G28 district
# plates + building boxes), attached to scene::Scene nodes; sun + CSM shadows + gradient sky,
# TAA + upscale + ACES — landscape overview, city overview + street level, headless to PNG.
add_executable(fuhglgraphics_worldgen_screenshot worldgen_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_worldgen_screenshot PRIVATE fuhglgraphics)
# -rdynamic: symbol names in the SIGSEGV backtrace printed by main.cpp (debug aid for
# headless llvmpipe crashes in CI)
if (UNIX AND NOT APPLE)
    target_link_options(fuhglgraphics_worldgen_screenshot PRIVATE -rdynamic)
endif()
# G32/G33/G34 post-effect showcase: chromatic aberration (dusk lamps, on/off), subsurface
# scattering (backlit thin panel, on/off) and screen-space GI (red-wall bounce on a box,
# on/off) — headless to PNG.
add_executable(fuhglgraphics_postfx2_screenshot postfx2_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_postfx2_screenshot PRIVATE fuhglgraphics)
# G36 ice-cave showcase: procedural SDF cave (marching cubes) with a campfire INSIDE the
# cave (G35 realistic flame particles + embers + smoke), ice crystals (SSR + SSS), a water
# puddle (planar reflection), HBAO, bloom, volumetric fog, CSM + point shadows, dark entrance
# glow + IBL — wide + crystals + entrance shots, headless to PNG.
add_executable(fuhglgraphics_cave_screenshot cave_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_cave_screenshot PRIVATE fuhglgraphics)
# G43-G45 horror showcase: dark wet SDF cave lit only by a campfire — G44 volumetric
# blackbody fire + heat haze + flickering fire light, blackbody-cooled embers, a G32 zombie
# behind the fire (seen through the haze) and one lurking in the tunnel, G45 glass (lantern,
# bottle, crystal ball refracting the fire), puddle, G40 horror grade — headless to PNG.
add_executable(fuhglgraphics_zombie_cave_screenshot zombie_cave_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_zombie_cave_screenshot PRIVATE fuhglgraphics)
# G43 sea state: open sea whose Gerstner waves are computed from Beaufort wind + fetch
# (JONSWAP, dispersion, spreading, Jacobian whitecaps) + a buoy floating on the computed
# surface (WaterSurface::sampleHeight) — one PNG per --beaufort, headless.
add_executable(fuhglgraphics_sea_state_screenshot sea_state_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_sea_state_screenshot PRIVATE fuhglgraphics)

# G38 weather screenshot tool: plaza driven by a weather::WeatherSystem through a
# scene::WeatherComponent -> FrameData::weather -> DeferredRenderer (Effect::Sky procedural
# sky + clouds, weather-driven G21 volumetric coverage, G5 rain + G22 wetness, Effect::Lightning
# flash + optional L-system bolt, bloom) — one PNG per --weather state, headless to PNG.
add_executable(fuhglgraphics_weather_screenshot weather_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_weather_screenshot PRIVATE fuhglgraphics)

# G41 demo: 2D UI layer in the G3 deferred renderer — a menu on a 3D screen model
# (WorldSurface texture + pickUv) plus a screen-space HUD overlay post pass
# (makeOverlayPass), headless to PNG (docs/images/).
add_executable(fuhglgraphics_ui_screenshot ui_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_ui_screenshot PRIVATE fuhglgraphics)

# G32 lineup: fixed procedural creatures, humans of different sex and age, and the zombie
# mode (humans + creatures) in rows on a daylight meadow; walk-cycle poses re-meshed via
# creatureGaitPose -> applyPose. Headless (surfaceless EGL) to PNG.
add_executable(fuhglgraphics_creature_lineup creature_lineup/main.cpp)
target_link_libraries(fuhglgraphics_creature_lineup PRIVATE fuhglgraphics)

# Character pipeline (steps 1-3): GPU morph/PSD/DQS + skin and eye shaders, headless PNGs.
add_executable(fuhglgraphics_character_screenshot character_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_character_screenshot PRIVATE fuhglgraphics)

# PA-1/PA-2 scene preview, compatible with the GL 3.1 forward path.
add_executable(fuhglgraphics_game_assets_screenshot game_assets_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_game_assets_screenshot PRIVATE fuhglgraphics)

# PA-2b standalone medieval props preview (lineup, LODs, open parts, variants).
add_executable(fuhglgraphics_medieval_props_screenshot medieval_props_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_medieval_props_screenshot PRIVATE fuhglgraphics)

# PA-1b furnished period dungeon level preview (whole level / one room).
add_executable(fuhglgraphics_dungeon_level_screenshot dungeon_level_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_dungeon_level_screenshot PRIVATE fuhglgraphics)

# PA-1c natural cave level preview (whole cave / one chamber).
add_executable(fuhglgraphics_cave_level_screenshot cave_level_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_cave_level_screenshot PRIVATE fuhglgraphics)

# P3: physical atmosphere + cloud shadows screenshot tool (docs/images/p3_atmosphere_*.png)
add_executable(fuhglgraphics_atmosphere_screenshot atmosphere_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_atmosphere_screenshot PRIVATE fuhglgraphics)

# P4: vegetation wind + impostors screenshot tool (docs/images/p4_vegetation_*.png)
add_executable(fuhglgraphics_vegetation_screenshot vegetation_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_vegetation_screenshot PRIVATE fuhglgraphics)

add_executable(fuhglgraphics_grown_world_screenshot grown_world_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_grown_world_screenshot PRIVATE fuhglgraphics)

# Apocalypse showcase: golden-hour mountain lake (ridged peaks with snow, cumulus sky + IBL,
# god rays, volumetric haze, G13 water mirror, G37 trees + instanced grass) overrun by a
# G32 zombie horde out of a burning village (G44 fires, soot plumes, embers, fire light),
# CSM/SSAO/SSR/bloom/heat haze/TAA + a G40 grade pass — one hero shot, headless to PNG.
add_executable(fuhglgraphics_apocalypse_showcase apocalypse_showcase/main.cpp)
target_link_libraries(fuhglgraphics_apocalypse_showcase PRIVATE fuhglgraphics)

# Water 2.0 river showcase: water::traceRiver() (steepest descent + meander, Manning speed,
# continuity widths, waterfall detection with ballistic curtains + plunge pools), RiverCarver
# (bed/banks/pools cut into the height field), FlowWaterComponent (flow-mapped ripples, SSR +
# sky reflection, absorption, foam), planar lake, spray/mist particles — headless to PNG.
add_executable(fuhglgraphics_river_screenshot river_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_river_screenshot PRIVATE fuhglgraphics)

# P6: strand hair + simulated garments, hair/cloth shading off vs on (docs/images/p6_character_*.png)
add_executable(fuhglgraphics_character_cloth_screenshot character_cloth_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_character_cloth_screenshot PRIVATE fuhglgraphics)

# P7: voxel cone traced GI off vs on (docs/images/p7_voxel_gi_compare.png)
add_executable(fuhglgraphics_voxel_gi_screenshot voxel_gi_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_voxel_gi_screenshot PRIVATE fuhglgraphics)

# P8: photogrammetry-style scan assets, Effect::ScanMaterials off vs on (docs/images/p8_scan_compare.png)
add_executable(fuhglgraphics_scan_asset_screenshot scan_asset_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_scan_asset_screenshot PRIVATE fuhglgraphics)

# Tech demo "Am Milmesgrund" (Plauen): street, allotments, weather, day/night, zombies
add_executable(fuhglgraphics_milmesgrund_demo milmesgrund_demo/main.cpp)
target_link_libraries(fuhglgraphics_milmesgrund_demo PRIVATE fuhglgraphics)
