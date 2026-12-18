# W3b: G3 demo scene in the browser (Emscripten / WebGL 2) on FuhGLCore's web SDK.
fuhgl_add_web_executable(fuhglgraphics_web_demo main.cpp TITLE "FuhGlGraphics – WebGL 2 demo")
target_link_libraries(fuhglgraphics_web_demo PRIVATE fuhglgraphics)
# the G3 renderer allocates a full-resolution G-buffer, post chain and CSM array
target_link_options(fuhglgraphics_web_demo PRIVATE "-sALLOW_MEMORY_GROWTH=1")
