# Volumetrics

Fog, clouds and light shafts: a ray-marched 3D-noise volume, god rays and the sky. Everything
atmospheric is driven by the same parameters the weather system writes.
*(History: G21, G30, G38.)*

![Volumetric fog on](../images/g21_volumetric_on.png)

## Why does it exist?

Distance, mood and weather are mostly atmosphere. A flat distance fog cannot show a storm front or
a campfire's glow.

## How it works

- **Volumetric fog / clouds** (`Effect::VolumetricFog`, pass `volumetric`, after the transparents and
  before bloom): for each pixel a ray is marched from the camera to the G-buffer depth through a 3D
  fBm-noise density with exponential height falloff, lit by the sun with a Henyey–Greenstein phase
  function (`volumetricAnisotropy`). It fogs geometry *and* sky.
  Parameters: `volumetricDensity`, `volumetricCloudiness`, `volumetricHeightFalloff`,
  `volumetricNoiseScale`, `volumetricMaxDist`, `volumetricSteps`, `volumetricClouds` /
  `volumetricCloudSteps`, `volumetricTime` (animates), `volumetricStrength`.
- **Point-light glow** (`volumetricPointLights`): fires and lamps scatter into the fog (the G44 fire glow uses it).
- **God rays**: occlusion-tested rays toward the sun in the tonemap pass (`renderer.godRays`), using
  the G-buffer depth as occluder; **lens flare** and **anamorphic streaks** are bloom-stage post
  passes (`Effect::LensFlare`, `Effect::Anamorphic`).
- **Small clouds** (`particles::EmitterConfig::volume`): every billboard of a particle system is marched as a
  sphere of 3D noise, lit from one side and shaded by itself: explosions, smoke, dust. With `heat` it glows
  like fire at birth and cools to smoke, so one emitter makes a whole fireball. The deferred pass takes
  eight steps with a shadow sample; the forward pass takes four without, for OpenGL 3.1 and small GPUs.
- **Sky** (`Effect::Sky`): a procedural sky (Rayleigh-ish gradient by sun elevation, HDR sun disc and
  halo, wind-scrolled fBm clouds) replaces the cubemap for background pixels. The weather system
  supplies sun, coverage, density and fog; CPU twins live in `render/sky.hpp` and
  `render/volumetric.hpp` for unit tests.

## Usage

```cpp
scene.root().effects.enable(render::Effect::VolumetricFog);
scene.root().effects.params.volumetricDensity = 0.03f;
// weather-driven: attach scene::WeatherComponent and call weather.setTarget(Rain, 20.f)
```

An explosion is a short burst of 20–40 particles in one system:

```cpp
particles::EmitterConfig ball;
ball.blend = particles::BlendMode::Alpha;      // clouds cover what is behind them
ball.volume = 7.f; ball.heat = 1.15f;          // density; glow at birth
ball.size = 1.5f; ball.grow = 1.f; ball.lifetime = 1.4f; ball.speed = 8.f; ball.spread = 1.2f; ball.drag = 3.f;
ball.rate = 250.f;                             // set to 0 after about 0.1 s
system.setCloudLight(toSun, sunColor, skyColor, glow); // glow < 1 when the picture is exposed for the night
```

![A burst as a fireball and, a second later, as smoke](../images/particle_clouds.png)

## Example

[G21 volumetric fog](../en/tutorials/g21_volumetric_fog.md) ·
[G38 weather](../en/tutorials/g38_weather.md) (storm shot: [g38_weather_storm.png](../images/g38_weather_storm.png)).

## Performance considerations

The march is full-resolution: `volumetricSteps` and `volumetricCloudSteps` are the cost. It runs at
the internal render scale, so `setRenderScale` helps.

## Limitations

Single scattering, one sun, no shadows inside the volume (no light shafts through individual
clouds). The fog pass runs after water, particles, fire and glass, so those are fogged like opaque
geometry.

## Related systems

[Weather](../world/weather.md) · [Fire](fire.md) · [Post-processing](post-processing.md)

## Source / Implementation

`render/volumetric.hpp`, `render/sky.hpp`, `shaders/deferred/volumetric.frag`,
`shaders/deferred/lighting/sky.glsl`.
