# Post-processing

Everything after lighting that works on the whole image: bloom, lens effects, depth of field,
tonemapping, stylisation and your own passes. *(History: G10, G17, G23, G30, G32, G40.)*

![Bloom on](../images/g17_bloom_on.png)

## Why does it exist?

The HDR image is not what a display can show. These passes bring it into range and add the optical
character of a camera — and a custom-pass hook lets applications add their own look without touching
the renderer.

## How it works

Order: `bloom → flare → taa → [exposure] → upscale → ca → dof → tonemap → [custom] → comic → present`
([full graph](deferred-renderer.md)).

| Pass | Effect | What it does | Main parameters |
| --- | --- | --- | --- |
| bloom (G17) | `Bloom` | bright-pass above a threshold + blur + add | `bloomThreshold`, `bloomStrength`, `bloomRadius` |
| flare (G30) | `LensFlare`, `Anamorphic` | glow + ghosts + streak around the sun; wide horizontal streaks from the bright-pass | `lensFlareStrength`, `anamorphicStrength/Stretch/Threshold` |
| chromatic aberration (G32) | `ChromaticAberration` | radial RGB split | `caStrength` |
| DoF (G10) | `Dof` | hexagonal bokeh kernel, circle of confusion from depth | `dofFocusDist`, `dofStrength`, `dofMaxCoC` |
| exposure (P1) | `AutoExposure` | 1x1 feedback pass: center-weighted log luminance after TAA, adapted over time | `autoExposure.key/minEv/maxEv/speedUp/speedDown` |
| tonemap (G23) | `Tonemap` | exposure (times eye adaptation), then `TonemapOperator` ACES / Reinhard / Uncharted 2 / linear / AgX, gamma | `exposure`, operator |
| vignette, grain (P1) | `Vignette`, `FilmGrain` | inside the tonemap pass: lens corner falloff (HDR), film grain (display space) | `cameraLook.vignette`, `cameraLook.grain` |
| comic (G40) | `ComicLook` | posterised colours + Sobel ink edges from the G-buffer | — |
| debug HUD (G10) | `DebugHud` | fps, frame time, effect toggles (drawn after the graph) | — |

CPU twins of the tonemap operators live in `render/tonemap.hpp` (unit-tested).

### Custom post passes (G40)

`DeferredRenderer::addPostPass(PostPass)` appends a pass after the tonemap: you name the pass, list its
input resources (the placeholder `"@chain"` resolves to the previous enabled pass's output), name an
owned output resource, and supply a draw callback that sets uniforms and calls `drawFs(material, …)`.
`setPostPassEnabled(name, on)` toggles without a rebuild; disabled passes are bypassed. The UI overlay
(`ui::makeOverlayPass`) is such a pass.

## Usage

```cpp
scene.root().effects.enable(render::Effect::Bloom);
scene.root().effects.params.bloomThreshold = 1.5f;
scene.root().effects.params.exposure = 1.1f;

render::DeferredRenderer::PostPass p;
p.name = "vignette";  p.inputs = {"@chain"};  p.output = "vignetteOut";
p.fn = [&](fuhgl::render::RenderGraph::PassContext&) { renderer.drawFs(vignetteMaterial, {}); };
renderer.addPostPass(p);
```

## Example

| Lens flare + anamorphic streaks (G30) | Chromatic aberration (G32) |
| --- | --- |
| ![Lens flare, ghosts and anamorphic streaks into a low sun](../images/postfx_flare.png) | ![Radial R/B split at high-contrast edges](../images/postfx2_ca.png) |
| `fuhglgraphics_postfx_screenshot --prefix postfx` (also `_noflare`, `_hbao`, `_ssao`) | `fuhglgraphics_postfx2_screenshot --prefix postfx2` (also `_ca_off`, `_sss`, `_gi`) |

All post effects with their demos: [tech demos → post-processing](../demos.md#post-processing).

[G17 bloom](../en/tutorials/g17_bloom.md) · [G23 tonemap](../en/tutorials/g23_tonemap.md) ·
[G10 DoF + HUD](../en/tutorials/g10_upgrades.md) · [G40 custom passes](../en/tutorials/g40_custom_post_passes.md).

### Readable figures in the comic look

At game distance the ink lines cover a small figure completely. Give figures their own material IDs and set
`comicFigureFirst/Last` to that range: they keep only `comicFigureInk` of the inner lines, `comicFigureLift` opens
their shadows and `comicFigureRim` draws a light edge around them. The rest of the frame does not change.

## Performance considerations

Bloom and flare run at the internal resolution, DoF/CA/tonemap at output resolution. Disabled passes are
skipped entirely.

## Limitations

New built-in effects are deliberately not planned without a concrete use
([roadmap](../project/roadmap.md)); use a custom pass for application-specific looks.

## Related systems

[Temporal effects](temporal-effects.md) · [Volumetrics](volumetrics.md) · [Deferred renderer](deferred-renderer.md)

## Source / Implementation

`shaders/deferred/` (`bloom.frag`, `flare.frag`, `ca.frag`, `dof.frag`, `tonemap.frag`, `comic.frag`),
`render/tonemap.hpp`, `render/bloom.hpp`, `render/debug_hud.hpp`; tests `test_bloom`, `test_tonemap`, `test_postpass`.
