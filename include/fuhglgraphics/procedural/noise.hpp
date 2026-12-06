#pragma once

/// @file noise.hpp (procedural)
/// @brief Compatibility header. The seeded CPU noise (G24: `Noise`, `Spline1D`) moved to
/// `math/noise.hpp` (namespace `fuhglgraphics::math`) so that the renderer's sky helpers
/// (`render/sky.hpp`) can use it without depending on the procedural module — see
/// docs/concepts/architecture.md. The names stay available as `fuhglgraphics::procedural::Noise`
/// and `fuhglgraphics::procedural::Spline1D`, so existing code keeps compiling unchanged.

#include "../math/noise.hpp"

namespace fuhglgraphics::procedural {
using math::Noise;
using math::Spline1D;
} // namespace fuhglgraphics::procedural
