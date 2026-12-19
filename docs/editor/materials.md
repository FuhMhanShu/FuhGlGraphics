# Editing materials

The **Material** section of the Inspector (select a mesh node) edits the PBR values with presets: Preset, Color,
Metallic, Roughness, Ambient occlusion, Emissive. It uses the same command as the console and MCP tool below, so
every edit is one undo step. Effects have their own **Effects** tab; textures are edited through the console or MCP.

## How it works

The console tab executes MCP tools in-process. `scene_set_material` changes any subset of the PBR
fields of one mesh entry of a node: `albedo [r,g,b]`, `metallic`, `roughness`, `ao`, `emissive [r,g,b]`.
It runs as an undoable command because the editor binds a command stack.

## Usage

```
scene_set_material {"name":"Cube","albedo":[0.8,0.1,0.1],"metallic":0.0,"roughness":0.35}
scene_set_material {"name":"Cube","mesh":1,"emissive":[2,1.2,0.4]}
```

`mesh` selects the mesh entry (default 0). Effect settings that influence the look are separate:
`scene_set_effect` / `scene_set_effect_param` (for example `bloomThreshold`).

## Limitations

Only the plain PBR constants above are exposed. Textures, glass, water and fire parameters are not
reachable through `scene_set_material` (`water_set_params` exists for water). A unified material
concept is only a [proposal](../concepts/materials.md).

## Related systems

[Materials concept](../concepts/materials.md) · [PBR](../rendering/pbr.md) · [Automation](automation.md)

## Source / Implementation

`src/mcp/tool_catalog.cpp` (`tSceneSetMaterial`), `command/scene_commands.hpp`.
