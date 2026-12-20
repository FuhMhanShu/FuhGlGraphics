# Tutorial G30 — Prozedurale Kreaturen (Skelett + SDF → Mesh + gebakte Haut)

> 🇬🇧 **English version:** [docs/en/tutorials/g30_creature.md](../../en/tutorials/g30_creature.md)

**Ziel:** komplette 3D-Kreaturen (Vierbeiner, Reptilien) prozedural generieren mit
`procedural/creature.hpp`. Pipeline: ein `Skeleton`-Graph (Knoten = Position/Radius/`BodyPart`)
wird in Welt-Raum-SDF-Primitive gebacken (ein Ellipsoid pro Knoten + eine verjüngte Kapsel pro
Eltern-Link, je mit Broadphase-AABB — lineare, cache-freundliche Auswertung). `creatureSdf()`
verbindet sie per G29 `sdf::smoothMin` (organische Muskel-/Hautübergänge) und moduliert das
Feld mit G24-Simplex-fBm (Schuppen/Rippen/Falten direkt in der Geometrie). `meshCreature()`
mesht das Feld per G25 Marching Cubes, berechnet analytische Normalen aus dem SDF-Gradienten
(Finite Differences), pro Vertex die Krümmung (SDF-Laplace) in den Vertex-Color-Kanal und eine
nahtlose zylindrische UV-Abwicklung. `bakeCreatureMaps()` backt Albedo- + Tangenten-Normal-Maps
aus 3D-Objektraum-Noise (Worley-Schuppenzellen, Streifen, Bauch). Reine CPU, deterministisch.

> Hinweis zur „Shader-Texturierung": FuhGLCore ist eine gepinnte externe Abhängigkeit, der
> Lighting-Shader kann also nicht um einen Triplanar-Pfad erweitert werden. Stattdessen werden
> die Maps auf der CPU aus 3D-Objektraum-Noise am rekonstruierten Oberflächenpunkt jedes Texels
> gebacken (nahtlos in u), und der G-Buffer-Pass multipliziert den Vertex-Color bereits in die
> Albedo (`albedo = uAlbedo * vColor [* Map]`) —dadurch dunkeln Falten automatisch ab und Kanten
> werden heller.

## Anwendung

```cpp
#include <fuhglgraphics/procedural/creature.hpp>

using namespace fuhglgraphics::procedural;

// Preset-Skelette: hündischer Vierbeiner / echsenartiges Reptil
Skeleton skel = makeQuadruped();          // oder makeReptile()

CreatureParams pr;
pr.seed = 21u;
pr.smoothK = 0.22f;                       // smooth-min-Blendenradius
pr.detailAmp = 0.02f;                     // Geometrie-Noise (Falten), Amplitude
pr.detailFreq = 6.f;
pr.scaleFreq = 5.5f;                      // gebachte Schuppenzellen-Frequenz
pr.bodyColor = {0.48f, 0.38f, 0.24f};     // Palette: Körper / Bauch / Akzent (Streifen)
pr.bellyColor = {0.78f, 0.70f, 0.55f};
pr.accentColor = {0.30f, 0.16f, 0.10f};

// Mesh: Marching Cubes + Gradienten-Normalen + Krümmung im Farbkanal + zylindrische UVs
const CreatureMesh cm = meshCreature(skel, pr, /*Auflösung=*/80, {1.f, 1.f, 1.f});
// cm.mesh: Farbkanal = Krümmungs-Shading (konkave Falten dunkler), uv = zylindrische Abwicklung

// Albedo + Normal-Maps backen (RGBA8, size x size), nahtlos in u
const CreatureMaps maps = bakeCreatureMaps(skel, pr, 256);

// hochladen + platzieren (braucht GL-Kontext)
fuhgl::render::Mesh mesh;
mesh.setMeshData(cm.mesh);
fuhgl::Texture albedoTex(fuhgl::Texture::Target::Tex2D), normalTex(fuhgl::Texture::Target::Tex2D);
albedoTex.bind();
albedoTex.setImage2D(0, fuhgl::gl::GL_RGBA8, maps.size, maps.size, fuhgl::gl::GL_RGBA,
                     fuhgl::gl::GL_UNSIGNED_BYTE, maps.albedo.data());
albedoTex.generateMipmap();                       // nötig für LINEAR_MIPMAP_LINEAR
albedoTex.setParameteri(fuhgl::gl::GL_TEXTURE_MIN_FILTER, fuhgl::gl::GL_LINEAR_MIPMAP_LINEAR);
albedoTex.setParameteri(fuhgl::gl::GL_TEXTURE_MAG_FILTER, fuhgl::gl::GL_LINEAR);
albedoTex.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_S, fuhgl::gl::GL_REPEAT);   // nahtlos in u
albedoTex.setParameteri(fuhgl::gl::GL_TEXTURE_WRAP_T, fuhgl::gl::GL_CLAMP_TO_EDGE);
// ... ebenso normalTex mit maps.normal ...

auto& e = node.attach<scene::MeshComponent>().addMesh(&mesh);
e.albedo = {1.f, 1.f, 1.f};        // Vertex-Color (Krümmung) * gebakte Albedo-Map
e.albedoTexture = &albedoTex;
e.normalMap = &normalTex;
e.roughness = pr.roughness;
```

