# Base human: one mesh and skeleton for every figure

The generators in [Characters](characters.md) mesh each figure anew, so vertices and UVs differ from figure to
figure. `character::HumanBase` is the counterpart for figures that must share animations, clothes and texture
masks: one vertex order, one set of UVs, one skeleton.

![Dressed figures of the same mesh](../images/human_base_people.png)

## Use

```cpp
character::HumanBase base;
std::string err;
if (!character::loadHumanBase("base_human.glb", base, &err)) { /* err names the problem */ }

character::HumanFigure figure;                                      // once per figure
character::buildHumanFigure(base, {{"Female", 1.f}, {"HeightHigh", 0.3f}},
                            {"underwear.bottom", "underwear.top", "hair.long", "top.shirt", "bottom.trousers", "shoes.boots"},
                            /*finest level*/ 1, figure, &err);

character::HumanLook look;                                          // skin picture, once per figure
look.skinTone = 0.2f; look.freckles = 0.5f;
std::vector<std::uint8_t> skin;
character::paintHumanSkin(base, look, 1024, skin, &err);

anim::GpuSkinner skinner;
skinner.create(figure.mesh, figure.skin);

std::vector<fuhgl::math::Mat4> palette;                             // every frame
character::humanPalette(base, figure.joints, localRotations, palette);
skinner.uploadPalette(palette);
int level = character::selectHumanLevel(base, character::HumanQuality::Medium, distance);
// draw figure.levels[level - finest].parts with render::SkinnedForwardPass (after ForwardRenderer::render())
```

`examples/human_screenshot` shows which settings fit which material.

The same skinner works in the G-buffer pass through `MeshEntry::gpuSkin`.

## Pieces

Body, eyes, mouth, each hairstyle and each garment are *pieces* of one mesh. A figure only gets the vertices of what it
wears. Skin below clothes is left out (`HumanPart::hiddenBy`), so it cannot poke through and costs nothing.

`SkinnedPart::bump` reads the alpha of the colour picture as height: folds and pores without tangents or a second
texture. With `alphaCutoff` alpha is coverage instead (strands of hair).

## File layout

A GLB with one skin and one mesh with one primitive that holds the vertices of all pieces. `mesh.extras.levels`, finest
first, lists the index ranges:

```json
{"name": "high", "parts": [{"piece": "skin", "material": 0, "first": 0, "count": 600, "hiddenBy": ["top.shirt"]}]}
```

Bind rotations are identity, parents come before children. Morph targets are named in `mesh.extras.targetNames`, body
shapes first; they only need positions, normals are computed when a figure is shaped. `asset.extras.bodyShapes` is their
number and `asset.extras.jointShapes[name]` what each of them adds to the joints. The pictures `skin_masks` (lips, brows,
beard, scalp), `skin_surface` (openness, flush, lashes) and `eyes` are found by name. `loadHumanBase` refuses anything else.

The model is not in this repository. FuhGameEngine ships `assets/human/base_human.glb` and the script that bakes it.

## Limits

- `SkinnedForwardPass`: one directional light, no shadows cast or received.
- Clothes follow the bones, they are not simulated: in a wide stride a long skirt can cut into the thigh.
- Weights of shapes are limited to -1..2; far outside 0..1 the body looks wrong.
- Linear blend skinning: strongly twisted joints lose volume. The dual quaternion path of `character/` needs GL 4.3.

## Technique review

Not subject to a new patent search: linear blend skinning with a matrix palette, linear morph targets and level of
detail by index lists are long-established standard methods and were in use here already (G6, G14, F41). What changed is
the buffer type and the file layout. The same holds for bump mapping from screen-space differences, alpha testing and value
noise. This is a technical note, not a legal clearance.

## Check

`test_human_base` (loader, shapes, pieces, skin picture, palette, levels), `gl_smoke_skinned_forward` (GPU equals CPU skinning with 256
joints, also on a GL 3.1 context), `fuhglgraphics_human_screenshot base_human.glb PREFIX` for pictures and `--bench`
for frame times.
