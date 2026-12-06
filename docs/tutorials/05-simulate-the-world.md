# 5 — Simulate the world

**Goal:** run the coupled world simulation on the world from step 4 — clear sky, a fire, then rain — and
read the state numerically. Like step 4, this needs **no GL context**.

## What you need to know

`world::WorldSimulation` keeps fields on a grid over the terrain (soil moisture, surface wetness,
vegetation, fire, char). It advances in fixed steps (0.5 s) from external drivers (`SimInputs`: rain, wind,
sun, temperature, lightning), normally taken from a `weather::WeatherSystem`. `world::SimulationRuntime`
adds the frame logic: it accumulates frame time into whole steps, can upload the field atlas for the
renderer and creates `FireComponent` nodes for burning cells. Details:
[Simulation](../concepts/simulation.md).

## The code

```cpp
#include <fuhglgraphics/procedural/worldgen.hpp>
#include <fuhglgraphics/weather/weather.hpp>
#include <fuhglgraphics/world/sim_runtime.hpp>
#include <fuhglgraphics/world/simulation.hpp>
#include <cmath>
#include <cstdio>
using namespace fuhglgraphics;

int main() {
    procedural::GeneratedWorld gw = procedural::generateWorld(procedural::worldPresetParams(7));

    world::WorldSimulation sim;
    if (!sim.init(gw)) { std::puts("world has no landscape maps"); return 1; }

    weather::WeatherSystem weather(/*seed=*/3);
    weather.setTimeOfDay(14.f);
    weather.setTarget(weather::WeatherType::Clear, 0.f);

    world::SimulationRuntime rt;
    rt.bind(&sim, /*fireParent=*/nullptr, &weather);     // no scene, no GL: pure CPU

    auto report = [&](const char* label) {
        world::SimStats s = sim.stats();
        std::printf("%-22s %4llu steps  moisture %.2f  vegetation %.2f  burning %3d  burnt %3d\n", label,
                    (unsigned long long)s.steps, s.meanMoisture, s.meanVegetation, s.burningCells, s.burntCells);
    };
    auto run = [&](int frames) { for (int i = 0; i < frames; ++i) { weather.update(1.f / 30.f); rt.update(1.f / 30.f); } };

    report("start");
    run(600);                                             // 20 s of clear sky
    report("after clear sky");

    bool lit = false;                                     // light a fire on the first dry, vegetated spot
    for (float r = 0.f; r < 140.f && !lit; r += 4.f)
        for (float a = 0.f; a < 6.28f && !lit; a += 0.4f)
            lit = sim.ignite(r * std::cos(a), r * std::sin(a));
    report("fire started");
    run(30 * 120);                                        // 2 minutes
    report("after 2 min of fire");

    weather.setTarget(weather::WeatherType::Rain, 10.f);  // the rain puts it out
    run(30 * 120);
    report("after 2 min of rain");
    std::printf("state hash %016llx\n", (unsigned long long)sim.hash());
}
```

## Result

Output of this program (one real run):

```
start                     0 steps  moisture 0.37  vegetation 0.48  burning   0  burnt   0
after clear sky          40 steps  moisture 0.36  vegetation 0.48  burning   0  burnt   0
fire started             40 steps  moisture 0.36  vegetation 0.48  burning   1  burnt   0
after 2 min of fire     280 steps  moisture 0.30  vegetation 0.47  burning 111  burnt 317
after 2 min of rain     520 steps  moisture 0.68  vegetation 0.47  burning   0  burnt 348
state hash b5048af8aa82c76f
```

Fire spreads on dry vegetation, dries its neighbours and leaves char; rain raises soil moisture and
extinguishes it. 600 frames of 1/30 s are 20 s, i.e. 40 fixed steps — the runtime advances in whole
steps only, so the result does not depend on how frame time is split. `sim.hash()` is the fingerprint of
the state; `sim.serialize()` / `deserialize()` give bit-reproducible save and load.

## See it

Bind the runtime to a scene to get the visuals: `rt.bind(&sim, &fireParentNode, &weather, &atlas)` creates
fire nodes (`simfire0`, …) that the renderer draws with flames and heat haze, and the field atlas drives
rain wetness and burn scars on terrain. Ready-made renderings:

```sh
./build/examples/fuhglgraphics_worldgen_screenshot --prefix fire --mode wildfire          # burning landscape
./build/examples/fuhglgraphics_worldgen_screenshot --prefix fire --mode wildfire --live-sim
```

## Limits

The grid is coarse (default 128 cells on the longer axis); it is a state field, not a fluid
simulation, and it has no smoke model ([Simulation](../concepts/simulation.md#limitations)). Ambient life and
settlements are not simulated.

Next: [6 — Control the engine with AI](06-control-with-ai.md).