Eigene Skelette: `skel.addNode(name, parent, offset, radius, ellipsoid, BodyPart, blend)` —
Eltern vor Kindern; Körperachse = +Z (Kopf nach vorn), oben = +Y. `BodyPart`-Werte:
`Torso, Neck, Head, Jaw, LegUpper, LegLower, Foot, Tail, Horn, Fin`.

## Demo + Ergebnis

`examples/creature_screenshot` — ein Vierbeiner und ein Reptil auf einem G24-Noise-Terrain, je
mit gebakten Schuppen-/Streifen-/Bauch-Maps + Normal-Map, Krümmungs-Vertex-Colors, bernsteinfarbene
Augen (Bloom), Abendsonne mit CSM-Schatten + Godrays, Sky-Cubemap + IBL, SSAO, volumetrischer
Nebel, Bloom, TAA + Upscale + ACES:

```bash
cmake --build build --target fuhglgraphics_creature_screenshot
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_creature_screenshot \
    --prefix g30_creature --width 1280 --height 720 --frames 16
# creature_screenshot: mesh 16792 tris, maps 256x256
# creature_screenshot: mesh 17792 tris, maps 256x256
```

Weitwinkel — beide Kreaturen in der Ebene bei Dämmerung:

![G30 Kreaturen: Weitwinkel](../../images/g30_creature_wide.png)

Nahaufnahme der Flanke des Vierbeiners — Schuppenzellen, Streifen und krümmungsgedunkelte Falten
zwischen Gliedmaßen und Torso:

![G30 Kreaturen: Nahaufnahme](../../images/g30_creature_closeup.png)

## G32 Showcase — Kreaturen auf korinthischen Säulen, fackelbeleuchtet

Die G32-Pipeline (`procedural/creaturegen.hpp`, Design-Dokument:
[docs/world/creatures.md](../../world/creatures.md)) erweitert G30: die allometrische
`deriveBlueprint()` bildet ökologische Eingaben (Körpermasse, Fortbewegung, Ernährung, Klima)
auf gekoppelte Proportionen ab (Knochenradius ~ M^0.36, Augenposition Jäger vs. Beute,
Klima-Regeln für Fett/Fell), `buildBlueprintSkeleton()` ergänzt bilaterale Symmetrie +
Mikro-Asymmetrie, `anatomySdf()` schichtet Knochen/Muskel/Haut (+ Schwerkraft-Sag),
`extractSurface()` liefert Krümmungs- und Material-Masken, `bakeMaterial()` backt das
Gray-Scott-Turing-Muster + Countershading UV-frei, und `solveTwoBoneIk()` /
`creatureGaitPose()` treiben die Lokomotion. Farben und Muster kommen aus der Ökologie über
`derivePalette()` (Biom-Hintergrundabgleich + Glogersche Regel + Aposematismus/Nachtaktiv-Shift,
HSV-Harmonie: Bauch/Muster/Akzent) und `derivePattern()` (Gray-Scott-Feed/Kill-Preset je nach
Vegetationsstruktur, Voronoi-Zellen auf Fels, nur Countershading im offenen Gelände,
Murray-Ringe an dünnen Teilen). `examples/creature_showcase` rendert drei verschiedene
G32-Kreaturen (Savannen-Herbivore mit Streifen, nachtaktiver Wald-Carnivore mit Flecken,
Wüsten-Serpentine mit Countershading) nebeneinander auf prozeduralen korinthischen Säulen in
einer stockdunklen Halle, beleuchtet nur von flackernden Fackel-Punktlichtern mit
G35-Flammpartikeln:

