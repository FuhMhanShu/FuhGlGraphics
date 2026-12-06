# Temporal effects

Everything that accumulates information across frames or across resolutions: TAA, upscaling and the
shared temporal state. *(History: G3, 16c.)*

## Why does it exist?

TAA removes shimmering on a deferred pipeline without MSAA's memory cost, and an upscaler lets the
whole HDR chain run at a fraction of the output resolution.

## How it works

- **TAA** (`Effect::Taa`): the projection is jittered with a Halton(2,3) sequence
  (`taaJitterNdc(frameIndex, w, h)`, pure and unit-tested); the resolve pass reprojects the history
  with the motion-vector attachment and blends (`taaBlend`, default 0.1). Moving objects need correct
  motion vectors from the G-buffer pass.
- **Upscaling** (`Effect::Upscale`): with `setRenderScale(s)`, `s < 1`, the HDR chain runs at the
  internal resolution; an FSR1-style EASU + RCAS pass (`upscaleSharpness`) brings it to the output
  size after TAA. Depth of field, chromatic aberration and tonemap run at output resolution.
- **`render::TemporalHistory`** is the shared state: frame counter, previous view-projection, reset
  reasons and **automatic camera-cut detection**, so history is dropped instead of ghosting.
  Today only TAA keeps history; SSR, volumetrics and AO are stateless and can adopt
  `renderer.temporal()` when they gain accumulation.
- The history texture `taa` is a feedback resource of the render graph.

## Usage

```cpp
renderer.setRenderScale(0.6f);                       // internal 60 %
renderer.setEffectEnabled(render::Effect::Taa, true);
scene.root().effects.params.taaBlend = 0.08f;        // less history = less ghosting
scene.root().effects.params.upscaleSharpness = 0.6f;
```

## Example

`fuhglgraphics_screenshot --scale 0.6` vs. `--no-taa` — see
[G3](../en/tutorials/g3_deferred_renderer.md) ([upscaled shot](../images/g3_deferred_upscale_0.6.png)).

## Performance considerations

Render scale is the biggest single lever (cost ≈ scale²). TAA is one pass plus a history copy.

## Limitations

FSR *1* is spatial: it cannot add detail the internal resolution lacks. A detected camera cut
resets the history.

## Related systems

[Post-processing](post-processing.md) · [Deferred renderer](deferred-renderer.md)

## Source / Implementation

`include/fuhglgraphics/render/temporal.hpp`, `render/effects.hpp` (`taaJitterNdc`),
`shaders/deferred/taa.frag`, `upscale.frag`, `tests/test_temporal.cpp`.
