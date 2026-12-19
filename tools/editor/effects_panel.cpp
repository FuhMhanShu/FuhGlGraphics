#include "effects_panel.hpp"

#include "editor_app.hpp"

#include <fuhglgraphics/command/scene_commands.hpp>
#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/scene/looks.hpp>
#include <fuhglgraphics/scene/node.hpp>
#include <fuhglgraphics/scene/serialize.hpp>
#include <fuhglgraphics/ui/containers.hpp>
#include <fuhglgraphics/ui/property_grid.hpp>
#include <fuhglgraphics/ui/widgets.hpp>

#include <algorithm>
#include <cmath>

namespace fuhglgraphics::editor {

namespace {

using render::Effect;

struct ParamDef {
    const char* name;
    const char* label;
    double min, max;
    bool isInt;
};
struct EffectDef {
    Effect effect;
    const char* title; ///< kid-friendly label next to the switch
    std::vector<ParamDef> params;
};
struct Group {
    const char* title;
    bool expanded;
    std::vector<EffectDef> effects;
};

// Ranges are generous editing ranges around the documented defaults (scene/effects.hpp), not hard limits of the
// renderer: the command validates the name and type, and the renderer clamps what it must.
const std::vector<Group>& groups() {
    static const std::vector<Group> g = {
        {"Look", true,
         {{Effect::Tonemap, "Tonemap (colors)", {{"exposure", "Exposure", 0.1, 4.0, false}}},
          {Effect::AutoExposure, "Auto exposure", {{"autoExposureKey", "Target brightness", 0.05, 0.5, false}}},
          {Effect::Bloom, "Bloom (glow)",
           {{"bloomThreshold", "Threshold", 0.0, 5.0, false}, {"bloomStrength", "Strength", 0.0, 3.0, false},
            {"bloomRadius", "Radius", 0.2, 4.0, false}}},
          {Effect::Vignette, "Vignette", {{"vignette", "Strength", 0.0, 1.0, false}}},
          {Effect::FilmGrain, "Film grain", {{"filmGrain", "Amount", 0.0, 0.3, false}}},
          {Effect::ComicLook, "Comic look",
           {{"comicLevels", "Color levels", 2.0, 12.0, false}, {"comicEdgeStrength", "Ink strength", 0.0, 4.0, false},
            {"comicSaturation", "Saturation", 0.5, 2.5, false}}},
          {Effect::Dof, "Depth of field",
           {{"dofFocusDist", "Focus distance", 0.5, 100.0, false}, {"dofStrength", "Strength", 0.0, 40.0, false},
            {"dofMaxCoC", "Max blur", 1.0, 48.0, false}}},
          {Effect::ChromaticAberration, "Color fringing", {}},
          {Effect::LensFlare, "Lens flare", {}},
          {Effect::Anamorphic, "Anamorphic streaks", {}}}},
        {"Light and shadows", true,
         {{Effect::Shadows, "Shadows", {{"shadowStrength", "Darkness", 0.0, 1.0, false}}},
          {Effect::CsmShadows, "Cascaded shadows", {}},
          {Effect::PointShadows, "Point shadows", {}},
          {Effect::ContactShadows, "Contact shadows", {}},
          {Effect::Ssao, "Ambient occlusion",
           {{"ssaoRadius", "Radius", 0.1, 4.0, false}, {"ssaoIntensity", "Strength", 0.0, 4.0, false}}},
          {Effect::Hbao, "Occlusion (HBAO)", {}},
          {Effect::Ssr, "Reflections", {{"ssrStrength", "Strength", 0.0, 1.5, false}, {"ssrMaxDist", "Distance", 5.0, 100.0, false}}},
          {Effect::Gi, "Global light (screen)", {}},
          {Effect::VoxelGi, "Global light (voxels)", {}},
          {Effect::Ibl, "Image based lighting", {}},
          {Effect::LightProbes, "Light probes", {{"lightProbeStrength", "Strength", 0.0, 3.0, false}}},
          {Effect::Subsurface, "Subsurface (wax, leaves)", {}}}},
        {"Air and weather", true,
         {{Effect::Sky, "Weather sky", {}},
          {Effect::Atmosphere, "Atmosphere",
           {{"atmosphereHaze", "Haze", 0.0, 4.0, false}, {"atmosphereSunIntensity", "Sun intensity", 0.0, 10.0, false}}},
          {Effect::VolumetricFog, "Fog and clouds",
           {{"volumetricDensity", "Density", 0.0, 0.2, false}, {"volumetricCloudiness", "Cloudiness", 0.0, 1.0, false},
            {"volumetricStrength", "Light", 0.0, 3.0, false}}},
          {Effect::Wetness, "Rain wetness", {{"wetnessAmount", "Amount", 0.0, 1.0, false}, {"wetnessPuddle", "Puddles", 0.0, 1.0, false}}},
          {Effect::Lightning, "Lightning", {}},
          {Effect::CloudShadows, "Cloud shadows", {{"cloudShadowStrength", "Strength", 0.0, 1.0, false}}},
          {Effect::HeatHaze, "Heat haze", {}},
          {Effect::Fire, "Fire", {}}}},
        {"World and surfaces", false,
         {{Effect::Water, "Water", {}},
          {Effect::Weathering, "Building weathering", {}},
          {Effect::SurfaceWear, "Surface wear", {}},
          {Effect::TerrainLayers, "Terrain layers", {}},
          {Effect::VegetationWind, "Wind in plants", {{"vegetationWindStrength", "Strength", 0.0, 3.0, false}}},
          {Effect::Glass, "Glass", {}},
          {Effect::HairShading, "Hair shading", {}},
          {Effect::ClothShading, "Cloth shading", {}},
          {Effect::ScanMaterials, "Scan materials", {}}}},
        {"Quality and speed", false,
         {{Effect::Taa, "Anti-aliasing (TAA)", {{"taaBlend", "Blend", 0.02, 1.0, false}}},
          {Effect::Particles, "Particles", {}},
          {Effect::Decals, "Decals", {}},
          {Effect::GpuSkinning, "GPU skinning", {}},
          {Effect::Impostors, "Impostors (far trees)", {}},
          {Effect::OcclusionCulling, "Occlusion culling", {}},
          {Effect::ShadowCulling, "Shadow culling", {}},
          {Effect::DebugHud, "Debug HUD", {}}}},
    };
    return g;
}

} // namespace

EffectsPanel::EffectsPanel(EditorApp& app) : app_(app) {}

int EffectsPanel::build(ui::TabView& outer) {
    outer_ = &outer;
    auto& page = outer.addPage<ui::Container>("Effects");
    outerIndex_ = outer.pageCount() - 1;
    page.padding = 2.f;
    page.setLayout(std::make_unique<ui::VBoxLayout>());
    grid_ = &page.add<ui::PropertyGrid>();
    grid_->labelWidth = 250.f;
    grid_->sizeHint.stretch = 1.f;
    rebuild();
    return outerIndex_;
}

void EffectsPanel::show() {
    if (outer_) outer_->current.set(outerIndex_);
}

void EffectsPanel::rebuild() {
    if (!grid_) return;
    grid_->clear();
    shown_.clear();
    shownParams_.clear();
    switches_ = params_ = 0;
    const mcp::ToolHost host = app_.document().makeToolHost();
    scene::Node& root = app_.document().scene().root();
    {
        std::vector<std::string> items{"Look..."};
        for (const scene::Look& l : scene::looks()) items.push_back(l.title);
        grid_->addEnum("look", "Look (preset)", items, 0, [this](int i) {
            const auto& all = scene::looks();
            if (i >= 1 && i <= static_cast<int>(all.size())) applyLook(all[static_cast<std::size_t>(i - 1)].name);
            if (grid_) grid_->setEnum("look", 0); // back to the title; the looks are actions, not a state
        });
    }
    for (const Group& grp : groups()) {
        grid_->beginCategory(grp.title, grp.expanded);
        for (const EffectDef& def : grp.effects) {
            if (!render::effectSupported(def.effect, host.glMajor, host.glMinor)) continue;
            const Effect e = def.effect;
            grid_->addBool("e." + std::to_string(static_cast<int>(e)), def.title, root.effects.enabled(e),
                           [this, e](bool on) { setEffectEnabled(e, on); });
            shown_.push_back(e);
            ++switches_;
            for (const ParamDef& p : def.params) {
                const io::Json cur = scene::effectParamToJson(root.effects.params, p.name);
                const std::string name = p.name;
                grid_->addFloat("p." + name, std::string("   ") + p.label, static_cast<float>(cur.asNumber(0.0)),
                                [this, name](float v) { setParam(name, v); }, static_cast<float>(p.min),
                                static_cast<float>(p.max));
                shownParams_.push_back(name);
                ++params_;
            }
        }
    }
    built_ = true;
}

void EffectsPanel::refresh() {
    if (!grid_ || !built_) return;
    const scene::Node& root = app_.document().scene().root();
    for (const Effect e : shown_) grid_->setBool("e." + std::to_string(static_cast<int>(e)), root.effects.enabled(e));
    for (const std::string& name : shownParams_)
        grid_->setFloat("p." + name, static_cast<float>(scene::effectParamToJson(root.effects.params, name).asNumber(0.0)));
}

void EffectsPanel::tick() {
    if (outer_ && outer_->current.get() == outerIndex_) refresh();
}

bool EffectsPanel::effectEnabled(Effect e) const { return app_.document().scene().root().effects.enabled(e); }

bool EffectsPanel::setEffectEnabled(Effect e, bool on) {
    scene::Node& root = app_.document().scene().root();
    if (root.effects.enabled(e) == on) return true; // nothing to do, no empty undo step
    std::string err;
    const bool ok = app_.document().editor().executeCommand(
        std::make_unique<command::SetEffectEnabledCommand>(app_.document().scene(), &root, e, on), &err);
    if (!ok) app_.logMessage("effect failed: " + err);
    return ok;
}

bool EffectsPanel::applyLook(const std::string& name) {
    scene::Node& root = app_.document().scene().root();
    std::string err;
    const bool ok = app_.document().editor().executeCommand(
        std::make_unique<command::ApplyLookCommand>(app_.document().scene(), &root, name), &err);
    if (!ok) app_.logMessage("look failed: " + err);
    else refresh();
    return ok;
}

bool EffectsPanel::setParam(const std::string& name, double value) {
    scene::Node& root = app_.document().scene().root();
    io::Json v;
    v.type = io::Json::Type::Number;
    v.number = value;
    std::string err;
    const bool ok = app_.document().editor().executeCommand(
        std::make_unique<command::SetEffectParamCommand>(app_.document().scene(), &root, name, v), &err);
    if (!ok) app_.logMessage("effect parameter failed: " + err);
    return ok;
}

} // namespace fuhglgraphics::editor