```bash
cmake --build build --target fuhglgraphics_creature_showcase
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_creature_showcase \
    --prefix g32_creature_showcase --width 1280 --height 720 --frames 16
```

Weitwinkel — gehörnter Herbivore, Carnivore mit Frontalaugen und gestreifte Serpentine auf ihren Säulen:

![G32 Showcase: Weitwinkel](../../images/g32_creature_showcase_wide.png)

Nahaufnahme des Carnivoren im Profil — Turing-Flecken und Countershading im Fackellicht:

![G32 Showcase: Nahaufnahme](../../images/g32_creature_showcase_closeup.png)

- CI: `docs-screenshots` rendert `docs/images/ci/g32_creature_showcase_{wide,closeup}.png`,
  per PSNR gegen die eingecheckten Referenzen oben gegated.

## G32-Korrekturen, Menschen, Zombie-Modus und Fantasy-Modi

Der Generator wurde überarbeitet (Details: [docs/world/creatures.md](../../world/creatures.md)
§10): realistische Allometrie, Füße auf dem Boden, Hinterbeine für Bipeden, sichtbare
Augen/Ohren, größenabhängige Anatomie (`deriveAnatomy()`), korrekte Abwicklungsachse,
lesbare Turing-Muster, Knie-IK in der Sagittalebene. Neu: Menschen jeden Geschlechts und
Alters (`procedural/humangen.hpp`), ein Zombie-Modus für Kreaturen und Menschen und die
Fantasy-Modi der Menschen (Roboter, Krieger, Vampir).

```cpp
#include <fuhglgraphics/procedural/humangen.hpp>
using namespace fuhglgraphics::procedural;

HumanTraits t;
t.sex = Sex::Male;
t.ageYears = 72.f;                      // Wachstumskurve, Proportionen, Altern
const HumanBlueprint bp = deriveHumanBlueprint(t, /*seed=*/7u);
Skeleton skel = buildHumanSkeleton(bp);
Anatomy an = deriveHumanAnatomy(bp);
HumanLook look = deriveHumanLook(t, 7u);  // Haut/Haare/Augen + Kleidung nach Alter

ZombieParams zp;                         // optional: Zombie-Modus
zp.decay = 0.8f;
zombifySkeleton(skel, zp);               // funktioniert auch mit Kreatur-Skeletten
an = zombifyAnatomy(an, skel, zp);
look = zombifyLook(look, zp);            // Kreaturen: zombifyPalette(pal, zp)

SurfaceMasks surf = extractSurface(skel, an, 200);
paintHuman(surf, skel, bp, look, an);    // UV-freie Vertex-Farben
// Gehen: creatureGaitPose(skel, zombifyGait(deriveHumanGait(bp), zp), t, terrain)
```

```bash
cmake --build build --target fuhglgraphics_creature_lineup
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_creature_lineup \
    --prefix g32_lineup --width 1280 --height 720 --frames 16
```

Kreaturen aus dem korrigierten Generator (Polar-Herbivore, gestreifter Savannen-Herbivore,
Dschungel-Biped, gefleckter Wald-Carnivore, Wüsten-Serpentine):

![G32 Lineup: Kreaturen](../../images/g32_lineup_creatures.png)

Menschen nach Geschlecht und Alter (84 ♂, 76 ♀, 38 ♂, 29 ♀, 15 ♀, 11 ♂, 6 ♀, 1 ♂):

![G32 Lineup: Menschen](../../images/g32_lineup_humans.png)

Porträts (Kopf als hochaufgelöste Detail-Region — ausgehöhlte Augen mit Lidern, Nasenrücken/
-flügel/-löcher, Lippen, Brauen, Wimpern, Stoppeln/Bart, Altersfalten, Zombie-Gesicht;
`creature_lineup --only faces`):

![G32 Lineup: Gesichter](../../images/g32_lineup_faces.png)

