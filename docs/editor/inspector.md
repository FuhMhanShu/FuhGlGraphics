# Inspector

The right-hand panel that edits the selected node.

## Why does it exist?

Numeric values are faster to type than to drag — and every inspector edit is an undoable command.

## How it works

The **Inspector** tab shows the selected node's name, position, rotation (degrees, converted from the
quaternion by `editor/transform_math.hpp`), scale and — for light nodes — the light parameters. Edits
create `SceneEditor` commands, so they appear in the **Log** and can be undone. Other tabs beside it:
**Assets** (browser with thumbnails; double-click opens a scene or imports a glTF), **Animation** (clips of
imported glTF assets: play / pause / stop), **Profiler**, **Console**, **Log**.

## Usage

Select a node in the tree or viewport, edit a field, press Enter. For anything the inspector does not
expose (materials, effect parameters, terrain brush) use the [console](automation.md).

## Example

The same edit from the console: `scene_set_trs {"name":"Cube","translation":[0,1,0]}`.

## Limitations

Effects are not edited in the inspector but in the **Effects** tab ([user guide](user-guide.md#effects-tab)); the
console tools `scene_set_material`, `scene_set_texture`, `scene_set_effect` and `scene_set_effect_param` do the same ([Materials](materials.md)).

## Related systems

[Scene editor](scene-editor.md) · [Automation](automation.md)

## Source / Implementation

`tools/editor/editor_app.cpp`, `include/fuhglgraphics/command/scene_editor.hpp`.
