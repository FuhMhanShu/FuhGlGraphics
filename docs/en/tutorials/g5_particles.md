# Tutorial G5 — GPU particles (`fuhglgraphics::particles::ParticleSystem`)

> 🇩🇪 **Deutsche Version:** [docs/de/tutorials/g5_particles.md](../../de/tutorials/g5_particles.md)

**Goal:** a GPU particle system on FuhGLCore's compute pattern (like `GpuCuller`, F34):
emitter + integrate compute shaders over an SSBO, rendered as instanced camera-facing
billboards through the G3 deferred renderer's "particles" post pass — with a CPU fallback
on GL 3.3–4.2.

## Design

- `particles::EmitterConfig` — position, direction, speed/spread cone, rate (particles/s),
  lifetime, size + growth, color/alpha, gravity, wind, drag, seed, blend mode
  (additive for sparks/fire, alpha for smoke).
- `particles::ParticleSystem` (PIMPL, movable). `create(maxParticles, cfg)` needs a current
  GL context: on **GL >= 4.3** (`system.gpu() == true`) it builds one SSBO of particle structs
  (`vec4 pos+size, vel+life, color+alpha, maxLife+seed`), an atomic-counter buffer, the
  emit/integrate compute shaders and an instanced-billboard program — the SSBO is at the
  same time the divisor-1 instance-attribute buffer (locations 4..7), exactly like
  `GpuCuller`. On **GL 3.3–4.2** the identical math runs on the CPU (`particles::CpuSim`,
  pure and unit-tested) and alive particles are streamed into a dynamic VBO per frame.
- `update(dt)` emits (fractional rate accumulator) and integrates (gravity/wind/drag/aging,
  size growth). `aliveCount()` is exact on CPU and read back from the GPU atomic alive
  counter.
- Rendering: the G3 `DeferredRenderer` gained a **"particles" post pass** between lighting
  and TAA (graph resource `hdr` → `hdrP`): a copy of the HDR image, then each system's
  billboards blended (ONE,ONE additive or SRC_ALPHA) with a radial falloff, a life fade and
  a **soft-particle depth fade** against the G-buffer depth (`uSceneDepth`). Toggle with
  `render::Effect::Particles`.

## Code (as a G9 component)

```cpp
#include <fuhglgraphics/graphics.hpp>

fuhglgraphics::scene::Scene scene;
auto& em = scene.root().createChild("fire").attach<fuhglgraphics::scene::ParticleEmitterComponent>();
em.config.position = {0.f, 0.35f, 0.f};
em.config.direction = {0.f, 1.f, 0.f};
em.config.speed = 1.6f;  em.config.rate = 350.f;   // embers/s
em.config.lifetime = 0.9f; em.config.size = 0.07f;
em.config.color = {1.0f, 0.55f, 0.15f};
em.config.blend = fuhglgraphics::particles::BlendMode::Additive;
em.system.create(8192, em.config);          // needs a current GL context (GPU on >= 4.3)

// per frame:
scene::FrameData frame;
scene.fillFrame(frame, nullptr, 1280, 720); // collects em.system into frame.particleSystems
frame.effects.enable(fuhglgraphics::render::Effect::Particles);
frame.effects.applyTo(renderer);
for (auto& c : scene.root().children())
    if (auto* e = c->find<fuhglgraphics::scene::ParticleEmitterComponent>())
        e->system.update(dt);
renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems);
```

## Forward renderer (GameEngine / custom viewports)

The same particle system can be drawn without a DeferredRenderer.
`particles::drawForwardParticles` uses a variant of the existing billboard
shader without a G-buffer depth sampler. This is especially important on
WebGL 2: sampling a depth texture attached to the active draw target would
create a feedback loop.

```cpp
// Each frame: opaque objects first, then particles, then HUD.
// Bind a color/depth framebuffer and set its viewport first.
renderer.render(camera, items, width, height);
// With an owned renderer target: renderer.target()->bind();
particles::drawForwardParticles(camera, float(width) / height, {&fire, &smoke});
```

