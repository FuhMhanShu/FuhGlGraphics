# Tutorial G38 — Wettersystem (Sonne, Mond, volumetrische Wolken, Regen, Gewitter, nasse Oberflächen, Tag/Nacht)

> 🇬🇧 **English version:** [docs/en/tutorials/g38_weather.md](../../en/tutorials/g38_weather.md)

**Ziel:** ein `weather::WeatherSystem` steuert das ganze Frame: ein Tageszeit-Sonnenpfad
(Richtung, Farbe, Intensität), ein prozeduraler Himmel mit Wolken (`Effect::Sky`),
wettergetriebene volumetrische Wolken (G21), Regenpartikel (G5) + nasse Böden (G22) und
Blitze (`Effect::Lightning`) — mit weichen, zeitbasierten Übergängen zwischen Wetterzuständen.
Design-Dokument: [docs/world/weather.md](../../world/weather.md).

## Der CPU-Kern (kein GL)

```cpp
#include <fuhglgraphics/weather/weather.hpp>

fuhglgraphics::weather::WeatherSystem weather(7u);        // geSeeder: deterministische Blitze
weather.setTimeOfDay(10.f);                               // 0..24 h, steuert den Sonnenpfad
weather.setTarget(fuhglgraphics::weather::WeatherType::Rain, 8.f); // weicher 8-s-Übergang
// pro Frame:
weather.update(dtSekunden);                               // Übergänge + Zeit + Nässe-Lag + Blitze
// abgeleitete Ausgaben (reine Funktionen des Zustands):
weather.sunDirection(); weather.sunColor(); weather.sunIntensity();
weather.lightningFlash();   // 0..1 Blitz-Hüllkurve des aktuellen Einschlags
weather.applyTo(sceneView); // Sonne/Ambient/Nebel + Haupt-Richtungslicht (Sonne oder Mond)
```

### Tag-Nacht-Wechsel, Jahreszeiten, Mond

```cpp
weather.setDayOfYear(172);      // 1..365: Sonnendeklination 23,44° · sin(2π (284 + N) / 365)
weather.setMoonPhase(0.5f);     // 0 Neumond .. 0,5 Vollmond .. 1 Neumond; Mond läuft Phase·24 h hinter der Sonne
weather.nightFactor();          // 0 Tag .. 1 Nacht (weich über die bürgerliche Dämmerung)
weather.moonDirection(); weather.moonIllumination(); weather.moonIntensity();
weather.keyLight();             // tags die Sonne, nachts der (schwache, kühle) Mond -> Schatten auch nachts
weather.starVisibility();       // Nacht + klarer Himmel (heller Mond überstrahlt schwache Sterne)
weather.godRayStrength();       // stark bei tiefer Sonne + aufgelockerten Wolken, 0 nachts / bei geschlossener Decke
weather.exposureScale();        // Augenadaption: hohe Mittagssonne blendet ab, Nacht öffnet (skotopisch)
weather.environmentLightScale();// dimmt eine statische (Tag-)IBL-Probe nachts / unter Wolken
```

Der Sonnenpfad ist ein echter Himmelspfad (Stundenwinkel, Breitengrad `setLatitudeDeg()`,
Deklination aus dem Tag im Jahr): Die Sommer-Mittagssonne steht höher als die im Winter. Nachts wird
das Richtungslicht der Szene zum Mondlicht (kühles Silberblau, ~1/25 der Sonne, skaliert mit Phase und
Wolken) — CSM-Schatten und Shading laufen weiter; `Effect::Sky` zeichnet die Mondscheibe mit
Phasen-Terminator und ein funkelndes Sternenfeld. Andere Lichter (Straßenlaternen, leuchtende
Fenster) bleiben unberührt — man schaltet sie über `nightFactor()` ein.

`WeatherType`-Presets: `Clear`, `PartlyCloudy`, `Overcast`, `Rain`, `Thunderstorm`
(`presetFor()`), jeweils ein `WeatherParams`-Satz (cloudCoverage, cloudDensity, fogDensity,
rainIntensity, stormIntensity, Wind, sunVisibility, wetness). `setTarget(type, sekunden)` mischt
alle Parameter per Smoothstep; `update(dt)` schreitet Mischung, Tageszeit, Nässe-Lag
(wird in ~3 s nass, trocknet in ~45 s) und den geseedeten Blitz-Zeitplan fort.
`setAutoAdvance(true)` wählt in einem Timer zufällige neue Ziele.

