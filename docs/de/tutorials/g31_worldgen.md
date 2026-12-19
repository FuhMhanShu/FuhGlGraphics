# Tutorial G31 — World-Generator (ganze Welt, Landschaft oder Stadt)

> 🇬🇧 **English version:** [docs/en/tutorials/g31_worldgen.md](../../en/tutorials/g31_worldgen.md)

**Ziel:** mit einem Funktionsaufruf eine komplette prozedurale **Welt „aus einem Guss“** —
Terrain, Stadt, Dörfer, Weiler, ein gemeinsames Straßennetz, Vegetation — oder nur eine
**Landschaft** bzw. **Stadt** generieren: `procedural::generateWorld(params)` in `procedural/worldgen.hpp`. Ein Parameter-Sruct
(`WorldGenParams`) wählt den Modus; das Ergebnis (`GeneratedWorld`) sind reine CPU-Daten —
Höhenfeld, WFC-Platzierungen, `MeshData`, platzierte Meshes — die man an eine `scene::Scene`
hängt. Deterministisch pro Seed, kein GL für die Generierung nötig.

![G31 die ganze Welt von oben: WFC-Stadt auf ihrem nivellierten Plateau (oben links), Seen und Flüsse, Dörfer und Weiler, alle über ein Straßennetz verbunden](../../images/g31_worldgen_world_map.png)

## Anwendung

```cpp
#include <fuhglgraphics/procedural/worldgen.hpp>

using fuhglgraphics::procedural::WorldGenParams;
using fuhglgraphics::procedural::generateWorld;

WorldGenParams p;
p.mode = WorldGenParams::Mode::Landscape;   // oder Mode::City / Mode::World
p.seed = 777;
const auto world = generateWorld(p);

// eine ganze Welt ad hoc, aus dem fertigen Preset:
const auto w = generateWorld(procedural::worldPresetParams(/*seed=*/42));
```

## Modus Welt — eine Welt „aus einem Guss“ (`Mode::World`)

`Mode::World` fährt die Landschafts-Pipeline und komponiert auf demselben Terrain eine
**Siedlungshierarchie** — alle Teile kennen einander, nichts wird app-seitig zusammengeklebt:

```cpp
WorldGenParams p = procedural::worldPresetParams(777); // 380-m-Terrain, See + Flüsse,
                                                       // 1 Stadt, 3 Dörfer, 4 Weiler
p.cityCount = 1;          // WFC-Städte (nutzen cityGrid / cellSize / houseStyle / roadSurface ...)
p.villageCount = 3;       // Dörfer: Highway-Knoten, Stadthäuser um den Anger
p.housesPerVillage = 14;
p.settlementCount = 4;    // Weiler (je housesPerSettlement Häuser)
p.cityPadBlend = 14.f;    // weicher Übergangsring zwischen Stadtplateau und Terrain
const GeneratedWorld w = generateWorld(p);

w.settlements;            // kind City / Village / Hamlet, center, roadHub, Haus-Bereich
w.buildings;              // Dorf- + Weilerhäuser (Weltkoordinaten, zur Straße, auf Pads)
w.cities;                 // PlacedCity: origin (Plattenoberkante), halfExtent, WFC-Zellen, Tor(e),
                          // ground/roads/pavements/districts + buildings/bushes (STADT-LOKAL —
                          // unter einen nach origin verschobenen Knoten hängen)
w.roads; w.bridges; w.roadProps;     // das EINE G38-Netz zwischen allen Siedlungen
w.heightmap; w.splatmap; ...         // Terrain inkl. Stadtplateau + Hauspads
```

Ablauf:

1. **Terrain, Hydrologie, Klima** — wie im Landschaftsmodus (unten).
2. **Stadtstandorte** — quadratische Kandidaten auf einem Raster werden bewertet nach Ebenheit
   (Standardabweichung des Terrains unter der Platte), Wasser unter der Platte (≤ 45 %, das
   Plateau wird zur Kaimauer), Abstand zum nächsten See/Fluss (Chamfer-Distanzfeld über Wasser +
   starke Abflussrinnen), Zentralität und Biom. Das beste Quadrat wird auf die Median-Landhöhe
   (≥ Pegel + 1,2) **nivelliert**, mit einem Smoothstep-Übergangsring in Form eines
   abgerundeten Quadrats (`cityPadBlend`).
3. **Dorfstandorte** — flacher, trockener Dorfkern (≤ 15 % Wasser im 0,6-fachen Radius), Wasser
   in der Nähe, verteilt weg von der Stadt und voneinander; der Boden wird sanft eingeebnet
   („Dorfanger“).
4. Steigungs-/Splat-/Klimakarten werden auf dem nivellierten Terrain **neu berechnet**.
5. **Stadttor** — nach dem WFC-Solve wandelt `openCityGate()` die Grundstückszellen zwischen
   Rand und erster Straße in eine gerade Torstraße um, auf der Seite, die zu den anderen
   Siedlungen zeigt **und außen trockenes Land hat** (kein Tor in den See). Die erreichte
   Straßenzelle wird aufgewertet (Sackgasse → Straße, Straße → T, T → Kreuzung,
   Sackgasse → Kurve). Die Torstraße läuft als Vorfeld eine halbe Zelle über die Platte hinaus;
   dort beginnt das Straßennetz (`Settlement::roadHub`, `PlacedCity::gates`).
6. **Weiler** — Poisson-Standorte wie im Landschaftsmodus, mit Abstand zu Stadt und Dörfern.
7. **Ein Straßennetz** — G38-A* über alle Knoten (Stadt + Dörfer sind Highway-Knoten, Weiler
   hängen per Landstraße daran). Stadtplatten sind für A* **Sperrfläche** (`RoadInput::keepOut`),
   keine Straße schneidet durch die Blöcke; der Straßendamm wird eingeschnitten, danach die
   Platte erneut nivelliert.
