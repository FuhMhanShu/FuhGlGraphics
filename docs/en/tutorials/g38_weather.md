# Tutorial G38 — Weather system (sun, moon, volumetric clouds, rain, thunderstorms, wet surfaces, day/night)

> 🇩🇪 **Deutsche Version:** [docs/de/tutorials/g38_weather.md](../../de/tutorials/g38_weather.md)

**Goal:** one `weather::WeatherSystem` drives the whole frame: a time-of-day sun path (direction,
color, intensity), a procedural sky with clouds (`Effect::Sky`), weather-driven volumetric clouds
(G21), rain particles (G5) + wet ground (G22), and lightning strikes (`Effect::Lightning`) —
with smooth time-based transitions between weather states. Design doc:
[docs/world/weather.md](../../world/weather.md).

## The CPU core (no GL)

```cpp
#include <fuhglgraphics/weather/weather.hpp>

fuhglgraphics::weather::WeatherSystem weather(7u);        // seeded: deterministic lightning
weather.setTimeOfDay(10.f);                               // 0..24 h, drives the sun path
weather.setTarget(fuhglgraphics::weather::WeatherType::Rain, 8.f); // smooth 8 s transition
// per frame:
weather.update(dtSeconds);                                // transitions + time + wetness lag + flashes
// derived outputs (pure functions of the state):
weather.sunDirection(); weather.sunColor(); weather.sunIntensity();
weather.lightningFlash();   // 0..1 flash envelope of the current strike
weather.applyTo(sceneView); // sun/ambient/fog + the key directional light (sun or moon)
```

### Day/night cycle, seasons, moon

```cpp
weather.setDayOfYear(172);      // 1..365: solar declination 23.44 deg * sin(2 pi (284 + N) / 365)
weather.setMoonPhase(0.5f);     // 0 new .. 0.5 full .. 1 new; the moon trails the sun by phase * 24 h
weather.nightFactor();          // 0 day .. 1 night (smooth over civil twilight)
weather.moonDirection(); weather.moonIllumination(); weather.moonIntensity();
weather.keyLight();             // the sun by day, the (dim, cool) moon by night -> shadows all night
weather.starVisibility();       // night + clear sky (a bright moon hides the faint stars)
weather.godRayStrength();       // strong at a low sun with broken clouds, 0 at night / closed deck
weather.exposureScale();        // eye adaptation: high noon sun closes, night opens (scotopic)
weather.environmentLightScale();// dims a static (daytime) IBL probe at night / under clouds
```

The sun path is a real celestial path (hour angle, latitude `setLatitudeDeg()`, declination from
the day of the year): summer noon stands higher than winter noon. At night the directional light
of the scene becomes the moonlight (cool silver-blue, ~1/25 of the sun, scaled by the phase and
the clouds), so CSM shadows and shading continue; `Effect::Sky` draws the moon disc with its
phase terminator and a twinkling star field. Lights other than the first directional one (street
lanterns, emissive windows) are untouched — switch them on with `nightFactor()`.

`WeatherType` presets: `Clear`, `PartlyCloudy`, `Overcast`, `Rain`, `Thunderstorm`
(`presetFor()`), each a `WeatherParams` set (cloudCoverage, cloudDensity, fogDensity,
rainIntensity, stormIntensity, wind, sunVisibility, wetness). `setTarget(type, seconds)` blends
all params with a smoothstep; `update(dt)` advances the blend, the time of day, the wetness lag
(wets in ~3 s, dries in ~45 s) and the seeded lightning schedule. `setAutoAdvance(true)` picks
random targets on a timer.

## Scene wiring (G9 → G3)

```cpp
using namespace fuhglgraphics;
scene::Scene scene;
// ... build nodes ...
auto& wc = scene.root().createChild("weather").attach<scene::WeatherComponent>();
wc.system = weather::WeatherSystem(7u);

auto& rain = scene.root().createChild("rain").attach<scene::ParticleEmitterComponent>();
rain.system.create(6000, weather::rainEmitterConfig(wc.system.params())); // needs a GL context

// per frame:
wc.system.update(dt);
weather::makeRainEmitter(rain.system, wc.system.params()); // spawn rate ~ rainIntensity
rain.system.update(dt);

scene::FrameData frame;
scene.fillFrame(frame, &cam, 1280, 720);   // applies the weather to frame.view + frame.effects.params
frame.effects.enable(render::Effect::Sky);
frame.effects.enable(render::Effect::VolumetricFog);
frame.effects.enable(render::Effect::Wetness);
frame.effects.enable(render::Effect::Particles);
frame.effects.enable(render::Effect::Lightning);
frame.effects.applyTo(renderer);
renderer.skyTime += dt;                    // scrolls the cloud field
renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface,
                frame.weather);        // G38: the weather state drives the passes
```

