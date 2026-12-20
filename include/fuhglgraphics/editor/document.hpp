#pragma once

/// @file document.hpp
/// @brief Editor core (Qt-free): EditorDocument = the model of one editing session. Owns the
/// scene graph, the GL mesh arenas, a command::SceneEditor (selection + undoable edits + edit
/// log), the project file (.fasset: scene::sceneToJson + io::writeJsonFile), the G11 asset
/// cache and the glTF GPU resources; builds the MCP ToolHost bound to the scene. No Qt, no
/// signals: front ends poll `revision()` (monotonic, bumps on every successful command and on
/// `markChanged()`) to refresh panels / the viewport.

#include <fuhglgraphics/anim/animation.hpp>
#include <fuhglgraphics/command/scene_editor.hpp>
#include <fuhglgraphics/io/asset_cache.hpp>
#include <fuhglgraphics/io/gltf.hpp>
#include <fuhglgraphics/mcp/tool_catalog.hpp>
#include <fuhglgraphics/scene/scene.hpp>
#include <fuhglgraphics/world/simulation.hpp>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::water {
class WaterSurface;
}
namespace fuhglgraphics::procedural {
struct GeneratedWorld;
}
namespace fuhglgraphics::weather {
class WeatherSystem;
}

namespace fuhglgraphics::editor {

class EditorDocument {
public:
    EditorDocument();
    EditorDocument(const EditorDocument&) = delete;
    EditorDocument& operator=(const EditorDocument&) = delete;

    scene::Scene& scene() { return scene_; }
    const scene::Scene& scene() const { return scene_; }
    command::SceneEditor& editor() { return editor_; }
    const command::SceneEditor& editor() const { return editor_; }

    /// @brief Monotonic change counter: successful commands (incl. undo/redo) + markChanged().
    std::uint64_t revision() const;
    /// @brief For edits that bypass the command stack (live gizmo drag, animation playback...).
    void markChanged() { ++external_; }
    bool dirty() const { return revision() != savedRevision_; }

    const std::string& projectPath() const { return projectPath_; }
    const std::string& projectName() const { return projectName_; }
    /// @brief Directory of the project file ("." for an unsaved document).
    std::string projectDir() const;

    /// @brief Empty scene (+ demo content when `demo`; needs a current GL context for the demo
    /// meshes), cleared undo history, untitled.
    bool newDocument(bool demo = true);
    /// @brief Loads a .fasset (needs a current GL context for meshes). The document is left
    /// unchanged when parsing fails early; a failure after clearing leaves an empty scene.
    bool open(const std::string& path, std::string* err = nullptr);
    /// @brief Writes the .fasset JSON; remembers the path/name and clears the dirty state.
    bool save(const std::string& path, std::string* err = nullptr);
    bool save(std::string* err = nullptr) { return projectPath_.empty() ? false : save(projectPath_, err); }
    /// @brief Loads a .gltf/.glb below `parent` (nullptr = root). Needs a current GL context.
    bool loadGltf(const std::string& path, scene::Node* parent, std::string* err = nullptr);

    // --- animation playback (clips of imported glTF assets; runtime pose, not part of the undo history) ---
    /// @brief Names of all clips of all imported assets (sorted, unique).
    std::vector<std::string> animationClips() const;
    /// @brief Plays `clip` on every imported asset that has it (others stop). False when unknown.
    bool playAnimation(const std::string& clip, anim::LoopMode loop = anim::LoopMode::Loop, float speed = 1.f);
    void pauseAnimation(bool paused) { animPaused_ = paused; }
    bool animationPaused() const { return animPaused_; }
    /// @brief Stops playback and restores the rest pose captured at the first play().
    void stopAnimation();
    bool animationPlaying() const { return !animClip_.empty(); }
    const std::string& animationClip() const { return animClip_; }
    float animationTime() const;
    /// @brief Advances the players, applies the pose to the nodes and updates the skins (needs a
    /// current GL context for GPU/CPU skinning uploads). No-op while stopped or paused.
    void tickAnimation(float dt);

    /// @brief MCP tool host bound to this document (call with a current GL context for mesh
    /// attach / water create / glTF; render + scene + water-param tools are GL-free).
    mcp::ToolHost makeToolHost();

    /// @brief The generated world published under `node` by procedural_worldgen (nullptr = none, e.g.
    /// after newDocument()/open(); worlds are not saved in the .fasset, only their meshes would be).
    std::shared_ptr<const procedural::GeneratedWorld> world(const std::string& node) const;
    /// @brief Name of the newest generated world root node ("" = none).
    const std::string& lastWorldNode() const { return lastWorld_; }
    /// @brief The first WeatherComponent's system in the scene (pre-order); nullptr when the scene has none.
    weather::WeatherSystem* weatherSystem();
    /// @brief The document's world simulation (grid empty until `sim_init` or `sim_load` ran).
    world::WorldSimulation& simulation() { return simulation_; }

