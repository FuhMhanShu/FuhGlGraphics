# FuhGlGraphics

### Eine prozedurale Echtzeit-Welt-Engine für C++17.

**Aus einem Seed wird eine lebendige Welt.**
Terrain, Flüsse, Städte, Vegetation und Leben erzeugen. Wetter, Bodenfeuchte und Feuer simulieren.
Alles in Echtzeit rendern. Die Welt von Hand bearbeiten — oder per MCP und KI steuern.

![Seed 1337, Mittelalter: Burg auf dem Hügel hinter der Stadtmauer, See und Gipfel](docs/images/showcase/hero.png)

<sub>Seed 1337 · ein Aufruf von `generateWorld()` · headless gerendert mit `fuhglgraphics_worldgen_screenshot`
(Software-Rendering, keine GPU nötig). Qt-frei, ohne Drittanbieter-Abhängigkeiten, auf
[FuhGLCore](https://github.com/FuhMhanShu/FuhGLCore). Jedes Bild in diesem Repository ist echte Engine-Ausgabe —
[so reproduzierst du es](docs/showcase.md#run-the-complete-showcase).</sub>

> 🇬🇧 **English version:** [README.md](README.md) · Die Seiten unter `docs/` sind englisch, die Tutorials
> auch auf Deutsch: [docs/de/tutorials/](docs/de/tutorials/README.md).

**Erzeugen. Streamen. Simulieren. Rendern. Bearbeiten. Per KI steuern.**
[Showcase](docs/showcase.md) · [In 30 Sekunden zur ersten Welt](#in-30-sekunden-zur-ersten-welt) · [Dokumentation](docs/README.md)


**Geplanter Ausbau:** prozedurale Dungeons/Raummodule und eigenständige Objekte aus unterschiedlichen Zeitepochen, mit gemeinsamem Asset-Katalog, Editorvorschau und Export. Siehe [Content-Roadmap](docs/world/procedural-game-assets.md) (Englisch).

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
2-Kern-Cloud-VM braucht die gesamte Pipeline etwa 0,75 s (37 + 6 + 10 + 331 + 328 + 29 ms).

### Deterministische Welten

Gleicher Seed, gleiche Parameter, gleiche Engine-Version → gleiche Welt. Jede Stufe hat einen Fingerabdruck,
sodass ein Unterschied die Stufe benennt, die abweicht. Echte Werte für `--mode stages --seed 1337 --era medieval`:

```
terrain      99a6e5ce158ba312        settlements  09f552595f7a24b4
hydrology    31707412cfeffffc        vegetation   9c669934ccbcd368
climate      feb5b81b5fa47cf8        life         3bbea46700bc1d72  (= worldHash(world).hex())
```

Gilt für die CPU-Daten; Kreaturen-Generatoren und die GPU-Ausgabe sind nicht gehasht, und eine Änderung am
Generator ändert den Hash absichtlich. Ein Golden-Hash ist in
[`tests/test_worldgen_determinism.cpp`](tests/test_worldgen_determinism.cpp) festgeschrieben.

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
python3 tools/check_layering.py            # layering ok: 66 module edges, all in the baseline
python3 tools/check_layering.py --report   # der gemessene Graph, inklusive der noch bestehenden Zyklen
```

Eine neue Abhängigkeitsverletzung lässt den CI-Build fehlschlagen; die bekannten Ausnahmen stehen mit Ursache
in der Doku. → [Architektur](docs/concepts/architecture.md) · [Engine-Überblick](docs/concepts/engine-overview.md)

---

## Was kannst du bauen?

- **Prozedurale Welten** — reproduzierbare Welten mit Terrain, Flüssen, Straßen, Siedlungen und Vegetation, in drei Epochen.
- **Lebendige Umgebungen** — Wetter, Feuchte, Vegetation und Feuer auf demselben Weltzustand.
- **Echtzeit-Szenen** — die erzeugte Welt mit der vollen Deferred-PBR-Pipeline.
- **Werkzeuge und Editoren** — den Welt-Zustand im mitgelieferten, Qt-freien Editor ansehen und ändern.
- **KI-gesteuerte Welten** — Engine-Operationen über MCP anbieten und dieselben Systeme programmatisch steuern.

---

## In 30 Sekunden zur ersten Welt

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/examples/fuhglgraphics_worldgen_screenshot --prefix meine_welt --mode world --seed 1337 --era medieval
```

Damit hast du aus einem Seed eine Welt erzeugt — `meine_welt_world_castle.png`, `meine_welt_panorama.png` und
fünf weitere Ansichten. (Der Build dauert einige Minuten. Headless unter Linux:
`-DFUHGL_LINUX_BACKEND=EGL` und `FUHGL_BACKEND=surfaceless`, Mesa llvmpipe genügt.) Voraussetzungen:
C++17-Compiler, CMake ≥ 3.20, OpenGL ≥ 3.3 (GL 4.3 aktiviert GPU-Partikel, -Skinning und -Culling).
FuhGLCore wird automatisch geholt. → [Vollständige Installation](docs/getting-started/installation.md)

---

## Die Engine lernen

Sieben Schritte von der leeren Szene zur KI-gesteuerten Welt (englisch;
[feature-bezogene Tutorials auch auf Deutsch](docs/de/tutorials/README.md)):

1. [Erste Szene](docs/tutorials/01-first-scene.md) · 2. [Modell laden](docs/tutorials/02-load-gltf.md) ·
3. [Lebendige Szene](docs/tutorials/03-living-scene.md) · 4. [Welt erzeugen](docs/tutorials/04-generate-a-world.md) ·
5. [Welt simulieren](docs/tutorials/05-simulate-the-world.md) · 6. [Per KI steuern](docs/tutorials/06-control-with-ai.md) ·
7. [Im Editor bauen](docs/tutorials/07-editor.md)

## Weiterlesen

[Showcase](docs/showcase.md) (jedes Bild mit dem Befehl dahinter) · [Dokumentation](docs/README.md) ·
[Entwicklung](docs/developer/development.md) · [Roadmap](docs/project/roadmap.md) ·
[Feature-Index (historische G-Nummern)](docs/project/feature-index.md)

## Lizenz

MIT — siehe [LICENSE](LICENSE).
