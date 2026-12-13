# Rivers and waterfalls (Water 2.0)

`fuhglgraphics/water/river.hpp` traces a river down any height function. It
returns the course, the hydraulics along it, the waterfalls, and the meshes for
the flowing water. `RiverCarver` cuts the bed, banks and plunge pools into the
terrain.

The renderer draws the meshes with the **flow-water** pass
(`water/flow_water.hpp`, `scene::FlowWaterComponent`). That pass adds
flow-mapped ripples, screen-space reflections, Beer-Lambert refraction, white
water and waterfall curtains. Everything except the pass runs on the CPU and is
deterministic.

![A valley river with two waterfalls running into a lake](../images/water2/river_wide.png)

| Main waterfall (17 m) | Rapids below the fall |
| --- | --- |
| ![Falls](../images/water2/river_falls.png) | ![Rapids](../images/water2/river_rapids.png) |

*`fuhglgraphics_river_screenshot --shot all` (1280×720, `--res 1`).*

## Why does it exist?

`water::WaterSurface` ([water](../rendering/water.md)) is a flat plane with
waves. It works for lakes and seas but cannot show water that *runs*: a river
follows the terrain downhill, gets faster on steep reaches, foams in rapids and
falls over cliffs. Water 2.0 covers that case and still uses the existing lake
surface for the water body the river runs into.

## How it works

`traceRiver(height, params)` runs these steps in order:

1. **Course.** It starts at `source` and walks downhill in `step` meter
   samples. Each step scores 9 candidate directions by descent, with `inertia`
   (keep going straight) and seeded `meander` noise. Water never flows uphill:
   the surface height is
   `min(previous − minSurfaceSlope·step, terrain − bankDrop)`. It only falls,
   even across a hollow, which fills up as a lake-like reach. The course ends at
   `sinkLevel` (a lake), at the bounds, or after `maxSteps`. Two smoothing passes
   round off the course.
2. **Waterfalls.** It looks for a surface drop of at least `fallMinHeight`
   within `fallMaxRun`. A fall also needs one *sheer* step (a sample-to-sample
   drop steeper than about 42°); a slope that is only steep becomes rapids. The
   lip is the last sample before that sheer step. The curtain runs on while the
   following samples keep dropping steeply, so one cliff gives one fall.
3. **Hydraulics.**
   - Discharge: `Q = sourceDischarge + dischargeGrowth·distance`.
   - Depth: `depth = depthPerDischarge·Q^0.4` (hydraulic geometry).
   - Speed: Manning, `v = (1/n)·R^(2/3)·S^(1/2)`, clamped to
     `[minSpeed, maxSpeed]` (`manningSpeed()`). The slope `S` is a 7-sample mean,
     so a single bump does not change the speed.
   - Width: from continuity, `Q = width·depth·v`, clamped to 1.2–90 m.
   - Foam: white water starts at `rapidsSlope`.
4. **Fall physics.** A fall launches with the lip speed `v0`.
   - Throw distance: `waterfallThrow(v0, h) = v0·sqrt(2h/g)`.
   - Impact speed: `sqrt(v0² + 2gh)`.
   - The plunge pool sits where the sheet lands.
   - Its foam decays downstream over `5 + 0.9·h` m, and spray points mark the
     impact.
5. **Meshes.**
   - `surface` is one ribbon per reach, cut at every lip and restarting at the
     pool. It has `crossSegments + 1` vertices across and reaches
     `bankOverlap` into the banks.
   - `curtains` are ballistic sheets. Each row is one moment `t` of the free
     fall. The sheet fans out by 18 % and hangs nearly vertical at the bottom.
     The normal comes from the trajectory tangent.
   - Vertex layout (the 11-float `MeshData` layout):

     | Field | Content |
     | --- | --- |
     | `color` | world velocity in m/s |
     | `uv.x` | foam (0..1) |
     | `uv.y` | water depth |

     `flowVertex(mesh, i)` decodes a vertex.

### The carver

`RiverCarver` builds a segment grid from the course for quick lookups.

- `carve(x, z, h)` returns the carved terrain height:
  - Channel: a parabolic bed `depth` below the water line, with a thin film at
    the edge.
  - Banks: from the water line up to 0.6 m above it, then blending back to the
    terrain at 2.4 half-widths. Lower ground is raised to a levee.
  - Plunge pools: lowered by `plungeDepth`.
  - Waterfalls: the samples inside a fall get no bed, so the cliff keeps its
    rock.
