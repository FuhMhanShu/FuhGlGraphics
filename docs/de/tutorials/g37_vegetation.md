# Tutorial G37 — ökophysiologischer Vegetations-Generator

> 🇬🇧 **English version:** [docs/en/tutorials/g37_vegetation.md](../../en/tutorials/g37_vegetation.md)

**Ziel:** biologisch stimmige Pflanzen aus *Umwelt-Parametern* wachsen lassen — denselben
`temperature`/`humidity`-Werten, die der G31-Weltgenerator pro Terrainzelle berechnet, plus
Wind-Exposition und Bestandesdichte. `procedural::VegetationGenerator`
(`procedural/vegetation.hpp`) lässt das Skelett per Space Colonization Algorithm zu
Licht-Attraktoren wachsen, wendet Klima-zu-Geometrie-Regeln an, dimensioniert die Ast-Radien
per Da-Vinci-Pipe-Model und bäckt Blatt-/Rinden-Tints in die Vertex-Farben. Design-Doku:
[docs/VEGETATION_GENERATION.md](../../VEGETATION_GENERATION.md).

## Verwendung

```cpp
#include <fuhglgraphics/procedural/vegetation.hpp>

using namespace fuhglgraphics::procedural;

// 1. Umgebung — derselbe Parameterraum wie die G31-Klimakarten von Terrain/Gebäuden
EcoEnvironment eco;
eco.temperature   = 0.85f;            // [0,1]: 0 kalt/schneereich .. 1 warm/frostfrei
eco.humidity      = 0.90f;            // [0,1]: 0 trocken .. 1 sehr nass (Tropen)
eco.windExposure  = 0.2f;             // [0,1]: 0 geschützt .. 1 Küste/Gipfel
eco.windDir       = {1.f, 0.f, 0.f};  // Richtung, in die der Wind weht
eco.standDensity  = 0.1f;             // [0,1]: 0 Einzelbaum .. 1 dichter Wald
eco.season        = 0.f;              // [0,1]: 0 Sommer .. 1 Spätherbst (Blattfarben)
eco.seed          = 42u;

// 2. generieren (pure CPU, deterministisch pro Seed)
VegetationGenerator gen;
VegetationParams p = VegetationGenerator::randomParams(eco, eco.seed);
p.scale = 1.2f;
const VegetationMesh plant = gen.generate(p);
// plant.branches / plant.leaves: MeshData (11 Floats/Vertex; uv.x = Alter/Radius,
// uv.y = Wetterseiten-Faktor, Vertex-Farben = gebackene Tints); plant.material = Shader-Parameter;
// plant.height, plant.form (die abgeleitete GrowthForm: Blatt-Morphologie, Krone, Hängen, ...)

// 3. hochladen + platzieren (braucht GL-Kontext); Blätter als eigener Eintrag bekommen
//    G33-SSS-Durchleuchtung
fuhgl::render::Mesh branchMesh, leafMesh;
branchMesh.setMeshData(plant.branches);
leafMesh.setMeshData(plant.leaves);
scene::Node& n = scene.root().createChild("tree");
n.translation = {x, terrain.heightAt(x, z), z};
scene::MeshEntry& be = n.attach<scene::MeshComponent>().addMesh(&branchMesh);
be.roughness = 0.9f;
scene::MeshEntry& le = n.attach<scene::MeshComponent>().addMesh(&leafMesh);
le.roughness = 0.75f;
le.subsurface = plant.material.sss;   // dünne Blätter leuchten bei Gegenlicht (Effect::Subsurface)
```

## Was die Umgebung ändert

| Eingabe | Effekt |
|---|---|
| `standDensity` → 1 | Licht-Attraktoren konzentrieren sich oben → hoher gerader Stamm, untere Äste self-prunen, kleine Krone oben (Regenwald); bei 0 → breite ausladende Krone (alte Eiche) |
| `humidity` > 0.72 | riesige dünne Blätter mit Träufelspitzen (Regen läuft ab) |
| `humidity` < 0.28 | kleine dicke wachsartige Blätter; < 0.12 warm → Dornen / Sukkulente (dicker Stamm, keine Blätter) |
| `temperature` < 0.32 | Nadelbaum, kegelförmige Krone, hängende Äste (Schnee rutscht ab) |
| `windExposure` → 1 | konstanter Wind-Vektor auf die Wachstumsrichtung, max. Höhe −55%, krummer „Windflüchter“ / flacher Bodendecker |
| `season` → 1 (oder sehr trocken) | Chlorophyll-Rampe im Blatt-Tint: grün → gelb → orange → rotbraun |

Die Space-Colonization-Stufe (`spaceColonization`) und das Pipe-Model (`applyPipeModel`,
R² = Σ rᵢ² pro Gabelung) sind auch einzeln nutzbar — mit einer `GrowthForm` aus
`deriveGrowthForm(eco)`.

## Wuchsformen, Arten, Laub und Gras

Der Umweltvektor biegt nicht nur einen Baum — er entscheidet, **was** wächst:

