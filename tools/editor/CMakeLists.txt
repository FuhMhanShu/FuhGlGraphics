# fuhglgraphics_editor - Editor 2.0 (Qt-free): Window + G41 UI + G3 renderer on top of the
# editor core (editor::EditorDocument, command::SceneEditor). See docs/project/editor-roadmap.md.
add_library(fuhglgraphics_editor_app STATIC
    asset_thumbnailer.cpp
    catalog_panel.cpp
    editor_app.cpp
    effects_panel.cpp
    generated_asset_file.cpp
    profiler.cpp
    viewport_view.cpp
    world_panels.cpp
)
target_include_directories(fuhglgraphics_editor_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(fuhglgraphics_editor_app PUBLIC fuhglgraphics)

add_executable(fuhglgraphics_editor main.cpp)
target_link_libraries(fuhglgraphics_editor PRIVATE fuhglgraphics_editor_app)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(fuhglgraphics_editor_app PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(fuhglgraphics_editor PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Headless smoke test (real UI events through the whole editor): needs a GL context
# (FUHGL_BACKEND=surfaceless on CI); exit code 77 = skipped.
if(FUHGLGRAPHICS_BUILD_TESTS)
    add_executable(fuhglgraphics_editor_smoke editor_smoke.cpp)
    target_link_libraries(fuhglgraphics_editor_smoke PRIVATE fuhglgraphics_editor_app)
    target_include_directories(fuhglgraphics_editor_smoke PRIVATE ${CMAKE_SOURCE_DIR}/examples/screenshot ${CMAKE_SOURCE_DIR}/tests)
    add_test(NAME fuhglgraphics_editor_smoke COMMAND fuhglgraphics_editor_smoke)
    set_tests_properties(fuhglgraphics_editor_smoke PROPERTIES LABELS "gl_context" SKIP_RETURN_CODE 77)
endif()
