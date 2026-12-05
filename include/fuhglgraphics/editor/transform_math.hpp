#pragma once

/// @file transform_math.hpp
/// @brief Editor helpers for transform editing (Qt-free, header-only): quaternion <-> Euler
/// angles in the fuhgl::math::fromEuler convention (yaw around Y, pitch around X, roll around
/// Z; composition Ry * Rx * Rz) - the inspector shows/edits rotation in degrees.

#include <fuhgl/math.hpp>

#include <cmath>

namespace fuhglgraphics::editor {

struct Euler {
    float yaw = 0.f, pitch = 0.f, roll = 0.f; ///< radians
};

/// @brief Inverse of fuhgl::math::fromEuler (pitch in [-pi/2, pi/2]; at gimbal lock roll = 0).
inline Euler toEuler(const fuhgl::math::Quat& q) {
    const fuhgl::math::Mat3 m = fuhgl::math::toMat3(q);
    Euler e;
    // Mat3::operator()(a, b) is column-major (a = column): m(c, r) is the usual row r, column c
    const float sp = -m(2, 1);
    e.pitch = std::asin(sp < -1.f ? -1.f : (sp > 1.f ? 1.f : sp));
    if (std::fabs(sp) < 0.99999f) {
        e.yaw = std::atan2(m(2, 0), m(2, 2));
        e.roll = std::atan2(m(0, 1), m(1, 1));
    } else { // gimbal lock: fold roll into yaw
        e.yaw = std::atan2(-m(0, 2), m(0, 0));
        e.roll = 0.f;
    }
    return e;
}

} // namespace fuhglgraphics::editor