The function does not simulate particles (continue calling
`system.update(dt)`) or bind framebuffers. It draws additive fire/sparks
and alpha smoke with hardware depth testing, but no depth writes. It
restores program, VAO, blending, depth and culling state. Alpha emitters
are drawn in caller order, without per-particle sorting. The soft-particle
intersection fade remains specific to the deferred path. The forward
pass targets direct color/depth rendering without HDR post composition;
HDR/bloom integration is a separate step.

`gl_smoke_forward_particles` checks both blend modes, occlusion by actual
opaque geometry, state restoration and a depth texture attached to the
render target. Export a real framebuffer image:

```bash
cmake --build build --target fuhglgraphics_gl_smoke_forward_particles
FUHGL_BACKEND=surfaceless FUHGL_FORWARD_PARTICLE_SCREENSHOT=forward_particles.png \
  ./build/tests/fuhglgraphics_gl_smoke_forward_particles
```

Actual framebuffer captures of the forward smoke test (Mesa GL 4.5
compute and GL 3.3 CPU fallback; also tested on OpenGL ES).
This simple test scene verifies rendering rather than a finished spell design.

![Forward fire and alpha smoke, GPU](../../images/g5_forward_particles.png)

![Forward fire and alpha smoke, CPU fallback](../../images/g5_forward_particles_cpu.png)

CI uploads this screenshot from the `gl-smoke` job as
`forward-particle-review`. The same test is registered in the WebGL smoke
suite.

## Reusing an emitter's resources

Keep stopped particle systems in a small pool **owned by the rendering context**.
The next effect of the same capacity and backend can call `reset(newConfig)`
instead of compiling both billboard variants and allocating buffers again:

```cpp
// With the original GL context current:
if (system.reset(newConfig)) {
    system.update(1.f / 60.f); // starts from an empty, deterministic simulation
}
```

`reset` clears every GPU or CPU instance slot, both GPU counters, CPU particles
and upload staging, fractional births, time and random state. It preserves the
shader programs, VAOs, allocated buffers and capacity; `setEmitter` instead
changes the configuration of an ongoing simulation. A failed reset must not be
drawn or returned to the pool. Release pooled systems before destroying the
context; never share them process-wide or across unrelated GL contexts.

The capacity is between 1 and `maxParticleCapacity` (1,048,576 slots, 64 MiB
of particle attributes). CPU emission drops excess births when the budget is
full and the compute path recycles occupied slots with an exact alive count.
Both bound work per step and drop excess whole births rather than accumulating
a backlog. CPU instance uploads reuse their allocated storage. The total
number and capacity of idle systems is up to the consumer (no global cache).

The following are real forward-test framebuffer captures **after resetting a
used smoke system and replaying the fire configuration**. The test compares
the empty reset against the opaque background and the replay against a fresh
system, and verifies bounded emission and expiration. Capture via
`FUHGL_PARTICLE_REUSE_SCREENSHOT=reuse.png`.

![Reused system, compute path GL 4.5](../../images/g5_particle_reuse.png)

![Reused system, CPU path GL 3.3](../../images/g5_particle_reuse_cpu.png)

## Size over particle lifetime

`sizeOverLife` is a validated, optional visual multiplier on the current
billboard size (including the existing `grow` term). The time is the
individual particle's age divided by its actual randomized lifetime, not the
emitter's clock. For example, start small, reach full size halfway through
life, then shrink:

```cpp
// EmitterConfig cfg; ParticleSystem system; (created in the owning context)
if (cfg.sizeOverLife.setKeys({{0.f, 0.1f}, {0.5f, 1.f}, {1.f, 0.f}})) {
    system.setEmitter(cfg);
}
```

The optional curve accepts 2–16 finite pairs in [0,1], with strictly
increasing progress and endpoints at 0 and 1. Invalid replacements leave the
old curve intact; `setKeys({})` restores the default multiplier 1. A zero
factor hides a particle without killing it. The streak width is scaled, not its
velocity-derived exposure length (zero hides the entire streak). Color,
lifetime, emission, seeds and integration are unchanged. `setEmitter`
changes current and future particles without restarting; `reset` installs
the supplied curve without retaining the previous one. The shared billboard
vertex shader evaluates it in both forward and deferred rendering from the
existing CPU/GPU instance attributes, without increasing the particle buffer.

