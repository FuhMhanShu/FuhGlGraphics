#pragma once

/// @file world_panels.hpp
/// @brief Editor "World" tab: CSG recipe editor (FuhGLCore solids), world generator settings with
/// humans/creatures placed into the generated world, weather control and the ambient-life runtime
/// (birds, fish, insects, fireflies, particles). Everything goes through the MCP tool catalog and the
/// document's command stack, so it is undoable and scriptable the same way as the console.

#include <fuhglgraphics/editor/document.hpp>
#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/procedural/ambient_life.hpp>
#include <fuhglgraphics/gpu/sim_fields.hpp>
#include <fuhglgraphics/scene/scene.hpp>
#include <fuhglgraphics/world/sim_runtime.hpp>

#include <fuhgl/cam/camera.hpp>
#include <fuhgl/render/mesh.hpp>

#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::ui {
class TabView;
class PropertyGrid;
class Label;
class Container;
} // namespace fuhglgraphics::ui

namespace fuhglgraphics::editor {

class EditorApp;

class WorldPanels {
public:
    explicit WorldPanels(EditorApp& app);
    ~WorldPanels();
    WorldPanels(const WorldPanels&) = delete;
    WorldPanels& operator=(const WorldPanels&) = delete;

    /// @brief Adds the "World" page (inner tabs CSG | Generate | Weather | Life | Simulation | House) to `outer`.
    /// @return the page index in `outer`
    int build(ui::TabView& outer);
    /// @brief Releases the GL meshes of the ambient-life layer (GL context must be current).
    void release();

    /// @brief Per frame: advances weather + ambient life, applies deferred panel rebuilds.
    void tick(float dt, const fuhgl::math::Vec3& viewer);
    /// @brief Adds the ambient-life geometry to the frame (no-op while it is off / empty).
    void appendToFrame(scene::FrameData& frame, const fuhgl::Camera& cam, int w, int h);

    /// @brief Shows an inner tab (0 CSG, 1 Generate, 2 Weather, 3 Life, 4 Simulation, 5 House) and the World page.
    void showTab(int inner);

    // --- CSG ---------------------------------------------------------------------------------
    struct CsgPart {
        int primitive = 0;            ///< index into primitiveNames()
        int op = 0;                   ///< index into opNames() (the first part is the start body)
        float half[3] = {0.6f, 0.6f, 0.6f};
        float radius = 0.7f, height = 1.4f, major = 0.6f, minor = 0.2f;
        float offset[3] = {0.f, 0.f, 0.f};
    };
    static const std::vector<std::string>& primitiveNames();
    static const std::vector<std::string>& opNames();
    std::vector<CsgPart>& csgParts() { return csgParts_; }
    /// @brief The recipe as a `scene_add_shape` shape spec (shape "csg" + parts).
    io::Json csgSpec() const;
    bool csgCreate();          ///< adds a new node with the recipe (undoable)
    bool csgLoadSelected();    ///< loads the recipe of the selected csg/cylinder/cone/torus node
    bool csgUpdateSelected();  ///< swaps the selected node's mesh for the recipe (undoable)
    void csgAddPart();
    void csgRemovePart();

    // --- world ---------------------------------------------------------------------------------
    /// @brief Calls procedural_worldgen with the current settings (attach:true, optional population).
    bool generateWorld();
    /// @brief Calls world_spawn_life on the newest generated world (or the selected world node).
    bool populateWorld();
    void randomSeed();
    void applyPreset(int index);
    static const std::vector<std::string>& presetNames();
    io::Json worldArgs() const; ///< the procedural_worldgen arguments of the current settings

    // --- weather -------------------------------------------------------------------------------
    /// @brief Creates the "Weather" node (WeatherComponent + sky/fog/wetness/lightning effects)
    /// when the scene has none.
    bool weatherAdd();
    bool weatherRemove();
    bool weatherSet(const std::string& key, double value);
    bool weatherType(const std::string& name);

    // --- ambient life -----------------------------------------------------------------------------
    bool lifeActive() const { return life_ != nullptr; }
    int lifeEntities() const { return life_ ? life_->entityCount() : 0; }
    void lifeRebuild();