8. **Häuser** — Dorf- und Weilerhäuser werden **zur Straße ausgerichtet** platziert: Kandidaten
   zuerst in einem Frontband (Vorgarten zur Straße, Abstand = Fahrbahn + Bankett + ¾ Grundfläche),
   danach irgendwo in der Siedlung (hintere Reihen schauen zur Mitte), nie überlappend
   (Grundflächenradius aus den echten Hausparametern). Die Haustür (lokal +z) dreht sich zum
   negativen Gradienten der Straßendistanz. Jedes Haus bekommt ein **nivelliertes Pad**
   (mittlere Bodenhöhe unter der Grundfläche, Smoothstep-Ring, blendet auf dem Straßendamm aus)
   — kein Haus hängt mehr über einem Hang. Stadthäuser bilden den Dorfkern.
9. **Straßengeometrie zuletzt** — Bänder, Brücken und Props werden auf dem finalen Terrain
   (Damm + Pads) extrudiert; Props in einer Grundfläche entfallen.
10. **Vegetation, Felsen, Clutter** meiden jede Grundfläche (Stadtplatte + Hauspads); kein Gras
    unter der Platte.

Stadt anhängen (stadt-lokale Meshes unter einem Knoten):

```cpp
for (const auto& c : w.cities) {
    scene::Node& cn = scene.root().createChild("city");
    cn.translation = c.origin;              // Plateau-Oberkante — die Platte sitzt bündig
    addMesh(cn, c.ground); addMesh(cn, c.pavements); addMesh(cn, c.districts);
    addRoadMesh(cn, c.roads, c.roadSurface, c.wetRoads); // inkl. Tor-Vorfeld
    for (const auto& b : c.buildings) addHouse(cn, b);   // straßenorientierte WFC-Häuser
}
```

![G31 Welt-Panorama: Stadt auf ihrem Plateau am See, Dörfer dahinter, ein Straßennetz](../../images/g31_worldgen_panorama.png)
![G31 Welt: die Landstraße führt durch das Stadttor in die Stadt (Asphalt → Kopfstein)](../../images/g31_worldgen_world_gate.png)
![G31 Welt: Dorf mit straßenorientierten Häusern auf eigenen nivellierten Pads](../../images/g31_worldgen_world_village.png)
![G31 Welt: Wiese in Augenhöhe — G37-Grasbüschel (mit Blüten), Bäume und Büsche aus dem Vegetationssystem](../../images/g31_worldgen_world_meadow.png)

