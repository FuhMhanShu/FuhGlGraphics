# PA-3 — Eine Welt wachsen lassen

> 🇬🇧 **English version:** [docs/tutorials/08-grow-a-world.md](../../tutorials/08-grow-a-world.md)

**Ziel:** Aus einem einzigen Seed entsteht eine kleine Welt:

- ein Dorf, das um seinen Brunnen gewachsen ist;
- davor eine Ruine, die sich der Wald zurückholt;
- darunter eine Höhle mit Bach, Wasserfall, Kristallen und leuchtenden Pilzen;
- in der Höhle Fledermäuse, Spinnen, Grottenolme und blinde Höhlenfische.

Nichts davon ist von Hand modelliert. Derselbe Seed liefert immer dieselbe
Welt. Für den Code ist **kein GL-Kontext** nötig, alles läuft auf der CPU. Die
Bilder stammen aus dem Vorschauprogramm am Ende.

![Die gewachsene Welt: Dorf, Ruine, Höhle, Höhlenbewohner](../../images/pa3_hero.png)

## Was du wissen solltest

Alle PA-3-Generatoren folgen vier Ideen:

1. **Gewachsen statt gebaut.** Nichts sitzt auf einem Raster.
   - Das Dorf beginnt an seinem Platz, und seine Wege suchen sich den Weg übers
     Gelände.
   - Häuser siedeln sich in der Reihenfolge ihres Alters an.
   - Efeu wandert Schritt für Schritt über Wände.
   - Wasser fließt bergab durch die Höhle.

   Die Formen entstehen aus dem Prozess.
2. **Pässe stapeln sich.** Jeder Generator ist ein Pass über das Ergebnis eines
   anderen:
   - Die Ruine ist ein [Dungeon-Level](../../world/dungeon-levels.md) plus Verfall.
   - [Verwitterung](../../world/weathering.md) und
     [Bewuchs](../../world/overgrowth.md) laufen über beliebige Meshes.
   - Die Fauna liest die Höhle, um ihre Plätze zu finden.

   Jeden Pass kannst du auch auf eigene Meshes anwenden.
3. **Gelenke zuerst.** Die [Höhlenfauna](../../world/cave-fauna.md) entsteht wie
   die Figuren: Die Gelenke legen alle Proportionen fest. Das Anatomie-SDF
   setzt Knochen, Muskeln und Haut darauf. Die Farbe kommt zuletzt.
4. **Seeds und Hashes.** Jede Ausgabe hat einen `contentHash`. Gleiche
   Parameter ergeben auf jeder Maschine den gleichen Hash. Tests und Caches
   können sich darauf verlassen.

## Schritt 1 — Ein Dorf wächst um seinen Brunnen

```cpp
pg::VillageParams vp;
vp.seed = 7;
vp.era = pg::Era::Medieval;   // Antique und Modern funktionieren genauso
vp.age = .6f;                 // die Gründerhäuser sind alt und bemoost
pg::Village village;
pg::generateVillage(vp, village, &error);
```

`generateVillage()` geht so vor:

1. Es ebnet einen Gründungsplatz und setzt einen Brunnen in die Mitte.
2. Es schickt drei bis fünf Hauptwege über die Wiese. Jeder Weg geht in 2-m-Schritten
   voran, bevorzugt die sanfteste Steigung und schlängelt sich leicht.
3. Von den Hauptwegen zweigen Gassen ab.
4. Es bietet Grundstücke an beiden Seiten jedes Weges und rund um den Platz an.
5. Es vergibt die Grundstücke vom ältesten zum jüngsten: zuerst am Platz, dann
   nach Entfernung entlang des Weges. Ein Grundstück wird nur bebaut, wenn das
   Haus (aus dem vorhandenen `HouseGenerator`, mit den Epochenregeln) mit der
   Tür zum Weg zwischen Wege und Nachbarn passt.
6. Jedes Haus bekommt ein eingeebnetes Fundament.
7. Am Rand entstehen Koppeln, Bäume und Gras. Auf dem Platz stehen
   Feuerschalen und Bänke, an den Türen Fässer und Säcke.

![Das Dorf von oben](../../images/pa3_village.png)

![Auf der Hauptstraße ins Dorf](../../images/pa3_village_street.png)

Die Reihenfolge ist das Alter: `village.houses.front()` ist das Gründerhaus
(`age = 1`), das letzte Haus das jüngste (`age = 0`). Das Alter steuert die
nächsten beiden Pässe: Alte Häuser verwittern stärker, und nur sie tragen
Efeu. Ein Dorfbild von außen nach innen gelesen zeigt, wie das Dorf gewachsen ist.