    // --- live simulation ---------------------------------------------------------------------------
    /// @brief Starts the document's simulation on the newest generated world (`sim_init`), uploads the field atlas
    /// and lets the terrain show drought and burn scars live. The simulation starts paused.
    bool simStart();
    /// @brief Runs / pauses the simulation in real time (times `simSpeed`). False before `simStart()`.
    bool simPlay(bool play);
    /// @brief `n` fixed steps right now (works while paused). False before `simStart()`.
    bool simStep(int n = 1);
    /// @brief Sets a fire on a random dry cell (a lightning strike). False when nothing could catch.
    bool simIgnite();
    /// @brief Stops the live view: releases the atlas and the terrain tint (the simulation data stays).
    void simStop();
    bool simReady() const { return simBound_; }
    bool simPlaying() const { return simBound_ && simPlaying_; }
    float simSpeed() const { return simSpeed_; }
    void setSimSpeed(float s);

    // --- single house (procedural_house / house_fit) ------------------------------------------------
    /// @brief Builds one house with the current House settings (`procedural_house`, attach:true). With the
    /// fit switches off the openings and rooms stay empty; the slots are counted for `houseFit`.
    bool houseBuild();
    /// @brief Puts the part with the given kind (0 door, 1 window, 2 furniture) into slot `index` of the
    /// last built house (`house_fit`). `kind` swaps the furniture piece (-1 = the slot's own kind).
    bool houseFit(int part, int index, int kind = -1);
    /// @brief Fits every slot of one part kind (0 door, 1 window, 2 furniture); -1 = all three.
    /// @return how many parts were put in
    int houseFitAll(int part = -1);
    int houseSlots(int part) const { return part >= 0 && part < 3 ? houseSlotCount_[part] : 0; }
    const std::string& houseNode() const { return houseNode_; }

    struct Settings;
    Settings& settings() { return *s_; }

private:
    void buildCsgPage(ui::Container& page);
    void buildWorldPage(ui::Container& page);
    void buildWeatherPage(ui::Container& page);
    void buildLifePage(ui::Container& page);
    void buildSimPage(ui::Container& page);
    void buildHousePage(ui::Container& page);
    void refreshHouseInfo();
    void tickSimulation(float dt);
    void refreshSimInfo();
    void tintTerrain(bool on);
    void rebuildCsgGrid();
    void rebuildWorldGrid();
    void rebuildWeatherGrid();
    void refreshWeatherValues();
    void syncLife(float dt, const fuhgl::math::Vec3& viewer);
    void say(const std::string& s);
    std::string uniqueNodeName(const std::string& base) const;

    EditorApp& app_;
    std::unique_ptr<Settings> s_;
    std::vector<CsgPart> csgParts_;
    int csgCur_ = 0;

    ui::TabView* inner_ = nullptr;
    ui::TabView* outer_ = nullptr;
    int outerIndex_ = 0;
    ui::PropertyGrid* csgGrid_ = nullptr;
    ui::PropertyGrid* worldGrid_ = nullptr;
    ui::PropertyGrid* weatherGrid_ = nullptr;
    ui::PropertyGrid* lifeGrid_ = nullptr;
    ui::Label* csgInfo_ = nullptr;
    ui::Label* worldInfo_ = nullptr;
    ui::Label* weatherInfo_ = nullptr;
    ui::Label* lifeInfo_ = nullptr;
    bool csgDirty_ = false, worldDirty_ = false, weatherDirty_ = false;
    float weatherTimer_ = 1e9f;
    bool weatherHad_ = false;

    // ambient life runtime (private scene, rendered additively into the frame)
    std::unique_ptr<procedural::AmbientLifeSystem> life_;
    std::shared_ptr<const procedural::GeneratedWorld> lifeWorld_;
    std::string lifeNode_;
    scene::Scene lifeScene_;
    fuhgl::render::Mesh body_, glow_;
    fuhgl::render::MeshData bodyData_, glowData_;
    bool lifeMeshes_ = false;

    // single house
    ui::Label* houseInfo_ = nullptr;
    ui::PropertyGrid* houseGrid_ = nullptr;
    std::string houseNode_;
    int houseSlotCount_[3] = {0, 0, 0};
    int houseFitted_[3] = {0, 0, 0};
    int houseFitIndex_ = 0, houseFitPart_ = 0, houseFitKind_ = 0;

    // live simulation (data lives in the document; this owns the runtime and the GL atlas)
    world::SimulationRuntime simRt_;
    std::unique_ptr<gpu::SimFieldTexture> simAtlas_;
    ui::Label* simInfo_ = nullptr;
    ui::PropertyGrid* simGrid_ = nullptr;
    bool simBound_ = false, simPlaying_ = false, simUseWeather_ = true;
    float simSpeed_ = 10.f, simInfoTimer_ = 1e9f, simTintTimer_ = 0.f;
};

} // namespace fuhglgraphics::editor
