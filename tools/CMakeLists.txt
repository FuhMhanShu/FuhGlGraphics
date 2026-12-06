# tools/ - executables (see docs/project/editor-roadmap.md, docs/editor/overview.md):
# - fuhglgraphics_mcp_server: stdio MCP server exposing the library tool catalog
#   (procedural G24-G31, deferred-render settings, G13 water, scene ops).
# - fuhglgraphics_editor: the Qt-free editor (Window + G41 UI + G3 renderer).
# Everything here is built whenever FUHGLGRAPHICS_BUILD_TOOLS=ON; there is no Qt dependency.

add_subdirectory(mcp_server)
add_subdirectory(editor)
