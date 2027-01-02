add_executable(fuhglgraphics_tests
    main.cpp
    test_version.cpp
    test_render.cpp
    test_postpass.cpp
    test_scene.cpp
    test_world_streaming.cpp
    test_tier_profile.cpp
    test_frame_renderer.cpp
    test_io.cpp
    test_io_image.cpp
    test_particles.cpp
    test_anim.cpp
    test_probes.cpp
    test_water.cpp
    test_water_flow.cpp
    test_fx_physics.cpp
    test_ssao.cpp
    test_ssr.cpp
    test_bloom.cpp
    test_picking.cpp
    test_serialize.cpp
    test_terrain_lod.cpp
    test_volumetric.cpp
    test_wetness.cpp
    test_tonemap.cpp
    test_surface_layers.cpp
    test_atmosphere.cpp
    test_vegetation_wind.cpp
    test_gpu_culling.cpp
    test_hair_cloth.cpp
    test_voxel_gi.cpp
    test_scan_asset.cpp
    test_parallax.cpp
    test_hbao.cpp
    test_procedural_noise.cpp
    test_procedural_mc.cpp
    test_procedural_lsystem.cpp
    test_procedural_wfc.cpp
    test_procedural_voronoi.cpp
    test_procedural_sdf.cpp
    test_procedural_creature.cpp
    test_procedural_creaturegen.cpp
    test_character.cpp
    test_human_base.cpp
    test_procedural_worldgen.cpp
    test_heightmap_import.cpp
    test_geo_features.cpp
    test_detail_materials.cpp
    test_procedural_roadgen.cpp
    test_procedural_clutter.cpp
    test_procedural_lifegen.cpp
    test_procedural_house.cpp
    test_street_assets.cpp
    test_procedural_citygen.cpp
    test_procedural_plant.cpp
    test_mcp.cpp
    test_solid_shapes.cpp
    test_spawn.cpp
    test_procedural_vegetation.cpp
    test_weather.cpp
    test_ui.cpp
    test_ui_window_input.cpp
    test_ui_tree_view.cpp
    test_ui_i18n.cpp
    test_ui_containers.cpp
    test_ui_menu_textarea.cpp
    test_editor_document.cpp
    test_light_clusters.cpp
    test_temporal.cpp
    test_profiler.cpp
    test_gpu_assets.cpp
    test_gpu_resources.cpp
    test_shader_library.cpp
    test_material_block.cpp
    test_scene_runtime.cpp
    test_asset_database.cpp
    test_sim_fields.cpp
    test_command.cpp
    test_scene_editor.cpp
    test_instance_batch.cpp
    test_world_simulation.cpp
    test_procedural_landmarks.cpp
    test_math_deterministic.cpp
    test_worldgen_determinism.cpp
    test_worldgen_json.cpp
)
target_link_libraries(fuhglgraphics_tests PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_tests COMMAND fuhglgraphics_tests)

# "unit": pure CPU tests, no GL context required.
set_tests_properties(fuhglgraphics_tests PROPERTIES LABELS "unit")

