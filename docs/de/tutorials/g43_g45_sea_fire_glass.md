# G43–G45: Seegang, physikalisches Feuer + Hitzeflimmern, Glas

Drei Erweiterungen des G3-Deferred-Renderers: ein Seegang-Modell für die G13-Wasserfläche
(G43), ein volumetrisches Schwarzkörper-Feuer mit lichtbrechender Heißluftfahne (G44) und
ein Glas-Pass (G45). Die Physik steckt in reinen CPU-Funktionen (headless getestet), das
GLSL spiegelt sie.

## G43 — Seegang

```cpp
water::SeaState ss;
ss.windSpeed = water::beaufortToWindSpeed(7.f); // oder U10 in m/s
ss.windDirection = {0.3f, -1.f};                // Richtung, in die der Wind weht
ss.fetchKm = 300.f;                             // freie Wasserstrecke in Luv
ss.depth = 0.f;                                 // 0 = tiefes Wasser
ss.swellHeight = 1.5f;                          // optionale Dünung
water::SeaStateStats st = water::applySeaState(waterComponent.surface, ss);
// st.significantHeight (Hs), st.peakPeriod (Tp), st.peakWavelength,
// st.whitecapCoverage, st.douglas + water::douglasName(st.douglas)

// Auftrieb: Höhe + Normale an fester Position (invertiert die Gerstner-Verschiebung)
fuhgl::math::Vec3 n;
float h = waterComponent.surface.sampleHeight({x, z}, &n);
```

1. **Wachstum** (CEM/JONSWAP): `g·Hs/U² = 0,0016·√X`, `g·Tp/U = 0,286·X^(1/3)` mit
   `X = g·F/U²`, gedeckelt bei ausgereifter See; in flachem Wasser `Hs ≤ 0,6·h`.
2. **Spektrum**: JONSWAP (γ = 3,3) in logarithmischen Frequenzbändern (0,7–6 ωp, bzw. bis
   zur kürzesten vom Mesh auflösbaren Welle), Amplituden `a = √(2 S Δω)`, normiert auf
   `Σa²/2 = Hs²/16` — die kurzen, steilen Windwellen sind enthalten.
3. **Dispersion**: `ω² = g k tanh(k h)` → Wellenlänge und Phasengeschwindigkeit.
4. **Richtungen**: Mitsuyasu-`cos^2s`-Streuung.
5. **Trochoiden**: jede Komponente ist eine Gerstner-Welle mit Faktor Q (`choppiness`).
6. **Brechen**: Faltet die Jacobi-Determinante der horizontalen Verschiebung (J → 0),
   bricht der Kamm → Schaumkronen, skaliert mit der Monahan-Bedeckung `W = 3,84·10⁻⁶ U^3,41`.

Opt-in-Parameter (setzt `applySeaState`, Defaults = bisheriger G13-Look): `sssStrength`,
`bottomlessDepth` (offene See ohne Grund), `detailFadeDistance` (kein Moiré),
`pointLightGlitter`. MCP: `water_set_sea_state`.

| Beaufort 3 | Beaufort 6 | Beaufort 9 |
| --- | --- | --- |
| ![](../../images/g43_sea_beaufort3.png) | ![](../../images/g43_sea_beaufort6.png) | ![](../../images/g43_sea_beaufort9.png) |

## G44 — Feuer und Hitzeflimmern

```cpp
auto& fc = scene.root().createChild("campfire").attach<scene::FireComponent>();
fc.fire.radius = 0.3f; fc.fire.height = 1.25f; fc.fire.temperature = 1550.f;
fc.fire.plumeHeight = 2.4f; fc.lightIntensity = 6.f;
scene.root().effects.enable(render::Effect::Fire);
scene.root().effects.enable(render::Effect::HeatHaze);
// pro Frame: fc.update(dt); scene.fillFrame(frame, ...); renderer.setFires(&frame.fires);
```

- **Farbe = Temperatur**: `blackbodyRgb(T)` integriert das Planck-Spektrum über die
  CIE-1931-Normspektralwertkurven; `blackbodyLuminance(T)` liefert die relative Leuchtdichte.
  Flamme, Feuerlicht, Flammen-Sprites und Glut (`EmitterConfig::temperature`, kühlt über die
  Lebensdauer ab) nutzen dieselbe Kurve.
- **Flammenvolumen** (`Effect::Fire`): Raymarching eines Temperaturfelds aus mehreren
  schwankenden Flammenzungen mit aufwärts advektierter Turbulenz; Emission =
  Schwarzkörperstrahlung × Rußdichte, abgekühlter Ruß darüber absorbiert.
- **Hitzeflimmern** (`Effect::HeatHaze`): Heiße Luft bricht schwächer (Gladstone–Dale
  `n − 1 = 2,93·10⁻⁴ · 288 K / T`). Über der Flamme steigt eine Morton–Taylor–Turner-Fahne
  mit turbulenten Grenzflächen; der Pass integriert den Gradienten von n quer zum Sehstrahl
  und verschiebt den Hintergrund um den Ablenkwinkel. `hazeStrength = 1` ist physikalisch —
  das ist auf wenige Meter etwa ein Pixel (vor allem in Bewegung sichtbar); das Bild unten
  nutzt `--haze 6`.

| Totale | durch die Heißluft (`--haze 6`) | Flamme |
| --- | --- | --- |
| ![](../../images/g44_zombie_cave_wide.png) | ![](../../images/g44_zombie_cave_haze.png) | ![](../../images/g44_zombie_cave_fire.png) |

## G45 — Glas

```cpp
auto& g = scene.root().createChild("ball").attach<scene::GlassComponent>();
g.mesh = &sphereMesh;                 // glatte Normalen sind wichtig
g.material = render::crystalGlass();  // n 1,70, Abbe 30, massiv
scene.root().effects.enable(render::Effect::Glass);
renderer.setGlass(&frame.glass);      // Glas landet nicht im G-Buffer
```

Exakte Fresnel-Gleichungen, Dispersion (Cauchy aus Brechzahl + Abbe-Zahl), dünne Scheiben
(Parallelversatz) vs. massive Körper (zweite Brechung an der Rückseite → die Kristallkugel
zeigt Feuer und Zombie kopfüber), Beer–Lambert-Absorption, Milchglas (`roughness`),
Spiegelungen, GGX-Glanzlichter. Grenzen: kein Glas hinter Glas, Partikel *vor* einem
Glasobjekt werden verdeckt, kein Schattenwurf.

![](../../images/g45_zombie_cave_glass.png)

## Showcase

`fuhglgraphics_zombie_cave_screenshot --prefix g44_zombie_cave --shot 0|1|2|3 [--haze 1]` —
nasse Höhle, nur vom Lagerfeuer beleuchtet: ein Zombie hinter den Flammen, ein zweiter
lauert im Tunnel, Laterne, Flasche, Kristallkugel, Knochen, Pfütze, Horror-Grading (G40).

## Tests

`tests/test_fx_physics.cpp` (reine CPU-Physik) und `tests/gl_smoke_fx.cpp` (headless GL).
