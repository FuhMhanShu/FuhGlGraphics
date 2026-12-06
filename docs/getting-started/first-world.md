# First world

A world is generated from a seed by pure CPU code — no GL context needed:

```cpp
#include <fuhglgraphics/procedural/worldgen.hpp>
using namespace fuhglgraphics::procedural;

GeneratedWorld world = generateWorld(worldPresetParams(/*seed=*/7));   // city + villages + hamlets + roads
std::string fingerprint = worldHash(world).hex();                      // same seed + params => same hash
```

To see it:

```sh
./build/examples/fuhglgraphics_worldgen_screenshot --prefix my_world --mode world --seed 7
```

Walk through the details, the stage hashes and the simulation on top in
[Journey 4 — Generate a world](../tutorials/04-generate-a-world.md) and
[Journey 5 — Simulate the world](../tutorials/05-simulate-the-world.md).