- `waterAt(x, z, &surface, &foam, &speed)` answers whether a point is in the
  river. Use it for grass, trees, buoyancy or splash sounds.

### Rendering: the flow-water pass

`Effect::Water` also enables the pass `flowWater`
(`{hdrW, gDepth} → {hdrFw}`). It runs after the lake surface and before the
particles, so mist and spray sit on top of the water.

- **Flow-mapped ripples.** Two phases of value noise move along the vertex
  velocity. They cross-fade on a triangle wave with period `flowCycle`
  (`flowPhase()`), so the pattern moves downstream without stretching forever.
  Fast water stretches the ripples into streaks along the flow.
- **Reflection.** A screen-space march over `ssrSteps` steps, with the sky
  cubemap and the sun as fallback.
- **Refraction.** The lit scene behind the water is distorted by the ripples
  and absorbed by `exp(−extinction·path)` along the real water thickness taken
  from the G-buffer depth. The water body blends from `shallowColor` to
  `deepColor`.
- **White water.**
  - Vertex foam (rapids, plunge pool) is broken up by foam cells that move with
    the flow.
  - Thin, fast water gets extra contact foam.
  - The banks fade in over `edgeFade`.
- **Curtains.** Sheets are seen from both sides. They get long streaks along
  the fall: glassy at the lip, white and torn toward the pool, with gaps that
  show the darkened rock behind.

The lake pass changed as well. The planar reflection target now writes
**alpha 0 for sky and 1 for geometry**. `water.frag` mixes the sky from the
cubemap with the reflected geometry by that alpha, so the sky is no longer
counted twice. `reflection.frag` adds hemispheric sky light to the reflected
geometry, so trees in the lake are no longer black.

## Usage

```cpp
#include <fuhglgraphics/water/river.hpp>
namespace wt = fuhglgraphics::water;

auto H0 = [&](float x, float z) { return valley.height(x, z); };
wt::RiverParams rp;
rp.source = {0.f, -175.f};
rp.initialDir = {0.f, 1.f};      // optional; 0 = steepest descent
rp.sourceDischarge = 10.f;       // m^3/s
rp.dischargeGrowth = 0.08f;
rp.fallMinHeight = 3.f;
rp.fallMaxRun = 6.f;
rp.sinkLevel = 0.05f;            // ends in the lake at y = 0
const wt::River river = wt::traceRiver(H0, rp);

const wt::RiverCarver carver(river);
auto H = [&](float x, float z) { return carver.carve(x, z, H0(x, z)); }; // build the terrain from H

fuhgl::render::Mesh riverMesh, curtainMesh;
riverMesh.setMeshData(river.surface);
curtainMesh.setMeshData(river.curtains);
auto& fw = scene.root().createChild("river").attach<scene::FlowWaterComponent>();
fw.mesh = &riverMesh;
auto& fc = scene.root().createChild("falls").attach<scene::FlowWaterComponent>();
fc.mesh = &curtainMesh;
fc.material.foamStrength = 1.1f;
scene.root().effects.enable(render::Effect::Water);

// per frame
fw.update(dt); fc.update(dt);
scene::FrameData frame;
scene.fillFrame(frame, &cam, w, h);
renderer.setFlowWater(&frame.flowWater);      // FrameData::flowWater is filled by fillFrame
renderer.render(frame.view, /* ... */);
renderer.setFlowWater(nullptr);
```

Mist and spray are ordinary particle emitters at `Waterfall::base`. Size the
mist rate by `height` and the spray speed by `impactSpeed`; see
`examples/river_screenshot/main.cpp`.

## Animation

The system separates the traced *course* from the *flow state*, so rivers and
waterfalls can be animated without re-tracing:

- **Slow changes (CPU)** — flood, drought, a dam opening. Animate a
  `water::RiverFlowState` (`dischargeScale`, `levelOffset`) and call
  `water::updateRiverFlow(river, params, state)`. Discharge, depth, Manning
  speed, width, foam, water level, brink drawdown and the waterfall launch
  (throw, impact, spray radius, mist height, power) are recomputed. The vertex
  and index counts never change, so only the vertex buffers are re-uploaded:

  ```cpp
  water::RiverFlowState st;
  st.dischargeScale = 1.f + 2.f * floodCurve(t);   // 1 -> 3x
  water::updateRiverFlow(river, params, st);
  riverMesh.setMeshData(river.surface, fuhgl::Buffer::Usage::DynamicDraw);
  curtainMesh.setMeshData(river.curtains, fuhgl::Buffer::Usage::DynamicDraw);
  ```

