#pragma once

/// @file particle_glsl.hpp
/// @brief G5 particle shaders: instanced billboard (VS+FS, GLSL 330) and the emit /
/// integrate compute shaders (GLSL 430, GL >= 4.3 path). SSBO layout per particle:
/// a = pos.xyz + size, b = vel.xyz + life, c = color.rgb + alpha, d = maxLife + seed.

#include "fuhglgraphics/shader/embedded_shaders.hpp"

namespace fuhglgraphics::particles {

inline const char* const kBillboardVert = shader::embeddedSource("particles/billboard.vert");

inline const char* const kBillboardFrag = shader::embeddedSource("particles/billboard.frag");

// --- compute (GL 4.3+): emit -------------------------------------------------------
inline const char* const kEmitComp = shader::embeddedSource("particles/emit.comp");

// --- compute (GL 4.3+): integrate ----------------------------------------------------
inline const char* const kIntegrateComp = shader::embeddedSource("particles/integrate.comp");

} // namespace fuhglgraphics::particles
