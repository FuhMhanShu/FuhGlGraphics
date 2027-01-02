#pragma once

/// @file human_base.hpp
/// @brief One fixed human for all figures: same vertex order, UVs and skeleton in every figure and every
/// level of detail. Loaded from a GLB (layout: docs/world/human-base.md); no GL context needed.
///
/// A level is an index list into the same vertices. Body shapes, skin weights and texture masks therefore fit
/// every level, and a figure needs one vertex buffer however many levels it has.
/// Shapes are added once when a figure is made (`shapeHuman`), so they cost nothing per frame.

#include <fuhglgraphics/anim/animation.hpp>
#include <fuhglgraphics/io/gltf.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace fuhglgraphics::character {

/// @brief Indices `first`.. of HumanBase::mesh with one material.
struct HumanPart {
    int material = 0; ///< index into HumanBase::materials
    int first = 0, count = 0;
    std::string piece;                 ///< what it belongs to: "skin", "eyes", "hair.short", "top.shirt" ...
    std::vector<std::string> hiddenBy; ///< not seen while one of these pieces is worn
};

struct HumanLevel {
    std::string name; ///< "high", "medium", "low", "far", "distant"
    std::vector<HumanPart> parts;
    int triangles = 0;
};

struct HumanMaterial {
    std::string name; ///< "skin", "eyes", "mouth", "cloth", "leather", "hair", "haircap"
    fuhgl::math::Vec3 color{1.f, 1.f, 1.f}; ///< linear
    float roughness = 0.6f;
    int image = -1;          ///< colour texture, index into HumanBase::images; -1 = none
    float alphaCutoff = 0.f; ///< > 0: pixels with less alpha are left out (strands of hair)
};

struct HumanBase {
    fuhgl::render::MeshData mesh;  ///< bind pose in metres, feet near y = 0, facing +Z; indices of all levels
    anim::SkinWeights skin;
    std::vector<HumanLevel> levels;    ///< finest first
    std::vector<HumanMaterial> materials;
    std::vector<io::GltfImage> images; ///< decoded RGBA8, first row = top (v = 0)
    std::vector<std::string> shapeNames;           ///< body and face shapes first, then expressions
    std::size_t bodyShapes = 0;
    std::vector<io::GltfMorphTarget> shapes;       ///< parallel to shapeNames
    std::vector<std::string> jointNames;           ///< parents before children
    std::vector<int> parents;                      ///< -1 = root
    std::vector<fuhgl::math::Vec3> joints;         ///< bind positions; bind rotations are identity
    std::vector<std::vector<fuhgl::math::Vec3>> jointShapes; ///< per body shape: what it adds to `joints`

    std::vector<std::uint32_t> sharedPoint; ///< per vertex: first vertex at the same place (UV seams), for normals
    int joint(const std::string& name) const;
    int shape(const std::string& name) const;
    bool hasPiece(const std::string& name) const;
    const io::GltfImage* image(const std::string& name) const;
};

/// @brief Reads and checks a base human. False + `err` when a part is missing or does not fit; `out` is
/// unchanged then.
bool loadHumanBase(const std::string& path, HumanBase& out, std::string* err = nullptr);

/// @brief A figure's own vertices and joints.
struct HumanShape {
    fuhgl::render::MeshData mesh; ///< same vertex order; indices as in the base
    std::vector<fuhgl::math::Vec3> joints;
};

/// @brief Adds the named shapes to the base and computes the normals anew where the file has none for its shapes.
/// Same weights = same result. False + `err` for an unknown name or a
/// weight that is not finite or outside [-1, 2].
bool shapeHuman(const HumanBase& base, const std::map<std::string, float>& weights, HumanShape& out,
                std::string* err = nullptr);

/// @brief A dressed figure, ready for anim::GpuSkinner: only the vertices it needs, in its own order.
struct HumanFigure {
    fuhgl::render::MeshData mesh;
    anim::SkinWeights skin;
    std::vector<fuhgl::math::Vec3> joints;
    std::vector<HumanLevel> levels;              ///< from `finest` on; parts hide what the clothes cover
    std::vector<std::string> expressionNames;
    std::vector<io::GltfMorphTarget> expressions; ///< for the face at run time
};

/// @brief Shapes the base, puts `pieces` on (for example "hair.short", "top.shirt") and drops all other vertices.
/// "skin", "eyes" and "mouth" are always there. Levels finer than `finest` are left out.
bool buildHumanFigure(const HumanBase& base, const std::map<std::string, float>& weights,
                      const std::vector<std::string>& pieces, int finest, HumanFigure& out, std::string* err = nullptr);

/// @brief Skinning matrices from local joint rotations (missing ones = identity). `offset` moves the root.
void humanPalette(const HumanBase& base, const std::vector<fuhgl::math::Vec3>& joints,
                  const std::vector<fuhgl::math::Quat>& rotations, std::vector<fuhgl::math::Mat4>& palette,
                  const fuhgl::math::Vec3& offset = {0.f, 0.f, 0.f});

enum class HumanQuality { Low, Medium, High };

/// @brief Level for a camera distance in metres: the quality sets the best level, distance only makes it coarser.
int selectHumanLevel(const HumanBase& base, HumanQuality quality, float distance);

} // namespace fuhglgraphics::character