The real forward framebuffer smoke compares a single particle at different
ages and the same simulation with and without size scaling; it captures
`FUHGL_PARTICLE_SIZE_SCREENSHOT` and
`FUHGL_PARTICLE_SIZE_FULL_SCREENSHOT`. The deferred smoke also checks hiding
and restoring the original image, and the unit tests check bounds, invalid
updates, interpolation and unchanged simulation. The following original framebuffer captures are from the successful
`gl-smoke` job in [CI run 51932304306](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/51932304306)
(code commit `589a1ba`, artifact `forward-particle-review`). Each pair shows
the same single particle at the same age with a linear 0-to-1 size curve
and with the default full size. The opaque scene is unchanged.

| Backend | Size curve | Full size |
| --- | --- | --- |
| GL 4.5 / GPU | ![GPU: size curve](../../images/g5_size_curve_gpu.png) | ![GPU: full size](../../images/g5_size_full_gpu.png) |
| GL 3.3 / CPU | ![CPU: size curve](../../images/g5_size_curve_cpu.png) | ![CPU: full size](../../images/g5_size_full_cpu.png) |

## Opacity over particle lifetime

`alphaOverLife` uses the same bounded `ParticleLifetimeCurve` as size, but
multiplies the alpha stored at birth rather than the billboard dimensions.
For example, fade in and then out:

```cpp
// EmitterConfig cfg; ParticleSystem system; (created in the owning context)
if (cfg.alphaOverLife.setKeys({{0.f, 0.f}, {0.25f, 1.f}, {1.f, 0.f}})) {
    system.setEmitter(cfg);
}
```

The two curves are independent. Alpha accepts 2–16 normalized, finite keys
with strictly increasing ages and endpoints 0 and 1; an empty curve
restores the factor 1. Invalid replacements preserve the previous curve.
A zero alpha factor hides a particle without killing it. This applies to
both additive and alpha blending, including streaks, flames, thermal embers
and the heated cloud mode. Existing life, depth and distance fades still
apply; cloud density, heat, tint and all simulation state are unchanged.
`setEmitter` updates the visual factor of existing particles without a
restart, and `reset` installs the supplied curve for the new simulation.
The forward and deferred billboard share the same age sampler for both
CPU- and GPU-generated particle data, with no additional particle buffer.

The real forward smoke compares the same live particle at different ages
and same-age full, reduced and zero alpha in six shading/blending modes.
It also checks cleared curves and deterministic reset/replay. The deferred
smoke checks hidden/visible/restore frames with the alpha curve. The unit
tests check independent curves, validation and unchanged CPU simulation.

The following original framebuffer captures are from the successful
`gl-smoke` job in [CI run 52015202833](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/52015202833)
(code commit `4611934`, artifact `forward-particle-review`).
Each pair shows the same live particle at the same age with a factor of
0.5 and with full opacity. The opaque scene is unchanged. The two paths
produce pixel-identical captures in this test.

| Backend | Half opacity | Full opacity |
| --- | --- | --- |
| GL 4.5 / GPU | ![GPU: half opacity](../../images/g5_alpha_curve_gpu.png) | ![GPU: full opacity](../../images/g5_alpha_full_gpu.png) |
| GL 3.3 / CPU | ![CPU: half opacity](../../images/g5_alpha_curve_cpu.png) | ![CPU: full opacity](../../images/g5_alpha_full_cpu.png) |

## RGB color over particle lifetime

The optional `EmitterConfig::colorOverLife` curve multiplies the
shaded particle color per channel by [red, green, blue]. It interpolates
linearly over each individual particle's normalized age (0 at birth,
1 at expiry), independently of the size and opacity curves.

```cpp
// White birth tint: the multipliers tint it over time.
cfg.color = {1.f, 1.f, 1.f};
const bool valid = cfg.colorOverLife.setKeys({
    {0.f,  {1.f, 0.25f, 0.f}},
    {0.5f, {0.2f, 0.7f, 1.f}},
    {1.f,  {0.2f, 0.2f, 0.2f}}
});
if (valid) system.setEmitter(cfg);
```