    water::WaterSurface* activeWater() const { return activeWater_; }
    void setActiveWater(water::WaterSurface* w) { activeWater_ = w; }
    io::AssetCache& assetCache() { return assetCache_; }

    /// @brief Small demo scene (ground quad, hero box, sun; needs a current GL context).
    void buildDemoScene();

    /// @brief Shape-spec -> GL mesh (box|quad|sphere) that also keeps the CPU triangles, so the
    /// shapes are pickable (scene::pick needs MeshEntry::meshData). Needs a current GL context.
    std::unique_ptr<fuhgl::render::Mesh> resolveShape(const io::Json& spec);
    /// @brief Why the last resolveShape() returned nullptr for a solid shape (e.g. an empty CSG
    /// intersection); empty when it succeeded or the shape is unknown.
    const std::string& lastShapeError() const { return lastShapeError_; }
    /// @brief The shape spec a document-made mesh was resolved from (box/quad/sphere/cylinder/
    /// cone/torus/csg; nullptr for meshes made elsewhere, e.g. glTF or generated worlds).
    const io::Json* meshSpec(const fuhgl::render::Mesh* mesh) const;
    /// @brief Swaps the first mesh of the node at `nodePath` for the shape built from `spec` (one
    /// undoable command; e.g. re-editing a CSG recipe). The old mesh stays alive for undo.
    /// Needs a current GL context. False + `err` when the node has no mesh or the shape fails.
    bool replaceShape(const std::string& nodePath, const io::Json& spec, std::string* err = nullptr);
    /// @brief Links MeshEntry::meshData for every entry whose mesh this document created (call
    /// after edits that add meshes: scene tools, open). Cheap no-op when everything is linked.
    void bindPickData();

    std::vector<std::unique_ptr<fuhgl::render::Mesh>>& meshArena() { return meshArena_; }
    /// @brief Loads an image file (PNG/JPEG) as a GL texture, cached by path for the life of the document (undo/redo and
    /// saved scenes keep pointing at it). nullptr + `err` when the file cannot be read or decoded.
    /// Needs a current GL context.
    const fuhgl::Texture* resolveTexture(const std::string& path, std::string* err = nullptr);
    std::vector<std::unique_ptr<fuhgl::render::MeshData>>& meshDataArena() { return meshDataArena_; }
    std::vector<std::unique_ptr<io::GltfGpuResources>>& gltfResources() { return gltfResources_; }

private:
    void resetContent();
    void markSaved() { savedRevision_ = revision(); }
    std::uint64_t cmdRevision() const; ///< sequence of the last successful command (0 = none)

    scene::Scene scene_;
    command::SceneEditor editor_; ///< bound to scene_ (declared after it)
    std::vector<std::unique_ptr<fuhgl::render::Mesh>> meshArena_;
    std::map<std::string, std::unique_ptr<fuhgl::Texture>> textures_; ///< image files loaded by resolveTexture
    std::vector<std::unique_ptr<fuhgl::render::MeshData>> meshDataArena_;
    std::vector<std::unique_ptr<io::GltfGpuResources>> gltfResources_;
    struct RestTrs {
        scene::Node* node;
        fuhgl::math::Vec3 t;
        fuhgl::math::Quat r;
        fuhgl::math::Vec3 s;
    };
    std::vector<RestTrs> animRest_;
    std::string animClip_;
    bool animPaused_ = false;
    void skinAsset(io::GltfGpuResources& res);
    std::map<const fuhgl::render::Mesh*, io::Json> meshSpecs_; ///< resolver spec per procedural mesh (saved into .fasset)
    std::map<const fuhgl::render::Mesh*, const fuhgl::render::MeshData*> pickData_; ///< CPU triangles of document-made meshes
    std::string lastShapeError_;
    std::map<std::string, std::shared_ptr<const procedural::GeneratedWorld>> worlds_;
    std::string lastWorld_;
    world::WorldSimulation simulation_; ///< started by `sim_init`; reset with the document
    std::uint64_t external_ = 0;
    std::uint64_t savedRevision_ = 0;
    std::uint64_t base_ = 0;       ///< revision offset kept across newDocument()/open() (monotonic)
    std::uint64_t cmdAtReset_ = 0; ///< command-log sequence at the last reset
    std::string projectPath_;
    std::string projectName_ = "untitled";
    io::AssetCache assetCache_;
    water::WaterSurface* activeWater_ = nullptr; ///< non-owning (owned by a WaterComponent)
};

} // namespace fuhglgraphics::editor
