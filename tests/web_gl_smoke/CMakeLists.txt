# WG2a: the native gl_smoke tests built for the browser (Emscripten / WebGL 2). Each test is its own
# page; tests/web/gl-smoke-suite.mjs runs them in Chromium and compares the exit codes with the
# expectations in tests/web/gl-smoke-expected.json. The sources are the native ones, unchanged.
set(_shell "${CMAKE_CURRENT_SOURCE_DIR}/shell.html")
file(GLOB _smoke_sources CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/tests/gl_smoke_*.cpp")
# gl_smoke_pi5 measures Raspberry Pi 5 drivers; it has no meaning in a browser
list(FILTER _smoke_sources EXCLUDE REGEX "gl_smoke_pi5\\.cpp$")
set(_targets "")
foreach(_src IN LISTS _smoke_sources)
    get_filename_component(_name "${_src}" NAME_WE)
    set(_target "web_${_name}")
    fuhgl_add_web_executable(${_target} "${_src}" SHELL_FILE "${_shell}" TITLE "${_name}")
    target_include_directories(${_target} PRIVATE "${PROJECT_SOURCE_DIR}/tests")
    target_link_libraries(${_target} PRIVATE fuhglgraphics)
    target_link_options(${_target} PRIVATE "-sALLOW_MEMORY_GROWTH=1" "-sEXIT_RUNTIME=1" "-sSTACK_SIZE=4MB" "-sASSERTIONS=1")
    set_target_properties(${_target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/web_gl_smoke")
    list(APPEND _targets ${_target})
endforeach()
add_custom_target(fuhglgraphics_web_gl_smoke DEPENDS ${_targets})
