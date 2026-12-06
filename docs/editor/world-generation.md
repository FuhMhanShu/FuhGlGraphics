# World generation in the editor

There is no world-generation dialog yet. Worlds are generated through the console tool
`procedural_worldgen` (the same tool an MCP client calls).

## How it works

`procedural_worldgen` takes a mode (`landscape | city | world`), a `seed` and the main
`WorldGenParams` fields (`worldSize`, `terrainGrid`, `terrainHeight`, `treeCount`, `erosionDroplets`,
`riverCount`, `settlementCount`, `cityCount`, `villageCount`, …). With `"attach": true` the editor turns the
terrain and placements into scene nodes (the editor binds the GL mesh resolvers; the stock stdio
server does not and answers `attached:false`). `stopAfter` (`terrain`, `hydrology`, `climate`,
`settlements`, `vegetation`, `life`, `city`, `done`) gives fast previews.

## Usage

```
procedural_worldgen {"mode":"world","seed":42,"worldSize":400,"attach":true}
procedural_worldgen {"mode":"landscape","seed":7,"stopAfter":"terrain","attach":true}
command_undo {}
```

## Limitations

Only a subset of `WorldGenParams` is in the tool schema (no era selection, for example; the
console command `tools` lists the exact schemas). Streaming is not driven by
the editor. Large worlds attached as plain nodes are not streamed.

## Related systems

[World generation](../world/world-generation.md) · [Automation](automation.md) · [Tutorial 4](../tutorials/04-generate-a-world.md)

## Source / Implementation

`src/mcp/tool_catalog.cpp` (schema), `src/mcp/tool_catalog_procedural.cpp` (`tProceduralWorldgen`), `include/fuhglgraphics/procedural/worldgen.hpp`.