`Scene::fillFrame()` pushes the state of the first `WeatherComponent` into `frame.view`
(sun/ambient/fog/lights) and `frame.effects.params` (G21 volumetric density/cloudiness, G22
wetness, sun optics) and exposes it as `frame.weather`. Passing it to
`DeferredRenderer::render(..., weather)` additionally enables:

| Pass | Effect | What the weather drives |
| --- | --- | --- |
| lighting (background pixels) | `Effect::Sky` | procedural sky: day/night gradient by sun elevation, HDR sun disc + halo, wind-scrolled fBm cloud layer (coverage/density from the weather block); the sky cubemap stays as fallback when off |
| "volumetric" post pass | `Effect::VolumetricFog` | `WeatherSystem::applyVolumetricParams()` maps cloudCoverage/cloudDensity onto the volume density + cloudiness, so storm clouds build up in the volume |
| lighting | `Effect::Wetness` | `wetnessAmount = max(wetnessAmount, weather.wetness)` — the lagged ground wetness with its decay tail |
| lighting + temporary light | `Effect::Lightning` | sky-flash uniform `uLightningFlash` + a point light at the bolt for 1–2 frames while `lightningFlash() > 0` |
| lighting (background pixels) | `Effect::Sky` | night: moon disc (phase terminator, maria, halo) + star field; clouds glow orange-pink at a low sun and turn dark grey-blue after dusk |
| lighting | `Effect::Ibl` | `uEnvIntensity *= weather.environmentLightScale()` — a static daytime sky probe does not light the night |
| tonemap | — | `uExposure *= weather.exposureScale()` (applied once, here — not via `EffectParams::exposure`): storms darken, eye adaptation to the sun height, night adaptation |
| tonemap / post | god rays, `Effect::LensFlare`, `Effect::Anamorphic` | `EffectParams::godRayStrength / lensFlareStrength / anamorphicStrength` are **scaled** by the weather (low sun + broken clouds → long shafts; flare only while the sun disc is visible); god rays need `EffectParams::godRays = true` |

The weather state serializes through G19 (`scene::WeatherComponent` → `"weather"` JSON: seed,
target type, params, time of day, day length, latitude). CPU twins of the procedural sky
(gradient, cloud field, `proceduralSkyColor`) live in `render/sky.hpp` and are unit-tested.

## Lightning bolt mesh (optional)

```cpp
fuhgl::render::Mesh boltMesh;
boltMesh.setMeshData(weather::makeLightningBolt(seed, ws.lightningDirection(), 60.f)); // jagged channel + forks
// attach as a MeshEntry with a HDR emissive color while ws.lightningFlash() > 0 — bloom (G17) picks it up
```

## Rain, thunderstorms, clouds and wet surfaces

**Volumetric clouds.** `Effect::Sky` raymarches a cloud slab (1.2–2.6 km; thunderstorms tower up
to ~6 km) through 3D fBm thresholded by `cloudCoverage`, with a height profile (flat bases,
rounded tops), a short light march toward the sun (self-shadowing, powder term), wind drift and
slow evolution. The palette follows the time of day (warm at a low sun, dark at night); lightning
lights the clouds from inside. `renderer.volumetricClouds = false` falls back to the flat 2D
layer (`volumetricCloudSteps` trades quality vs. cost).

**Rain streaks around the camera.** `weather::rainVolumeConfig(params, center, radius)` spawns
drops in a box above the camera (`EmitterConfig::spawnBox`), falling at terminal speed and drawn
as motion-blurred streaks (`EmitterConfig::streak` = exposure time); drops right at the lens fade
out. Re-center it every frame:

```cpp
rain.system.setEmitter(weather::rainVolumeConfig(ws.params(), cam.position - Vec3{0, 8, 0}, 16.f));
rain.system.update(dt);
```

**Surface-dependent wetness.** How a surface reacts to rain depends on what it is — per G-buffer
material ID: `renderer.setWetSurface(id, render::WetSurface::sealed())`.

| `WetSurface` | gloss | darken | puddles | for |
| --- | --- | --- | --- | --- |
| `sealed()` | 1 | 0.45 | yes | cobblestones, asphalt, paving, stone, plazas |
| `porous()` | 0.3 | 0.55 | in hollows | soil, sand, gravel, dirt (darkens, stays matte) |
| `wood()` | 0.55 | 0.4 | little | boards, shingles, bark |
| `vegetation()` | 0.12 | 0.22 | no | grass, leaves, moss |
| `dry()` | 0 | 0 | no | glass, sheltered parts, interiors |