Use 2 to 16 keys with strictly increasing times, endpoints 0 and 1,
and finite RGB factors between 0 and 1. An empty curve is neutral
(1, 1, 1); invalid replacement preserves the previous curve.
Factors can attenuate the calculated color, not amplify it.
Black adds no RGB light in additive blending; in alpha blending,
black can darken the background. Use the independent opacity
curve for fading out.

The multiplier is applied after legacy shading (including flames,
heated clouds and thermal embers), before blending with the scene.
It does not alter temperature, opacity, size, lifetime or simulation.
`setEmitter` updates already-live particles; `reset` adopts the new
curve. Forward/deferred and CPU/GPU use a shared shader without
additional instance buffers.

Unit tests exercise validation, interpolation and unchanged simulation.
Forward and deferred smokes compare actual framebuffers, including
seven shading modes, independent RGB/alpha behavior and replay.
The following original captures (480 × 320) are from successful
[CI run 52053916142](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/52053916142)
(code commit `73d5434`, artifact `forward-particle-review`).
At identical particle ages the factors reduce only the red channel
in 2780 pixels; green and blue remain byte-identical.
CPU and GPU captures are byte-identical for each comparison.

| Path | Neutral | RGB curve |
| --- | --- | --- |
| CPU | ![Neutral](../../images/g5_color_full_cpu.png) | ![Reduced red](../../images/g5_color_curve_cpu.png) |
| GPU | ![Neutral](../../images/g5_color_full_gpu.png) | ![Reduced red](../../images/g5_color_curve_gpu.png) |

## One-shot spawn bursts

Use an explicit integer count instead of briefly increasing the emitter's
rate. A burst is an additional birth request for exactly one simulation tick:

```cpp
EmitterConfig config;
config.rate = 0.f; // no continuous births
ParticleSystem system;
// In the owning current GL context:
if (system.create(256, config)) {
    system.update(1.f / 60.f, 24); // 24 births, then integrate
    system.update(1.f / 60.f);     // only aging/motion, no new births
}
```

A positive burst can accompany the normal rate, whose fractional accumulator
is preserved. A zero or negative count adds no births. An invalid/nonpositive
time step adds none and is not queued. An invalid lifetime prevents births,
but a valid positive step still ages existing particles. Rate and burst
together are capped by capacity; on CPU excess births are dropped when
slots are occupied, on GPU existing slots may be recycled. There is no
backlog; living counts can be smaller than requested when particles expire
during that same step. No new shaders, buffers, or second renderer.

The forward smoke tests the same zero-rate emitter before a burst and after
32 births, deterministic replay, capacity and expiry on both paths.
Original 480 × 320 framebuffers from the
[successful CI run](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/52098215646)
show the same scene with a quiet emitter and the visible particle cloud after
one burst (CPU: 2558, GPU: 2520 changed pixels).

| Path | Before the burst (rate 0) | After 32 births |
| --- | --- | --- |
| CPU | ![Quiet CPU emitter](../../images/g5_burst_quiet_cpu.png) | ![CPU burst](../../images/g5_burst_cpu.png) |
| GPU | ![Quiet GPU emitter](../../images/g5_burst_quiet_gpu.png) | ![GPU burst](../../images/g5_burst_gpu.png) |

## Optional billboard texture

A complete caller-owned 2D RGBA8 texture can modulate the existing billboard:
`system.setSpriteTexture(&texture)` returns false for an invalid texture or
shader creation failure. Use the existing asset/texture upload path. The
texture must outlive the selection in the same current context, and may not
be a draw-target attachment. Set `nullptr` to clear it. A reset also clears the
selection, but retains lazily created programs for reuse.

The shared shader maps existing billboard coordinates from [-1,1] to [0,1].
Straight RGB and alpha multiply the legacy shade and opacity before blending,
including flame, streak and cloud modes. White is neutral, transparent pixels
hide the sprite without changing its lifetime or emission. The radial or
procedural shape remains; this is not an atlas, flipbook, or material system.
The untextured variants have no additional active sampler. Forward and
deferred tests compare actual pixels, including transparent/white and a
self-generated split texture; drawPass restores the active unit and binding.

This is conventional UV/RGBA texture modulation in the existing renderer
(no new technical method, external assets or dependencies).

