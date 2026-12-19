# WG1b: reference scenes (terrain, dungeon, animated character, props) in the browser
# (Emscripten / WebGL 2) on FuhGLCore's web SDK; ?scene= selects one.
fuhgl_add_web_executable(fuhglgraphics_web_scenes main.cpp TITLE "FuhGlGraphics – WebGL 2 reference scenes")
target_link_libraries(fuhglgraphics_web_scenes PRIVATE fuhglgraphics)
target_link_options(fuhglgraphics_web_scenes PRIVATE "-sALLOW_MEMORY_GROWTH=1")