Green-dominant albedo counts as vegetation regardless of the ID (`wetnessVegetationFromAlbedo`,
for splat-textured terrain). Puddles form on flat sealed ground once the rain lasts
(`wetness > 0.3`), with a flat water normal, so they mirror; the SSR pass reflects with the same
wet roughness (wet cobbles mirror the houses, the meadow does not). The weather's lagged
`wetness` keeps the ground wet after the rain — the low sun then glints on the street. CPU twin:
`render::wetSurfaceResponse()` in `render/wetness.hpp`.

**In a generated world:** `worldgen_screenshot --mode rain` renders the Mode::World under one
seed: the city gate street in the rain, the village (wet dirt road vs. matte meadow), a
thunderstorm with cloud towers and a bolt, and the street after the rain against the low sun.

| Rain — city street | Rain — village |
| --- | --- |
| ![street](../../images/g38_world_rain_street.png) | ![village](../../images/g38_world_rain_village.png) |
| **Thunderstorm** | **After the rain** |
| ![storm](../../images/g38_world_rain_storm.png) | ![after](../../images/g38_world_rain_after.png) |

## Realistic effect stack

Recommended set for a weather-driven outdoor scene (as in `weather_screenshot` and
`worldgen_screenshot --mode daycycle`):

```cpp
auto& fx = scene.root().effects;
for (auto e : {render::Effect::Sky, render::Effect::VolumetricFog, render::Effect::CsmShadows,
               render::Effect::Hbao, render::Effect::Bloom, render::Effect::LensFlare,
               render::Effect::Anamorphic, render::Effect::Wetness, render::Effect::Ssr,
               render::Effect::Particles, render::Effect::Lightning})
    fx.enable(e);
fx.params.godRays = true;          // crepuscular rays toward the sun, strength from the weather
renderer.enableCsmShadows(1024, 3);
// after a jump in the time of day / a camera cut:
renderer.resetTemporalHistory();   // else TAA ghosts the previous image in
```

## Demo + result

`examples/weather_screenshot` — plaza with crates and an emissive pillar, rendered per weather
state (`--weather clear|partly|overcast|rain|storm`, `--tod`, `--transition`, `--flash`):

- [g38_weather_clear.png](../../images/g38_weather_clear.png) — clear day, few clouds
- [g38_weather_partly.png](../../images/g38_weather_partly.png) — scattered clouds
- [g38_weather_overcast.png](../../images/g38_weather_overcast.png) — closed deck, dim sun
- [g38_weather_rain.png](../../images/g38_weather_rain.png) — rain streaks + wet ground (G22)
- [g38_weather_storm.png](../../images/g38_weather_storm.png) — thunderstorm at dusk with a
  lightning flash + emissive bolt (`--flash`)
- [g38_weather_transition.png](../../images/g38_weather_transition.png) — mid-transition frame
  (`--transition 8 --frames 32`)
- [g38_weather_dawn.png](../../images/g38_weather_dawn.png) — morning sun with broken clouds
- [g38_weather_night.png](../../images/g38_weather_night.png) — clear night: stars, moonlit
  crates with moon shadows
- [g38_weather_moonrise.png](../../images/g38_weather_moonrise.png) — the full moon rising in
  the east (`--tod 19.9 --yaw -116`; `--moon <phase>`, `--doy <day>` set phase and season)

**Day/night cycle of a generated world** — `worldgen_screenshot --mode daycycle` renders the
Mode::World village under one weather state at four times of day (midsummer, broken clouds):
lit windows (emissive glass, a seeded 60 % subset) and lanterns switch on with `nightFactor()`.

| Dawn | Noon |
| --- | --- |
| ![dawn](../../images/g38_world_daycycle_dawn.png) | ![noon](../../images/g38_world_daycycle_noon.png) |
| **Sunset** | **Night** |
| ![sunset](../../images/g38_world_daycycle_sunset.png) | ![night](../../images/g38_world_daycycle_night.png) |

CI renders all of them in the `docs-screenshots` job (`docs/images/ci/g38_weather_*.png`).
The day-cycle shots are rendered into `docs/images/ci/manual/` (not PSNR-gated, like the tropical
shot). Tests: `tests/test_weather.cpp` (unit: transitions, sun path, seasons, moon path/phase,
moonlight key light, stars, god-ray strength, wind shortest-arc blend, wetness lag, lightning
schedule, rain-emitter config, bolt mesh, sky + night-sky twins, serialization) and `tests/gl_smoke_weather.cpp`
(sky on/off, weather states, rain + wetness, flash frame brightness).