## Scene-Wiring (G9 → G3)

```cpp
using namespace fuhglgraphics;
scene::Scene scene;
// ... Nodes aufbauen ...
auto& wc = scene.root().createChild("weather").attach<scene::WeatherComponent>();
wc.system = weather::WeatherSystem(7u);

auto& rain = scene.root().createChild("rain").attach<scene::ParticleEmitterComponent>();
rain.system.create(6000, weather::rainEmitterConfig(wc.system.params())); // braucht GL-Kontext

// pro Frame:
wc.system.update(dt);
weather::makeRainEmitter(rain.system, wc.system.params()); // Spawn-Rate ~ rainIntensity
rain.system.update(dt);

scene::FrameData frame;
scene.fillFrame(frame, &cam, 1280, 720);   // wendet das Wetter auf frame.view + frame.effects.params an
frame.effects.enable(render::Effect::Sky);
frame.effects.enable(render::Effect::VolumetricFog);
frame.effects.enable(render::Effect::Wetness);
frame.effects.enable(render::Effect::Particles);
frame.effects.enable(render::Effect::Lightning);
frame.effects.applyTo(renderer);
renderer.skyTime += dt;                    // scrollt das Wolkenfeld
renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems,
                frame.lightProbes, &frame.decals, frame.water, &frame.skins, &frame.subsurface,
                frame.weather);        // G38: der Wetterzustand treibt die Pässe
```

`Scene::fillFrame()` überträgt den Zustand der ersten `WeatherComponent` in `frame.view`
(Sonne/Ambient/Nebel/Lichter) und `frame.effects.params` (G21-Volumen-Dichte/-Wolkigkeit, G22-Nässe,
Sonnen-Optik) und exponiert ihn als `frame.weather`. Übergibt man ihn an
`DeferredRenderer::render(..., weather)`, wirkt er zusätzlich:

| Pass | Effect | Was das Wetter steuert |
| --- | --- | --- |
| Lighting (Hintergrundpixel) | `Effect::Sky` | prozeduraler Himmel: Tag/Nacht-Verlauf je Sonnenhöhe, HDR-Sonnenscheibe + Halo, windgescrollte fBm-Wolkenschicht (Coverage/Dichte aus dem Wetter-Block); Sky-Cubemap bleibt Fallback |
| „volumetric"-Postpass | `Effect::VolumetricFog` | `WeatherSystem::applyVolumetricParams()` mappt cloudCoverage/cloudDensity auf Volumen-Dichte + Wolkigkeit — Sturmwolken bauen sich im Volumen auf |
| Lighting | `Effect::Wetness` | `wetnessAmount = max(wetnessAmount, weather.wetness)` — die gelaggte Bodenfeuchte mit Trocknungs-Tail |
| Lighting + temporäres Licht | `Effect::Lightning` | Sky-Flash-Uniform `uLightningFlash` + Punktlicht am Blitz für 1–2 Frames während `lightningFlash() > 0` |
| Lighting (Hintergrundpixel) | `Effect::Sky` | Nacht: Mondscheibe (Phasen-Terminator, Maria, Halo) + Sternenfeld; Wolken glühen bei tiefer Sonne orange-rosa und werden nach der Dämmerung dunkel graublau |
| Lighting | `Effect::Ibl` | `uEnvIntensity *= weather.environmentLightScale()` — eine statische Tageshimmel-Probe beleuchtet nicht die Nacht |
| Tonemap | — | `uExposure *= weather.exposureScale()` (genau einmal, hier — nicht über `EffectParams::exposure`): Gewitter dunkeln ab, Augenadaption an die Sonnenhöhe, Nachtadaption |
| Tonemap / Post | God Rays, `Effect::LensFlare`, `Effect::Anamorphic` | `EffectParams::godRayStrength / lensFlareStrength / anamorphicStrength` werden vom Wetter **skaliert** (tiefe Sonne + aufgelockerte Wolken → lange Strahlen; Flare nur bei sichtbarer Sonnenscheibe); God Rays brauchen `EffectParams::godRays = true` |

