#include "catalog_panel.hpp"

#include "editor_app.hpp"

#include <fuhglgraphics/command/scene_commands.hpp>
#include <fuhglgraphics/mcp/tool_catalog.hpp>
#include <fuhglgraphics/ui/containers.hpp>
#include <fuhglgraphics/ui/property_grid.hpp>
#include <fuhglgraphics/ui/widgets.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <random>

namespace fuhglgraphics::editor {

namespace {

namespace pg = procedural;
using Type = pg::AssetParamSpec::Type;

io::Json jNum(double v) {
    io::Json j;
    j.type = io::Json::Type::Number;
    j.number = v;
    return j;
}
io::Json jStr(const std::string& s) {
    io::Json j;
    j.type = io::Json::Type::String;
    j.str = s;
    return j;
}
io::Json jBool(bool b) {
    io::Json j;
    j.type = io::Json::Type::Bool;
    j.boolean = b;
    return j;
}
io::Json jObj() {
    io::Json j;
    j.type = io::Json::Type::Object;
    return j;
}

io::Json defaultValue(const pg::AssetParamSpec& s) {
    switch (s.type) {
    case Type::Bool: return jBool(s.def != 0.0);
    case Type::Enum: return jStr(s.values[static_cast<std::size_t>(s.def)]);
    default: return jNum(s.def);
    }
}

const pg::AssetGeneratorInfo& genInfo(int index) {
    const auto& all = pg::assetGenerators();
    return all[static_cast<std::size_t>(std::clamp(index, 0, static_cast<int>(all.size()) - 1))];
}

ui::Container& makeBar(ui::Container& page) {
    auto& bar = page.add<ui::Container>();
    bar.sizeHint.prefH = 22.f;
    bar.setLayout(std::make_unique<ui::HBoxLayout>());
    return bar;
}

void addButton(ui::Container& bar, const std::string& text, std::function<void()> fn) {
    auto& b = bar.add<ui::Button>();
    b.text.set(text);
    b.clicked.connect(std::move(fn));
}

} // namespace

CatalogPanel::CatalogPanel(EditorApp& app) : app_(app) {
    resetParams();
}

CatalogPanel::~CatalogPanel() = default;

int CatalogPanel::generatorCount() const { return static_cast<int>(pg::assetGenerators().size()); }

int CatalogPanel::build(ui::TabView& outer) {
    outer_ = &outer;
    auto& page = outer.addPage<ui::Container>("Catalog");
    outerIndex_ = outer.pageCount() - 1;
    page.padding = 2.f;
    page.setLayout(std::make_unique<ui::VBoxLayout>());
    grid_ = &page.add<ui::PropertyGrid>();
    grid_->labelWidth = 150.f;
    grid_->sizeHint.stretch = 1.f;
    info_ = &page.add<ui::Label>();
    info_->sizeHint.prefH = 18.f;
    auto& bar = makeBar(page);
    addButton(bar, "Create", [this] { create(); });
    addButton(bar, "New seed", [this] { randomSeed(); });
    addButton(bar, "Defaults", [this] { resetParams(); });
    addButton(bar, "Save .fgasset", [this] { saveDefinition(); });
    rebuildGrid();
    return outerIndex_;
}

void CatalogPanel::show() {
    if (outer_) outer_->current.set(outerIndex_);
}

void CatalogPanel::tick() {
    if (dirty_ && grid_) {
        dirty_ = false;
        rebuildGrid();
    }
}

void CatalogPanel::say(const std::string& s) { app_.logMessage(s); }

void CatalogPanel::setGenerator(int index) {
    generator_ = std::clamp(index, 0, generatorCount() - 1);
    kind_ = 0;
    resetParams();
}

void CatalogPanel::setKind(int index) {
    kind_ = std::clamp(index, 0, static_cast<int>(genInfo(generator_).kinds.size()) - 1);
    revalidate();
    dirty_ = true;
}

void CatalogPanel::setSeed(unsigned seed) {
    seed_ = seed;
    revalidate();
}

void CatalogPanel::setParam(const std::string& key, const io::Json& value) {
    values_.obj[key] = value;
    revalidate();
}

void CatalogPanel::resetParams() {
    values_ = jObj();
    for (const pg::AssetParamSpec& s : genInfo(generator_).params) values_.obj[s.key] = defaultValue(s);
    revalidate();
    dirty_ = true;
}

void CatalogPanel::randomSeed() {
    static std::mt19937 rng{std::random_device{}()};
    seed_ = 1u + static_cast<unsigned>(rng() % 2147483646u);
    revalidate();
    dirty_ = true;
}

pg::AssetDefinition CatalogPanel::definition() const {
    const pg::AssetGeneratorInfo& g = genInfo(generator_);
    pg::AssetDefinition d;
    d.generator = g.id;
    d.kind = g.kinds[static_cast<std::size_t>(std::clamp(kind_, 0, static_cast<int>(g.kinds.size()) - 1))];
    d.seed = seed_;
    d.params = values_;
    return d;
}

void CatalogPanel::revalidate() {
    std::string err;
    const pg::AssetDefinition d = definition();
    status_ = pg::validateAssetDefinition(d, &err) ? "ok: " + pg::assetTypeId(d) : err;
    if (info_) info_->text.set(status_);
}

void CatalogPanel::rebuildGrid() {
    if (!grid_) return;
    const pg::AssetGeneratorInfo& g = genInfo(generator_);
    grid_->clear();
    grid_->beginCategory("Asset");
    std::vector<std::string> ids;
    for (const pg::AssetGeneratorInfo& x : pg::assetGenerators()) ids.push_back(x.id);
    grid_->addEnum("c.generator", "Generator", ids, generator_, [this](int v) {
        if (v != generator_) {
            setGenerator(v);
            dirty_ = true; // the rows are rebuilt next frame
        }
    });
    grid_->addEnum("c.kind", "Kind", g.kinds, kind_, [this](int v) { setKind(v); });
    grid_->addInt("c.seed", "Seed", static_cast<int>(std::min<unsigned>(seed_, 2147483647u)),
                  [this](int v) { setSeed(static_cast<unsigned>(std::max(v, 0))); }, 0, 2147483647);
    grid_->beginCategory("Parameters");
    for (const pg::AssetParamSpec& s : g.params) {
        const std::string key = "p." + s.key;
        const io::Json* cur = values_.find(s.key);
        const std::string k = s.key;
        switch (s.type) {
        case Type::Float:
            grid_->addFloat(key, s.key, cur ? static_cast<float>(cur->asNumber(s.def)) : static_cast<float>(s.def),
                            [this, k](float v) { setParam(k, jNum(v)); }, static_cast<float>(s.min), static_cast<float>(s.max));
            break;
        case Type::Int:
            grid_->addInt(key, s.key, cur ? cur->asInt(static_cast<int>(s.def)) : static_cast<int>(s.def),
                          [this, k](int v) { setParam(k, jNum(v)); }, static_cast<int>(s.min), static_cast<int>(s.max));
            break;
        case Type::Bool:
            grid_->addBool(key, s.key, cur ? cur->asBool(s.def != 0.0) : s.def != 0.0,
                           [this, k](bool v) { setParam(k, jBool(v)); });
            break;
        case Type::Enum: {
            int idx = static_cast<int>(s.def);
            if (cur && cur->isString())
                for (std::size_t i = 0; i < s.values.size(); ++i)
                    if (s.values[i] == cur->str) idx = static_cast<int>(i);
            const std::vector<std::string> names = s.values;
            grid_->addEnum(key, s.key, names, idx, [this, k, names](int v) {
                if (v >= 0 && v < static_cast<int>(names.size())) setParam(k, jStr(names[static_cast<std::size_t>(v)]));
            });
            break;
        }
        }
    }
    revalidate();
}

std::string CatalogPanel::uniqueNodeName(const std::string& base) const {
    scene::Scene& sc = app_.document().scene();
    if (!command::findNodeByPath(sc, base)) return base;
    for (int i = 2; i < 10000; ++i) {
        const std::string n = base + "_" + std::to_string(i);
        if (!command::findNodeByPath(sc, n)) return n;
    }
    return base;
}

bool CatalogPanel::create() {
    const pg::AssetDefinition d = definition();
    std::string err;
    if (!pg::validateAssetDefinition(d, &err)) {
        say("catalog: " + err);
        return false;
    }
    std::string base = d.generator + "_" + d.kind;
    std::replace(base.begin(), base.end(), '.', '_');
    const std::string name = uniqueNodeName(base);
    io::Json args = jObj();
    args.obj["definition"] = pg::assetDefinitionToJson(d);
    args.obj["attach"] = jBool(true);
    args.obj["name"] = jStr(name);
    mcp::ToolHost host = app_.document().makeToolHost();
    const io::Json r = mcp::callTool("asset_generate", args, host, &err);
    if (r.isNull()) {
        say("catalog: " + (err.empty() ? std::string("generation failed") : err));
        return false;
    }
    if (!r.at("attached").asBool()) {
        say("catalog: not added (" + r.at("reason").asString("no reason") + ")");
        return false;
    }
    say("catalog: added " + name + " (" + r.at("typeId").asString() + ", " + r.at("contentHash").asString() + ")");
    app_.selectNode(name);
    // frame what was made: the bounds of its main mesh
    for (const char* key : {"mesh", "walls", "rock"}) {
        const io::Json& m = r.at(key);
        if (!m.isObject()) continue;
        const io::Json& lo = m.at("boundsMin");
        const io::Json& hi = m.at("boundsMax");
        if (lo.size() < 3 || hi.size() < 3) continue;
        const float c[3] = {static_cast<float>(lo[0].asNumber() + hi[0].asNumber()) * .5f,
                            static_cast<float>(lo[1].asNumber() + hi[1].asNumber()) * .5f,
                            static_cast<float>(lo[2].asNumber() + hi[2].asNumber()) * .5f};
        const float ext = std::max({static_cast<float>(hi[0].asNumber() - lo[0].asNumber()),
                                    static_cast<float>(hi[1].asNumber() - lo[1].asNumber()),
                                    static_cast<float>(hi[2].asNumber() - lo[2].asNumber())});
        app_.viewport().frame({c[0], c[1], c[2]}, std::max(1.5f, ext * 0.6f));
        break;
    }
    return true;
}

bool CatalogPanel::saveDefinition() {
    const pg::AssetDefinition d = definition();
    std::string err;
    if (!pg::validateAssetDefinition(d, &err)) {
        say("catalog: " + err);
        return false;
    }
    namespace fs = std::filesystem;
    std::string base = d.kind + "_" + std::to_string(d.seed);
    const fs::path dir(app_.browseDir().empty() ? "." : app_.browseDir());
    fs::path file = dir / (base + ".fgasset");
    for (int i = 2; fs::exists(file) && i < 10000; ++i) file = dir / (base + "_" + std::to_string(i) + ".fgasset");
    std::ofstream f(file, std::ios::binary | std::ios::trunc);
    const std::string text = pg::assetDefinitionToString(d) + "\n";
    if (!f || !f.write(text.data(), static_cast<std::streamsize>(text.size()))) {
        say("catalog: cannot write " + file.generic_string());
        return false;
    }
    say("catalog: saved " + file.generic_string());
    app_.refreshAssets();
    return true;
}

} // namespace fuhglgraphics::editor