- **Wuchsform** (`VegetationParams::habit`, `PlantHabit`): `Tree`, `Shrub` (mehrstämmiger
  Busch aus dem Wurzelstock, 0,4–2,5 m, Kuppelkrone; Zwergkonifere in der Kälte, Dornbusch bei
  Trockenheit, üppiges Laub bei Nässe, licht und hochgeschossen im Kronen-`shade`) und `Palm`
  (gebogener, unverzweigter Stamm mit Blattnarben-Ringen + Krone aus bogigen Wedeln). Ein `Tree`
  in den feuchten Tropen am Wasser (`EcoEnvironment::waterProximity`) wird zur Palme.
- **Artengruppe / Kronenarchitektur** (`GrowthForm::crown`, `CrownShape`), aus Klima + Seed
  gewählt, damit eine Zone eine *Mischung* zeigt: kalt → kegelförmige Fichte / säulenförmige
  Kiefer; trocken + heiß → Schirmakazie / runder Ölbaum; am Wasser → Trauerweide; feuchte Tropen →
  Urwaldriesen / rund / oval; gemäßigt → rund (Eiche), oval (Linde), säulenförmig (Pappel). Jede
  Gruppe hat ihre eigene Attraktor-Hülle (Kegel, Säule, flaches Schirmdach, Ellipsoid,
  Halbkugel) und eine Arttönung (`leafHue`).
- **Klassische Space Colonization** (korrigiert): jeder Licht-Attraktor wählt den nächsten
  Knoten im Einflussradius, jeder gewählte Knoten wächst einen Schritt in die mittlere Richtung
  seiner Attraktoren, Attraktoren im Kill-Abstand werden verbraucht; Verzweigung entsteht dort,
  wo Licht ist. (Die alte Schleife ließ eine Spitze pro Iteration einen Attraktor fressen,
  *ohne zu wachsen* — schmale Kronen blieben bei einer Handvoll Knoten stecken — und schnitt
  einen Stammknoten ab, den ein Seitenzweig überholt hatte, wodurch der ganze Baum starb.)
- **Volles Laub**: Blätter sitzen in Büscheln (`leavesPerTwig`, 2 trocken … 5 üppig) an allen
  jungen Zweigen (`foliageReach`), nicht nur an den äußersten Spitzen, und jedes Blatt / jede
  Nadel / jeder Dorn ist zweiseitig (der Renderer verwirft Rückseiten — einseitige Blätter
  machten die halbe Krone unsichtbar).
- **Gras** (`procedural/grass.hpp`): `makeGrassTuft(GrassKind)` baut ein Büschel gebogener,
  spitz zulaufender, zweiseitiger Halme (Wiese mit Blüten, üppig hoch dunkelgrün, kurz
  strohgelb trocken, kurz blaugrün alpin; `grassKindFor(eco)` wählt die Art),
  `scatterGrass(world, params)` setzt Büschel auf das Grasland der Welt (Splatmap-Grasgewicht,
  über Wasser, nicht auf Straßen / Pads / Stadtplatten, ausgedünnt unter Baumkronen, Größe nach
  Feuchte) innerhalb von Fokus-Kreisen und liefert eine Lage pro Art — jede mit EINEM
  instanzierten Aufruf zeichnen über `scene::InstanceLayout::Explicit` (`Instancing::transforms`).

In der G31-Welt kommen die Eingaben aus der Welt selbst: Klimakarten, der vorherrschende
Weltwind (`WorldGenParams::wind`) + Exposition aus Hang/Höhe, die *lokale* Bestandsdichte
(Nachbarn im Baum-Scatter), Wassernähe und Kronenschatten (Büsche unter/neben Kronen);
`WorldGenParams::season` färbt die ganze Welt herbstlich. Büsche (Landschaft: Grasland,
Waldränder, Unterholz, Straßenränder; Stadtparks) sind `PlantHabit::Shrub`-Pflanzen.

## Demo + Ergebnis

`examples/vegetation_showcase` — der Pflanzenzoo auf einem G24-Noise-Terrain: Bäume (gemäßigt
rund / oval, dichter Wald, borealer Nadelbaum, Weide am Wasser, Savannen-Schirmbaum, Regenwald,
Strandpalme, Herbst), Büsche (gemäßigt, Zwergkonifere, Dornbusch, tropisch, Herbst) und Teppiche
der vier Grasarten (instanzierte Büschel); tiefe Sonne, CSM-Schatten, Sky-Cubemap + IBL,
`Effect::Subsurface`:

```bash
cmake --build build --target fuhglgraphics_vegetation_showcase
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_vegetation_showcase \
    --prefix docs/images/g37_vegetation --width 1280 --height 720 --frames 16
# -> docs/images/g37_vegetation_wide.png, g37_vegetation_driptip_closeup.png
```

Unit-Tests: `tests/test_procedural_vegetation.cpp` (Klima→Geometrie-Regeltabelle, Konkurrenz
offen vs. dicht, Pipe-Model-Identität, Wind-Lean, Determinismus, Mesh-Gültigkeit, klassisches
SCA-Wachstum jeder Kronenform, Artenvielfalt je Klima, Büsche/Palmen, zweiseitiges Laub,
Grasbüschel + Scatter).

![G37 Vegetations-Showcase — Bäume, Büsche und Grasarten aus verschiedenen Umgebungen](../../images/g37_vegetation_wide.png)

![Tropen im Closeup: Regenwaldkrone, Palme, üppiger Busch und Gras (G33-SSS)](../../images/g37_vegetation_driptip_closeup.png)