Zombie-Modus auf einem Herbivoren, vier Menschen und einem Carnivoren:

![G32 Lineup: Zombies](../../images/g32_lineup_zombies.png)

### Fantasy-Modi: Roboter, Krieger, Vampir

`HumanModeParams` ersetzt die drei Modellier-Stufen (Skelett -> Muskulatur -> Haut) und den Gang
— genauso, wie es `ZombieParams` für die Kreaturen tut; `strength` 0 lässt den Menschen
unverändert. Designdetails: [docs/world/creatures.md](../../world/creatures.md) 9.1.

```cpp
HumanModeParams mp;                       // Normal (Standard) | Robot | Warrior | Vampire
mp.mode = HumanMode::Robot;
mp.strength = 0.7f;
modeSkeleton(skel, mp);                   // aufrechter, starrer Bau, Aktuatorgehäuse, keine Haare
an = modeAnatomy(an, mp);                 // Maschinenhülle: harte Blends, kein Fett, keine Falten
look = modeLook(look, mp);                // Panzerung (Platten, Nähte, Gelenkspalten), kein Bart
const Gait gait = modeGait(deriveHumanGait(bp), mp);   // steif, präzise, kaum Atmung
// Krieger: Knochenplatten an Schulter/Unterarm/Schienbein, dichte Muskulatur, nackte
//          vernarbte Haut, schwerer Schritt — Vampir: längere Gliedmaßen/Hals, hohe
//          Wangenknochen, spitze Ohren, Fangzähne, Alabasterhaut mit sichtbaren Venen
```

Die Modi sind exklusiv zum Zombie-Modus (beide schreiben dieselben Stufen um) und nutzen den
normalen Oberflächenpfad: `paintHuman()` zeichnet Panzerung/Narben/Venen, die angehängten
Platten- und Fang-Knoten sind normale Gelenke — Rigging und `exportRiggedGlb()` bleiben
unverändert.

Großflächige Wunden (aufgerissene Brust mit Rippen, Halsbiss, aufgerissene Wange mit Zähnen,
bis auf den Knochen abgenagte Gliedmaße) und Strähnen-Haare (`procedural/hairgen.hpp`, an das
geskinnte Mesh angehängt):

Bei anatomischen Menschen werden Wunden an die aktuelle Hautoberfläche angepasst. Der Wundschnitt entfernt Haut, Fett und Muskulatur in unterschiedlichen Tiefen, lässt aber die vorhandenen Knochen (einschließlich Rippen) stehen. Die Färbung folgt dem tatsächlichen Gewebe und den unregelmäßigen Schnittkanten. Nicht-anatomische Kreaturen verwenden weiterhin den bisherigen Ersatzknochen-Pfad. Der Seed bestimmt außerdem Reihenfolge, Größe und Proportionen der menschlichen Wundregionen. Fortgeschrittener Zerfall vergrößert und vertieft diese Wunden, ohne ihre Reihenfolge zu ändern. Die Oberflächensuche am Unterarm folgt dessen tatsächlicher Ausrichtung. Feine Risse bilden eine echte unregelmäßige Hautkante; Fett bleibt als schmaler Saum, Muskelbäuche ziehen sich bei fortgeschrittenem Zerfall zurück. Sehnenansätze werden ausschließlich aus den vorhandenen Muskelkapseln erhalten und entsprechend ihrer Faserachse gefärbt. An ausgewählten Abschnitten des Wundrandes bleiben nach innen eingerollte Hautlappen erhalten. Ausgefranste Muskelfaserbündel folgen der Achse der tatsächlich vorhandenen Muskelkapseln. Beide Details entstehen im selben SDF-Mesh wie die übrige Haut und nutzen das vorhandene Rig; zusätzliche Gelenke sind nicht erforderlich. Im Zombie-Gesicht schwinden die Wangenpolster asymmetrisch, die Lippen ziehen sich zurück und die Mundöffnung folgt der vorhandenen Zahnreihe. Die Schädelknochen bleiben bei der Gesichtsverwesung erhalten. Anatomische Figuren besitzen nun zwei Zahnbögen mit je 16 unterschiedlich geformten Zahnkronen. Der Unterkiefer, seine Zähne und die unteren Lippen folgen dem neuen Rig-Gelenk `jawHinge`; `poseHumanJaw()` öffnet den Mund bis 0,45 Radiant. Der Zombie öffnet ihn abhängig vom Zerfall. Die Zahnanordnung bleibt bei Alters-Morphs stabil (kein exaktes kindliches Milchgebiss). Die Iris ist relativ zum Augapfel kleiner und klarer abgegrenzt. Mit `creature_lineup --only dental` lassen sich Nahaufnahmen geöffneter Menschen- und Zombiemünder erzeugen.