![Mittelalter, Antike, Moderne](../../images/pa3_village_eras.png)

## Schritt 2 — Die Zeit hinterlässt Spuren: Verwitterung

Die Verwitterung ist ein eigener Pass, hier auf einem einzelnen Prop:

```cpp
pg::MedievalPropData barrel;
pg::generateMedievalProp(mp, barrel);
pg::WeatheringParams wp;
wp.age = 1;          // Jahrhunderte
wp.refine = .06f;    // große Flächen unterteilen, damit die Muster sichtbar werden
pg::weatherProp(barrel, wp);
```

![Neu (hinten) und verwittert (vorn)](../../images/pa3_weathering.png)

Der Pass liest die Form:

- Konvexe Kanten nutzen sich ab.
- In Ritzen und am Wandfuß sammelt sich Schmutz.
- Auf nach oben zeigenden Flächen wächst Moos.
- An steilen Flächen laufen Feuchtespuren herunter.
- Eisen rostet.
- Holz vergraut silbern.
- Über Flammen schwärzt Ruß die Flächen.

Es ändern sich nur die Vertexfarben, LODs und Kollider bleiben gültig. Das Dorf
hat genau diesen Pass auf jedes Haus angewendet, jeweils mit dessen Alter.

## Schritt 3 — Der Wald holt sich eine Ruine zurück

```cpp
pg::RuinLevelParams rp;
rp.level.seed = 7;
rp.level.roomCount = 6;
rp.decay = .6f;        // Mauern brechen entlang der Lagen, Möbel verschwinden
rp.overgrowth = .7f;   // Efeu, Wurzeln, Ranken, Gras
pg::RuinLevel ruin;
pg::generateRuinLevel(rp, ruin, &error);
```

Die Ruine beginnt als möblierter Dungeon-Level und durchläuft dann diese
Schritte:

1. Die Mauern brechen zu zerklüfteten, gestuften Kronen ab.
2. Herabgefallene Steine häufen sich am Mauerfuß.
3. In den größten Räumen wachsen Bäume und heben den Boden an.
4. Türen und Möbel verschwinden.
5. Gras und Erde füllen die Ecken.
6. Der Bewuchs-Pass lässt Efeu die Mauern hinauf, Wurzeln von den Bäumen und
   Ranken über die Kanten wachsen.
7. Die Verwitterung lässt den Stein altern.

Mit `season = 1` wird dieselbe Ruine herbstlich.

![Die überwucherte Ruine](../../images/pa3_ruin.png)

![Dieselbe Ruine im Herbst](../../images/pa3_ruin_autumn.png)

## Schritt 4 — Unter Tage: eine Höhle mit Bach

```cpp
pg::CaveLevelParams cp;
cp.seed = 21;
cp.river = true;       // Quelle, Wasserfall, Bachbett, Kaskaden, Endbecken
cp.crystals = .45f;    // Anteil der Kristallgrotten
cp.mushrooms = .6f;    // Anteil der Kammern mit Leuchtpilzen
pg::CaveLevel cave;
pg::generateCaveLevel(cp, cave, &error);
```

Die Höhle ist ein einziges Signed Distance Field. Der Bach wird als Rinne
hineingeschnitten:

1. Er beginnt an einer Quelle hoch in einer Kammerwand.
2. Er stürzt als Wasserfall in ein Tosbecken.
3. Er fließt bergab durch die Tunnel und fällt in Kaskaden, wo sie abfallen.
4. Er endet in einem Becken.

Wo das Wasser fällt, tragen die Wasserflächen Schaum. Das `flow`-Mesh trägt
eine stromabwärts wachsende `v`-Koordinate, damit ein Shader die Textur
fließen lassen kann. Kristallgrotten und Pilzkammern bringen eigenes farbiges
Licht mit. Tropfstellen und Nebelbänke sind Daten für Partikel- und
Nebelsysteme.

![Die Höhle von oben](../../images/pa3_cave_river.png)

## Schritt 5 — Wer hier wohnt: Höhlenfauna

```cpp
pg::CaveFaunaParams fp;
fp.density = 1;
fp.scale = 2.5f;                       // größer als echt, damit man sie erkennt
std::vector<pg::CaveCreaturePlacement> fauna;
pg::populateCave(cave, fp, fauna, &error);
for (const auto& f : fauna) {
    pg::CaveCreature c;
    pg::generatePlacedCreature(f, 72, c);  // c.mesh bei translate(f.position) * rotate(f.yaw, {0, 1, 0}) zeichnen
}
```

