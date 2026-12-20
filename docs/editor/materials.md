# Editing materials

The **Material** section of the Inspector (select a mesh node) edits the PBR values with presets: Preset, Color,
Metallic, Roughness, Ambient occlusion, Emissive. It uses the same command as the console and MCP tool below, so
every edit is one undo step. Below the PBR rows, **Texture file** and **Normal map file** take the path of a PNG/JPEG. Effects have their own **Effects** tab.

## How it works

The console tab executes MCP tools in-process. `scene_set_material` changes any subset of the PBR
fields of one mesh entry of a node: `albedo [r,g,b]`, `metallic`, `roughness`, `ao`, `emissive [r,g,b]`.
It runs as an undoable command because the editor binds a command stack.

## Usage

```
scene_set_material {"name":"Cube","albedo":[0.8,0.1,0.1],"metallic":0.0,"roughness":0.35}
scene_set_material {"name":"Cube","mesh":1,"emissive":[2,1.2,0.4]}
```

Textures: `scene_set_texture` sets the colour texture (`slot` "albedo", default) or the normal map (`slot` "normal") of
one mesh entry from an image file; `"path":"none"` removes it. One undo step each. A file that cannot be read is refused
and nothing changes. An entry that uses an imported glTF material is refused (its textures come from the source asset).

```
scene_set_texture {"name":"Cube","path":"textures/brick.png"}
scene_set_texture {"name":"Cube","slot":"normal","path":"textures/brick_normal.png"}
scene_set_texture {"name":"Cube","path":"none"}
```

The file path is saved with the scene (`.fasset`); opening the scene loads the images again. A missing file keeps the
path and shows no texture. In the Assets tab, select an image and press **As texture** / **As normal map** / **No texture**,
or drop an image onto the window to texture the selected mesh.

`mesh` selects the mesh entry (default 0). Effect settings that influence the look are separate:
`scene_set_effect` / `scene_set_effect_param` (for example `bloomThreshold`).

## Limitations

`scene_set_material` only changes the plain PBR constants above. Colour texture and normal map have their own tool
(`scene_set_texture`); height maps, glass, water and fire parameters are not reachable (`water_set_params` exists for water). A unified material
concept is only a [proposal](../concepts/materials.md).

## Related systems

[Materials concept](../concepts/materials.md) · [PBR](../rendering/pbr.md) · [Automation](automation.md)

## Source / Implementation

`src/mcp/tool_catalog.cpp` (`tSceneSetMaterial`, `tSceneSetTexture`), `command/scene_commands.hpp` (`SetTextureCommand`).