- **Per frame (GPU)** — `FlowWaterComponent::anim` (`water::FlowWaterAnimation`):
  `flowRate` scales flow speed, ripples and foam (0 = still water),
  `standingWaves` lifts standing waves in foamy rapids, `curtainWobble` sends
  disturbances down a curtain together with the water. Set `anim.curtain = true`
  on the component that draws `River::curtains`.
- **Waterfall start / stop** — curtain vertices store their fall time since the
  lip (`velocity.y = -g t`). `water::animateCurtain(anim, t, startTime, stopTime)`
  sets `curtainFront` / `curtainTail`: new water drops ballistically from the
  lip with a ragged, white leading edge; after a stop the lip runs dry and the
  last water falls into the pool.

CPU twins of the shader math (`flowDisplacement()`, `curtainCoverage()`,
`curtainFallTime()`) are pure and tested, e.g. for buoyancy or for timing a
splash emitter to the moment the front reaches the pool.

### Waterfall physics

- **Brink drawdown**: over `brinkRun` water depths before a lip the surface sags
  to the brink depth `0.715 * yc` (critical depth `yc = (q^2/g)^(1/3)`); the
  speed follows by continuity (clamped to `maxSpeed`), which sets the launch.
- **Curtain**: the sheet thins as it accelerates (thickness `q / |v|`, stored in
  `uv.y`), is glassy at the lip and fully aerated after `breakupLength`
  (heuristic `1.5 + 8 yc` m).
- **Pool boil**: below the impact the ribbon wells up slightly and streams
  outward (`poolBoil`).
- `Waterfall` also carries `power` (rho g Q h), `sprayRadius` and `mistHeight` to
  drive particle emitters and audio.

## Tuning

| Goal | Parameter |
| --- | --- |
| Wider, calmer river | raise `sourceDischarge` and `dischargeGrowth`, raise `roughness` |
| Faster mountain stream | lower `roughness` (0.03), raise `maxSpeed` |
| More or fewer waterfalls | `fallMinHeight` and `fallMaxRun` (the sheer step is always required) |
| Straighter or wilder course | `meander`, `meanderScale`, `inertia` |
| Glassier water | material `foamStrength` ↓, `normalStrength` ↓, `rippleScale` ↓ |
| Muddy water | `extinction` ↑, `shallowColor` toward brown |
| Slow motion | material `speedScale` < 1 |

## Example

`fuhglgraphics_river_screenshot --prefix water2 --shot all|wide|falls|rapids`
renders the valley above: two terraces with a 17 m and a 7 m fall, a lake,
trees, grass, boulders in the white water, and mist and spray. The GL smoke test
is `fuhglgraphics_gl_smoke_river`. The unit tests are in
`tests/test_water_flow.cpp` and need no GL:
- course, monotone surface and hydraulics;
- one fall at the cliff and its ballistics;
- mesh attributes, determinism, carver and bounds.

## Performance considerations

Tracing and carving are cheap: about 200 samples and well under a millisecond
per river. The carver looks up a segment grid, so carving a 300×390 terrain
takes a few milliseconds. The flow-water pass costs one full-screen copy plus
the water pixels. The SSR march (`ssrSteps`) is the main per-pixel cost; set it
to 0 for sky-only reflections.

## Limitations

- The course follows a height function. Rivers do not merge: a tributary is a
  second `traceRiver` call.
- A hollow on the way fills only along the course. It does not become a real
  lake polygon; use a `WaterComponent` for that, as the example does.
- The hydraulics are quasi-steady: `updateRiverFlow()` jumps to a new flow
  state (no flood wave travelling downstream, no erosion), and the curtain is a
  mesh, not a fluid simulation.
- Flow water is drawn after the lit scene and does not cast shadows or write
  depth.

## Related systems

[Water](../rendering/water.md) · [Terrain](terrain.md) · [Cave levels](cave-levels.md)
(PA-3d underground streams) · [Vegetation](vegetation.md)

## Source / Implementation

- `include/fuhglgraphics/water/river.hpp`, `src/water/river.cpp`
- `include/fuhglgraphics/water/flow_water.hpp`, `src/water/flow_water.cpp`
- `scene::FlowWaterComponent` (`scene/component.hpp`), `FrameData::flowWater`
- `DeferredRenderer::setFlowWater()`, `shaders/deferred/flow_water.vert` and
  `flow_water.frag`
- `examples/river_screenshot/main.cpp`, tests `tests/test_water_flow.cpp`