Der Wetterzustand serialisiert über G19 (`scene::WeatherComponent` → `"weather"`-JSON: Seed,
Ziel-Typ, Parameter, Tageszeit, Tageslänge, Breitengrad). CPU-Zwillinge des prozeduralen Himmels
(Verlauf, Wolkenfeld, `proceduralSkyColor`) liegen in `render/sky.hpp` und sind per Unit-Test
abgedeckt.

## Blitz-Bolt-Mesh (optional)

```cpp
fuhgl::render::Mesh boltMesh;
boltMesh.setMeshData(weather::makeLightningBolt(seed, ws.lightningDirection(), 60.f)); // Zickzack-Kanal + Gabelungen
// als MeshEntry mit HDR-emissiver Farbe anhängen, solange ws.lightningFlash() > 0 — Bloom (G17) fängt es auf
```

## Regen, Gewitter, Wolken und nasse Oberflächen

**Volumetrische Wolken.** `Effect::Sky` raymarcht eine Wolkenschicht (1,2–2,6 km; Gewitter türmen
sich bis ~6 km) durch 3D-fBm, geschwellt mit `cloudCoverage`, mit Höhenprofil (flache Basis,
gerundete Köpfe), kurzem Licht-March zur Sonne (Selbstverschattung, Powder-Term), Winddrift und
langsamer Entwicklung. Die Farben folgen der Tageszeit (warm bei tiefer Sonne, dunkel nachts);
Blitze erhellen die Wolken von innen. `renderer.volumetricClouds = false` fällt auf die flache
2D-Schicht zurück (`volumetricCloudSteps`: Qualität vs. Kosten).

**Regenstreifen um die Kamera.** `weather::rainVolumeConfig(params, center, radius)` erzeugt
Tropfen in einer Box über der Kamera (`EmitterConfig::spawnBox`), die mit Endgeschwindigkeit fallen
und als bewegungsunscharfe Streifen gezeichnet werden (`EmitterConfig::streak` = Belichtungszeit);
Tropfen direkt vor der Linse werden ausgeblendet. Pro Frame neu zentrieren:

```cpp
rain.system.setEmitter(weather::rainVolumeConfig(ws.params(), cam.position - Vec3{0, 8, 0}, 16.f));
rain.system.update(dt);
```

**Untergrundabhängige Nässe.** Wie eine Fläche auf Regen reagiert, hängt davon ab, was sie ist —
pro G-Buffer-Material-ID: `renderer.setWetSurface(id, render::WetSurface::sealed())`.

| `WetSurface` | Glanz | Abdunkeln | Pfützen | für |
| --- | --- | --- | --- | --- |
| `sealed()` | 1 | 0,45 | ja | Kopfsteinpflaster, Asphalt, Platten, Stein, Plätze |
| `porous()` | 0,3 | 0,55 | in Mulden | Erde, Sand, Kies, Feldwege (dunkler, bleibt matt) |
| `wood()` | 0,55 | 0,4 | wenig | Bretter, Schindeln, Rinde |
| `vegetation()` | 0,12 | 0,22 | nein | Gras, Laub, Moos |
| `dry()` | 0 | 0 | nein | Glas, geschützte Teile, Innenräume |

Grün dominierte Albedo zählt unabhängig von der ID als Vegetation (`wetnessVegetationFromAlbedo`,
für Splat-texturiertes Terrain). Pfützen bilden sich auf ebenem versiegeltem Boden, sobald der
Regen anhält (`wetness > 0,3`), mit flacher Wassernormale — sie spiegeln; der SSR-Pass spiegelt
mit derselben nassen Rauheit (nasses Pflaster spiegelt die Häuser, die Wiese nicht). Die
nachlaufende `wetness` des Wetters hält den Boden nach dem Regen nass — die tiefe Sonne glitzert
dann auf der Straße. CPU-Zwilling: `render::wetSurfaceResponse()` in `render/wetness.hpp`.

**In einer generierten Welt:** `worldgen_screenshot --mode rain` rendert die Mode::World eines
Seeds: die Stadttor-Straße im Regen, das Dorf (nasser Feldweg vs. matte Wiese), ein Gewitter mit
Wolkentürmen und Blitz und die Straße nach dem Regen gegen die tiefe Sonne.