Actual forward framebuffer captures from the CI particle smoke (480 × 320).
The self-generated split texture tints one half green and makes the other
transparent; the untextured reference is unchanged. CPU (GL 3.3) and GPU
(GL 4.5) captures are byte-identical for each setting. The split texture
changes 2,780 pixels in each comparison; no simulation change is required.

| Backend | Without sprite texture | With split sprite texture |
| --- | --- | --- |
| CPU | ![Untextured CPU sprite](../../images/g5_texture_full_cpu.png) | ![Textured CPU sprite](../../images/g5_texture_cpu.png) |
| GPU | ![Untextured GPU sprite](../../images/g5_texture_full_gpu.png) | ![Textured GPU sprite](../../images/g5_texture_gpu.png) |

## Trails and beams (ribbons)

For a continuous unlit strip, use `fuhglgraphics::render::RibbonRenderer`
rather than spawning many streak particles. Two path points form a beam;
a path of up to 128 points forms a bent trail. The application supplies world
positions, full widths and straight RGBA per point (all color channels in
0..1). The CPU builds a shared-vertex strip with a soft transverse edge; a
fixed-sized VBO is reused for every draw. There is no trail history or
particle simulation in this reusable drawing primitive.

```cpp
#include <fuhglgraphics/render/ribbon.hpp>
using namespace fuhglgraphics::render;
RibbonRenderer ribbons; // create once with the owning GL context current
if (!ribbons.create()) { /* choose a fallback */ }
const RibbonPoint beam[] = {
    {{-1.f, 1.f, 0.f}, 0.1f, {1, 0.2f, 0.05f, 0.4f}},
    {{ 1.f, 2.f, 0.f}, 0.3f, {1, 0.8f, 0.1f, 1.f}}
};
// After opaque geometry, with the caller's color/depth target still bound:
ribbons.draw(camera, aspect, beam, 2, RibbonBlend::Additive);
```

Use `RibbonBlend::Alpha` for smoke-like colored strips. The pass depth-tests,
never writes depth and restores the changed GL state, including VAO and
array-buffer bindings. The untextured variant uses no texture sampler; a depth attachment may
remain bound as a texture. It works with a caller-provided forward LDR or lit
HDR target; history and sorting of intersecting transparent paths
remain separate work. See the deferred integration below. The
camera-facing side uses the camera view axis with a deterministic fallback
for edge-on paths. Sharp reversals may overlap; duplicate consecutive
positions are ignored, invalid/oversized paths are rejected, and an empty
path never draws stale geometry. The renderer must be destroyed before its
GL context. No compute shader is required.

The headless `test_particles.cpp` checks the CPU geometry including
degeneracies and bounds. `gl_smoke_forward_particles.cpp` exercises both
blends, occlusion, replay, state restoration and transparent zero alpha in
the real framebuffer. Native GL 3.3, GLES and WebGL 2 run the same smoke.
The [native CI run](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/52235701451)
verified both blend modes and depth occlusion. Its original framebuffer
shows the turquoise bent trail and orange beam over the lit scene. The
GL 4.5 and [GL 3.3 captures](../../images/g5_ribbon_gl33.png) are
byte-identical (480 × 320); this pass does not depend on compute shaders.

![G5: bent alpha trail and additive beam (GL 4.5)](../../images/g5_ribbon_gl45.png)

The [WebGL 2 run](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/52235701448)
passed the shared forward-particle smoke with 433 checks.

### Deferred HDR integration

For a deferred scene, submit the same points with the optional borrowed
`FrameInputs::ribbons` list (no separate scene renderer):

```cpp
const std::vector<RibbonDraw> paths{{beam, 2, RibbonBlend::Additive}};
FrameInputs inputs;
inputs.scene = &sceneView;
inputs.ribbons = &paths;
deferred.renderFrame(inputs);
```

Keep the descriptors and their points alive through the call. The existing
`Effect::Particles` gate controls both the particle and ribbon draws; Low
ignores ribbons. At most the first 64 descriptors are considered per frame,
each with at most 128 points. Ribbons draw after particles in caller order,
before bloom. The context owns and reuses the geometry buffer and lazily
builds the depth-sampling shader variant. The color-only HDR target samples
the opaque G-buffer depth at the internal pixel coordinates, matching the
jittered opaque projection. No depth attachment feedback or depth writes.
The same-size HDR copy uses exact texels (no UV filtering), including at
non-power-of-two sizes, so a fully occluded path does not alter opaque pixels.
A missing or empty list leaves no stale draw. Trail history and transparency
sorting remain caller responsibilities.

