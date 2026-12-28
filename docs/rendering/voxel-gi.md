# Dynamic global illumination: voxel cone tracing (P7)

`Effect::VoxelGi` ("voxel GI") adds dynamic indirect light. It works like the voxel GI of
large open-world engines, and moving lights, objects and the time of day update it every
frame. It is off by default and needs GL 4.3 (compute shaders, image load/store). It is not
available on the Low tier.

![Voxel GI off (left) and on (right)](../images/p7_voxel_gi_compare.png)

Image: `fuhglgraphics_voxel_gi_screenshot`. With voxel GI on:
- sunlight bounces off the yard into the shaded room;
- the ember lights the walls and the floor around it;
- corners and the space under the roof see less sky.

## How it works

Every frame, around the camera:

1. **Voxelize:** the draw items are rasterized three times (along x, y and z, no depth test)
   into a `resolution`³ grid of `extent` metres. Each fragment stores albedo, normal and
   emission into its voxel.
2. **Inject light** (compute): each filled voxel gets its outgoing radiance from:
   - direct light from up to 16 scene lights; the CSM light is shadowed by the cascaded shadow
     map, so `enableCsmShadows` matters here;
   - its emission;
   - the scene ambient, weighted by how open the voxel is;
   - `bounce` × the indirect light of the previous frame. Light therefore bounces many times
     over a few frames.

   The radiance volume is RGBA16F, premultiplied by coverage. Its mip chain gives the cone
   footprints.
3. **Cone trace** (lighting pass): 6 diffuse cones per pixel, one along the normal and five at
   60°, weighted cosine-correctly so the weights sum to π.
   - The cones give bounce light (rgb) and occlusion (a).
   - Occlusion darkens the ambient / sky light in rooms, under roofs and in alleys.
   - The bounce adds `albedo / π · E`.
   - An optional glossy cone along the reflection vector adds indirect reflections (`specular`).

Only items that touch the volume are voxelized. The grid snaps to whole voxels as the camera moves, so it does not swim. It fades out over
the outer 20 % of the volume. Outside the volume, the frame shades as without the effect.
Switching the effect off gives a frame identical to one without it.

## Settings (`DeferredRenderer::voxelGi`, `render::VoxelGiSettings`)

| Field | Default | Meaning |
| --- | --- | --- |
| `resolution` | 64 | voxels per axis (power of two) |
| `extent` | 40 | edge length of the volume around the camera [m] |
| `intensity` | 1 | bounce light scale |
| `occlusion` | 0.85 | how strongly voxel occlusion darkens the ambient |
| `bounce` | 0.8 | share of the previous frame's indirect light that is injected again |
| `specular` | 0.5 | glossy cone strength (0 = off) |
| `coneAperture` | 0.577 | tan of the diffuse cone half angle |
| `maxDistance` | 0.5 | cone length as a fraction of `extent` |
| `normalOffset` | 1.5 | cone start offset along the normal [voxels] |
| `ambientInject` | 1 | scene ambient that lights the voxels (sky bounce) |
| `followCamera`, `center` | true | volume around the camera; false = around `center`, for a camera high above the scene (the point it looks at) |
| `updateInterval` | 1 | voxelize every N frames; light injection still runs every frame |

## Limits

- At most 16 lights: the sun, lights without a range, then the nearest to the volume.
- Instance batches (vegetation) and GPU-skinned items are not voxelized. They still receive
  GI, but they do not block or bounce it.
- One volume, no cascades. Voxels are `extent / resolution` big (0.6 m by default), so small
  objects disappear.
- The texture unit is 30. Where the fragment stage has fewer units, the effect stays off in the
  lighting pass.

## Code

- `render/voxel_gi.hpp`, `src/render/voxel_gi.cpp`:
  - `VoxelGi` (GL);
  - CPU twins `voxelGridAround`, `voxelIndex`, `voxelDiffuseCones`, `voxelAccumulate`,
    `voxelConeSchedule`, `voxelConeLod` and `voxelEdgeFade`.
- Shaders:
  - `deferred/voxelize.vert` / `voxelize.frag`;
  - `deferred/voxel_clear.comp`, `deferred/voxel_inject.comp`;
  - `deferred/lighting/voxel_gi.glsl` (cone tracing, shared by lighting and injection);
  - `applyVoxelGi()` in `lighting/pbr.glsl`.

## Tests

- `test_voxel_gi.cpp` (unit): grid snapping and lookup, cone set (weights sum to π,
  symmetry), compositing, schedule / mip selection, edge fade, effect registry.
- `fuhglgraphics_gl_smoke_voxel_gi` (GL 4.3):
  - the frame changes, and the bounce on a box beside a sunlit red wall is red-dominant;
  - the ground under a low table gets darker;
  - switching off reproduces the baseline frame exactly;
  - no GL error is left over.
