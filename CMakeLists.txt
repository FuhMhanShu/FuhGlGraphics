cmake_minimum_required(VERSION 3.20)
project(FuhGlGraphics VERSION 0.1.0 LANGUAGES CXX)

if(EMSCRIPTEN)
    # W3b: browser build — library + web examples; the native test suite and tools stay native-only.
    # WG2a: the gl_smoke tests are built as browser pages instead (FUHGLGRAPHICS_BUILD_WEB_TESTS).
    set(FUHGLGRAPHICS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    option(FUHGLGRAPHICS_BUILD_WEB_TESTS "Build the gl_smoke tests as browser pages (WG2a)" ON)
    set(FUHGLGRAPHICS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
endif()
option(FUHGLGRAPHICS_BUILD_TESTS "Build FuhGlGraphics tests" ON)
option(FUHGLGRAPHICS_BUILD_EXAMPLES "Build FuhGlGraphics examples (screenshot tool)" ON)
option(FUHGLGRAPHICS_ENABLE_HARDENING "Compiler/linker hardening (stack protector, FORTIFY, RELRO) for GNU/Clang" ON)

# --- P3 determinism: the world pipeline routes ALL transcendentals through the dmath layer
# (math/deterministic.hpp) and the seeded noise (procedural/noise.hpp). Their code lives in
# HEADERS, so every TU that includes them emits its own inline/weak copy and the LINKER
# picks one - a per-file flag list therefore does not work: a copy from an unflagged TU
# (FMA-capable target: Apple arm64, x86-64-v3, -march=native) is contracted, keeps one
# rounding per multiply-add and silently changes the last bits of the world. Every target in
# this tree (library, tests, tools, examples - the linker picks an inline copy per PROGRAM)
# is compiled with -ffp-contract=off instead, so all copies are identical. MSVC gets the same
# from `#pragma fp_contract(off)` inside those headers.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-ffp-contract=off)
endif()

# --- FuhGLCore dependency (resolution order, see docs/project/requirements.md G1) ---------
# 1) -DFUHGLGRAPHICS_FUHGLCORE_DIR=<path>  -> add_subdirectory (local checkout)
# 2) find_package(FuhGLCore)               -> installed package
# 3) FetchContent from github.com/FuhMhanShu/FuhGLCore
#    (git ref: FUHGLGRAPHICS_FUHGLCORE_GIT_TAG, default "main")
set(FUHGLGRAPHICS_FUHGLCORE_DIR "" CACHE PATH
    "Path to a local FuhGLCore checkout (add_subdirectory); takes precedence over find_package/FetchContent")
set(FUHGLGRAPHICS_FUHGLCORE_GIT_TAG "main" CACHE STRING
    "Git ref of FuhGLCore used by the FetchContent fallback")
# W3b: the browser build (emcmake) needs FuhGLCore's web SDK (W3a). It is pinned to a tested
# revision; move the pin forward deliberately (docs/en/tutorials/web-demo.md).
set(FUHGLGRAPHICS_FUHGLCORE_WEB_GIT_TAG "a7428f9b7cf1cc8dcf412f45c2d5363f4de193c7" CACHE STRING
    "Git ref of FuhGLCore used by the FetchContent fallback of the browser build")
if(EMSCRIPTEN)
    set(_fuhglcore_git_tag ${FUHGLGRAPHICS_FUHGLCORE_WEB_GIT_TAG})
else()
    set(_fuhglcore_git_tag ${FUHGLGRAPHICS_FUHGLCORE_GIT_TAG})
endif()

if(FUHGLGRAPHICS_FUHGLCORE_DIR)
    set(FUHGL_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(FUHGL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    add_subdirectory(${FUHGLGRAPHICS_FUHGLCORE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/_deps/fuhglcore)
else()
    find_package(FuhGLCore QUIET)
    if(NOT TARGET FuhGLCore::fuhglcore)
        include(FetchContent)
        FetchContent_Declare(FuhGLCore
            GIT_REPOSITORY https://github.com/FuhMhanShu/FuhGLCore.git
            GIT_TAG ${_fuhglcore_git_tag}
        )
        set(FUHGL_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(FUHGL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
        FetchContent_MakeAvailable(FuhGLCore)
    endif()
endif()

# --- library ----------------------------------------------------------------------
add_library(fuhglgraphics STATIC
    src/version.cpp
    src/render/deferred_renderer.cpp
    src/render/light_clusters.cpp
    src/render/temporal.cpp
    src/render/debug_hud.cpp
    src/render/gpu_profiler.cpp
    src/render/material_block.cpp
    src/render/instance_batch.cpp
    src/render/impostor.cpp
    src/render/gpu_culling.cpp
    src/render/voxel_gi.cpp
    src/render/scan_material.cpp
    src/gpu/gpu_assets.cpp
    src/gpu/gpu_resources.cpp
    src/gpu/sim_fields.cpp
    src/shader/shader_library.cpp
    src/assets/asset_database.cpp
    src/assets/mesh_pack.cpp
    src/assets/gltf_pack.cpp
    src/render/ssao.cpp
    src/render/fire.cpp
    src/render/glass.cpp
    src/scene/component.cpp
    src/scene/item_batcher.cpp
    src/scene/effects.cpp
    src/scene/looks.cpp
    src/command/command.cpp
    src/command/scene_commands.cpp
    src/command/scene_editor.cpp
    src/command/terrain_commands.cpp
    src/scene/node.cpp
    src/scene/runtime_view.cpp
    src/scene/scene_query.cpp
    src/scene/scene.cpp
    src/world/streaming.cpp
    src/world/tier_profile.cpp
    src/world/simulation.cpp
    src/world/sim_runtime.cpp
    src/world/cave_atmosphere.cpp
    src/scene/picking.cpp
    src/scene/serialize.cpp
    src/scene/solid_shapes.cpp
    src/io/json.cpp
    src/io/gltf.cpp
    src/io/asset_cache.cpp
    src/io/glb_export.cpp
    src/io/inflate.cpp
    src/io/png.cpp
    src/io/png_encode.cpp
    src/io/jpeg.cpp
    src/io/image.cpp
    src/content/generated_asset.cpp
    src/mcp/jsonrpc.cpp
    src/mcp/tool_catalog.cpp
    src/mcp/tool_catalog_procedural.cpp
    src/mcp/tool_catalog_assets.cpp
    src/mcp/tool_catalog_scene_query.cpp
    src/mcp/mcp_server.cpp
    src/particles/particle_system.cpp
    src/render/ribbon.cpp
    src/render/skinned_forward.cpp
    src/anim/animation.cpp
    src/anim/gpu_skinner.cpp
    src/anim/cloth.cpp
    src/probes/light_probes.cpp
    src/editor/gizmo.cpp
    src/editor/document.cpp
    src/water/water_surface.cpp
    src/water/sea_state.cpp
    src/water/river.cpp
    src/water/flow_water.cpp
    src/procedural/marching_cubes.cpp
    src/procedural/lsystem.cpp
    src/procedural/wfc.cpp
    src/procedural/voronoi.cpp
    src/procedural/sdf.cpp
    src/procedural/creature.cpp
    src/procedural/creaturegen.cpp
    src/procedural/humangen.cpp
    src/procedural/human_anatomy.cpp
    src/procedural/human_sheet.cpp
    src/procedural/creature_rig.cpp
    src/character/character_asset.cpp
    src/character/character_morph.cpp
    src/character/character_bake.cpp
    src/character/human_base.cpp
    src/character/human_look.cpp
    src/character/character_skinning.cpp
    src/character/character_shading.cpp
    src/character/character_textures.cpp
    src/character/character_ssss.cpp
    src/procedural/hairgen.cpp
    src/procedural/garment.cpp
    src/procedural/scan_asset.cpp
    src/procedural/worldgen.cpp
    src/procedural/worldgen_json.cpp
    src/procedural/heightmap_import.cpp
    src/procedural/geo_features.cpp
    src/procedural/footprint_building.cpp
    src/procedural/half_timbered.cpp
    src/procedural/game_assets.cpp
    src/procedural/dungeon_level.cpp
    src/procedural/cave_level.cpp
    src/procedural/grown_detail.cpp
    src/procedural/weathering.cpp
    src/procedural/overgrowth.cpp
    src/procedural/ruin_level.cpp
    src/procedural/cave_fauna.cpp
    src/procedural/village.cpp
    src/procedural/medieval_props.cpp
    src/procedural/prop_builder.cpp
    src/procedural/antique_props.cpp
    src/procedural/modern_props.cpp
    src/procedural/asset_catalog.cpp
    src/procedural/roadgen.cpp
    src/procedural/terrain_palette.cpp
    src/procedural/bridgegen.cpp
    src/procedural/clutter.cpp
    src/procedural/lifegen.cpp
    src/procedural/ambient_life.cpp
    src/procedural/spawn.cpp
    src/procedural/house.cpp
    src/procedural/landmarks.cpp
    src/procedural/building_materials.cpp
    src/procedural/street_materials.cpp
    src/procedural/detail_materials.cpp
    src/procedural/mesh_builder.cpp
    src/procedural/street_assets.cpp
    src/procedural/citygen.cpp
    src/procedural/plant.cpp
    src/procedural/vegetation.cpp
    src/procedural/foliage.cpp
    src/procedural/grass.cpp
    src/procedural/wildflowers.cpp
    src/weather/weather.cpp
    src/ui/batch2d.cpp
    src/ui/widget.cpp
    src/ui/widgets.cpp
    src/ui/ui_root.cpp
    src/ui/overlay.cpp
    src/ui/containers.cpp
    src/ui/property_grid.cpp
    src/ui/menu.cpp
    src/ui/i18n.cpp
    src/ui/text_area.cpp
    src/ui/tree_view.cpp
    src/ui/window_input.cpp
)
add_library(FuhGlGraphics::fuhglgraphics ALIAS fuhglgraphics)

# --- shaders/ (GLSL files) embedded at build time ---------------------------------------
file(GLOB_RECURSE FUHGL_SHADER_FILES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.vert"
     "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.comp")
set(FUHGL_EMBEDDED_SHADERS_CPP "${CMAKE_CURRENT_BINARY_DIR}/generated/embedded_shaders.cpp")
add_custom_command(
    OUTPUT "${FUHGL_EMBEDDED_SHADERS_CPP}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/generated"
    COMMAND ${CMAKE_COMMAND} -DSHADER_DIR=${CMAKE_CURRENT_SOURCE_DIR}/shaders
            -DOUT=${FUHGL_EMBEDDED_SHADERS_CPP} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedShaders.cmake
    DEPENDS ${FUHGL_SHADER_FILES} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedShaders.cmake"
    COMMENT "Embedding shaders/*.glsl"
    VERBATIM)
target_sources(fuhglgraphics PRIVATE "${FUHGL_EMBEDDED_SHADERS_CPP}")

target_include_directories(fuhglgraphics PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_compile_features(fuhglgraphics PUBLIC cxx_std_17)
set_target_properties(fuhglgraphics PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)
target_compile_definitions(fuhglgraphics PUBLIC FUHGLGRAPHICS_VERSION_STRING="${PROJECT_VERSION}")
find_package(Threads REQUIRED) # G42 world streaming workers
target_link_libraries(fuhglgraphics PUBLIC FuhGLCore::fuhglcore Threads::Threads)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(fuhglgraphics PRIVATE -Wall -Wextra -Wpedantic)
endif()

# --- hardening flags (GNU/Clang, Linux; opt out with -DFUHGLGRAPHICS_ENABLE_HARDENING=OFF) ---
if(FUHGLGRAPHICS_ENABLE_HARDENING AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag("-fstack-protector-strong" FUHGLGRAPHICS_HAS_STACK_PROTECTOR)
    if(FUHGLGRAPHICS_HAS_STACK_PROTECTOR)
        target_compile_options(fuhglgraphics PRIVATE -fstack-protector-strong)
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        include(CheckLinkerFlag)
        check_cxx_compiler_flag("-fstack-clash-protection" FUHGLGRAPHICS_HAS_STACK_CLASH)
        if(FUHGLGRAPHICS_HAS_STACK_CLASH)
            target_compile_options(fuhglgraphics PRIVATE -fstack-clash-protection)
        endif()
        # _FORTIFY_SOURCE only does something with optimization enabled
        target_compile_options(fuhglgraphics PRIVATE
            $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:-D_FORTIFY_SOURCE=2>)
        check_linker_flag(CXX "-Wl,-z,relro,-z,now" FUHGLGRAPHICS_HAS_FULL_RELRO)
        if(FUHGLGRAPHICS_HAS_FULL_RELRO)
            target_link_options(fuhglgraphics PUBLIC -Wl,-z,relro,-z,now)
        endif()
        check_linker_flag(CXX "-Wl,-z,noexecstack" FUHGLGRAPHICS_HAS_NOEXECSTACK)
        if(FUHGLGRAPHICS_HAS_NOEXECSTACK)
            target_link_options(fuhglgraphics PUBLIC -Wl,-z,noexecstack)
        endif()
    endif()
endif()

# --- install / package export -------------------------------------------------------
include(GNUInstallDirs)
install(TARGETS fuhglgraphics
    EXPORT FuhGlGraphicsTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

include(CMakePackageConfigHelpers)
install(EXPORT FuhGlGraphicsTargets
    NAMESPACE FuhGlGraphics::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/FuhGlGraphics
)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/FuhGlGraphicsConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)
configure_package_config_file(
    cmake/FuhGlGraphicsConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/FuhGlGraphicsConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/FuhGlGraphics
)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/FuhGlGraphicsConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/FuhGlGraphicsConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/FuhGlGraphics
)

# --- tests --------------------------------------------------------------------------
if(FUHGLGRAPHICS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# --- tools (Qt-free editor + MCP server; after enable_testing(): the editor registers a smoke test) --
option(FUHGLGRAPHICS_BUILD_TOOLS "Build the tools/ executables (editor, MCP server)" ON)
if(FUHGLGRAPHICS_BUILD_TOOLS)
    add_subdirectory(tools)
endif()

# --- WG2a: the native gl_smoke tests as browser pages -----------------------------------
if(EMSCRIPTEN AND FUHGLGRAPHICS_BUILD_WEB_TESTS)
    add_subdirectory(tests/web_gl_smoke)
endif()

# --- examples -----------------------------------------------------------------------
if(FUHGLGRAPHICS_BUILD_EXAMPLES)
    if(EMSCRIPTEN)
        add_subdirectory(examples/web_demo) # W3b
        add_subdirectory(examples/web_scenes) # WG1b
    else()
        add_subdirectory(examples)
    endif()
endif()
