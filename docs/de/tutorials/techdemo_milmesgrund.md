# Tech-Demo: „Am Milmesgrund“ (Plauen) – ein Tag mit Zombies

Eine Wohnstraße in Plauen (Vogtland), die ins Tal des Milmesbachs hinunterführt, daneben die
Kleingartenanlage „Milmesgrund“, der Bach und der bewaldete Hang dahinter – an dem Tag, an dem
die Toten kamen. Ein Programm, eine Szene, ein ganzer Tag:

```sh
./build/examples/fuhglgraphics_milmesgrund_demo --prefix milmesgrund --width 1280 --height 720
# einzelne Aufnahme:  --only sonnenaufgang|vormittag|regen|sonnenuntergang|nacht|gewitter
# Zeitraffer (05:00 -> 05:00): --timelapse 48 --width 640 --height 360 --res 0.6
# laufende Zombies (12 Bilder/s): --walk 36 --width 640 --height 360 --frames 3 --res 0.6
```

| Sonnenaufgang | Vormittag | Regen |
| --- | --- | --- |
| ![](../../images/milmesgrund/milmesgrund_sonnenaufgang.png) | ![](../../images/milmesgrund/milmesgrund_vormittag.png) | ![](../../images/milmesgrund/milmesgrund_regen.png) |
| **Sonnenuntergang** | **Nacht** | **Gewitter** |
| ![](../../images/milmesgrund/milmesgrund_sonnenuntergang.png) | ![](../../images/milmesgrund/milmesgrund_nacht.png) | ![](../../images/milmesgrund/milmesgrund_gewitter.png) |

![Zeitraffer eines Tages](../../images/milmesgrund/milmesgrund_tag.gif)

![Die Zombies schlurfen die Straße herauf](../../images/milmesgrund/milmesgrund_walk.gif)

## Was die Demo zeigt

- **Wettersystem (G38):** `weather::WeatherSystem` mit Plauens Breitengrad (50,5° N), Mitte
  Oktober, Vollmond. Klar, bewölkt, bedeckt, Regen, Gewitter mit Blitz (Himmelsblitz,
  Punktlicht, L-System-Blitz). Regenpartikel um die Kamera, nasse Straße mit Pfützen und SSR
  (G22), die Nässe trocknet nach dem Regen verzögert ab.
- **Tag-/Nachtwechsel:** Sonne und Mond folgen dem echten Sonnenstand; Sonnenauf- und -untergang
  werden aus dem Sonnenstand berechnet. Die Szene ist so gedreht, dass die Straße in die
  aufgehende Sonne blickt.
- **Beleuchtung bei Nacht:** Straßenlaternen schalten in der Dämmerung ein (eine flackert, eine
  ist umgefahren), erleuchtete Fenster in Häusern und Plattenbauten, Kerzenlicht in Gartenlauben,
  Blaulicht des Polizeiwagens, Warnblinker des Unfallwagens, Scheinwerfer, Feuer (brennendes Auto,
  Ölfass an der Barrikade, brennende Laube) mit Rauch, Glut und Hitzeflimmern.
- **Parallax- und Bump-Mapping (POM):** Jede Oberfläche der Straße hat eigene Texturen für
  Albedo, Höhe und Normalen (`procedural/street_materials.hpp`, `makeStreetTextures`). Oben
  liegt Asphalt mit Splitt, Rissen, vergossenen Fugen und Flicken, unten im alten Teil
  Granitpflaster im Segmentbogen. Dazu kommen Granitbordsteine, Betonplatten-Gehwege mit Moos in
  den Fugen, Verbundpflaster in den Einfahrten und Kies in den Gartenwegen. Die Meshes haben
  metrische UVs; die Tiefe der Fugen kommt aus Parallax-Occlusion-Mapping, das Licht aus der
  Normal-Map. Auch Putz-, Klinker- und Betonfassaden sowie Ziegel-, Schiefer- und Flachdächer
  nutzen POM (`makeFacadeTextures`, `makeRoofTextures`).
