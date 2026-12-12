# Tech-Demo: „Am Milmesgrund“ (Plauen) – ein Tag mit Zombies

Eine Wohnstraße in Plauen (Vogtland), die ins Tal des Milmesbachs hinunterführt, daneben die
Kleingartenanlage „Milmesgrund“, der Bach und der bewaldete Hang dahinter – an dem Tag, an dem
die Toten kamen. Ein Programm, eine Szene, ein ganzer Tag:

```sh
./build/examples/fuhglgraphics_milmesgrund_demo --prefix milmesgrund --width 1280 --height 720
# einzelne Aufnahme:  --only sonnenaufgang|vormittag|regen|sonnenuntergang|nacht|gewitter
# Zeitraffer (05:00 -> 05:00): --timelapse 48 --width 640 --height 360 --res 0.6
```

| Sonnenaufgang | Vormittag | Regen |
| --- | --- | --- |
| ![](../../images/milmesgrund/milmesgrund_sonnenaufgang.png) | ![](../../images/milmesgrund/milmesgrund_vormittag.png) | ![](../../images/milmesgrund/milmesgrund_regen.png) |
| **Sonnenuntergang** | **Nacht** | **Gewitter** |
| ![](../../images/milmesgrund/milmesgrund_sonnenuntergang.png) | ![](../../images/milmesgrund/milmesgrund_nacht.png) | ![](../../images/milmesgrund/milmesgrund_gewitter.png) |

![Zeitraffer eines Tages](../../images/milmesgrund/milmesgrund_tag.gif)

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
- **Straße mit Details:** Asphalt mit Flicken, Rissen und Fahrspuren, Bordsteine, Gehwege,
  Zebrastreifen, Gullys und Kanaldeckel, Bushaltestelle mit „H“-Schild, Straßenschild
  „Am Milmesgrund“, Mülltonnen (grau/blau/gelb/braun, teils umgekippt), Briefkästen, Hecken,
  parkende Autos (u. a. ein kleiner hellblauer), Unfallwagen an der Laterne, Polizeiwagen,
  ausgebranntes Auto, Barrikade mit Absperrung, Glassplitter, Kartons, Blutspuren.
- **Kleingartenanlage „KGV Milmesgrund e.V.“:** Tor mit Schild, 18 Parzellen mit Lauben,
  Lattenzäunen, Hochbeeten, Gewächshäusern, Regentonnen, Wäscheleinen, Gartenzwergen und
  Obstbäumen.
- **Zombies (G32):** 14 prozedurale Varianten (Mensch → `zombify` → Gangpose, teils mit
  ausgestreckten Armen), 60 Stück: auf der Straße, am Unfallwagen, an der Haltestelle, in den
  Gärten und vor den Häusern.

## Hinweis zum Ort

Die Lage (Kleingartenanlage Milmesgrund, Milmesbach) stammt aus den OSM-Daten in `geo-data/`.
Die Straße selbst ist eine nachempfundene, prozedurale Szene, keine vermessene Nachbildung.
