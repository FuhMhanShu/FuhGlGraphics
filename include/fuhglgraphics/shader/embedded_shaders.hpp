#pragma once

/// @file embedded_shaders.hpp
/// @brief The renderer's GLSL as files under shaders/, embedded at build time (cmake/EmbedShaders.cmake).

#include <cstddef>

namespace fuhglgraphics::shader {

/// @brief One embedded shader source; `name` is the path relative to shaders/ (e.g. "fx/fire.frag").
struct EmbeddedShader {
    const char* name;
    const char* text; ///< NUL-terminated
    std::size_t size; ///< bytes without the NUL
};

/// @brief All embedded sources, sorted by name. `count` receives the number of entries.
const EmbeddedShader* embeddedShaders(std::size_t* count);

/// @brief The text of one embedded shader (path relative to shaders/), NUL-terminated and valid for
/// the program's lifetime; an empty string when the name is unknown (the shader then fails to
/// compile with a clear log instead of crashing).
const char* embeddedSource(const char* name);

} // namespace fuhglgraphics::shader
