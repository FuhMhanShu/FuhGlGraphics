# Relief materials

Joints, grain, straw and ruts belong into textures, not into the mesh. This page shows how a model without
textures gets relief, and which finished surfaces exist.

## Models with vertex colours

`procedural/detail_materials.hpp` holds twelve neutral materials in one atlas: planks, timber, bark, thatch, hay,
rock, iron, cloth, skin, leaves, soil, masonry. The vertex colour tints them.

```cpp
std::vector<fuhgl::render::MeshData> frames{mesh};
procedural::projectDetail(frames, {{{0.40f, 0.25f, 0.12f}, procedural::DetailMaterial::Timber},
                                   {{0.60f, 0.60f, 0.58f}, procedural::DetailMaterial::Rock}});
const auto atlas = procedural::makeDetailAtlas(256);   // upload albedo, height, normal; GL_TEXTURE_MAX_LEVEL 4
renderer.detailAtlasMaterialId = 23;                   // items with this material ID use the atlas
entry.materialId = 23;
entry.albedo = Vec3{1.f, 1.f, 1.f} * (1.f / procedural::kDetailBrightness);
```

Every triangle takes the material whose colour is closest; brightness counts little. All frames of an animation
share the coordinates, so the relief sticks to the surface. The triangle count does not change, and a model stays
one draw call however many materials it has.

`DetailMaterial::Glow` has no relief: it shines in its vertex colour, `DeferredRenderer::detailGlow` sets how strongly.

## Finished surfaces

| Function | Surface | UV |
| --- | --- | --- |
| `makeTrackTextures()` | dirt track: ruts, stones, grass on the crown | u 0..1 across, v along, 4 m per tile |
| `makeCropRowTextures()` | rows of a field | u four rows, v 2.4 m |
| `makeTurfTextures()` | meadow for terrain | 3 m per tile |
| `makeBeamTextures()` | flat beams with rounded edges | u 1.6 m along, v 0..1 across |

`WorldGenParams::flatBeams` builds half-timbered houses with such beams: one face per beam instead of a box.

## Limits

- Parallax mapping does not change silhouettes: what stands out against the sky needs triangles.
- The atlas has 16 cells, two of them are free.
- Relief needs the deferred renderer. The atlas UVs are wrong for other renderers, use the plain vertex colours there.

Related: [Materials](materials.md), [PBR](../rendering/pbr.md), source `src/procedural/detail_materials.cpp`,
`shaders/deferred/gbuffer.frag`, test `tests/test_detail_materials.cpp`.
