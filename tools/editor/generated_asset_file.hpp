#pragma once

/// @file generated_asset_file.hpp
/// @brief Puts a `.fgasset` file (a definition of the generator catalog) into an editor document as a group
/// node, through the MCP tool `asset_generate`: the same validation as everywhere else, and one undo step
/// when the document's host has a command stack.

#include <fuhglgraphics/editor/document.hpp>

#include <string>

namespace fuhglgraphics::editor {

/// @brief Reads `path`, generates the asset and attaches it under the scene root as one group node named after
/// the file (made unique). `nodeName` receives the node's name. False + message in `err` for an unreadable or
/// invalid file or when the document has no GL mesh resolver.
bool addGeneratedAssetFile(EditorDocument& doc, const std::string& path, std::string* nodeName,
                           std::string* err);

} // namespace fuhglgraphics::editor