Das MCP-Tool `procedural_worldgen` akzeptiert `mode: "world"` (+ `cityCount`, `villageCount`,
`housesPerVillage`) und hängt jede Stadt unter einen eigenen Knoten. Statt der Einzelargumente nimmt es auch
`params` (die gespeicherte Welt, siehe [Saving a world](../../concepts/procedural-worlds.md#saving-a-world), englisch);
`returnParams: true` liefert sie zurück.

## Modus Landschaft

```cpp
WorldGenParams p;
p.mode = WorldGenParams::Mode::Landscape;
p.seed = 777;
p.worldSize = 200.f;        // X/Z-Ausdehnung in Welt-Einheiten (Zentrum im Ursprung)
p.terrainGrid = 129;        // Auflösung der Heightmap
p.terrainHeight = 34.f;     // Höhenskalierung (Heightmap selbst ist in [0,1])
p.noiseScale = 0.045f;      // Noise-Skalierung pro Welt-Einheit
p.octaves = 6;              // fBm-Oktaven der Flachland-Schicht
p.warpStrength = 0.6f;      // Domain-Warp des Noise-Inputs (0 = aus)
p.heightExponent = 0.85f;   // Kontrast-Shaping pow(h, exponent); <1 -> ausgeprägtere Gipfel
p.waterLevel = 0.30f;       // >0: Wasser/See auf diesem normalisierten Pegel
p.lakeRadius = 55.f;        // >0: runder Seebecken-Radius um das Zentrum
p.lakeCarve = 0.18f;         // Beckentiefe unterhalb des Pegels
p.erosionDroplets = 4000;   // hydraulische Erosion: Tropfen-Partikelsim (0 = aus)
p.thermalPasses = 4;        // thermische Erosion: Durchläufe (0 = aus)
p.talus = 0.09f;             // Talus-Schwelle (normalisierter Höhenabfall pro Zelle)
p.treeCount = 130;          // verstreute L-System-Bäume (Poisson-Disk, grasgewichtet)
p.bushCount = 180;          // verstreute Büsche
p.rockCount = 60;           // verstreute Felsen (Splatmap-Felsmaske)
p.grassBlades = 6000;       // Hinweis fürs App: instanziertes Gras via Instancing::heightFn
p.treeMinDist = 6.f;        // Poisson-Disk-Mindestabstand
// Form-Shaping (Spline-gemappte Noise-Layer + Terracing):
p.contOcean = 0.40f;        // Continentalness-Spline-Knoten: darunter = tiefer Ozean
p.contCoast = 0.45f;        // Küstenband bis hierher
p.contPlains = 0.70f;       // Ebenen bis hierher, darüber steil zu Bergen
p.erosionScale = 0.011f;    // Noise-Skala der Erosionskarte (hoch = glatt)
p.pvScale = 0.06f;          // Peaks&Valleys-Detail-Noise-Skala
p.pvWeight = 0.16f;         // Peaks&Valleys-Gewicht
p.terraceSteps = 0;         // >0: hohes Gelände in Stufen terassieren (0 = aus)
p.terraceStrength = 0.65f; // Terracing-Blend-Stärke
// Hydrologie (Flüsse) + Klima/Biome:
p.riverCount = 10;          // Flüsse: Gradientenabstieg von Bergquellen (0 = aus)
p.riverSourceMinH = 0.55f;  // Mindesthöhe einer Quellzelle
p.riverDepth = 0.05f;       // Flussbett-Eintiefe (normalisiert)
p.riverWidth = 1.6f;        // Flussbett-Halbebreite in Zellen
p.climateMaps = true;       // Temperatur-/Feuchte-/Biom-Karten (Whittaker)
p.lapseRate = 0.5f;         // Temperaturabfall pro normalisierter Höhe

const auto w = generateWorld(p);
w.heightmap;                // gridW*gridH floats, zeilenweise (x + gridW*z), [0,1]
w.heightAt(x, z);           // bilineare Welt-Höhe (Sample * heightScale, geclampt)
w.waterLevelWorld;          // Pegel in Welt-Einheiten (hier WaterComponent platzieren)
w.splatmap;                 // gridW*gridH RGBA-Gewichte: R Vegetation, G Fels, B Sand, A Schnee
w.flowmap;                  // gridW*gridH float [0,1]: Flussakkumulation (Erosion + Flüsse)
w.temperature;              // gridW*gridH float [0,1]: Breite + Noise - Höhe (Lapse-Rate)
w.humidity;                 // gridW*gridH float [0,1]: Noise + Nahe-Wasser + Fluss-Boost
w.biome;                    // gridW*gridH Biome-Cast (Whittaker-Lookup + Küste/Fels/Schnee)
w.pondMask;                 // gridW*gridH: 1 = Bergsee-Zelle (Senke bis zum Überlaufpunkt gefüllt)
w.trees;                    // PlacedMesh: Mesh (L-System-Baum) + position/rotY/scale/tint
w.bushes;                   // PlacedMesh: Büsche, gleiche Platzierungsregeln
w.rocks;                    // PlacedMesh: Kugel-Felsen auf steilen/Fels-Splatmap-Bereichen
```

### Landschafts-Pipeline (was `generateLandscape` macht)

1. **Makro-Relief** — Minecraft-artig drei Noise-Layer, zunächst domain-gewarpt
   (`warpStrength`): (a) *Continentalness* (sehr niederfrequenter Simplex), über eine
   `Spline1D`-Kurve mit Knoten `contOcean`/`contCoast`/`contPlains` gemappt — darunter tiefer
   Ozean, Küstenband, weite Ebenen, darüber steiler Anstieg zu Bergen; (b) eine
   *Erosionskarte* (niederfrequentes fBm), die pro Zelle glattes fBm (Wiesen/Seeflächen) mit
   *ridged* Multifraktal (zerklüftete Grate) mischt; (c) eine höherfrequente
   *Peaks&Valleys*-Ridged-Schicht, gewichtet mit der Continentalness-Basis, damit Ozeane neben
   dramatischen Graten flach bleiben. Danach Kontrast-Shaping `pow(h, heightExponent)`, das
   runde `lakeRadius`-Becken und ein Island-Falloff am Rand. Mit Wasserpegel liegen die
   Spline-Knoten **relativ zu `waterLevel`** (Meeresboden darunter, Küste knapp über der
   Wasserlinie, Ebenen ein Drittel höher), und die Relief-Modulation skaliert nur die Höhe über
   der Wasserlinie — mit festen Knoten lagen die meisten Ebenen unter dem Pegel (~70 % Wasser
   bei `waterLevel` 0,3).
2. **Erosion + Geologie + Hydrologie** — `erosionDroplets` virtuelle Regentropfen laufen bergab,
   nehmen Sediment auf/ab (hydraulische Erosion frisst Täler und füllt die `flowmap`; Abtrag und
   Ablagerung werden **bilinear** auf die 4 Zellen um den Tropfen verteilt, ein Bergauf-Schritt
   füllt nur die Mulde — Einzelzellen-Schreibzugriffe erzeugten Nadelspitzen und Löcher), danach
   relaxieren `thermalPasses` Hänge steiler als `talus` zu Geröllhalden (doppelt gepuffert, das
   Geröll verteilt sich gleichmäßig statt entlang der Scan-Richtung). `terraceSteps > 0`
   quantisiert hohes Gelände in Stufen (Mesa/Canyon/Reisterrassen, geblendet mit
   `terraceStrength`). `riverCount` Flüsse laufen per Gradientenabstieg von Berg-Quellzellen
   (`riverSourceMinH`) bis zum Pegel und schneiden ein V-förmiges Bett (`riverDepth`/`riverWidth`)
   in Heightmap und Flowmap; eine Senke über dem Pegel wird bis zum Überlaufpunkt als Bergsee
   gefüllt (`pondMask`). Strata (Sedimentschichten in Klippen) sind ein Shading-Trick: den
   Fels-Splat-Kanal nach Welt-Y + Noise einfärben (siehe Demo).
3. **Klima & Biome** — `temperature` (geografische Breite + Variations-Noise − Höhe·`lapseRate`)
   und `humidity` (Noise + Nahe-Wasser-Boost + Fluss-Boost) pro Zelle; die `biome`-Karte ist ein
   Whittaker-2D-Lookup über (Feuchte, Temperatur) → Wüste/Wiese/Wald/Dschungel/Taiga/Tundra plus
   Ocean/Shore/Rock/Snow-Overrides. Weil Temperatur/Feuchte kontinuierliche niederfrequente
   Felder sind, weichen Biome-Grenzen weich aus (keine harten Kanten — die App mischt die
   Biom-Farben mit denselben Gewichten). Der Scatter nutzt das Biom ebenfalls: Taiga/Tundra →
   Tannen, Wüsten dünn, usw.
4. **Splatmap** — pro Zelle: G Fels aus der Welt-Steigung (Band relativ zum 99,5-%-Perzentil der
   Steigung, damit Klippen bei jeder heightScale/Auflösung Fels bekommen und ein einzelner
   Ausreißer — Straßendamm, Kaimauer — den Fels nicht überall auswäscht), A Schnee aus der Höhe
   (Schneegrenze relativ zum Pegel: `smoothstep(0.58 + 0.21·waterLevel, +0.22, h)`), B Sand nahe
   dem Pegel plus echte Flussbetten (`flow²`), R Vegetation als Rest. `splatmap` als RGBA-Textur hochladen und als Terrain-Splatmap verwenden.
5. **Meshing & LOD** — Grid-`MeshData` aus `heightmap` bauen (uv = Grid-uv, damit die Splatmap 1:1
   auf die Zellen mappt). Für große Welten stattdessen `scene::TerrainComponent`: kapselt dieselbe
   Heightmap in einem `LodMesh` (F38/F41 quadtree-artiges LOD mit bildschirmraum-basierten
   Umschaltdistanzen) — `w.heightmap` in `TerrainComponent::heights` kopieren und `rebuildLod()`
   rufen; Triplanar-Mapping für steile Klippen liegt im Terrain-Shader (shader-seitig).
6. **Siedlungen** — Weiler-Standorte nach Terrain- + Klima-Eignung, das G38-Straßennetz
   dazwischen, dann straßenorientierte, überlappungsfreie Häuser auf nivellierten Pads (siehe
   Welt-Modus, Schritte 6–9).
7. **Scattering** — Poisson-Disk-Sampling (Dart-Throwing mit Spatial Hash, garantierter
   `treeMinDist`), gewichtet mit der Splatmap: Bäume/Büsche auf Gras über dem Pegel, Felsen auf
   der Felsmaske; nichts wächst auf Straßen, in Hausgrundflächen oder auf Stadtplatten. Gras selbst ist app-seitig GPU-Instancing (`Node::instancing`) mit einer
   `heightFn`, die Halme auf `heightAt` snappt und unter Wasser / auf Fels-Schnee-Sand-Texeln
   versteckt (Dichte-Maske).

An die Szene hängen (Terrain-Grid-Mesh mit Splatmap als Albedo-Textur oder `TerrainComponent` +
Splatmap-Shader; Bäume/Büsche/Felsen → je ein Knoten; Gras → ein instanzierter Knoten):

```cpp
scene::Scene scene;
scene::Node& tn = scene.root().createChild("terrain");
fuhgl::render::Mesh terrainMesh;
terrainMesh.setMeshData(terrainMeshData(w)); // Grid aus w.heightmap, uv = Grid-uv
auto& te = tn.attach<scene::MeshComponent>().addMesh(&terrainMesh);
te.albedoTexture = &splatmapTexture;         // RGBA: R Gras / G Fels / B Sand / A Schnee
for (size_t i = 0; i < w.trees.size(); ++i) {
    auto& n = scene.root().createChild("tree" + std::to_string(i));
    n.translation = w.trees[i].position;
    n.rotation = fuhgl::math::fromAxisAngle(w.trees[i].rotY, {0, 1, 0});
    n.scale = {w.trees[i].scale, w.trees[i].scale, w.trees[i].scale};
    auto& e = n.attach<scene::MeshComponent>().addMesh(treeMeshes[i]); // Mesh::setMeshData(...)
    e.albedo = w.trees[i].tint;
}
```

 siehe `examples/worldgen_screenshot/main.cpp` für eine komplette, lauffähige Version.

## Modus Stadt

```cpp
WorldGenParams p;
p.mode = WorldGenParams::Mode::City;
p.seed = 777;
p.cityGrid = 12;            // WFC-Zellen pro Seite
p.cellSize = 8.f;           // Welt-Größe einer Zelle
p.buildingHeight = 7.f;     // Basis-Wandhöhe (pro Stil skaliert, pro Block gejittert)
p.houseFootprint = 0.62f;   // Haus-Grundfläche als Anteil der Zelle
p.houseStyle = HouseStyle::Town; // Village | Town | Highrise — Architekturstil
p.blocksPerDistrict = 28;   // >0: Voronoi-Stadtteilplatten unter der Stadt
p.parkBushesPerPlaza = 3;   // Büsche pro Plaza (Park)
p.roadSurface = RoadSurface::Cobble; // Asphalt | Cobble | Paving | Dirt (Texturwahl app-seitig)
p.roadIrregularity = 0.06f; // Kanten-Jitter der Straßenplatten in Welteinheiten (0 = gerade)
p.roadDamage = 0.35f;       // Wahrscheinlichkeit eines Schlaglochs (dunkler Fleck) pro Straßenzelle
p.wetRoads = false;         // nasse Straßen: app-seitig dunkel + reflektierend rendern
p.allowPathCuts = false;    // false: Straßen werden nie durch Wege/Parks unterbrochen (Default)
```

const auto w = generateWorld(p);
w.cells;                    // cityW*cityH WfcCell {tile, rot}, zeilenweise
w.tiles;                    // Tile-Set (w.cells[].tile indexiert hinein)
w.cityGround;               // MeshData-Basisplatte (Oberkante bei y = 0)
w.roads;                    // nur Straßenplatten (irreguläre Kanten, Oberflächen-Farbe/UV, Schlaglöcher) —
                            // das texturierte Mesh: hier Road-Textursatz anhängen (Cobble mit POM)
w.pavements;                // Bürgersteig + Beton-Lots + Park-Rasen (reine Vertex-Farben)
w.districts;                // Voronoi-Platten (leer bei blocksPerDistrict == 0)
w.buildings;                // ein prozedurales Haus pro Nicht-Park-"block"-Zelle, Mesh-Teile:
                            // mesh = Wände (Fassaden-POM-Satz je `facade`), detailMesh = Tür/Fenster/
                            // Läden/Kamin/Erker/Dachrinne/Garage/Balkon (reine Vertex-Farben),
                            // glassMesh = reflektierende Fensterscheiben (eigener Entry, metallisch),
                            // roofMesh = Dach (roofType: 0 = Satteldach, 1 = Schleppdach, 2 = Walmdach,
                            // 3 = flach); facade: 0 = Backstein, 1 = Rauhputz, 2 = Stein;
                            // Stile: Village (Erker + Kamin), Town (Fenster pro Etage),
                            // Highrise (Fensterraster + Rücksprung + Flachdach)
w.roadSurface;              // Echo von WorldGenParams::roadSurface (Texturwahl app-seitig)
w.wetRoads;                 // Echo von WorldGenParams::wetRoads (nasses Material app-seitig)
w.bushes;                   // Park-Grün (PlantGenerator-Büsche) auf Park-Zellen
```

Das Layout ist ein G27-WFC-Solve über `makeCityTiles()` — Edge-Tags `"r"` (Straße), `"s"`
(Grundstück/Bürgersteig, zugleich Rand-Tag) und `"p"` (Plaza); Tile-Namen `block`, `plaza`,
`streetH`, `streetV`, `cross`, `tE`, `endE` und `cornerES` (L-Kurve, Straßen können abbiegen),
Rotationen übernimmt der Solver. Straßenzellen werden zu den texturierten Road-Slabs in `w.roads`
(irreguläre Kanten, Schlaglöcher), Plaza-/Block-Zellen zu Rasen-/Lot-Platten in `w.pavements`,
und `block`-Zellen bekommen zusätzlich ein Haus mit pro Block gejitterter Größe/Farbe, das
**zur angrenzenden Straße zeigt** (Haustür zur vorbeiführenden Straße; vorher kam die Ausrichtung
aus der zufälligen WFC-Rotation des symmetrischen Block-Tiles).

`openCityGate(cells, tiles, grid, side, along)` öffnet ein Straßentor durch den geschlossenen
Randring (vom Welt-Modus genutzt): Grundstückszellen bis zur ersten Straße werden zur geraden
Straße, die erreichte Straßenzelle bekommt die zusätzliche `"r"`-Kante; innen bleibt das Layout
gültig, nur die Torkante zeigt zum Rand.

**Straßen werden per Default nicht durch Wege unterbrochen** (`allowPathCuts = false`): Plaza-Tiles
werden aus dem Tile-Set entfernt und nach dem Solve wird jedes Straßen-Fragment außerhalb der
größten zusammenhängenden Straßen-Komponente zurück in einen `block` verwandelt (der Repair hält den
Solve gültig, denn in einem gültigen Solve ist jede `"r"`-Kante von einer `"r"`-Kante des Nachbarn
gepaart, also intern zu einer Komponente). `procedural::wfcRoadsConnected(cells, tiles, gridW,
gridH)` prüft die Eigenschaft (BFS über gemeinsame `"r"`-Kanten); mit `allowPathCuts = true` wird
jeder gültige Solve akzeptiert und Straßen dürfen fragmentieren.

## HouseGenerator-Klasse (variantenreiche Häuser)

Für volle Kontrolle über einzelne Häuser `procedural::HouseGenerator` in
`procedural/house.hpp` direkt nutzen — `generateWorld` verwendet sie intern für die Stadtblöcke:

```cpp
fuhglgraphics::procedural::HouseGenerator gen;
auto p = fuhglgraphics::procedural::HouseGenerator::randomParams(
    fuhglgraphics::procedural::HouseStyle::Village, /*cellSize=*/8.f, /*seed=*/123u);
const auto house = gen.generate(p);
// house.walls    -> Fassade (hier Fassaden-POM-Satz je spec.facade anhängen)
// house.details  -> Tür/Fenster/Läden/Kamin/Erker/Gauben/Fachwerk/Dachrinne/Garage/Balkon
//                   (reine Vertex-Farben)
// house.glass    -> Fensterscheiben (eigener MeshEntry mit reflektierendem Material)
// house.roof     -> Dachkörper; house.spec.roofType = Gable | Shed | Hipped | Flat
// house.spec     -> was gebaut wurde (facade, hasGutter, hasShutters, hasGarage, hasBalcony,
//                   wallIrregular, hasBay, hasDormers, hasAnnex, hasPorch, ...)
```

Varianten: Dachformen Satteldach, Schleppdach, Walmdach, Flachdach; Features Erker, Dachgauben,
Anbau, Vordach, Kamin, Fachwerk (auf Putz); der Stil Highrise ergänzt echte Geschosse + Rücksprung +
Flachdach. Fassadenmaterial `spec.facade` wählbar: `Brick` (Backstein), `Plaster` (Rauhputz),
`Stone` (Naturstein), `Wood` (Bretter / Blockbau), `Adobe` (Lehm), `Concrete` (Beton). Weitere Details: Dachrinne + Fallrohr
(`hasGutter`), Fensterläden (`hasShutters`), reflektierende Scheiben (`house.glass`), Garage mit
Rolltor (`hasGarage`), Balkon mit Balkontür (`hasBalcony`) und leicht unregelmäßige Wände
(`wallIrregular`, Per-Vertex-Jitter in x/z — bump-artig ohne Textur). `Params::facade` erzwingt
ein Material, `randomParams()` wählt eines. Deterministisch pro Seed; Unit-Tests in
`tests/test_procedural_house.cpp`.

### Materialien, Texturen & Realismus (metrische UVs, POM, Dächer, Holz, Klima)

![G31 HouseGenerator-Showcase: Backstein-Dorfhaus, verputztes Stadthaus, alpines Steinhaus mit Schiefer, Blockhaus mit gekreuzten Balkenköpfen, tropischer Pfahlbau mit Strohdach, Lehmhaus mit Flachdach](../../images/g31_houses.png)

- **Metrische UVs**: Wände und Dach tragen planare UVs in Metern / Kachel (`facadeTileMeters`,
  `roofTileMeters` in `house.hpp`): u läuft entlang der Fläche (horizontale Tangente `up × n`,
  nie gespiegelt), v die Wand bzw. den Dachhang hinauf. Jedes Wandstück — das Segment zwischen
  zwei Fenstern, die Brüstung, der Sturz — zeigt Ziegel von genau 25 × 7,5 cm, und das
  Parallax-Höhenfeld läuft über die Stücke durch. (Vorher trug jedes Quad UV 0..1, die
  Ziegeltextur war auf jedem Stück anders gestreckt.)
- **Textursätze** (`procedural/building_materials.hpp`, reine CPU): `makeFacadeTextures()` /
  `makeRoofTextures()` backen nahtlose Albedo- + Höhen- (1 = Oberfläche) + Normal-Maps pro
  Material — Läuferverband-Backstein mit Klinkern, Rauhputz, Naturstein-Quader mit Scharrierung,
  waagerechte Holzbretter mit Maserung/Ästen/Stoßfugen, Lehmputz mit Stroh und Haarrissen,
  Sichtbeton; Hohlpfannen, Schiefer, Holzschindeln, Reet/Stroh, Stehfalzblech, Kiesdach.
  Albedo als sRGB hochladen, Höhe als `heightMap` mit dem `parallaxScale` des Satzes anhängen.
  Die Vertex-Farbe ist eine Tönung: Anstrichfarbe auf Putz/Lehm, leichte Variation pro Haus sonst.
- **Dachdeckung** (`spec.roofMaterial`, `resolveRoofMaterial`): Tonziegel auf Backstein/Lehm/
  warmem Putz, Schiefer auf Stein und kaltem Putz, Holzschindeln (Blech in der Kälte) auf Holz,
  Stroh auf Holz/Putz im heißen, feuchten Klima, Blech auf Beton oder armen Häusern, Kiesdach auf
  Flachdächern.
- **Dachaufbau**: Traufbretter, Ortgangbretter und Untersicht unter dem Überstand (Dachstärke
  ~16 cm); Giebel- und Pultdach-Endwände sind Fassade in der Wandebene (keine Dachziegel am
  Überstand); die Lücke über der Wand vorne am Pultdach ist geschlossen.
- **Holzhäuser** (`FacadeMaterial::Wood`): Stülpschalung mit Eckbrettern oder — an kalten
  Standorten — Blockbau mit gekreuzten Balkenköpfen an den Ecken (`spec.logCorners`); weite
  Dachüberstände. Pfahlbauten am Wasser stehen auf Holzpfählen mit Bohlendeck, Geländer und
  Treppe (Steinfundamente nur in kalten / massiven Kontexten).
- **Echte Räume für jeden Stil**: Village, Town und Highrise bekommen alle Grundriss →
  Wandschale mit echten Öffnungen → FuhGLCore-CSG-Decken/Rahmen/Türblätter/Möbel (Hochhaus:
  Möbel in den zwei unteren Geschossen); der geschlossene Kasten mit aufgesetzten Fenstern ist
  nur noch Rückfall für Grundflächen unter 2,6 m.

![G31 Backsteinfassade nah: metrische UVs + Parallax Occlusion Mapping (Ziegel stehen vor, Fugen liegen zurück)](../../images/g31_house_facade.png)
![G31 Blockhaus und tropischer Pfahlbau mit Strohdach](../../images/g31_house_timber.png)

### BuildingContext: Architektur- & Sozioökonomie-Regeln

Übergibt man `randomParams()` bzw. `Params` ein `BuildingContext` (Temperatur, Niederschlag,
Feuchtigkeit, Wassernähe, Wohlstand, Dichte, Biome, lokales Material, Bodenfarbe), leitet der
Generator Form, Materialien und Farben automatisch ab:

- **Klima → Form**: viel Regen/Schnee → steiles Sattel-/Walmdach (`spec.roofHeight` erhöht),
  weite Dachüberstände (`spec.roofOverhang`), Dachrinne immer an; trocken/heiß → Flachdach mit
  Brüstung (`hasParapet`); heiß → kleine Fenster (`spec.windowScale < 1`), Fensterläden,
  helle Fassade (hohe Albedo); kühl → große Fenster + Kamin; Überschwemmungsgebiet/Küste
  (`waterProximity > 0.55`) → Haus auf Stelzen (`onStilts`, `stiltHeight`): Holzpfähle + Deck
  in warmen / Holz-Kontexten, sonst hohes Steinfundament.
- **Lokale Ressourcen + Klima → Material** (`resolveFacadeMaterial`): ein heißer, feuchter
  „paradiesischer“ Standort bekommt Holz (70 %) oder gestrichenen Putz — nie massiven Stein — und
  oft ein Strohdach; Dschungel → `Wood`, Wald/Taiga → meist `Wood`, Tundra/Fels/Schnee → `Stone` +
  Schiefer, Ufer → Holz wenn warm / Backstein wenn kühl, Grasland → `Brick` / `Plaster` / etwas
  `Wood`, Wüste → `Adobe`, Metropole (Dichte > 0.85 + Wohlstand > 0.6) → `Concrete`. Statik: ab 4
  Geschossen nie Holz/Lehm (→ Putz oder Beton).
- **Sozioökonomie**: niedrige Dichte → 1–2 Stockwerke + Gartenzaun (`hasFence`); hohe Dichte →
  Blockrandbebauung (Grundfläche füllt das Lot), 4–6+ Stockwerke, Erdgeschoss als Ladenlokal mit
  Schaufenstern + Schildband (`hasShopFront`); Wohlstand hoch → Gesimse pro Stockwerk
  (`hasCornice`), saubere Wände; niedrig → Flicken/Patches auf der Wand (`hasPatches`), stärkerer
  Wall-Jitter.
- **Weathering im Shader** (`Effect::Weathering`, Lighting-Pass, nur Gebäude-Material-IDs 5..8):
  Moos/Flechten auf Nord- und Obenflächen (über `params.weatherHumidity`), spritzwasserfarbener
  Schmutzsockel in den untersten ~2 m über `params.weatherBaseY` in der lokalen Bodenfarbe
  (`params.weatherSoilColor`), vertikale Regenschlieren an den Wänden (`params.weatherRainStreaks`).
  `generateWorld`/`generateCityWorld` befüllen den Kontext pro Haus aus den Klima-/Zonen-Maps.

### Organische Architektur (Baugeschichte, Imperfektion, Statik, Clutter)

Damit Häuser nicht wie sterile Lego-Klötze wirken, simuliert der Generator gezielt Zeit und
menschliche Nutzung (`Params`): **Additive Baugeschichte** — Kernbau + später angedockte Volumina
(überhängendes Fachwerk-Obergeschoss auf Streben `hasOverhang`, Treppenturm mit Kegeldach,
Anbau/Garage/Erker) sowie Dach-Durchbrüche (Solarpanels `hasSolar`, Dachfenster `hasRoofWindow`).
**Kontrollierte Imperfektion**: abgefasste Kanten (`bevelEdges`, Chamfer-Box statt scharfer 90°-Kanten
→ realistische Specular-Highlights), niederfrequentes fbm3-Vertex-Warping (`warpAmount`: Wände bauchen
leicht, Dachfirst hängt in der Mitte durch), Micro-Jitter (Fensterläden hängen leicht schief, Kamin
leicht geneigt). **Statik**: massiver hervorstehender Sockel aus lokaler Bodenfarbe (`hasPlinth`),
Ecklisenen, Sturzbalken über Tür/Fenstern + zurückgesetzte Laibungen (`hasLintels`). **Menschliche Spuren**
(`clutter`): Blumenkästen (CSG-Hohlkasten + Blumenkugeln), Klimaanlage, Satellitenschüssel (CSG-Kugelkappe),
Feuerholzstapel (CSG-Zylinder-Union), Wäscheleine am Zaun — CSG-Solids kommen aus FuhGLCore
(`fuhgl/render/solid.hpp`, Marching Tetrahedra). **Efeu** (`ivy`): Ranken wachsen vom Boden die
Sonnen-/Feuchtseite hoch (Dichte folgt `context.humidity`). Im Shader blättert außerdem an bodennahen
Stellen der Putz ab (`Effect::Weathering`, Material-ID 5) und legt Ziegelmauerwerk frei
(`weatherBrickColor`).
## PlantGenerator-Klasse (Bäume + Büsche)

`procedural::PlantGenerator` in `procedural/plant.hpp` generiert Pflanzen auf L-System-Basis mit
artspezifischen Regeln, Paletten und Seed-Jitter {EM} `generateWorld` nutzt sie für den
Landschafts-Scatter und die Stadtparks:

```cpp
fuhglgraphics::procedural::PlantGenerator gen;
auto p = fuhglgraphics::procedural::PlantGenerator::randomParams(
    fuhglgraphics::procedural::PlantKind::Fir, /*seed=*/42u); // Deciduous | Fir | Birch | Bush
const auto plant = gen.generate(p);
// plant.mesh        -> Stamm + Krone (Vertex-Farben: Stamm/Blatt je Art)
// plant.trunkColor / plant.leafColor / plant.kind / plant.height
```

Arten: `Deciduous` (Laubbaum), `Fir` (Tanne {EM} konische Krone über eine eigene Regel plus
konisches Zusammendrücken der Blatt-Vertexe), `Birch` (Birke {EM} weiße Borke, helle Blätter,
hängende Zweige), `Bush` (Busch). Deterministisch pro Seed; Unit-Tests in
`tests/test_procedural_plant.cpp`.

## Pipeline-Stadtgenerator (Terrain -> Straßen -> Grundstücke -> Häuser)

`procedural::generateCityWorld(CityGenParams)` in `procedural/citygen.hpp` implementiert die
 volle Pipeline als getrennte, unit-testbare Stufen:

1. **Terrain & Zonen**: fBm-Höhenkarte mit abgeflachtem Stadt-Plateau und See unterhalb von
   `waterLevel`; Zonen-Gitter `density` (Zentrum -> Hochhäuser, Rand -> Dorf) und `wealth`
   aus unabhängigen Noise-Layern (`CityWorld::heightAt/densityAt/wealthAt`).
2. **Straßennetz**: noise-gewarptes Straßengitter als planarer Graph (`RoadGraph`: Knoten =
   Kreuzungen, Kanten = Abschnitte); Knoten im Wasser werden verworfen. Gerendert in
   `CityWorld::roadMesh` (Straßen-Quads mit irregulären Kanten, gewählter Oberfläche + Schlaglöcher {EM}
   das texturierte Mesh) und `CityWorld::sidewalkMesh` (Bürgersteig + Kreuzungsflächen).
   `CityGenParams` hat dieselben Road-Knobs wie `WorldGenParams` (`roadSurface`,
   `roadIrregularity`, `roadDamage`, `wetRoads`, `allowPathCuts`).
3. **Parzellierung**: jede überlebende Gitterzelle ist ein Block-Polygon, rekursiv per OBB
   gesplittet (Half-Plane-Split entlang der längsten PCA-Achse, eigenes `clipHalfPlane`/
   `computeObb`); `earClip` trianguliert die Grundstücks-Platten (`lotMesh`). Rand-nahe Lots
   bekommen Straßenzugang, innenliegende werden Parks {EM} und zu kleine Lots, die bis an die
   Straße reichen, werden nur dann zu "Weg"-Lots (Park), wenn `allowPathCuts` gesetzt ist {EM}
   sonst bleibt die Straßenfront ununterbrochen.
4. **Gebäude**: pro zugänglichem Lot ein `HouseGenerator`-Haus, Stil aus der Dichte-Zone
   (Village/Town/Highrise); Park-Lots bekommen Büsche.

Keine externe Polygon-Bibliothek nötig (Ear-Clipping, Half-Plane-Clip und OBB/PCA sind in
`citygen.cpp` selbst implementiert). Performance-Hinweise app-seitig: statische Stadt-Geometrie
in wenige Meshes mergen (wie die Demo), Fassaden-POM nur auf den Wänden, für wiederholte Module
LOD/Instancing nutzen. Unit-Tests: `tests/test_procedural_citygen.cpp`.

```cpp
procedural::CityGenParams p;
p.seed = 777;
const auto city = procedural::generateCityWorld(p);
// city.heightmap -> TerrainComponent, city.roadMesh (texturierte Oberfläche) /
// city.sidewalkMesh / city.lotMesh -> Nodes, city.houses -> PlacedMesh-Liste (Wände POM je
// Fassade + Glass + Details + Dach); city.roadSurface / city.wetRoads echoen die Params
```

## Screenshot-Demo

`examples/worldgen_screenshot` rendert alle Modi headless zu PNG. Die CI rendert und
PSNR-gated `docs/images/ci/g31_worldgen_{landscape,city,city_street}.png` sowie das
Kopfsteinpflaster+Nass-Straßen-Showcase `g31_cobble_{city,city_street}.png` (`--mode city
--surface cobble --wet`; per optipng komprimiert; eingecheckte Referenzen in
[docs/images/](../../images/g31_worldgen_city.png)). Die Pipeline-Shots (`--mode pipeline`,
~6500 Häuser) sind unter headless llvmpipe flaky, daher rendert die CI sie in ein nicht gatedes
`manual/`-Unterverzeichnis des Artefakts und gute Runs werden von Hand nach
`docs/images/g31_pipeline{,_street}.png` kopiert:

```bash
cmake --build build --target fuhglgraphics_worldgen_screenshot
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_worldgen_screenshot \
    --prefix g31_worldgen --width 1280 --height 720 --frames 16 --seed 777 --mode both
#   (both = Landschaft + Stadt + Welt; --mode world rendert nur die komponierte Welt:
#    g31_worldgen_{world_map,panorama,world_gate,world_village,world_meadow}.png)
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_worldgen_screenshot \
    --prefix g31 --width 1280 --height 720 --frames 16 --seed 777 --mode pipeline
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_worldgen_screenshot \
    --prefix g31 --width 1280 --height 720 --frames 16 --seed 777 --mode houses
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_worldgen_screenshot \
    --prefix g31_worldgen --width 1280 --height 720 --frames 16 --seed 777 --mode village
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_worldgen_screenshot \
    --prefix g31_worldgen --width 1280 --height 720 --frames 16 --seed 777 --mode tropical
# --mode houses schreibt g31_houses.png, g31_house_facade.png, g31_house_timber.png
# schreibt g31_worldgen_{landscape,roads,clutter,shore,world_map,panorama,world_gate,world_village,
#   city,city_street,village,tropical_sunset}.png und g31_pipeline{,_street}.png
# (--mode village: große Landschaft + kleines prozedurales Dorf am Seeufer, gerendert mit
#  Wasser, CSM-Schatten, IBL, HBAO, SSR, Bloom, volumetrischem Nebel und Wetness)
# (--mode tropical: tropisches Fischerdorf am Meer im Sonnenuntergang bei leichter
#  Bewölkung — große Bucht, Dschungel-Klima, G38-Weather-Sky mit tiefstehender Sonne)
# Straßenbelag + nasse Straßen für die Stadt-Modi (Default: asphalt, trocken):
#   --surface asphalt|cobble|paving|dirt   (cobble/paving rendern mit POM-Parallax)
#   --wet                                  (dunkle reflektierende Straßen: SSR + roughness 0.12)
```

![G31 Landschaft: Weiler mit straßenorientierten Häusern auf nivellierten Pads am See](../../images/g31_worldgen_landscape.png)
![G31 Straßenansicht am Hauptweiler](../../images/g31_worldgen_roads.png)
![G31 Clutter in Bodennähe am Weiler (Unkraut, Kisten, Kies an den Hauspads)](../../images/g31_worldgen_clutter.png)
![G31 Ufer-Nahaufnahme (Schilf, Kiesel an der Wasserlinie)](../../images/g31_worldgen_shore.png)
![G31 Dorf am Seeufer](../../images/g31_worldgen_village.png)
![G31 Tropisches Fischerdorf am Meer im Sonnenuntergang bei leichter Bewölkung](../../images/g31_worldgen_tropical_sunset.png)
![G31 Weltkarte (Mode::World)](../../images/g31_worldgen_world_map.png)
![G31 Welt-Panorama: Stadt auf ihrem Plateau, See, Dörfer, ein Straßennetz](../../images/g31_worldgen_panorama.png)
![G31 Welt: Straße führt durchs Stadttor](../../images/g31_worldgen_world_gate.png)
![G31 Welt: Dorf mit straßenorientierten Häusern](../../images/g31_worldgen_world_village.png)
![G31 Stadt Übersicht](../../images/g31_worldgen_city.png)
![G31 Stadt Straßenebene](../../images/g31_worldgen_city_street.png)
![G31 Kopfsteinpflaster + nasse Straßen Übersicht](../../images/g31_cobble_city.png)
![G31 Kopfsteinpflaster + nasse Straßen Straßenebene](../../images/g31_cobble_city_street.png)
![G31 Pipeline-Stadt Übersicht](../../images/g31_pipeline.png)
![G31 Pipeline Straßenebene](../../images/g31_pipeline_street.png)

## Tests

- `tests/test_procedural_worldgen.cpp` (Unit): Heightmap-Größe/Wertebereich/Rand/See, `heightAt`
  Sampling + Clamping, Erosion (Tropfen senken die Gipfel, flowmap bleibt in [0,1]), Splatmap-Kanäle
  (Vegetation/Fels/Sand/Schnee vorhanden und im Wertebereich), Spline1D (Knoten, Clamping,
  Monotonie), Klimakarten (Wertebereiche, Lapse-Rate: niedrige Zellen wärmer als Gipfel,
  Nahe-Wasser feuchter als Binnenland, Biom-IDs gültig), Flüsse (Flow-Kanäle, Schneiden senkt
  das Terrainvolumen, Pond-Maske), Terracing (hohes Gelände auf Stufen quantisiert), Poisson-Scatter (Mindestabstand, Felsen
  auf der Felsmaske, Determinismus pro Seed), Baum-Platzierungsregeln (auf dem Terrain, nicht im
  See, Mindestabstand), WFC-Layout-Gültigkeit inkl. Rand-Tags, Block→Gebäude-Mapping, Modus-Wahl, Roads
(per Default keine Plaza-Tiles + `wfcRoadsConnected`, Schlagloch-/Irregularitäts-/Oberflächen-/Nässe-Effekte
auf den Slab-Meshes), Glass + Fassaden-Plumbing; `tests/test_procedural_citygen.cpp`: Road-Graph-
Konnektivität, keine Straßen im Wasser, `sidewalkMesh`, Lot-Zugang (per Default keine Weg-Durchbrüche),
Road-Damage/Irregularität/Oberfläche/Nässe auf `roadMesh`; `tests/test_procedural_plant.cpp`: art-spezifische
Formen (Tannenkrone verjüngt sich, Birke weiße Borke), Größen, Determinismus. Verbesserungen/
Welt-Modus: `testCityHousesFaceStreets` (jedes Haus mit Straßennachbar schaut zu ihr,
Kurven-Tile vorhanden), `testOpenCityGate` (Tor auf jeder Seite, Layout gültig, genau eine
Rand-Straßenkante, ein zusammenhängendes Netz), `testHamletHousesFootprints` (keine
Überlappungen, keine Bäume/Felsen in Häusern, ebene Pads, Häuser an der Straße schauen zu ihr),
`testWorldMode` (Hierarchie Stadt/Dorf/Weiler, jeder Knoten am Straßennetz, Platte bündig auf dem
nivellierten Terrain und frei von Landstraßen-Maske, Tor knapp außerhalb der Platte,
Vegetation/Clutter weg von Platte und Häusern, Determinismus, `cityCount = 0`).

## Hinweise

- Gleicher Seed → identische Welt auf jeder Plattform (die Generatoren sind die geseedeten
  G24-G28-Module).
- Generierung ist reine CPU; nur `Mesh::setMeshData` braucht einen GL-Kontext.
- `generateWorld(worldPresetParams(seed))` braucht auf einer Desktop-CPU deutlich unter einer
  Sekunde (380-m-Welt, 193²-Raster, ~520 Bäume, ~100 Häuser); der GPU-Upload der Meshes dominiert.
- Volle Kontrolle über das Stadt-Tile-Set: eigene Tiles direkt an `procedural::Wfc` übergeben
  (siehe [G27](g27_wfc.md)); `makeCityTiles()` ist nur das fertige Set von `generateWorld`.
