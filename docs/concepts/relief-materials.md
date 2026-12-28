# Relief materials

Joints, grain, straw and ruts belong into textures, not into the mesh. This page shows how a model without
textures gets relief, and which finished surfaces exist.

## Models with vertex colours

`procedural/detail_materials.hpp` holds neutral materials in one atlas: planks, timber, bark, thatch, hay,
rock, iron, cloth, skin, leaves, soil, masonry, rags, decay, leather, fur, wool, feathers, scales, horn
and brass, plus plain and glow. The vertex colour tints them.

```cpp
std::vector<fuhgl::render::MeshData> frames{mesh};
procedural::projectDetail(frames, {{{0.40f, 0.25f, 0.12f}, procedural::DetailMaterial::Timber},
                                   {{0.60f, 0.60f, 0.58f}, procedural::DetailMaterial::Rock}});
const auto atlas = procedural::makeDetailAtlas(256);   // upload albedo, height, normal; GL_TEXTURE_MAX_LEVEL 4
renderer.detailAtlasMaterialId = 23;                   // items with this material ID use the atlas
entry.materialId = 23;
entry.albedo = Vec3{1.f, 1.f, 1.f} * (1.f / procedural::kDetailBrightness);
```

Every triangle takes the closest matching material. Frames with the same topology share coordinates from the
first pose, so the relief sticks to the surface. If topology differs, each frame is projected separately
using the existing single-mesh path instead of silently abandoning the clip. This fallback may cause some
texture movement when the mesh is regenerated. The triangle count does not change, and a model stays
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
- The atlas now has 25 cells (5 × 5), 23 occupied; existing material IDs are unchanged. At 256 pixels per cell it is 1280 × 1280 instead of 1024 × 1024 (56.25% more texels). The renderer selects roughness and metallic values for iron and the seven new cells in the existing PBR path.
- Relief needs the deferred renderer. The atlas UVs are wrong for other renderers, use the plain vertex colours there.

Related: [Materials](materials.md), [PBR](../rendering/pbr.md), source `src/procedural/detail_materials.cpp`,
`shaders/deferred/gbuffer.frag`, test `tests/test_detail_materials.cpp`.

## Provenance and verification

Routine extension of existing material slots, periodic grain/noise/cells, CPU bake, single-frame projection
and existing PBR scalar values; no new rendering or texture-generation method, imported textures,
third-party code or dependencies. The independently generated frames test verifies material ID and index
count for both topologies, and the atlas test checks all cells. GPU visual acceptance and frame time on
older hardware remain open; this is not a legal clearance.
