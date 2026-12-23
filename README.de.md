# FuhGlGraphics

### Eine prozedurale Echtzeit-Welt-Engine für C++17.

**Aus einem Seed wird eine lebendige Welt.**
Terrain, Flüsse, Städte, Vegetation und Leben erzeugen. Wetter, Bodenfeuchte und Feuer simulieren.
Alles in Echtzeit rendern. Die Welt von Hand bearbeiten — oder per MCP und KI steuern.

![Seed 1337, Mittelalter: Burg auf dem Hügel hinter der Stadtmauer, See und Gipfel](docs/images/showcase/hero.png)

<sub>Seed 1337 · ein Aufruf von `generateWorld()` · headless gerendert mit `fuhglgraphics_worldgen_screenshot`
(Software-Rendering, keine GPU nötig). Qt-frei, ohne Drittanbieter-Abhängigkeiten, auf
[FuhGLCore](https://github.com/FuhMhanShu/FuhGLCore). Jedes Bild in diesem Repository ist echte Engine-Ausgabe —
[so reproduzierst du es](docs/demos.md#keeping-this-page-true).</sub>

> 🇬🇧 **English version:** [README.md](README.md) · Die Seiten unter `docs/` sind englisch, die Tutorials
> auch auf Deutsch: [docs/de/tutorials/](docs/de/tutorials/README.md).

**[Was du bekommst – und wie schnell](#was-du-bekommst--und-wie-schnell) · [Was die Engine kann](#was-die-engine-kann) ·
[In 30 Sekunden zur ersten Welt](#in-30-sekunden-zur-ersten-welt) · [Alle Tech-Demos](docs/demos.md) ·
[Showcase](docs/showcase.md) · [Dokumentation](docs/README.md)**

---

## Was du bekommst – und wie schnell

Jeweils ein Befehl. Die Zeiten sind gemessene Gesamtlaufzeiten — Erzeugen, Backen, Rendern aller Bilder,
PNGs schreiben — **mit Software-Rendering auf einer 4-Kern-Cloud-VM ohne GPU** (Mesa llvmpipe). Mit GPU
ist der Render-Anteil deutlich schneller; der CPU-Anteil der Generierung bleibt gleich.

| Du willst … | Du startest | Dauer | Du bekommst |
| --- | --- | --- | --- |
| **eine ganze Welt als Daten** | `generateWorld(worldPresetParams(1337))` — reine CPU, kein GL | **0.73 s** | Terrain, Flüsse, Biome, ummauerte Stadt mit Burg, Dörfer, ein Straßennetz, ~107 Häuser, Bäume, Leben — reproduzierbar bis auf den [Hash](#deterministische-welten) |
| **diese Welt gerendert** | `fuhglgraphics_worldgen_screenshot --mode world --seed 1337` | 2.6 min | [Karte, Panorama und fünf Bodenansichten](docs/demos.md#world) |
| **eine beleuchtete PBR-Szene** | `fuhglgraphics_scene_screenshot` | 3.1 s | [Deferred PBR, Kaskadenschatten, IBL, TAA](docs/demos.md#scene-graph) |
| **ein Gewitter, das zum Waldbrand wird** | `fuhglgraphics_worldgen_screenshot --mode firestory` | 1.2 min | [fünf Bilder eines simulierten Feuers](docs/demos.md#wildfire) |
| **ein gewachsenes Dorf** | `fuhglgraphics_grown_world_screenshot --scene village` | 1.9 s | [Platz, Brunnen, Wege, gealterte Häuser mit Efeu](docs/demos.md#grown-village) |
| **eine Höhle mit Bach und Fauna** | `fuhglgraphics_grown_world_screenshot --scene cave` | 3.6 s | [Kristalle, leuchtende Pilze, Fledermäuse, Olme, Fische](docs/demos.md#grown-cave) |
| **ein möbliertes Dungeon-Level** | `fuhglgraphics_dungeon_level_screenshot --era medieval` | 0.7 s | [Räume mit Rollen, Türen, Props, Lichter](docs/demos.md#dungeon-levels) |
| **30 Spiel-Props je Epoche** | `fuhglgraphics_medieval_props_screenshot --mode lineup` | 0.3 s | [Möbel, Türen, Werkzeug, Behälter, Lampen mit LODs](docs/demos.md#props) |
| **Charaktere und Kreaturen** | `fuhglgraphics_creature_lineup` | 2.7 min | [Menschen, Zombies, Kreaturen, Laufposen](docs/demos.md#lineups) |
| **Flüsse und Wasserfälle** | `fuhglgraphics_river_screenshot --shot all` | 48 s | [ein Fluss sucht sich seinen Weg ins Tal](docs/demos.md#rivers) |
| **alles in einem Bild** | `fuhglgraphics_apocalypse_showcase` | 1.4 min | [brennendes Dorf, 90 Zombies, 60 000 Grasbüschel](docs/demos.md#apocalypse) |
| **eine KI, die die Szene bearbeitet** | MCP `tools/call` → `fuhglgraphics_mcp_server` / Editor-Konsole | 1.2 s | [rückgängig machbare, protokollierte Änderungen](#die-engine-lässt-sich-per-ki-steuern) |
| **jede Demo, von null** | `cmake --build build -j`, dann `tools/render_demos.sh` | Build about 3 min, Demos 20.1 min | [alle 60 Tech-Demos](docs/demos.md) |

Die Bausteine sind genauso direkt: ein Aufruf von `generateVillage`, `generateDungeonLevel`,
`generateCaveLevel`, `generateMedievalProp`, `VegetationGenerator`, `generateCaveCreature`, … liefert reine
Mesh- und Platzierungsdaten, die du rendern, streamen, exportieren oder an eine Game-Engine geben kannst.

### Was kannst du bauen?

- **Prozedurale Welten** — reproduzierbare Welten mit Terrain, Flüssen, Straßen, Siedlungen und Vegetation, in drei Epochen ([Tutorial](docs/tutorials/04-generate-a-world.md)).
- **Lebendige Umgebungen** — Wetter, Feuchte, Vegetation und Feuer auf demselben Weltzustand ([Tutorial](docs/tutorials/05-simulate-the-world.md)).
- **Echtzeit-Szenen** — die erzeugte Welt mit der vollen Deferred-PBR-Pipeline ([Tutorial](docs/tutorials/01-first-scene.md)).
- **Spielinhalte** — möblierte Dungeons, Höhlen, Ruinen, Dörfer und Epochen-Props für dein eigenes Spiel ([Tutorial](docs/de/tutorials/pa3_gewachsene_welt.md)).
- **Werkzeuge und Editoren** — den Welt-Zustand im mitgelieferten, Qt-freien Editor ansehen und ändern ([Tutorial](docs/tutorials/07-editor.md)).
- **KI-gesteuerte Welten** — Engine-Operationen über MCP anbieten und dieselben Systeme programmatisch steuern ([Tutorial](docs/tutorials/06-control-with-ai.md)).

---

## Was die Engine kann

60 Tech-Demos, eine pro System — ein Klick aufs Bild zeigt Befehl, Systeme und Laufzeit (englisch).

| | | | |
| --- | --- | --- | --- |
| [![Deferred PBR renderer](docs/images/demos/deferred.png)](docs/demos.md#deferred)<br>**Deferred PBR renderer** | [![Landscape, sky, god rays, shadow kit](docs/images/demos/landscape.png)](docs/demos.md#landscape)<br>**Landscape, sky, god rays, shadow kit** | [![Voxel cone traced GI](docs/images/demos/voxel-gi.png)](docs/demos.md#voxel-gi)<br>**Voxel cone traced GI** | [![Parallax occlusion mapping](docs/images/demos/parallax.png)](docs/demos.md#parallax)<br>**Parallax occlusion mapping** |
| [![Lens flare, anamorphic streaks, HBAO](docs/images/demos/lens-flare.png)](docs/demos.md#lens-flare)<br>**Lens flare, anamorphic streaks, HBAO** | [![Volumetric fog and clouds](docs/images/demos/volumetric-fog.png)](docs/demos.md#volumetric-fog)<br>**Volumetric fog and clouds** | [![Weather system](docs/images/demos/weather.png)](docs/demos.md#weather)<br>**Weather system** | [![Water](docs/images/demos/water.png)](docs/demos.md#water)<br>**Water** |
| [![Rivers and waterfalls](docs/images/demos/rivers.png)](docs/demos.md#rivers)<br>**Rivers and waterfalls** | [![Fire, heat haze and glass](docs/images/demos/fire-glass.png)](docs/demos.md#fire-glass)<br>**Fire, heat haze and glass** | [![Ice cave](docs/images/demos/ice-cave.png)](docs/demos.md#ice-cave)<br>**Ice cave** | [![Sunrise: every effect at once](docs/images/demos/sunrise.png)](docs/demos.md#sunrise)<br>**Sunrise: every effect at once** |
| [![2D UI layer](docs/images/demos/ui.png)](docs/demos.md#ui)<br>**2D UI layer** | [![Photogrammetry-style scan assets](docs/images/demos/scan-assets.png)](docs/demos.md#scan-assets)<br>**Photogrammetry-style scan assets** | [![SDF and fractals](docs/images/demos/mandelbulb.png)](docs/demos.md#mandelbulb)<br>**SDF and fractals** | [![Ecophysiological vegetation](docs/images/demos/vegetation.png)](docs/demos.md#vegetation)<br>**Ecophysiological vegetation** |
| [![A whole world from a seed](docs/images/demos/world.png)](docs/demos.md#world)<br>**A whole world from a seed** | [![Simulation: a storm becomes a wildfire](docs/images/demos/wildfire.png)](docs/demos.md#wildfire)<br>**Simulation: a storm becomes a wildfire** | [![Grown village](docs/images/demos/grown-village.png)](docs/demos.md#grown-village)<br>**Grown village** | [![Cave with a stream and its fauna](docs/images/demos/grown-cave.png)](docs/demos.md#grown-cave)<br>**Cave with a stream and its fauna** |
| [![Furnished dungeon levels](docs/images/demos/dungeon-levels.png)](docs/demos.md#dungeon-levels)<br>**Furnished dungeon levels** | [![Period props (medieval, antique, modern)](docs/images/demos/props.png)](docs/demos.md#props)<br>**Period props (medieval, antique, modern)** | [![Character pipeline](docs/images/demos/characters.png)](docs/demos.md#characters)<br>**Character pipeline** | [![Strand hair + simulated garments](docs/images/demos/hair-cloth.png)](docs/demos.md#hair-cloth)<br>**Strand hair + simulated garments** |
| [![Procedural creatures](docs/images/demos/creatures.png)](docs/demos.md#creatures)<br>**Procedural creatures** | [![Humans, zombies, creatures: line-ups](docs/images/demos/lineups.png)](docs/demos.md#lineups)<br>**Humans, zombies, creatures: line-ups** | [![The end of the valley](docs/images/demos/apocalypse.png)](docs/demos.md#apocalypse)<br>**The end of the valley** | [![Editor console = MCP tool calls](docs/images/demos/editor-console.png)](docs/demos.md#editor-console)<br>**Editor console = MCP tool calls** |

| Bereich | Systeme | Demos |
| --- | --- | --- |
| **Renderer** | Deferred PBR, IBL, Kaskaden-/Punkt-/Kontaktschatten (PCF, PCSS, VSM), SSAO/HBAO, SSR, Light-Probes, Screen-Space-GI, Voxel-Cone-Tracing-GI, Decals, Parallax-Occlusion-Mapping, Subsurface, physikalische Atmosphäre, Wolkenschatten, Terrain-Schichten, Render-Graph mit Zeitmessung je Pass, GPU-Culling + Indirect Draw | [Renderer](docs/demos.md#renderer-lighting-shadows-global-illumination) |
| **Post-Processing** | Bloom, Lens Flare, anamorphe Streifen, chromatische Aberration, DoF (Hex-Bokeh), TAA, FSR1-artiges Upscaling, 4 Tonemapper, Vignette/Körnung, eigene Post-Pässe, Comic-Look, Debug-HUD | [Post](docs/demos.md#post-processing) |
| **Atmosphäre und Elemente** | volumetrischer Nebel und Wolken, Wetter-Zustandsautomat mit Tageslauf und Blitzen, Nässe und Pfützen, GPU-Partikel, Gerstner-Wasser, Seegang aus Wind/Fetch/Tiefe, Flüsse und Wasserfälle, Schwarzkörper-Feuer, Hitzeflimmern, Glas | [Elemente](docs/demos.md#atmosphere-weather-water-fire-glass) |
| **Szene und Assets** | Szenengraph, glTF-2.0-Import, `.fasset`/JSON-Serialisierung, Picking, CPU- und GPU-Skinning, Animations-Clips, 2D-UI-Layer (im Raum und als HUD), Photogrammetrie-artige Scan-Assets | [Szene](docs/demos.md#scene-assets-animation-ui) |
| **Prozedurale Bausteine** | Noise, Marching Cubes, L-Systeme, Wave Function Collapse, Voronoi, SDF/Fraktale, Terrain + LOD, ökophysiologische Vegetation, Impostors | [Bausteine](docs/demos.md#procedural-building-blocks) |
| **Welten** | Welt-Generator in sechs Stufen (Terrain → Hydrologie → Klima → Siedlungen → Vegetation → Leben), drei Epochen, Straßen und Brücken, Städte, Häuser, Landmarken, Import echter Geländedaten, Chunk-Streaming, gekoppelte Wetter-/Feuchte-/Feuer-Simulation | [Welten](docs/demos.md#worlds) |
| **Spielinhalte** | modulare Dungeons, möblierte Dungeon-Level, gewachsene Höhlen mit Bächen, gewachsene Dörfer, Ruinen, Verwitterung, Bewuchs, 30 Epochen-Props je Epoche (Mittelalter, Antike, Moderne) | [Inhalte](docs/demos.md#game-content-levels-and-props) |
| **Charaktere** | Anatomie ab den Gelenken (Knochen → Muskeln → Haut → Haare), DQS/PSD-Skinning, SSSS-Haut, Strähnenhaar, Stoffsimulation, prozedurale Kreaturen, Zombies, Höhlenfauna | [Charaktere](docs/demos.md#characters-and-creatures) |
| **Editor und KI** | Qt-freier Editor auf einem rückgängig machbaren Command-Stack, 50 MCP-Tools über JSON-RPC, Konsole = MCP-Aufrufe | [Editor](docs/demos.md#editor-and-ai-control) |

Was noch offen ist, steht ehrlich in der [Roadmap](docs/project/roadmap.md) und im
[Plan für Spielinhalte](docs/world/procedural-game-assets.md#status-what-already-ships).

---

## In 30 Sekunden zur ersten Welt

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/examples/fuhglgraphics_worldgen_screenshot --prefix meine_welt --mode world --seed 1337 --era medieval
```

Damit hast du aus einem Seed eine Welt erzeugt — `meine_welt_world_castle.png`, `meine_welt_panorama.png` und
fünf weitere Ansichten. Der Build dauert about 3 min auf 4 Kernen; der Welt-Lauf 2.6 min mit
Software-Rendering und Sekunden mit GPU. Headless unter Linux: `-DFUHGL_LINUX_BACKEND=EGL` und
`FUHGL_BACKEND=surfaceless`, Mesa llvmpipe genügt. Voraussetzungen: C++17-Compiler, CMake ≥ 3.20,
OpenGL ≥ 3.3 (GL 4.3 aktiviert GPU-Partikel, -Skinning und -Culling). FuhGLCore wird automatisch geholt.
→ [Vollständige Installation](docs/getting-started/installation.md)

---

## Ein Seed. Eine Welt.

Ein Seed und ein paar Weltparameter erzeugen eine reproduzierbare Welt mit Terrain, Flüssen, Biomen,
Straßen, Siedlungen, Vegetation und Umgebungsleben. Die Pipeline ist explizit — sechs Stufen, jede liest, was
die vorigen erzeugt haben:

```
Seed + Parameter → Terrain → Hydrologie → Klima → Siedlungen → Vegetation → Leben → GeneratedWorld
```

![Derselbe Seed nach jeder der sechs Stufen](docs/images/showcase/generate.gif)

`GeneratedWorld` sind reine CPU-Daten — dieselben Daten lesen Renderer, Streamer und Simulation. Auf einer
4-Kern-Cloud-VM braucht die gesamte Pipeline etwa 0,73 s (39 + 6 + 9 + 366 + 283 + 27 ms).

### Deterministische Welten

Gleicher Seed, gleiche Parameter, gleiche Engine-Version → gleiche Welt. Jede Stufe hat einen Fingerabdruck,
sodass ein Unterschied die Stufe benennt, die abweicht. Echte Werte für `--mode stages --seed 1337 --era medieval`:

```
terrain      99a6e5ce158ba312        settlements  09f552595f7a24b4
hydrology    31707412cfeffffc        vegetation   e0ad68c3af81b1f7
climate      feb5b81b5fa47cf8        life         d2ad4f0dfc1c87cd  (= worldHash(world).hex())
```

Gilt für die CPU-Daten; Kreaturen-Generatoren und die GPU-Ausgabe sind nicht gehasht, und eine Änderung am
Generator ändert den Hash absichtlich (und erhöht `kWorldVersion`). Ein Golden-Hash ist in
[`tests/test_worldgen_determinism.cpp`](tests/test_worldgen_determinism.cpp) festgeschrieben. Die Parameter einer Welt
werden zusammen mit dieser Version als JSON gespeichert (`procedural/worldgen_json.hpp`,
[Saving a world](docs/concepts/procedural-worlds.md#saving-a-world), englisch).

```cpp
WorldGenParams p = worldPresetParams(1337);
p.era = Era::Medieval;
GeneratedWorld world = generateWorld(p);          // reine CPU, kein GL-Kontext
std::string fingerprint = worldHash(world).hex();
```

→ [Weltgenerierung](docs/world/world-generation.md) · [Architektur der Generierung (englisch)](docs/concepts/procedural-worlds.md)

---

## Die Welt lebt

Kein Wettersystem, kein Feuersystem und kein Vegetationssystem nebeneinander — eine Kette aus Ursache und
Wirkung auf einem gemeinsamen Raster:

```
Sturm → Regen / Trockenheit → Bodenfeuchte → Vegetation → Brennstoff → Blitz → Feuer → Brandnarben
```

### Ein Sturm wird zum Waldbrand

| 1 · Frühling | 2 · Der Einschlag | 3 · Zündung | 4 · Waldbrand | 5 · Danach |
| --- | --- | --- | --- | --- |
| ![](docs/images/showcase/fire_1_spring.png) | ![](docs/images/showcase/fire_2_storm.png) | ![](docs/images/showcase/fire_3_ignition.png) | ![](docs/images/showcase/fire_4_wildfire.png) | ![](docs/images/showcase/fire_5_aftermath.png) |

Fünf Bilder, eine Kamera, aus dem laufenden Simulationszustand. Nichts wird von Hand angezündet: Ein trockenes
Gewitter speist `SimInputs::lightningFlash` in `world::WorldSimulation`; die Simulation wählt die
Einschlagzelle selbst, zündet nur bei trockenem Brennstoff, und der Wind treibt das Feuer. Verbrannte Bäume
lichten sich, das Terrain wird aschfarben. Ehrlicher Umfang: ein lokales Ereignis auf einem groben Raster
(wenige Prozent der Zellen), keine Strömungssimulation; Tiere und Siedlungen werden nicht simuliert.
([Animierte Version](docs/images/showcase/wildfire.gif))

```sh
./build/examples/fuhglgraphics_worldgen_screenshot --prefix fire --mode firestory --seed 1337
```

| Morgen | Mittag | Abend | Nacht |
| --- | --- | --- | --- |
| ![](docs/images/showcase/day_dawn.png) | ![](docs/images/showcase/day_noon.png) | ![](docs/images/showcase/day_sunset.png) | ![](docs/images/showcase/day_night.png) |

→ [Simulation (englisch)](docs/concepts/simulation.md) · [Wetter](docs/world/weather.md) · [Feuer](docs/rendering/fire.md)

---

## Eine Welt. Ein Frame.

![Wasser: Wellen, Reflexion, Refraktion, Schaum](docs/images/showcase/water.png)

Jeder Frame durchläuft denselben Render-Graph, in dieser Reihenfolge:

```
Reflexion → Schatten → G-Buffer → SSAO/HBAO → Beleuchtung → GI → SSR → Wasser → Partikel → Feuer
→ Hitzeflimmern → Glas → Volumetrik → Bloom → Lens Flare → TAA → Upscale → Chromatische Aberration
→ DoF → Tonemap → [eigene Post-Pässe] → Present
```

Ein vollständiger Echtzeit-Renderer: Deferred PBR mit IBL, Kaskaden- und Punktschatten, SSR, Screen-Space-GI,
TAA mit Upscaling, Volumetrik, Wasser, Feuer, Glas, Partikel. Der Graph misst CPU-/GPU-Zeit je Pass und VRAM.
→ [Der Renderer](docs/rendering/deferred-renderer.md)

**GPU-getrieben, wo es zählt — und ehrlich, wo nicht:** Instanzierte Inhalte (Vegetation, Props, Häuser)
werden auf der GPU gecullt, mit LOD versehen und mit einem Indirect-Draw je Batch gezeichnet (GL ≥ 4.3); auf
GL 3.3 läuft derselbe Test auf der CPU. Das Frustum-Culling der Szenenknoten ist heute ein CPU-Pass.

**Streaming:** Kamera → Streaming-Raster → Chunk-Anfragen → Aufbau auf Worker-Threads → fertig →
Upload mit Budget → resident (mit LOD) → entladen (optional in einen LRU-Cache). Ein Chunk wird erst
angehängt, wenn er vollständig ist. → [Streaming (englisch)](docs/world/streaming.md)

---

## Die Engine lässt sich per KI steuern

![Editor-Konsole: drei Tool-Aufrufe, eine rote Kugel, das Command-Log](docs/images/showcase/editor_console.png)

Das Bild entsteht aus drei Konsolenzeilen — denselben `tools/call`-Anfragen, die ein MCP-Client sendet:

```text
scene_add_shape    {"shape":"sphere","name":"ball","radius":0.8,"translation":[0,0.9,2]}
scene_set_material {"name":"ball","albedo":[0.9,0.15,0.1],"metallic":0.9,"roughness":0.25}
scene_add_light    {"type":"point","name":"lamp","translation":[-2,1.8,1],"color":[0.3,0.5,1.0],"intensity":40,"range":8}
```

```
Mensch / KI → Editor bzw. MCP → Command-System (rückgängig machbar, protokolliert) → Welt-Zustand
```

Wichtig ist nicht die Zahl der Tools (50), sondern dass die Engine sinnvolle Operationen — Knoten anlegen,
Material setzen, Effekt schalten, Terrain malen, Welt erzeugen — über ein gemeinsames Command- und
Zustandsmodell anbietet. Was gebunden ist, hängt vom Host ab: Der mitgelieferte MCP-Server hat keinen
Command-Stack (kein Undo), keine Simulation und keinen Renderer; es gibt kein Tool, das ein gerendertes Bild
zurückgibt. Die Editor-Konsole bindet Command-Stack und GL-Meshes. `sim_*` / `weather_*` brauchen eine
Anwendung, die sie bindet — keiner der mitgelieferten Hosts tut das.
→ [Automatisierung (englisch)](docs/editor/automation.md) · [Tutorial 6](docs/tutorials/06-control-with-ai.md)

---

## Eine Architektur, die sich selbst prüft

Die Architektur-Dokumentation ist **aus dem Code gemessen, nicht idealisiert gezeichnet**:

```sh
python3 tools/check_layering.py            # layering ok: 67 module edges, all in the baseline
python3 tools/check_layering.py --report   # der gemessene Graph, inklusive der noch bestehenden Zyklen
```

Eine neue Abhängigkeitsverletzung lässt den CI-Build fehlschlagen; die bekannten Ausnahmen stehen mit Ursache
in der Doku. → [Architektur](docs/concepts/architecture.md) · [Engine-Überblick](docs/concepts/engine-overview.md)

---

## Die Engine lernen

Acht Schritte von der leeren Szene zur KI-gesteuerten, gewachsenen Welt (englisch;
[feature-bezogene Tutorials auch auf Deutsch](docs/de/tutorials/README.md)):

1. [Erste Szene](docs/tutorials/01-first-scene.md) · 2. [Modell laden](docs/tutorials/02-load-gltf.md) ·
3. [Lebendige Szene](docs/tutorials/03-living-scene.md) · 4. [Welt erzeugen](docs/tutorials/04-generate-a-world.md) ·
5. [Welt simulieren](docs/tutorials/05-simulate-the-world.md) · 6. [Per KI steuern](docs/tutorials/06-control-with-ai.md) ·
7. [Im Editor bauen](docs/tutorials/07-editor.md) · 8. [Eine Welt wachsen lassen](docs/tutorials/08-grow-a-world.md)
   ([deutsch](docs/de/tutorials/pa3_gewachsene_welt.md))

## Weiterlesen

[Tech-Demos](docs/demos.md) (jedes System mit Bild, Befehl und Laufzeit) · [Showcase](docs/showcase.md) (jedes Bild mit dem Befehl dahinter) · [Dokumentation](docs/README.md) ·
[Entwicklung](docs/developer/development.md) · [Roadmap](docs/project/roadmap.md) ·
[Feature-Index (historische G-Nummern)](docs/project/feature-index.md)

## Lizenz

[PolyForm Noncommercial 1.0.0](LICENSE): kostenlos für Privatleute, Schulen und andere nichtkommerzielle Nutzung.
Kommerzielle Nutzung braucht eine kostenpflichtige Lizenz. Einzelheiten: [LICENSING.de.md](LICENSING.de.md).
