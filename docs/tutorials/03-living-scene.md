# 3 — A living scene

**Goal:** make the scene of step 1 change over time: a sky that turns from clear to rain, fog and
clouds that follow the weather, water around the island and a campfire with heat haze.

## What you need to know

Systems that change over time are **components** plus a per-frame update that the *application* calls.
The scene never advances time by itself:

| Thing | Component | You call per frame |
| --- | --- | --- |
| weather | `scene::WeatherComponent` (`.system` is a `weather::WeatherSystem`) | `weather.system.update(dt)` |
| water | `scene::WaterComponent` (`.surface`) | — (animated by time in the renderer) |
| fire | `scene::FireComponent` (`.fire`) | `fire.update(dt)`, and `renderer.setFires(&frame.fires)` |

`fillFrame()` collects them into the `FrameData`; the renderer receives weather and water as extra
`render()` arguments. Effects must be switched on: `Sky`, `VolumetricFog`, `Water`, `Fire`, `HeatHaze`,
`Wetness`.

## The code

Replace steps 4–5 of the program from [step 1](01-first-scene.md) with:

```cpp
scene::Scene scene;
auto& fx = scene.root().effects;
for (auto e : {render::Effect::Sky, render::Effect::VolumetricFog, render::Effect::Water,
               render::Effect::Fire, render::Effect::HeatHaze, render::Effect::Wetness,
               render::Effect::Bloom, render::Effect::Tonemap, render::Effect::Shadows})
    fx.enable(e);
fx.params.shadowCenter = {0.f, 1.f, 0.f};  fx.params.shadowRadius = 15.f;   // region covered by the shadow map
fx.params.shadowZNear = 0.5f;  fx.params.shadowZFar = 60.f;
scene.root().createChild("camera").attach<scene::CameraComponent>().camera = &cam;
// ... island ground, ball and sun as in step 1 (island: quad of half-size 9) ...

// water around the island
scene::Node& waterNode = scene.root().createChild("water");
waterNode.translation = {0.f, -1.2f, 0.f};            // below the island: waves rise about a metre
scene::WaterComponent& wc = waterNode.attach<scene::WaterComponent>();
wc.surface.create(160, 220.f);          // grid resolution, world size (GL context required)
wc.surface.setDefaultWaves();

// a campfire
scene::Node& fireNode = scene.root().createChild("campfire");
fireNode.translation = {2.5f, 0.f, 1.5f};
scene::FireComponent& fc = fireNode.attach<scene::FireComponent>();
fc.fire.radius = 0.35f;  fc.fire.height = 1.3f;  fc.lightIntensity = 6.f;

// weather: late afternoon, clear at first, rain after a 6 s transition
scene::WeatherComponent& weather = scene.root().createChild("weather").attach<scene::WeatherComponent>();
weather.system = weather::WeatherSystem(/*seed=*/3);
weather.system.setTimeOfDay(17.f);
weather.system.setTarget(weather::WeatherType::Rain, 6.f);

render::DeferredRenderer renderer;
if (!renderer.create(960, 540, 0)) return 1;
renderer.enableShadows(1024);

const float dt = 1.f / 30.f;
for (int i = 0; i < 240; ++i) {                               // 8 s of simulated time
    weather.system.update(dt);                                // the application drives time
    fc.update(dt);
    scene::FrameData frame;
    scene.fillFrame(frame, &cam, 960, 540);
    frame.effects.applyTo(renderer);
    renderer.setFires(&frame.fires);                          // fires are not in the G-buffer
    renderer.skyTime += dt;
    renderer.volumetricTime = renderer.skyTime;               // animates clouds and fog
    renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                    frame.lightProbes, &frame.decals, frame.water, &frame.skins,
                    &frame.subsurface, frame.weather);
}
```

Save the last frame as in step 1 (`living_scene.png`). The finished programs for individual states are
`fuhglgraphics_weather_screenshot --weather rain --tod 17`, `fuhglgraphics_water_screenshot` and
`fuhglgraphics_zombie_cave_screenshot` (fire + glass).

## Result

Over the eight seconds the sky darkens and clouds thicken, fog density follows the weather, the ground
turns wet and glossy, waves move on the water and the fire glows and distorts the air behind it.
Rain *streaks* are particles: the weather screenshot tool shows how to drive a rain emitter
(`weather::rainVolumeConfig`) — the weather system itself only supplies the parameters.

## Try next

- `weather.system.setTarget(weather::WeatherType::Thunderstorm, 4.f)` for lightning
  (`Effect::Lightning`; [Weather](../world/weather.md)).
- Use a physical sea instead of default waves: `water::applySeaState` ([Water](../rendering/water.md)).
- Set the time of day to sunrise and watch the sky and flare ([Volumetrics](../rendering/volumetrics.md)).

Next: [4 — Generate a world](04-generate-a-world.md).