![G32 Lineup: Wunden](../../images/g32_lineup_wounds.png)

Gang-Posen (IK-Füße auf dem Boden, Armschwung; Zombie-Schlurfen mit ausgestreckten Armen):

![G32 Lineup: Gehen](../../images/g32_lineup_walk.png)

### Rig, Skinning und glTF-Export

Alle Figuren sind geriggt (`procedural/creature_rig.hpp`): einmal in der Ruhepose vernetzen,
dann per Skinning animieren — keine Neuvernetzung pro Frame.

```cpp
#include <fuhglgraphics/procedural/creature_rig.hpp>

const CreatureRig rig = buildRig(skel);                       // Gelenke + Inverse-Bind
const anim::SkinWeights sw = computeSkinWeights(surf.mesh, skel, 0.35f * an.skinBlendK);
const anim::AnimationClip walk = bakeGaitClip(skel, rig, gait); // ein loopbarer Zyklus
// pro Frame (GPU, G14): Palette aus dem Clip
skinner.uploadPalette(rigPalette(rig, sampleClipPose(rig, walk, time)));
// Export: geskinntes + animiertes glTF für Blender & Co.
exportRiggedGlb("zombie.glb", surf.mesh, sw, rig, {walk});
```

`creature_lineup --glb <dir>` schreibt geriggte .glb-Dateien der Figuren aus dem
Skinning-Shot. Dieser nutzt einmal in der Ruhepose erzeugte Meshes, die der gebackene
Lauf-Clip auf der GPU verformt (gleiche Posen wie im neu vernetzten Lauf-Shot oben):

![G32 Lineup: Skinning](../../images/g32_lineup_skinned.png)

Das MCP-Tool `procedural_creature` kennt `preset: "g32" | "human"` (+ `massKg`, `locomotion`,
`diet` / `sex`, `age`, `skinTone`, `hairTone`, `hairStyle`, `hairLength`, `hairCurl`, `faceWidth` / `faceLength` / `faceJaw` / `faceChin` / `faceChinWidth` / `faceCheekbones`, `eyeSize` / `eyeSpacing` / `eyeOpening` / `browHeight`, `noseLength` / `noseWidth` / `noseBridge`, `lipFullness` / `mouthWidth` / `earSize` (all -1 .. 1), `faceVariation`, `bodyFat`, `muscle`, `heightScale`, `dimorphism`, `frame`, `fatDistribution`, `breastSize`), `zombie: true` (+ `decay`),
`mode: none|robot|warrior|vampire` (+ `modeStrength`, exklusiv zu `zombie`) und
`exportGlb: "<Pfad>"` (geriggtes, geskinntes .glb mit gebackenem Lauf-Clip).

## Tests

- `tests/test_procedural_creature.cpp` (Unit): Skeleton-finalize (Welt-Positionen akkumulieren,
  Prim-Anzahl, Bounds), `creatureSdf` Vorzeichen innen/außen + Determinismus + Stetigkeit entlang
  einer Gliedmaßen-Linie + Noise-Modulation durch `detailAmp` begrenzt, `meshCreature`
  (indexiertes Mesh, Einheits-Gradientennormalen, uv in [0,1], Krümmungsvariation,
  Determinismus), Krümmungsvorzeichen (Zweikugel-Hantel: der smin-Hals ist dunkler als der
  konvexe Pol), `bakeCreatureMaps` (Größen, Alpha, Determinismus, Muservariation), Presets
  verschieden.
- `tests/gl_smoke_procedural.cpp` (gl_context): lädt einen `meshCreature`-Vierbeiner hoch und
  prüft, dass sich das Center-Pixel ändert.
- CI: `docs-screenshots` rendert `docs/images/ci/g30_creature_{wide,closeup}.png`.
