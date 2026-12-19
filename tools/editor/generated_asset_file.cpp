#include "generated_asset_file.hpp"

#include <fuhglgraphics/command/scene_commands.hpp>
#include <fuhglgraphics/io/json.hpp>
#include <fuhglgraphics/mcp/tool_catalog.hpp>
#include <fuhglgraphics/procedural/asset_catalog.hpp>

#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fuhglgraphics::editor {

namespace {

/// File name without extension, reduced to letters, digits and `_ -` (a node name must not contain '/').
std::string nodeBaseName(const std::string& path) {
    std::string n = std::filesystem::path(path).stem().string();
    for (char& c : n)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-')) c = '_';
    return n.empty() ? std::string("generated") : n;
}

} // namespace

bool addGeneratedAssetFile(EditorDocument& doc, const std::string& path, std::string* nodeName, std::string* err) {
    auto fail = [&](const std::string& m) {
        if (err) *err = m;
        return false;
    };
    std::ifstream f(path, std::ios::binary);
    if (!f) return fail("cannot read " + path);
    std::stringstream ss;
    ss << f.rdbuf();
    procedural::AssetDefinition def;
    std::string msg;
    if (!procedural::assetDefinitionFromString(ss.str(), def, &msg)) return fail(path + ": " + msg);

    const std::string base = nodeBaseName(path);
    std::string name = base;
    for (int i = 2; command::findNodeByPath(doc.scene(), name) && i < 10000; ++i) name = base + "_" + std::to_string(i);

    io::Json args;
    args.type = io::Json::Type::Object;
    args.obj["definition"] = procedural::assetDefinitionToJson(def);
    args.obj["attach"].type = io::Json::Type::Bool;
    args.obj["attach"].boolean = true;
    args.obj["name"].type = io::Json::Type::String;
    args.obj["name"].str = name;
    mcp::ToolHost host = doc.makeToolHost();
    const io::Json r = mcp::callTool("asset_generate", args, host, &msg);
    if (r.isNull()) return fail(path + ": " + (msg.empty() ? std::string("generation failed") : msg));
    if (!r.at("attached").asBool()) return fail(path + ": not added (" + r.at("reason").asString("no reason") + ")");
    if (nodeName) *nodeName = name;
    return true;
}

} // namespace fuhglgraphics::editor