`populateCave()` liest die Höhle, um die Tiere zu verteilen:

- **Fledermäuse** hängen unter Decken oder fliegen, wo das Level aufgeschnitten
  ist.
- **Spinnen** sitzen auf trockenem Boden nahe den Wänden.
- **Olme** liegen in den Becken.
- **Blinde Fische** stehen im Bach mit dem Kopf gegen die Strömung.

Jedes Tier entsteht in der Reihenfolge Gelenke → Knochen/Muskeln/Haut → Farbe.
Die Gelenke halten alle Proportionen. Darauf legt das geschichtete
Anatomie-SDF Knochen, Muskeln und Haut, dann folgt die Farbe. Die
Fledermausflügel sind Hautmembranen zwischen den Fingergelenken.

![Fledermaus, Spinne, Olm und Höhlenfisch](../../images/pa3_fauna.png)

![Nahaufnahmen](../../images/pa3_fauna_closeups.png)

![Eine Pilzgrotte mit ihren Bewohnern](../../images/pa3_cave.png)

## Das ganze Programm und das Ergebnis

Das vollständige Programm (alle fünf Schritte plus Reproduzierbarkeitstest)
steht im [englischen Tutorial](../../tutorials/08-grow-a-world.md#the-whole-program).
Es liefert diese Ausgabe; die Zeiten hängen von der Maschine ab:

```
1 village: 7 roads, 12 houses (oldest age 1.00), 20 props, 2260 ivy leaves  [1162 ms]
2 weathering: 60326 vertices, 12279 worn, 28094 grimy, 8830 mossy, 30193 damp, 15000 rusty  [24 ms]
3 ruin: walls 0.4..3.6 m, 2 trees, 83 props left, 832 plant strands  [1332 ms]
4 cave: 7 chambers, stream through 4 chambers with a 2.5 m waterfall, 3 crystal and 1 fungal chambers, 18 drips, 15 fog banks  [958 ms]
5 fauna: 7 bats, 9 spiders, 4 olms, 12 cave fish, 114448 triangles  [939 ms]
reproducible: yes
```

Angefragt waren 14 Häuser, gebaut wurden 12: Innerhalb des Radius ging den
Wegen der Platz aus. Das ist die Wachstumsregel, kein Fehler.

## Selbst ansehen

Die Vorschauprogramme rendern alle Bilder dieser Seite (mit GL-Kontext oder
headless mit `xvfb-run`):

```bash
grown=build/examples/fuhglgraphics_grown_world_screenshot
$grown --scene village --out dorf.png                     # Übersicht
$grown --scene village --view street --out strasse.png    # Augenhöhe auf der Hauptstraße
$grown --scene weathering --out verwitterung.png
$grown --scene ruin --season 1 --out herbst.png
$grown --scene cave --out hoehle.png                      # Perspektive: Bach, Pilze, Fauna
$grown --scene fauna --creature bat --out fledermaus.png  # bat, spider, olm, cave_fish
```

## Selbst variieren

| Probiere | Was sich ändert |
| --- | --- |
| `vp.era = pg::Era::Antique` | Römische Steinplatten, geweißte Häuser mit Tonziegeln, Dreifuß-Feuerschalen, Amphoren an den Türen |
| `vp.age = 1`, `vp.season = 1` | Ein altes Dorf im Herbst: viel Moos und Efeu, braunes Gras, rote Blätter |
| `vp.hilliness = 1`, `vp.radius = 60`, `vp.houses = 30` | Ein größeres Dorf in Hügeln; die Wege schlängeln sich an den Hängen entlang |
| `rp.decay = 1`, `rp.trees = 1` | Nur Mauerstümpfe, in fast jedem Raum ein Baum |
| `cp.cutawayHeight = 0` | Geschlossene Decke: Fledermäuse hängen in Kolonien, statt zu fliegen |
| `weatherMesh()` und `growOvergrowth()` auf eigenen Meshes | Jede Mauer, Statue oder jedes Schiff altert und wird bewachsen |

## Weiter

- Referenzseiten (englisch):
  [Verwitterung](../../world/weathering.md),
  [Bewuchs](../../world/overgrowth.md),
  [Ruinen](../../world/ruins.md),
  [Höhlen](../../world/cave-levels.md),
  [Höhlenfauna](../../world/cave-fauna.md),
  [Dörfer](../../world/villages.md).
- Die gelenkbasierte Anatomie-Pipeline der Fauna:
  [G30 Kreaturen](g30_creature.md).
