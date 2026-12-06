# Simulation

The engine simulates the *state of the world* on top of the generated terrain: weather drives soil
moisture and surface wetness, moisture drives vegetation growth, vegetation is fuel, lightning and
wind drive fire — and the result flows back into the picture.

## Why does it exist?

A generated world that looks the same in every weather is a diorama. The simulation couples a few
systems on **one shared grid** so that they act on each other instead of living side by side:
rain makes grass grow, drought makes it burn, fire dries its neighbourhood and leaves char.

## How it works

Two pure-CPU (no GL, no threads, no per-step allocation) systems:

**`weather::WeatherSystem`** — a seeded state machine: `Clear`, `PartlyCloudy`, `Overcast`, `Rain`,
`Thunderstorm` with time-based transitions (`setTarget(type, seconds)`), a time-of-day sun path with
seasons, moon phases, stars, a wetness lag (ground dries after rain stops) and a lightning schedule.
It feeds the renderer through `scene::WeatherComponent` → `FrameData::weather` (sky, clouds, fog
coverage, exposure, god rays, rain emitter, lightning flash).

**`world::WorldSimulation`** — a coarse grid over the generated terrain (`SimParams::resolution`,
default 128 cells on the longer axis) with the fields `moisture`, `surfaceWet`, `vegetation`,
`fire` and `char`. Each fixed step (`fixedDt`, default 0.5 s) applies these couplings:

```
Rain ──► surface wetness (fast) + soil moisture (slow)
Sun / temperature / wind ──► evaporation
Soil moisture above field capacity ──► runs off downhill (D8 steepest descent)
Moisture + temperature ──► vegetation growth (drought: wilts)
Vegetation ──► shades the soil (less evaporation)      and      is fuel
Lightning ──► ignites a seeded cell;  wind tilts and speeds the spread;  rain extinguishes
Fire ──► consumes biomass, dries neighbours, leaves char
```

The inputs of a step are `SimInputs` (rain, wind speed and direction, sun, air temperature,
lightning flash), usually `SimInputs::fromWeather(weather)`.

Every update is a "pull" — each cell reads the previous state of its neighbours and writes only
itself, double-buffered — so the result does not depend on iteration order. Randomness is a hash of
`(seed, step, cell)`.

### Driving it every frame: `SimulationRuntime`

```
frame dt ─► fixed-step accumulator ─► WorldSimulation::step()   (drivers from the weather system)
                                   ─► gpu::SimFieldTexture upload (RGBA16F field atlas)
                                   ─► FireComponent nodes ("simfire0", …) for burning cells
```

The runtime advances in whole `fixedDt` steps only, so N seconds of frame time always yield
`floor(N / fixedDt)` steps however the frames are split. Frame-time spikes are clamped
(`maxFrameDt`, `maxStepsPerUpdate`).

### Where the state shows up

| State | Visible as |
| --- | --- |
| rain, `surfaceWet` | `Effect::Wetness`: dark, glossy surfaces and puddles; with `wetnessFromSimField` per pixel from the field atlas |
| `vegetation`, `char` | terrain tint (drought colours, burn scars) via `simTint` + the field atlas; streamed vegetation thins out where `survives()` is false, burnt trees stay as charred remnants |
| `fire` | `render::FireSource` flames + heat haze + flickering firelight + embers |
| weather | sky, clouds, fog, rain particles, lightning, exposure |

## Usage

```cpp
#include <fuhglgraphics/world/simulation.hpp>
#include <fuhglgraphics/world/sim_runtime.hpp>
using namespace fuhglgraphics;

procedural::GeneratedWorld gw = procedural::generateWorld(procedural::worldPresetParams(7));
world::WorldSimulation sim;
sim.init(gw);                            // grid over the terrain

weather::WeatherSystem weather;          // see weather/weather.hpp for the seed/time API
world::SimulationRuntime rt;
rt.bind(&sim, /*fireParent=*/nullptr, &weather);   // atlas = GL-thread SimFieldTexture (optional)

for (int frame = 0; frame < 600; ++frame) {
    weather.update(1.f / 60.f);
    rt.update(1.f / 60.f);               // fixed steps from the weather drivers
}
sim.ignite(10.f, -5.f);                  // start a fire at world x/z
std::uint64_t h = sim.hash();            // state fingerprint (bit-identical across runs)
```

## Example

`fuhglgraphics_worldgen_screenshot --mode wildfire --prefix wildfire` renders a landscape after a
dry summer whose wildfire was run by the simulation (add `--live-sim` to tint the terrain from the
live field atlas instead of baking it). Screenshot: [g46_wildfire.png](../images/g46_wildfire.png).

## Performance considerations

No allocation per step and no GL calls in the simulation; the only GPU cost is one RGBA16F atlas
upload when the state advanced. `SimRuntimeParams` bounds the work per frame.

## Limitations

- The grid is coarse (default 128 cells along the longer axis); it is a state field, not a fluid or
  particle simulation. There is **no smoke or atmospheric emission model** — fire shows up as
  flames, heat haze, light and char (smoke exists only as an optional G5 particle emitter).
- Hydrology is moisture runoff on the grid, not a river simulation.
- "Wildlife" and "human settlements" are not simulated; ambient life is a generated, wind-driven
  decoration ([Ambient life](../world/ambient-life.md)).
- The stock MCP server and the editor do not bind a simulation (see
  [Editor automation](../editor/automation.md)); `sim_*` tools need an application that sets
  `ToolHost::simulation`.

## Long-term direction

```
World Simulation
 ├── Climate        (exists: climate map, temperature offset, seasons in WeatherSystem)
 ├── Weather        (exists)
 ├── Hydrology      (partial: moisture runoff; rivers are generated geometry)
 ├── Vegetation     (exists: biomass growth / wilt)
 ├── Fire           (exists)
 ├── Wildlife       (not present)
 └── Settlements    (not present)
```

Systems are coupled only through the shared grid fields (`SimInputs` in, fields out), which is what
keeps them composable. Add a new coupling by adding a field and a pull-style update, not by
letting systems call each other.

## Related systems

[Weather](../world/weather.md) · [Wetness](../rendering/lighting.md) ·
[Fire](../rendering/fire.md) · [Streaming](../world/streaming.md) ·
[Engine overview](engine-overview.md)

## Source / Implementation

`include/fuhglgraphics/world/simulation.hpp`, `world/sim_runtime.hpp`, `weather/weather.hpp`,
`gpu/sim_fields.hpp`; tests `test_world_simulation`, `test_weather`, `test_sim_fields`. Design
history: [developer/architecture.md](../developer/architecture.md) §7 (phase 12).