The extended native and WebGL 2 deferred smoke checks a visible path,
an opaque wall hiding a path, replay, the effect gate, empty and oversized
lists, particles alongside ribbons, and resize with the split G-buffer.
Actual framebuffer captures from the [native GL smoke](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/52289895030)
with the normal G-buffer (256 × 256) and after resize with the split
G-buffer (192 × 160). The [WebGL 2 smoke](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/52289895031)
reports 1437 and 560 visible pixels respectively, and zero changed
pixels for the fully occluded path in both cases.

![Visible turquoise path in front of the opaque wall](../../images/g5_ribbon_deferred.png)

![The same path after resize with the split G-buffer](../../images/g5_ribbon_deferred_split.png)

## Demo + result

`examples/particles_screenshot` builds a campfire scene (log pile, sun, sky cubemap, CSM
shadows via the F45 shadow kit, god rays) with three emitters, selectable via
`--kind fire|smoke|pollen|all`, and writes a PNG headless:

```bash
cmake --build build --target fuhglgraphics_particles_screenshot
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_particles_screenshot \
    --out fire.png --kind fire --width 1280 --height 720 --frames 24
```

Rendered headless (surfaceless EGL, Mesa llvmpipe, GL 4.5 → compute path active,
`gpu=1`, ~300 alive embers):

![G5 campfire: additive embers/flame over the log pile](../../images/g5_particles_fire.png)

Smoke plume (alpha blend, expanding billboards, `--kind smoke`):

![G5 smoke plume](../../images/g5_particles_smoke.png)

Pollen/dust motes drifting through the god rays (`--kind pollen`):

![G5 pollen motes in the sun's god rays](../../images/g5_particles_pollen.png)

Same scene with particles/shadows/rays off (`--no-particles --no-shadows --no-rays`) for
comparison:

![G5 scene without particles/effects](../../images/g5_particles_all_nofx.png)

## Tests

- `tests/test_particles.cpp` (label `unit`, no GL): `CpuSim` emission rate + fractional
  accumulator, integration (gravity/wind/drag/aging/size growth), compaction of dead
  particles, determinism per seed.
- `tests/gl_smoke_particles.cpp` (label `gl_context`, skips with 77 without GL >= 3.3):
  creates a system on the GL context, checks `gpu()` against the GL version, simulates 1 s
  (`aliveCount() > 50`), renders through the G3 renderer with and without the system and
  asserts the emitter's screen region gets brighter + no GL error.


### Optional ribbon texture

Pass a complete RGBA8 2D texture in the same context as the last draw argument,
or as the fourth member of `RibbonDraw`. It must outlive the draw/frame and must
not alias an active framebuffer attachment. Its straight RGBA multiplies
vertex color and soft-edge opacity on the existing UVs (u = normalized path
length, v = across width). White has no effect; transparent samples add no
color. Null keeps the original untextured path. Invalid texture descriptors
return false without drawing. Color uses unit zero and restores the previous
texture, sampler and active unit; deferred depth stays on unit one. No upload,
atlas, sorting or history is added. This is routine standard UV modulation of
the existing geometry, with self-generated test pixels and no new dependencies.
The native and WebGL smokes exercise white, transparent, patterned, invalid
and occluded textures, replay and both deferred G-buffer layouts.
CI checks white textures against the untextured variant bit for bit.
Shared interpolants and the base color use precise calculations when shader-5
precision support is available (including ESSL 310); the ESSL 300 path remains
usable without that extension.

Original CI captures using a patterned texture:

![Textured ribbon in Forward GL 4.5](../../images/g5_ribbon_texture_gl45.png)

![Textured ribbon in Forward GL 3.3](../../images/g5_ribbon_texture_gl33.png)

![Textured ribbon in Deferred](../../images/g5_ribbon_texture_deferred.png)

![Textured ribbon after resize with split G-buffer](../../images/g5_ribbon_texture_deferred_split.png)
