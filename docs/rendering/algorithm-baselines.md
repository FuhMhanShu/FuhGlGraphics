# Rendering algorithm baselines

This page records the actual rendering variants in FuhGlGraphics, their technical
background and the regression checks that preserve their behaviour. Baseline reviewed
on 2026-12-28 at commit `c49cdbaafdca0d4e7357d73e48edc172e307868b`.
The corresponding shader sources and voxel implementation are identical at the
graphics revision `c9045f53c4ee466ff6e32e5e88fa5a6e84570dbc` used by FuhGameEngine.

## Voxel global illumination

- [Voxel GI](voxel-gi.md): a regular 3D texture grid around the camera or a given
  point (`followCamera`, `center`), not a sparse scene hierarchy. The placement changes
  only the origin of the grid, not its representation. Items outside are skipped by their
  bounding sphere, at most 16 lights are injected (`voxelLights`). Geometry is rasterized along three axes. Surface attributes
  (albedo, normals and emission) are stored in the grid.
- The compute pass injects direct lighting and optionally samples the previous
  radiance volume for another bounce. Mipmaps are built for the radiance texture.
- The lighting shader samples the volume along cone axes; the footprint determines
  mip level. Six diffuse cones and an optional specular cone approximate indirect
  light. The cone step schedule depends on the voxel size and aperture.
- Sources: `src/render/voxel_gi.cpp`, `shaders/deferred/voxelize.frag`,
  `shaders/deferred/voxel_inject.comp`, `shaders/deferred/lighting/voxel_gi.glsl`.
- Tests: `tests/test_voxel_gi.cpp` (grid, mips, cone schedule including scale
  invariance), `tests/gl_smoke_voxel_gi.cpp` (rendered indirect colour bounce).
  Existing effect gating, capability checks and default settings are unchanged.

Technical background: Crassin et al., *Interactive Indirect Illumination Using
Voxel Cone Tracing* (2011, [publication](https://research.nvidia.com/publication/2011-09_interactive-indirect-illumination-using-voxel-cone-tracing)).
The publication describes an octree representation; this renderer uses a dense texture
volume instead. A cone-tracing reference is not a dependency or a source-code import.

## Horizon-based ambient occlusion

- The [deferred renderer](deferred-renderer.md) samples screen-space depth along
  tangent directions. Each direction keeps a maximum horizon proxy with a smooth
  distance fade. Directional contributions are averaged and shaped by a power.
- The CPU mirror in `include/fuhglgraphics/render/hbao.hpp` documents the
  approximation in `shaders/deferred/hbao.frag`.
- Tests: `tests/test_hbao.cpp` (near occluders, distance fade, sample ordering and
  duplicate samples), `tests/gl_smoke_hbao.cpp` (occlusion darkens rendered geometry).
  The existing SSAO path is available as a separate effect.

Technical background: Bavoil, Sainz and Dimitrov, *Image-Space Horizon-Based Ambient
Occlusion* (2008).

## Temporal anti-aliasing

- [Temporal effects](temporal-effects.md): reproject one previous resolved frame
  using the motion texture. Compute componentwise minimum and maximum from **all**
  nine current-frame RGB samples in a 3×3 neighbourhood. Clamp history to these
  bounds and blend with the current sample. Moving outlines can increase the
  current-frame weight. History reset uses the current image.
- No sample rejection or variance-based envelope, and no separate short and
  long history accumulation, are part of this resolve.
- Source: `shaders/deferred/taa.frag`. Tests: `tests/test_temporal.cpp` and
  `tests/gl_smoke_temporal.cpp`. The latter checks the real embedded resolve
  shader against a deliberately skewed neighbourhood, including extrema, weight,
  reset and moving-outline behaviour, as well as camera-cut handling.

Technical background: Karis, *High Quality Temporal Supersampling* (2014);
Yang, Liu and Salvi, *A Survey of Temporal Antialiasing Techniques* (2020,
[DOI](https://doi.org/10.1111/cgf.14018)).

## Maintenance and distribution

These are descriptions of the existing implementations, not new rendering
features or dependencies. The cited literature is background, not a claim that
code was copied from it or that a citation grants any rights.

Keep regression fixtures up to date if the algorithms change. In particular,
changes to the volume representation, horizon estimator, history model or the
neighbourhood envelope require a new technical and rights review according to
[AGENTS.md](../../AGENTS.md). The release review of actual distributed binaries,
embedded shaders, versions and target markets remains open; this page is not
a freedom-to-operate opinion or commercial release approval.