- **Straße mit Details:** Asphalt mit Flicken, Rissen und Fahrspuren, Bordsteine, Gehwege,
  Zebrastreifen, Gullys und Kanaldeckel, Bushaltestelle mit „H“-Schild, Straßenschild
  „Am Milmesgrund“, Mülltonnen (grau/blau/gelb/braun, teils umgekippt), Briefkästen, Hecken,
  parkende Autos (u. a. ein kleiner hellblauer), Unfallwagen an der Laterne, Polizeiwagen,
  ausgebranntes Auto, Barrikade mit Absperrung, Glassplitter, Kartons, Blutspuren. Neu sind eine
  Litfaßsäule, Glas- und Papiercontainer, Bänke, Poller, Hydranten, ein Fahrradständer, eine
  Baustelle mit offenem Schacht und Absperrschranken, Verkehrsschilder (Zone 30, Gefahrstelle),
  ein Mittelstreifen, Gullyroste und Laub in der Rinne.
- **Kleingartenanlage „KGV Milmesgrund e.V.“:** Tor mit Schild, 18 Parzellen mit Lauben,
  Lattenzäunen, Hochbeeten, Gewächshäusern, Regentonnen, Wäscheleinen, Gartenzwergen und
  Obstbäumen.
- **Zombies (G32), die laufen und schlurfen:** 14 prozedurale Varianten (Mensch → `zombify`),
  60 Stück: auf der Straße, am Unfallwagen, an der Haltestelle, in den Gärten und vor den
  Häusern. Jede Variante wird **einmal** in der Ruhepose vernetzt und dann geriggt
  (`procedural/creature_rig.hpp`: `buildRig`, `computeSkinWeights`). Pro Bild:
  - `creatureGaitPose` liefert die Gelenkpositionen des zombifizierten Gangs
    (`zombifyGait`: langsam, hinkend); einige Varianten strecken dabei die Arme nach vorn;
  - `solveRigPose` + `rigPalette` machen daraus Gelenkmatrizen;
  - `anim::skinMeshCpu` verformt das Mesh (Linear Blend Skinning, ~40 ms für alle 35 Gruppen).
  Zombies, die zur Kamera schauen, laufen mit ihrer Schrittgeschwindigkeit
  (`strideLength · cycleHz`) die Straße herauf. Die übrigen (an den Autos, in den Gärten)
  schlurfen auf der Stelle. Zombies einer Variante teilen sich ein Mesh in drei Schrittphasen,
  damit sie nicht im Gleichschritt gehen. Schatten bewegen sich mit.

## Assets in der Bibliothek

Alle Objekte der Demo kommen aus FuhGlGraphics selbst, nicht aus dem Beispiel:

| Header | Inhalt |
| --- | --- |
| `procedural/street_assets.hpp` | `generateCar` (5 Karosserien, offene Türen, Knautschzone, ausgebrannt, Polizei), Straßenlaterne, Bushaltestelle, Schilder, Litfaßsäule, Container, Bank, Poller, Hydrant, Fahrradständer, Absperrschranke, Barrikade, Briefkasten, Laube, Gewächshaus, Hochbeet, Regentonne, Gartenzwerg, Komposter, Lattenzaun; Schildtexturen (`makeTextSign`, `makeRoundSign`, `makeTriangleSign`, `makeBusStopSign`) |
| `procedural/street_materials.hpp` | POM-Textursätze: Asphalt, Kopfsteinpflaster, Betonplatten, Verbundpflaster, Kies, Granitbordstein |
| `procedural/mesh_builder.hpp` | `MeshBuilder`: Quader, Zylinder, Giebel und Scheiben mit metrischen UVs |

Ein Asset (`StreetAsset`) besteht aus einem Mesh pro Material-Slot (Lack, Glas, Gummi, Chrom,
Leuchten, Holz, …) und aus Licht-Hinweisen (`StreetLightHint`: Laterne, Scheinwerfer,
Warnblinker, Blaulicht, Fenster). `appendStreetAsset` fügt viele Assets zu einem Draw pro Slot
zusammen. Die App entscheidet, welche Hinweise echte Lichter werden.

## Hinweis zum Ort

Die Lage (Kleingartenanlage Milmesgrund, Milmesbach) stammt aus den OSM-Daten in `geo-data/`.
Die Straße selbst ist eine nachempfundene, prozedurale Szene, keine vermessene Nachbildung.
