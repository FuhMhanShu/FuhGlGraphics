#pragma once

/// @file item_batcher.hpp
/// @brief Draws equal items of a frame with one instanced call: crowds of figures that share the
/// meshes of their animation frames, rows of equal props.
///
/// Unlike render::InstanceBatch nothing has to be set up: the items stay ordinary nodes that
/// move, change their mesh and are culled one by one. Between Scene::fillFrame() and the
/// renderer:
/// @code
///   scene.fillFrame(frame, &camera, w, h);
///   batcher.merge(frame, camera.eye());
///   renderer.render(frame...);
/// @endcode

#include <fuhgl/math.hpp>

#include <cstddef>
#include <unordered_map>
#include <vector>

namespace fuhgl::render {
class Mesh;
} // namespace fuhgl::render

namespace fuhglgraphics::scene {

struct FrameData;

class ItemBatcher {
public:
    struct Result { std::size_t before = 0, after = 0; }; ///< items = draw calls per pass

    /// @brief Merges items with the same mesh (after the LOD choice for `eye`) and the same look into one
    /// item with instances. Items with a skin, an own shader or instances of their own stay as they are.
    /// The meshes drawn that way keep the instances until the next merge() or clear(), so they
    /// must outlive it, and one mesh must not be drawn by two scenes in turn.
    Result merge(FrameData& frame, const fuhgl::math::Vec3& eye);
    /// @brief World transforms of the merged items by mesh. Give them to
    /// render::DeferredRenderer::setItemPlaces(), so that a shadow map only draws the figures it can show.
    const std::unordered_map<const fuhgl::render::Mesh*, std::vector<fuhgl::math::Mat4>>& places() const { return places_; }
    /// @brief Takes the instances away, e.g. to draw the meshes without merging again.
    void clear();

private:
    struct Group { std::size_t first = 0; int count = 0; bool mixed = false; };
    std::vector<fuhgl::render::Mesh*> used_;
    std::unordered_map<const fuhgl::render::Mesh*, Group> groups_;
    std::unordered_map<const fuhgl::render::Mesh*, std::vector<fuhgl::math::Mat4>> places_;
};

} // namespace fuhglgraphics::scene