| Regen — Stadtstraße | Regen — Dorf |
| --- | --- |
| ![Straße](../../images/g38_world_rain_street.png) | ![Dorf](../../images/g38_world_rain_village.png) |
| **Gewitter** | **Nach dem Regen** |
| ![Gewitter](../../images/g38_world_rain_storm.png) | ![Danach](../../images/g38_world_rain_after.png) |

## Realistischer Effekt-Satz

Empfohlener Satz für eine wettergetriebene Außenszene (wie in `weather_screenshot` und
`worldgen_screenshot --mode daycycle`):

```cpp
auto& fx = scene.root().effects;
for (auto e : {render::Effect::Sky, render::Effect::VolumetricFog, render::Effect::CsmShadows,
               render::Effect::Hbao, render::Effect::Bloom, render::Effect::LensFlare,
               render::Effect::Anamorphic, render::Effect::Wetness, render::Effect::Ssr,
               render::Effect::Particles, render::Effect::Lightning})
    fx.enable(e);
fx.params.godRays = true;          // Lichtstrahlen zur Sonne, Stärke vom Wetter
renderer.enableCsmShadows(1024, 3);
// nach einem Tageszeit-Sprung / Kameraschnitt:
renderer.resetTemporalHistory();   // sonst blendet TAA das vorige Bild noch ein
```

## Demo + Ergebnis

`examples/weather_screenshot` — Platz mit Kisten und emissiver Säule, pro Wetterzustand gerendert
(`--weather clear|partly|overcast|rain|storm`, `--tod`, `--transition`, `--flash`):

- [g38_weather_clear.png](../../images/g38_weather_clear.png) — klarer Tag, wenige Wolken
- [g38_weather_partly.png](../../images/g38_weather_partly.png) — aufgelockerte Wolkendecke
- [g38_weather_overcast.png](../../images/g38_weather_overcast.png) — geschlossene Decke, gedämpfte Sonne
- [g38_weather_rain.png](../../images/g38_weather_rain.png) — Regenstreifen + nasser Boden (G22)
- [g38_weather_storm.png](../../images/g38_weather_storm.png) — Gewitter in der Dämmerung mit
  Blitz + emissivem Bolt (`--flash`)
- [g38_weather_transition.png](../../images/g38_weather_transition.png) — Frame mitten im
  Übergang (`--transition 8 --frames 32`)
- [g38_weather_dawn.png](../../images/g38_weather_dawn.png) — Morgensonne mit aufgelockerten Wolken
- [g38_weather_night.png](../../images/g38_weather_night.png) — klare Nacht: Sterne, mondbeschienene
  Kisten mit Mondschatten
- [g38_weather_moonrise.png](../../images/g38_weather_moonrise.png) — Vollmond-Aufgang im Osten
  (`--tod 19.9 --yaw -116`; `--moon <phase>`, `--doy <tag>` setzen Phase und Jahreszeit)

**Tag-Nacht-Wechsel einer generierten Welt** — `worldgen_screenshot --mode daycycle` rendert das
Mode::World-Dorf unter einem Wetterzustand zu vier Tageszeiten (Mittsommer, aufgelockerte Wolken):
Fenster (emissives Glas, geseedete 60 %) und Laternen gehen mit `nightFactor()` an.

| Morgen | Mittag |
| --- | --- |
| ![Morgen](../../images/g38_world_daycycle_dawn.png) | ![Mittag](../../images/g38_world_daycycle_noon.png) |
| **Abend** | **Nacht** |
| ![Abend](../../images/g38_world_daycycle_sunset.png) | ![Nacht](../../images/g38_world_daycycle_night.png) |

CI rendert alle in den `docs-screenshots`-Job (`docs/images/ci/g38_weather_*.png`).
Die Tageszyklus-Bilder landen in `docs/images/ci/manual/` (nicht PSNR-geprüft, wie das
Tropen-Bild). Tests: `tests/test_weather.cpp` (Unit: Übergänge, Sonnenpfad, Jahreszeiten,
Mondbahn/-phase, Mondlicht als Hauptlicht, Sterne, God-Ray-Stärke, Wind-Mischung über den kürzeren
Bogen, Nässe-Lag, Blitz-Zeitplan, Rain-Emitter-Konfig, Bolt-Mesh, Himmels- + Nachthimmel-Zwillinge,
Serialisierung) und `tests/gl_smoke_weather.cpp`
(Sky an/aus, Wetterzustände, Regen + Nässe, Blitz-Frame-Helligkeit).
