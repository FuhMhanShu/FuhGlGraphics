#pragma once

/// @file solid_shapes.hpp
/// @brief Shape specs backed by FuhGLCore solids (render/solid.hpp): the primitives `cylinder`,
/// `cone`, `torus` and the CSG shape `csg` (union / subtract / intersect of several primitives).
/// A spec is the same JSON object the shape-spec system already uses for box/quad/sphere
/// (`scene_add_shape`, .fasset mesh specs, EditorDocument::resolveShape), so CSG nodes are
/// undoable, saved with the project and reachable over MCP without any extra plumbing.
///
/// @code
/// {"shape": "csg", "color": [0.8, 0.5, 0.3], "resolution": 48, "uv": "planarXZ",
///  "parts": [
///    {"primitive": "cube",     "halfExtents": [0.6, 0.6, 0.6]},                   // first part = start body
///    {"primitive": "sphere",   "radius": 0.8,  "op": "subtract"},                 // cube with a spherical cut
///    {"primitive": "cylinder", "radius": 0.2, "height": 2.0, "offset": [0, 0, 0], "op": "union"}]}
/// @endcode
///
/// Primitive parameters: cube `halfExtents` [x,y,z] | sphere `radius` | cylinder / cone `radius`,
/// `height` (axis = Y) | torus `majorRadius`, `minorRadius`. Every part may carry `offset` [x,y,z]
/// and (from the second part on) `op`: "union" (default) | "subtract" | "intersect"; the parts
/// are folded left to right. Pure CPU (marching tetrahedra), no GL context needed.

#include <fuhglgraphics/io/json.hpp>

#include <fuhgl/render/mesh.hpp>

#include <string>

namespace fuhglgraphics::scene {

/// @brief Most parts one CSG shape may have (keeps meshing time and spec size bounded).
constexpr int kMaxCsgParts = 16;

/// @brief True for the shapes this file builds: "cylinder", "cone", "torus", "csg".
bool isSolidShape(const std::string& shape);

/// @brief Builds the triangle mesh of a solid-shape spec (see the file comment). False + `err`
/// for an unknown shape/primitive/op, a malformed part list, or a result without triangles
/// (e.g. an empty intersection). `out` is untouched on failure.
bool solidMeshDataFromSpec(const io::Json& spec, fuhgl::render::MeshData& out, std::string* err = nullptr);

} // namespace fuhglgraphics::scene