# Headless GL smoke test for the G3 deferred renderer (label "gl_context"):
# renders via a surfaceless EGL context and verifies pixels. Skips (exit code 77)
# when no GL >= 3.3 context is available.
add_executable(fuhglgraphics_gl_smoke_render gl_smoke_render.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_render PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_render COMMAND fuhglgraphics_gl_smoke_render)
set_tests_properties(fuhglgraphics_gl_smoke_render PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Every program of the deferred renderer builds and stays within the driver's sampler limit, plus one small
# picture with lamp shadows. Quick enough for the software OpenGL of the macOS runners.
add_executable(fuhglgraphics_gl_smoke_programs gl_smoke_programs.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_programs PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_programs COMMAND fuhglgraphics_gl_smoke_programs)
set_tests_properties(fuhglgraphics_gl_smoke_programs PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless WG1 smoke test (label "gl_context"): G-buffer fallback for fewer than six draw
# buffers (two geometry passes) against the one-pass path. Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_gbuffer_split gl_smoke_gbuffer_split.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_gbuffer_split PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_gbuffer_split COMMAND fuhglgraphics_gl_smoke_gbuffer_split)
set_tests_properties(fuhglgraphics_gl_smoke_gbuffer_split PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for the G9 scene graph (label "gl_context"): builds a
# scene::Scene, fills a FrameData, applies the merged effects to the G3 renderer
# and verifies frame contents + pixels. Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_scene gl_smoke_scene.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_scene PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_scene COMMAND fuhglgraphics_gl_smoke_scene)
set_tests_properties(fuhglgraphics_gl_smoke_scene PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless G42 world streaming smoke test (label "gl_context"): WorldStreamer with worker
# threads, upload budget, residency/unload around the camera, one rendered frame.
add_executable(fuhglgraphics_gl_smoke_streaming gl_smoke_streaming.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_streaming PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_streaming COMMAND fuhglgraphics_gl_smoke_streaming)
set_tests_properties(fuhglgraphics_gl_smoke_streaming PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for the G4 glTF loader (label "gl_context"): parses a generated
# .glb fixture, instantiates it into a scene::Scene (GL meshes/materials), renders through
# the G3 DeferredRenderer and verifies pixels + per-item material IDs.
# Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_gltf gl_smoke_gltf.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_gltf PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_gltf COMMAND fuhglgraphics_gl_smoke_gltf)
set_tests_properties(fuhglgraphics_gl_smoke_gltf PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for the G5 particle system (label "gl_context"): creates a
# ParticleSystem (compute path on GL >= 4.3, CPU fallback below), simulates 1 s, renders
# through the G3 renderer's particles pass and verifies the frame gets brighter.
# Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_particles gl_smoke_particles.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_particles PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_particles COMMAND fuhglgraphics_gl_smoke_particles)
set_tests_properties(fuhglgraphics_gl_smoke_particles PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Forward particles: same emitters, caller-owned depth target, both blend modes.
add_executable(fuhglgraphics_gl_smoke_forward_particles gl_smoke_forward_particles.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_forward_particles PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_forward_particles COMMAND fuhglgraphics_gl_smoke_forward_particles)
set_tests_properties(fuhglgraphics_gl_smoke_forward_particles PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for the G35 flame billboard mode (label "gl_context"): renders
# the same emitter with flame on/off and verifies the frames differ and the sim clock
# (uTime flicker uniform) advances. Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_flame gl_smoke_flame.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_flame PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_flame COMMAND fuhglgraphics_gl_smoke_flame)
set_tests_properties(fuhglgraphics_gl_smoke_flame PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for the G6 animation module (label "gl_context"): parses the
# fixture's animation clip + skin, plays the clip, renders two frames at different times
# (images must differ) and checks CPU skinning moves weighted vertices.
# Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_anim gl_smoke_anim.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_anim PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_anim COMMAND fuhglgraphics_gl_smoke_anim)
set_tests_properties(fuhglgraphics_gl_smoke_anim PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for the G7 light probes (label "gl_context"): bakes an SH probe
# grid over a colored-wall room on the CPU, uploads it, renders through the G3 renderer
# with Effect::LightProbes on vs off and verifies the frames differ and the shadowed
# corner gets brighter with probes. Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_probes gl_smoke_probes.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_probes PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_probes COMMAND fuhglgraphics_gl_smoke_probes)
set_tests_properties(fuhglgraphics_gl_smoke_probes PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for the G8 decals (label "gl_context"): renders a ground quad with
# a red decal box with Effect::Decals on vs off and verifies the mark appears only when
# enabled and only on the targeted material ID. Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_decals gl_smoke_decals.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_decals PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_decals COMMAND fuhglgraphics_gl_smoke_decals)
set_tests_properties(fuhglgraphics_gl_smoke_decals PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for G40 (custom post passes + Effect::ComicLook, label
# "gl_context"): renders a scene with the comic look on vs off (frames must differ, ink
# pixels present) and with a custom addPostPass() pass enabled vs disabled (disabled must
# restore the exact base frame via the "@chain" fallback). Skips (exit code 77) without
# GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_comic gl_smoke_comic.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_comic PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_comic COMMAND fuhglgraphics_gl_smoke_comic)
set_tests_properties(fuhglgraphics_gl_smoke_comic PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for the G10 upgrades (label "gl_context"): DoF (Effect::Dof blurs
# a near crate when focused far) and the debug HUD (Effect::DebugHud draws the panel
# top-left). Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_g10 gl_smoke_g10.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_g10 PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_g10 COMMAND fuhglgraphics_gl_smoke_g10)
set_tests_properties(fuhglgraphics_gl_smoke_g10 PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for the G13 water effect (label "gl_context"): builds a small
# scene with a water surface (Gerstner waves), renders through the G3 renderer with
# Effect::Water on vs off and verifies that the frames differ and that the reflection
# texture is non-black. Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_water gl_smoke_water.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_water PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_water COMMAND fuhglgraphics_gl_smoke_water)
set_tests_properties(fuhglgraphics_gl_smoke_water PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for the G14 GPU skinning (label "gl_context"): a 2-joint skinned
# ribbon is rendered with Effect::GpuSkinning on (palette in a uniform buffer) at two palettes —
# the frames must differ; with the effect off both frames are identical (CPU fallback).
# Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_gpu_skin gl_smoke_gpu_skin.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_gpu_skin PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_gpu_skin COMMAND fuhglgraphics_gl_smoke_gpu_skin)
set_tests_properties(fuhglgraphics_gl_smoke_gpu_skin PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Forward pass for skinned figures, also on OpenGL 3.1 (Raspberry Pi 5): GPU and CPU skinning must match.
add_executable(fuhglgraphics_gl_smoke_skinned_forward gl_smoke_skinned_forward.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_skinned_forward PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_skinned_forward COMMAND fuhglgraphics_gl_smoke_skinned_forward)
set_tests_properties(fuhglgraphics_gl_smoke_skinned_forward PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)
add_test(NAME fuhglgraphics_gl_smoke_skinned_forward_gl31 COMMAND fuhglgraphics_gl_smoke_skinned_forward) # Mesa only
set_tests_properties(fuhglgraphics_gl_smoke_skinned_forward_gl31 PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77
    ENVIRONMENT "MESA_GL_VERSION_OVERRIDE=3.1;MESA_GLSL_VERSION_OVERRIDE=140")

# Headless GL smoke test for the G15 SSAO (label "gl_context"): box on ground — with
# Effect::Ssao on vs off the frames must differ and the changed pixels must get darker
# (AO is multiplicative), concentrated at the contact corner. Skips (exit code 77) without GL.
add_executable(fuhglgraphics_gl_smoke_ssao gl_smoke_ssao.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_ssao PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_ssao COMMAND fuhglgraphics_gl_smoke_ssao)
set_tests_properties(fuhglgraphics_gl_smoke_ssao PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for the G16 SSR (label "gl_context"): mirror floor + bright emissive
# box — with Effect::Ssr on the box appears reflected in the floor region (brighter there).
# Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_ssr gl_smoke_ssr.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_ssr PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_ssr COMMAND fuhglgraphics_gl_smoke_ssr)
set_tests_properties(fuhglgraphics_gl_smoke_ssr PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for the G17 bloom (label "gl_context"): dark scene + HDR-bright
# emissive lamp — with Effect::Bloom on there is a halo ring around the lamp; with a very
# high bloom threshold there is none (adjustable threshold). Skips (exit code 77) no GL.
add_executable(fuhglgraphics_gl_smoke_bloom gl_smoke_bloom.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_bloom PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_bloom COMMAND fuhglgraphics_gl_smoke_bloom)
set_tests_properties(fuhglgraphics_gl_smoke_bloom PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for the G18 picking (label "gl_context"): picks the center pixel of
# a scene with a box (meshData set), checks the hit node/distance, then renders a marker at
# the hit point and verifies it is visible. Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_picking gl_smoke_picking.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_picking PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_picking COMMAND fuhglgraphics_gl_smoke_picking)
set_tests_properties(fuhglgraphics_gl_smoke_picking PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for the G19 scene serialization (label "gl_context"): saves a scene
# to .json, loads it back with the default shape resolver (real GL meshes), renders it and
# verifies items/lights + non-dark pixels. Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_serialize gl_smoke_serialize.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_serialize PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_serialize COMMAND fuhglgraphics_gl_smoke_serialize)
set_tests_properties(fuhglgraphics_gl_smoke_serialize PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# G20: terrain LOD smoke test (near/far camera -> lastLodLevel, lodEnabled=false -> -1).
add_executable(fuhglgraphics_gl_smoke_terrain gl_smoke_terrain.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_terrain PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_terrain COMMAND fuhglgraphics_gl_smoke_terrain)
set_tests_properties(fuhglgraphics_gl_smoke_terrain PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# G21: volumetric fog smoke test (fog on vs off -> measurable difference, sky fogged too).
add_executable(fuhglgraphics_gl_smoke_volumetric gl_smoke_volumetric.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_volumetric PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_volumetric COMMAND fuhglgraphics_gl_smoke_volumetric)
set_tests_properties(fuhglgraphics_gl_smoke_volumetric PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# G22: wetness smoke test (dry vs wet with SSR on -> measurable difference).
add_executable(fuhglgraphics_gl_smoke_wetness gl_smoke_wetness.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_wetness PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_wetness COMMAND fuhglgraphics_gl_smoke_wetness)
set_tests_properties(fuhglgraphics_gl_smoke_wetness PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# P6: hair / cloth shading smoke test (tagged ribbons + garment + cloth-masked box, toggles).
add_executable(fuhglgraphics_gl_smoke_hair_cloth gl_smoke_hair_cloth.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_hair_cloth PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_hair_cloth COMMAND fuhglgraphics_gl_smoke_hair_cloth)
set_tests_properties(fuhglgraphics_gl_smoke_hair_cloth PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# P7: voxel GI smoke test (red bounce, occlusion under a table, toggle reproduces the baseline).
add_executable(fuhglgraphics_gl_smoke_voxel_gi gl_smoke_voxel_gi.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_voxel_gi PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_voxel_gi COMMAND fuhglgraphics_gl_smoke_voxel_gi)
set_tests_properties(fuhglgraphics_gl_smoke_voxel_gi PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# G23: tonemap-operator smoke test (ACES/Reinhard/Uncharted2/linear/AgX frames differ) + P1 camera post.
add_executable(fuhglgraphics_gl_smoke_tonemap gl_smoke_tonemap.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_tonemap PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_tonemap COMMAND fuhglgraphics_gl_smoke_tonemap)
set_tests_properties(fuhglgraphics_gl_smoke_tonemap PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Parallax occlusion mapping smoke test (label "gl_context"): grazing view on a brick wall
# with a height map \u2014 POM on vs off must differ measurably. Skips (exit code 77) without GL.
add_executable(fuhglgraphics_gl_smoke_parallax gl_smoke_parallax.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_parallax PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_parallax COMMAND fuhglgraphics_gl_smoke_parallax)
set_tests_properties(fuhglgraphics_gl_smoke_parallax PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# G24 lens flare + anamorphic smoke test (label "gl_context"): sun in front of the camera —
# flare/anamorphic on vs off must differ, and the anamorphic streak must concentrate on the
# sun's screen row. Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_flare gl_smoke_flare.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_flare PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_flare COMMAND fuhglgraphics_gl_smoke_flare)
set_tests_properties(fuhglgraphics_gl_smoke_flare PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# G31 HBAO smoke test (label "gl_context"): box on ground — HBAO on vs off must differ and
# the changed pixels must mostly get darker (AO is multiplicative). Skips (exit code 77).
add_executable(fuhglgraphics_gl_smoke_hbao gl_smoke_hbao.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_hbao PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_hbao COMMAND fuhglgraphics_gl_smoke_hbao)
set_tests_properties(fuhglgraphics_gl_smoke_hbao PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)
# Headless GL smoke test for the G24/G25 procedural module (label "gl_context"): builds a
# metaball-style blob from a G24 noise volume with G25 marching cubes, uploads the MeshData,
# renders it through the G3 renderer and verifies the blob pixels are lit and differ from a
# mesh-less frame. Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_procedural gl_smoke_procedural.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_procedural PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_procedural COMMAND fuhglgraphics_gl_smoke_procedural)
set_tests_properties(fuhglgraphics_gl_smoke_procedural PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# G32 chromatic aberration smoke test (label "gl_context"): high-contrast box — CA on vs off
# must differ, with R/B shifted at the corners and G untouched. Skips (exit code 77) no GL.
add_executable(fuhglgraphics_gl_smoke_ca gl_smoke_ca.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_ca PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_ca COMMAND fuhglgraphics_gl_smoke_ca)
set_tests_properties(fuhglgraphics_gl_smoke_ca PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# G33 subsurface scattering smoke test (label "gl_context"): backlit thin panel — SSS on vs
# off must brighten the dark side (wrap + translucency). Skips (exit code 77) without GL.
add_executable(fuhglgraphics_gl_smoke_sss gl_smoke_sss.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_sss PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_sss COMMAND fuhglgraphics_gl_smoke_sss)
set_tests_properties(fuhglgraphics_gl_smoke_sss PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# G34 screen-space GI smoke test (label "gl_context"): white box next to a red wall — GI on
# must add (red) bounce light on the shadowed side. Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_gi gl_smoke_gi.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_gi PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_gi COMMAND fuhglgraphics_gl_smoke_gi)
set_tests_properties(fuhglgraphics_gl_smoke_gi PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# G38 weather smoke test (label "gl_context"): WeatherComponent -> FrameData::weather ->
# DeferredRenderer — Effect::Sky on/off and weather states differ, volumetric coverage follows
# the weather, rain particles + wetness coupling differ, a lightning flash frame is brighter.
# Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_weather gl_smoke_weather.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_weather PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_weather COMMAND fuhglgraphics_gl_smoke_weather)
set_tests_properties(fuhglgraphics_gl_smoke_weather PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)
# Headless GL smoke test for the G41 2D UI layer (label "gl_context"): WorldSurface
# offscreen UI pixels, the overlay post pass on the G3 renderer, pickUv mapping.
# Skips (exit code 77) without GL >= 3.3.
add_executable(fuhglgraphics_gl_smoke_ui gl_smoke_ui.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_ui PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_ui COMMAND fuhglgraphics_gl_smoke_ui)
set_tests_properties(fuhglgraphics_gl_smoke_ui PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Headless GL smoke test for G43-G45 (label "gl_context"): Effect::Fire makes the fire
# region warm and bright, Effect::HeatHaze displaces only pixels behind the plume,
# Effect::Glass changes only the glass region, and the sea-state water pass renders.
add_executable(fuhglgraphics_gl_smoke_fx gl_smoke_fx.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_fx PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_fx COMMAND fuhglgraphics_gl_smoke_fx)
set_tests_properties(fuhglgraphics_gl_smoke_fx PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Milestone A profiler + render-graph introspection smoke test (label "gl_context"):
# renders frames through the DeferredRenderer, checks the profiler scopes (GPU timestamps
# when available), draw/triangle/pass counters and the post-graph snapshot (order, ran
# flags, VRAM estimate, DOT export). Prints the per-pass timings as a measurement baseline.
add_executable(fuhglgraphics_gl_smoke_profiler gl_smoke_profiler.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_profiler PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_profiler COMMAND fuhglgraphics_gl_smoke_profiler)
set_tests_properties(fuhglgraphics_gl_smoke_profiler PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Milestone A4 GPU resource registry smoke test (label "gl_context"): DeferredRenderer
# registrations per category (G-buffer, output, reflection, shadows, post graph), GL object
# labels, resize/MSAA re-registration, nothing left behind after destruction.
add_executable(fuhglgraphics_gl_smoke_gpu_resources gl_smoke_gpu_resources.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_gpu_resources PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_gpu_resources COMMAND fuhglgraphics_gl_smoke_gpu_resources)
set_tests_properties(fuhglgraphics_gl_smoke_gpu_resources PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Milestone B1 shader library smoke test (label "gl_context"): renderer programs via the
# library, resize reuse, mapped compiler errors, on-disk binary cache, hot reload.
add_executable(fuhglgraphics_gl_smoke_shader_library gl_smoke_shader_library.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_shader_library PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_shader_library COMMAND fuhglgraphics_gl_smoke_shader_library)
set_tests_properties(fuhglgraphics_gl_smoke_shader_library PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# PI-6: world generation benchmark (label "bench": not part of the "unit" run; CI passes --max-ms).
add_executable(fuhglgraphics_bench_worldgen bench_worldgen.cpp)
target_link_libraries(fuhglgraphics_bench_worldgen PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_bench_worldgen COMMAND fuhglgraphics_bench_worldgen --runs 1)
set_tests_properties(fuhglgraphics_bench_worldgen PROPERTIES LABELS "bench")

# PI-3: every embedded 330 shader compiled as GLSL 1.40 / 3.10 es (Low-Tier set must pass).
add_executable(fuhglgraphics_gl_smoke_shader_variants gl_smoke_shader_variants.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_shader_variants PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_shader_variants COMMAND fuhglgraphics_gl_smoke_shader_variants)
set_tests_properties(fuhglgraphics_gl_smoke_shader_variants PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# B4b GPU asset pipeline smoke test (label "gl_context"): derived bytes -> GL objects over
# the AssetDatabase (async request -> update(), dedup by derived key, reload, registry).
add_executable(fuhglgraphics_gl_smoke_gpu_assets gl_smoke_gpu_assets.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_gpu_assets PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_gpu_assets COMMAND fuhglgraphics_gl_smoke_gpu_assets)
set_tests_properties(fuhglgraphics_gl_smoke_gpu_assets PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# 12d live simulation fields smoke test (label "gl_context"): the RGBA16F field atlas is
# uploaded + re-uploaded when the sim advances, sampled in the G-buffer pass (simTint) —
# the burnt frame is measurably darker.
add_executable(fuhglgraphics_gl_smoke_sim_fields gl_smoke_sim_fields.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_sim_fields PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_sim_fields COMMAND fuhglgraphics_gl_smoke_sim_fields)
set_tests_properties(fuhglgraphics_gl_smoke_sim_fields PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

add_executable(fuhglgraphics_gl_smoke_material_permutations gl_smoke_material_permutations.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_material_permutations PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_material_permutations COMMAND fuhglgraphics_gl_smoke_material_permutations)
set_tests_properties(fuhglgraphics_gl_smoke_material_permutations PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Milestone B2 material system smoke test (label "gl_context"): MaterialBlock UBO path in the
# G-buffer pass — shared materials deduplicated, per-item MaterialInstance overrides visible in
# the G-buffer, profiler counter, many materials over several frames.
add_executable(fuhglgraphics_gl_smoke_materials gl_smoke_materials.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_materials PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_materials COMMAND fuhglgraphics_gl_smoke_materials)
set_tests_properties(fuhglgraphics_gl_smoke_materials PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Milestone C1 culled instance batches smoke test (label "gl_context"): 10k boxes as draw items
# vs one InstanceBatch on the GPU (compute + indirect) and CPU paths — same frame incl. shadows.
add_executable(fuhglgraphics_gl_smoke_instancing gl_smoke_instancing.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_instancing PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_instancing COMMAND fuhglgraphics_gl_smoke_instancing)
set_tests_properties(fuhglgraphics_gl_smoke_instancing PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)
add_executable(fuhglgraphics_gl_smoke_item_batcher gl_smoke_item_batcher.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_item_batcher PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_item_batcher COMMAND fuhglgraphics_gl_smoke_item_batcher)
set_tests_properties(fuhglgraphics_gl_smoke_item_batcher PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# rendering 2.0 lighting terms (sRGB decode, spec AA, multi-scatter, hemisphere ambient)
add_executable(fuhglgraphics_gl_smoke_clusters gl_smoke_clusters.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_clusters PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_clusters COMMAND fuhglgraphics_gl_smoke_clusters)
set_tests_properties(fuhglgraphics_gl_smoke_clusters PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)
add_executable(fuhglgraphics_gl_smoke_temporal gl_smoke_temporal.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_temporal PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_temporal COMMAND fuhglgraphics_gl_smoke_temporal)
set_tests_properties(fuhglgraphics_gl_smoke_temporal PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)
add_executable(fuhglgraphics_gl_smoke_lighting gl_smoke_lighting.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_lighting PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_lighting COMMAND fuhglgraphics_gl_smoke_lighting)
set_tests_properties(fuhglgraphics_gl_smoke_lighting PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Offline compile of the character-pipeline GLSL shaders (label "shader"); only when the
# reference compiler glslangValidator is installed.
find_program(FUHGLGRAPHICS_GLSLANG glslangValidator)
if(FUHGLGRAPHICS_GLSLANG)
    add_executable(fuhglgraphics_character_shaders character_shader_check.cpp)
    target_link_libraries(fuhglgraphics_character_shaders PRIVATE fuhglgraphics)
    add_test(NAME fuhglgraphics_character_shaders
             COMMAND fuhglgraphics_character_shaders ${FUHGLGRAPHICS_GLSLANG} ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(fuhglgraphics_character_shaders PROPERTIES LABELS "shader")
endif()

# Exercise the same GLSL 1.40 pixel probe on Mesa CI and the physical Pi.
add_executable(fuhglgraphics_gl_smoke_pi5 gl_smoke_pi5.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_pi5 PRIVATE FuhGLCore::fuhglcore)
add_test(NAME fuhglgraphics_gl_smoke_pi5 COMMAND fuhglgraphics_gl_smoke_pi5)
set_tests_properties(fuhglgraphics_gl_smoke_pi5 PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# PA-1/PA-2: deterministic standalone game content, independently runnable.
add_executable(fuhglgraphics_test_game_assets test_game_assets.cpp)
target_link_libraries(fuhglgraphics_test_game_assets PRIVATE fuhglgraphics)
# The Pi 5 main-only workflow builds fuhglgraphics_tests explicitly before
# running the entire unit label. Keep the standalone unit target in that build.
add_dependencies(fuhglgraphics_tests fuhglgraphics_test_game_assets)
add_test(NAME fuhglgraphics_test_game_assets COMMAND fuhglgraphics_test_game_assets)
set_tests_properties(fuhglgraphics_test_game_assets PROPERTIES LABELS "unit")

# PA-2b: standalone medieval props (furniture, doors, tools, containers, lighting).
add_executable(fuhglgraphics_test_medieval_props test_medieval_props.cpp)
target_link_libraries(fuhglgraphics_test_medieval_props PRIVATE fuhglgraphics)
add_dependencies(fuhglgraphics_tests fuhglgraphics_test_medieval_props)
add_test(NAME fuhglgraphics_test_medieval_props COMMAND fuhglgraphics_test_medieval_props)
set_tests_properties(fuhglgraphics_test_medieval_props PROPERTIES LABELS "unit")
add_executable(fuhglgraphics_test_asset_catalog test_asset_catalog.cpp)
target_link_libraries(fuhglgraphics_test_asset_catalog PRIVATE fuhglgraphics)
add_dependencies(fuhglgraphics_tests fuhglgraphics_test_asset_catalog)
add_test(NAME fuhglgraphics_test_asset_catalog COMMAND fuhglgraphics_test_asset_catalog)
set_tests_properties(fuhglgraphics_test_asset_catalog PROPERTIES LABELS "unit")
add_executable(fuhglgraphics_test_generated_asset test_generated_asset.cpp)
target_link_libraries(fuhglgraphics_test_generated_asset PRIVATE fuhglgraphics)
add_dependencies(fuhglgraphics_tests fuhglgraphics_test_generated_asset)
add_test(NAME fuhglgraphics_test_generated_asset COMMAND fuhglgraphics_test_generated_asset)
set_tests_properties(fuhglgraphics_test_generated_asset PROPERTIES LABELS "unit")
add_executable(fuhglgraphics_test_period_props test_period_props.cpp)
target_link_libraries(fuhglgraphics_test_period_props PRIVATE fuhglgraphics)
add_dependencies(fuhglgraphics_tests fuhglgraphics_test_period_props)
add_test(NAME fuhglgraphics_test_period_props COMMAND fuhglgraphics_test_period_props)
set_tests_properties(fuhglgraphics_test_period_props PROPERTIES LABELS "unit")
add_executable(fuhglgraphics_test_dungeon_level test_dungeon_level.cpp)
target_link_libraries(fuhglgraphics_test_dungeon_level PRIVATE fuhglgraphics)
add_dependencies(fuhglgraphics_tests fuhglgraphics_test_dungeon_level)
add_test(NAME fuhglgraphics_test_dungeon_level COMMAND fuhglgraphics_test_dungeon_level)
set_tests_properties(fuhglgraphics_test_dungeon_level PROPERTIES LABELS "unit")

add_executable(fuhglgraphics_test_cave_level test_cave_level.cpp)
target_link_libraries(fuhglgraphics_test_cave_level PRIVATE fuhglgraphics)
add_dependencies(fuhglgraphics_tests fuhglgraphics_test_cave_level)
add_test(NAME fuhglgraphics_test_cave_level COMMAND fuhglgraphics_test_cave_level)
set_tests_properties(fuhglgraphics_test_cave_level PROPERTIES LABELS "unit")

add_executable(fuhglgraphics_test_grown_world test_grown_world.cpp)
target_link_libraries(fuhglgraphics_test_grown_world PRIVATE fuhglgraphics)
add_dependencies(fuhglgraphics_tests fuhglgraphics_test_grown_world)
add_test(NAME fuhglgraphics_test_grown_world COMMAND fuhglgraphics_test_grown_world)
set_tests_properties(fuhglgraphics_test_grown_world PROPERTIES LABELS "unit")
add_executable(fuhglgraphics_gl_smoke_medieval_props ../examples/medieval_props_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_medieval_props PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_medieval_lineup COMMAND fuhglgraphics_gl_smoke_medieval_props --mode lineup --width 800 --height 500)
add_test(NAME fuhglgraphics_gl_smoke_medieval_open COMMAND fuhglgraphics_gl_smoke_medieval_props --mode open --width 800 --height 500)
add_test(NAME fuhglgraphics_gl_smoke_antique_lineup COMMAND fuhglgraphics_gl_smoke_medieval_props --era antique --mode lineup --width 800 --height 500)
add_test(NAME fuhglgraphics_gl_smoke_modern_lineup COMMAND fuhglgraphics_gl_smoke_medieval_props --era modern --mode lineup --width 800 --height 500)
add_test(NAME fuhglgraphics_gl_smoke_modern_open COMMAND fuhglgraphics_gl_smoke_medieval_props --era modern --mode open --width 800 --height 500)
set_tests_properties(fuhglgraphics_gl_smoke_medieval_lineup fuhglgraphics_gl_smoke_medieval_open
                     fuhglgraphics_gl_smoke_antique_lineup fuhglgraphics_gl_smoke_modern_lineup fuhglgraphics_gl_smoke_modern_open PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Build the same real preview even when examples are disabled.
add_executable(fuhglgraphics_gl_smoke_game_assets ../examples/game_assets_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_game_assets PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_dungeon COMMAND fuhglgraphics_gl_smoke_game_assets --mode dungeon)
add_test(NAME fuhglgraphics_gl_smoke_era_props COMMAND fuhglgraphics_gl_smoke_game_assets --mode props)
set_tests_properties(fuhglgraphics_gl_smoke_dungeon fuhglgraphics_gl_smoke_era_props PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)
add_executable(fuhglgraphics_gl_smoke_dungeon_level ../examples/dungeon_level_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_dungeon_level PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_dungeon_level COMMAND fuhglgraphics_gl_smoke_dungeon_level --width 800 --height 500)
add_test(NAME fuhglgraphics_gl_smoke_dungeon_room COMMAND fuhglgraphics_gl_smoke_dungeon_level --era antique --mode room --ceilings --width 800 --height 500)
set_tests_properties(fuhglgraphics_gl_smoke_dungeon_level fuhglgraphics_gl_smoke_dungeon_room PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)
add_executable(fuhglgraphics_gl_smoke_cave_level ../examples/cave_level_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_cave_level PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_cave_level COMMAND fuhglgraphics_gl_smoke_cave_level --width 800 --height 500)
add_test(NAME fuhglgraphics_gl_smoke_cave_chamber COMMAND fuhglgraphics_gl_smoke_cave_level --era modern --mode chamber --closed --width 800 --height 500)
set_tests_properties(fuhglgraphics_gl_smoke_cave_level fuhglgraphics_gl_smoke_cave_chamber PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)
add_test(NAME fuhglgraphics_gl_smoke_cave_river COMMAND fuhglgraphics_gl_smoke_cave_level --river --crystals .5 --mushrooms .5 --fauna .5 --width 800 --height 500)
set_tests_properties(fuhglgraphics_gl_smoke_cave_river PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)
# PA-3 grown world previews (weathering, overgrowth, ruin, village, cave, fauna).
add_executable(fuhglgraphics_gl_smoke_grown_world ../examples/grown_world_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_grown_world PRIVATE fuhglgraphics)
foreach(scene weathering overgrowth ruin village cave fauna)
    add_test(NAME fuhglgraphics_gl_smoke_grown_${scene} COMMAND fuhglgraphics_gl_smoke_grown_world --scene ${scene} --width 800 --height 500)
    set_tests_properties(fuhglgraphics_gl_smoke_grown_${scene} PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)
endforeach()
# Water 2.0 (rivers, waterfalls, flow water) and the apocalypse showcase.
add_executable(fuhglgraphics_gl_smoke_river ../examples/river_screenshot/main.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_river PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_river COMMAND fuhglgraphics_gl_smoke_river --prefix smoke_river --shot falls --width 640 --height 360 --frames 2 --res 0.3)
add_executable(fuhglgraphics_gl_smoke_apocalypse ../examples/apocalypse_showcase/main.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_apocalypse PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_apocalypse COMMAND fuhglgraphics_gl_smoke_apocalypse --out smoke_apocalypse.png --width 640 --height 360 --frames 2 --res 0.3 --zombies 20)
set_tests_properties(fuhglgraphics_gl_smoke_river fuhglgraphics_gl_smoke_apocalypse PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# P2: terrain layers (grass top / rock sides / mud ground) + surface wear (crate, material mask).
add_executable(fuhglgraphics_gl_smoke_surface_layers gl_smoke_surface_layers.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_surface_layers PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_surface_layers COMMAND fuhglgraphics_gl_smoke_surface_layers)
set_tests_properties(fuhglgraphics_gl_smoke_surface_layers PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# P3: physical atmosphere (blue sky, aerial perspective, warm low sun) + cloud shadows.
add_executable(fuhglgraphics_gl_smoke_atmosphere gl_smoke_atmosphere.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_atmosphere PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_atmosphere COMMAND fuhglgraphics_gl_smoke_atmosphere)
set_tests_properties(fuhglgraphics_gl_smoke_atmosphere PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# P4: vegetation wind + impostors.
add_executable(fuhglgraphics_gl_smoke_vegetation gl_smoke_vegetation.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_vegetation PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_vegetation COMMAND fuhglgraphics_gl_smoke_vegetation)
set_tests_properties(fuhglgraphics_gl_smoke_vegetation PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# P5: GPU culling (Hi-Z occlusion + shadow caster culling)
add_executable(fuhglgraphics_gl_smoke_culling gl_smoke_culling.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_culling PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_culling COMMAND fuhglgraphics_gl_smoke_culling)
set_tests_properties(fuhglgraphics_gl_smoke_culling PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# Maps of imported models: occlusion/roughness/metallic, emissive, cut-out (G-buffer readback)
add_executable(fuhglgraphics_gl_smoke_material_maps gl_smoke_material_maps.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_material_maps PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_material_maps COMMAND fuhglgraphics_gl_smoke_material_maps)
set_tests_properties(fuhglgraphics_gl_smoke_material_maps PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)

# P8 photogrammetry scan materials smoke test (registered rock changes, everything else exact)
add_executable(fuhglgraphics_gl_smoke_scan_asset gl_smoke_scan_asset.cpp)
target_link_libraries(fuhglgraphics_gl_smoke_scan_asset PRIVATE fuhglgraphics)
add_test(NAME fuhglgraphics_gl_smoke_scan_asset COMMAND fuhglgraphics_gl_smoke_scan_asset)
set_tests_properties(fuhglgraphics_gl_smoke_scan_asset PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)
