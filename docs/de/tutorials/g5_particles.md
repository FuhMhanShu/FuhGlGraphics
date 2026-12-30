# Tutorial G5 — GPU-Partikel (`fuhglgraphics::particles::ParticleSystem`)

> 🇬🇧 **English version:** [docs/en/tutorials/g5_particles.md](../../en/tutorials/g5_particles.md)

**Ziel:** ein GPU-Partikelsystem nach dem Compute-Pattern von FuhGLCore (wie `GpuCuller`,
F34): Emitter- + Integrate-Compute-Shader über ein SSBO, gerendert als instanzierte
kamera-facing Billboards im „particles"-Post-Pass des G3-Deferred-Renderers — mit
CPU-Fallback auf GL 3.3–4.2.

## Design

- `particles::EmitterConfig` — Position, Richtung, Speed/Spread-Kegel, Rate (Partikel/s),
  Lifetime, Größe + Wachstum, Farbe/Alpha, Gravitation, Wind, Drag, Seed, Blend-Modus
  (additiv für Funken/Feuer, Alpha für Rauch).
- `particles::ParticleSystem` (PIMPL, movable). `create(maxParticles, cfg)` braucht einen
  aktuellen GL-Kontext: ab **GL 4.3** (`system.gpu() == true`) wird ein SSBO mit
  Partikel-Structs gebaut (`vec4 pos+size, vel+life, color+alpha, maxLife+seed`), ein
  Atomic-Counter-Puffer, die Emit/Integrate-Compute-Shader und ein instanziertes
  Billboard-Programm — das SSBO ist zugleich der Divisor-1-Instanzattribut-Puffer
  (Locations 4..7), genau wie beim `GpuCuller`. Auf **GL 3.3–4.2** läuft dieselbe Mathematik
  auf der CPU (`particles::CpuSim`, rein und unit-getestet), lebende Partikel werden pro
  Frame in ein dynamisches VBO gestreamt.
- `update(dt)` emittiert (fraktionaler Raten-Akkumulator) und integriert (Gravitation/Wind/
  Drag/Altering, Größenwachstum). `aliveCount()` ist auf CPU exakt und wird auf GPU aus dem
  atomaren Alive-Counter gelesen.
- Rendering: Der G3-`DeferredRenderer` hat einen neuen **„particles"-Post-Pass** zwischen
  Lighting und TAA (Graph-Resource `hdr` → `hdrP`): eine Kopie des HDR-Bildes, dann die
  Billboards jedes Systems geblendet (ONE,ONE additiv oder SRC_ALPHA) mit radialem Falloff,
  Life-Fade und **Soft-Particle-Depth-Fade** gegen den G-Buffer-Depth (`uSceneDepth`).
  Schalter: `render::Effect::Particles`.

## Code (als G9-Komponente)

```cpp
#include <fuhglgraphics/graphics.hpp>

fuhglgraphics::scene::Scene scene;
auto& em = scene.root().createChild("fire").attach<fuhglgraphics::scene::ParticleEmitterComponent>();
em.config.position = {0.f, 0.35f, 0.f};
em.config.direction = {0.f, 1.f, 0.f};
em.config.speed = 1.6f;  em.config.rate = 350.f;   // Funken/s
em.config.lifetime = 0.9f; em.config.size = 0.07f;
em.config.color = {1.0f, 0.55f, 0.15f};
em.config.blend = fuhglgraphics::particles::BlendMode::Additive;
em.system.create(8192, em.config);          // aktueller GL-Kontext nötig (GPU ab 4.3)

// pro Frame:
scene::FrameData frame;
scene.fillFrame(frame, nullptr, 1280, 720); // sammelt em.system in frame.particleSystems
frame.effects.enable(fuhglgraphics::render::Effect::Particles);
frame.effects.applyTo(renderer);
for (auto& c : scene.root().children())
    if (auto* e = c->find<fuhglgraphics::scene::ParticleEmitterComponent>())
        e->system.update(dt);
renderer.render(frame.view, &frame.materialIds, &frame.castShadow, &frame.particleSystems);
```

## Forward-Renderer (GameEngine / eigene Viewports)

Dasselbe Partikelsystem kann auch ohne DeferredRenderer gezeichnet werden.
Die neue `particles::drawForwardParticles`-Funktion verwendet eine Variante
des vorhandenen Billboard-Shaders ohne G-Buffer-Tiefensampler. Das ist
insbesondere auf WebGL 2 wichtig: eine gerade als Renderziel gebundene
Tiefentextur darf nicht gleichzeitig abgetastet werden.

```cpp
// Beim Frame: zuerst alle undurchsichtigen Objekte, dann Partikel, dann HUD.
// Der Aufrufer bindet einen Farb-/Tiefen-Framebuffer und setzt den Viewport.
renderer.render(camera, items, width, height);
// Bei einem eigenen Renderer-Target: renderer.target()->bind();
particles::drawForwardParticles(camera, float(width) / height, {&fire, &smoke});
```

Die Funktion simuliert keine Partikel (weiterhin `system.update(dt)`),
setzt keine Framebuffer, zeichnet additive Feuer/Funken und Alpha-Rauch mit
Hardware-Tiefentest, aber ohne Tiefenschreiben. Sie stellt Programm, VAO,
Blend-, Depth- und Cull-Zustand wieder her. Alpha-Emitter werden in
Aufrufreihenfolge gezeichnet, nicht pro Partikel sortiert. Der gewohnte
Soft-Particle-Übergang an Geometriekanten bleibt dem Deferred-Pass
vorbehalten. Der Forward-Pass ist für den direkten Farb-/Tiefenpfad ohne
nachgeschaltete HDR-Komposition gedacht; Bloom-/HDR-Integration ist separat.

`gl_smoke_forward_particles` testet beide Blend-Modi, Verdeckung durch
eine echte Wand, unveränderte GL-Zustände und eine gebundene Tiefentextur
als Renderziel. Mit einem aktuellen GL-Kontext lässt sich das echte
Framebuffer-Bild exportieren:

```bash
cmake --build build --target fuhglgraphics_gl_smoke_forward_particles
FUHGL_BACKEND=surfaceless FUHGL_FORWARD_PARTICLE_SCREENSHOT=forward_particles.png \
  ./build/tests/fuhglgraphics_gl_smoke_forward_particles
```

Tatsächliche Framebuffer-Aufnahmen des Forward-Smoke-Tests (Mesa
GL 4.5 Compute und GL 3.3 CPU-Fallback; zusätzlich OpenGL ES getestet).
Die einfache Testszene dient der Render-Abnahme, nicht der künstlerischen
Gestaltung eines Zaubers.

![Forward-Feuer und Alpha-Rauch, GPU](../../images/g5_forward_particles.png)

![Forward-Feuer und Alpha-Rauch, CPU-Fallback](../../images/g5_forward_particles_cpu.png)

Der CI-Job `gl-smoke` lädt dieses Bild als Artifact
`forward-particle-review` hoch. Der WebGL-Smoke-Suite ist derselbe Test
zugeordnet.

## Emitter-Ressourcen wiederverwenden

Gestoppte Partikelsysteme können in einem kleinen, **dem Render-Kontext
gehörenden** Pool aufbewahrt werden. Für den nächsten Effekt mit gleicher
Kapazität und gleichem Backend genügt `reset(newConfig)`, statt Shader und
Puffer nochmals zu erstellen:

```cpp
// Mit dem ursprünglichen GL-Kontext als aktuellem Kontext:
if (system.reset(newConfig)) {
    system.update(1.f / 60.f); // leere, deterministische Simulation
}
```

`reset` leert sämtliche GPU- bzw. CPU-Instanzslots, beide GPU-Zähler,
CPU-Partikel und Upload-Zwischenspeicher sowie Emissionsrest, Zeit und
Zufallszustand. Shaderprogramme, VAOs, Puffer und Kapazität bleiben erhalten.
`setEmitter` dagegen ändert die Einstellungen der laufenden Simulation.
Ein System mit fehlgeschlagenem Reset nicht zeichnen oder in den Pool geben.
Alle gepoolten Systeme vor dem GL-Kontext freigeben, niemals global oder
zwischen fremden Kontexten teilen.

Die Kapazität liegt zwischen 1 und `maxParticleCapacity` (1.048.576 Slots bzw.
64 MiB Partikelattribute). Bei vollem Budget verwirft die CPU neue Partikel;
der Compute-Pfad überschreibt Slots mit korrektem Lebendzähler. Beide
begrenzen die Arbeit pro Schritt und verwerfen überschüssige ganze Emissionen
ohne Rückstau. CPU-Uploads nutzen den vorhandenen Speicher. Die Gesamtzahl
und Kapazität ruhender Systeme begrenzt der Aufrufer (kein globaler Cache).

Hier sind echte Forward-Test-Framebuffer **nach dem Reset eines zuvor
benutzten Rauchsystems und der erneuten Simulation als Feuer**. Der Test
vergleicht den leeren Reset mit dem Hintergrund und das Replay mit einem
neuen System. Er prüft auch begrenzte Emission und Ablauf der Lebensdauer.
Aufnahme über `FUHGL_PARTICLE_REUSE_SCREENSHOT=reuse.png`.

![Wiederverwendetes System, Compute GL 4.5](../../images/g5_particle_reuse.png)

![Wiederverwendetes System, CPU GL 3.3](../../images/g5_particle_reuse_cpu.png)

## Größe über das Partikelalter

`sizeOverLife` ist ein optionaler, validierter visueller Faktor auf die
aktuelle Billboard-Größe (einschließlich `grow`). Die Zeit entspricht dem
Alter bezogen auf die tatsächliche, zufällig variierte Lebensdauer jedes
Partikels, nicht der Uhr des Emitters. Beispiel: klein starten, nach halber
Lebensdauer volle Größe, danach schrumpfen:

```cpp
// EmitterConfig cfg; ParticleSystem system; (im eigenen GL-Kontext erstellt)
if (cfg.sizeOverLife.setKeys({{0.f, 0.1f}, {0.5f, 1.f}, {1.f, 0.f}})) {
    system.setEmitter(cfg);
}
```

Erlaubt sind 2–16 endliche Paare in [0,1], strikt steigende Zeiten und die
Endpunkte 0 und 1. Fehler lassen die bisherige Kurve unverändert;
`setKeys({})` setzt den Standardfaktor 1 wieder ein. Faktor 0 blendet das
Partikel aus, ohne es zu töten. Bei Bewegungsstreifen wird die Breite
skaliert, nicht die geschwindigkeitsabhängige Belichtungslänge (0 blendet den
ganzen Streifen aus). Farbe, Lebensdauer, Emission, Seeds und Integration
bleiben unverändert. `setEmitter` wirkt ohne Neustart auf vorhandene und
zukünftige Partikel; `reset` übernimmt die neue Kurve. Der gemeinsame
Billboard-Vertex-Shader wertet sie in Forward und Deferred aus vorhandenen
CPU-/GPU-Instanzattributen aus, ohne größere Partikelpuffer.

Der echte Forward-Framebuffer-Smoke vergleicht ein Partikel in verschiedenen
Altersphasen sowie dieselbe Simulation mit und ohne Größenfaktor. Er erzeugt
Aufnahmen über `FUHGL_PARTICLE_SIZE_SCREENSHOT` und
`FUHGL_PARTICLE_SIZE_FULL_SCREENSHOT`. Deferred-Smoke und Unit-Tests prüfen
Ausblenden, Wiederherstellen, Grenzen, Interpolation, Fehler und unveränderte
Simulation. Die folgenden Original-Framebuffer-Aufnahmen stammen aus dem erfolgreichen
`gl-smoke`-Job des [CI-Laufs 51932304306](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/51932304306)
(Code-Commit `589a1ba`, Artefakt `forward-particle-review`). Jedes Paar
zeigt dasselbe einzelne Partikel im selben Alter mit linearer Größenkurve
von 0 bis 1 und mit voller Standardgröße. Die undurchsichtige Szene bleibt
unverändert.

| Backend | Größenkurve | Volle Größe |
| --- | --- | --- |
| GL 4.5 / GPU | ![GPU: Größenkurve](../../images/g5_size_curve_gpu.png) | ![GPU: volle Größe](../../images/g5_size_full_gpu.png) |
| GL 3.3 / CPU | ![CPU: Größenkurve](../../images/g5_size_curve_cpu.png) | ![CPU: volle Größe](../../images/g5_size_full_cpu.png) |

## Deckkraft über das Partikelalter

`alphaOverLife` nutzt dieselbe begrenzte `ParticleLifetimeCurve` wie die
Größe, multipliziert aber den beim Erzeugen gespeicherten Alphawert statt
der Billboard-Abmessungen. Beispiel: einblenden und dann ausblenden:

```cpp
// EmitterConfig cfg; ParticleSystem system; (im eigenen GL-Kontext erstellt)
if (cfg.alphaOverLife.setKeys({{0.f, 0.f}, {0.25f, 1.f}, {1.f, 0.f}})) {
    system.setEmitter(cfg);
}
```

Beide Kurven sind unabhängig. Erlaubt sind 2–16 normierte, endliche Punkte
mit streng steigendem Alter und den Endpunkten 0 und 1. Leer bedeutet
Faktor 1; fehlerhafte Ersetzungen lassen die bisherige Kurve unverändert.
Faktor 0 blendet das Partikel aus, ohne es zu töten. Dies gilt für additive
und Alpha-Mischung, auch bei Streifen, Flammen, thermisch gefärbten Funken
und glühenden Wolken. Bestehende Lebensdauer-, Tiefen- und Abstandsblenden
wirken weiterhin; Dichte, Hitze, Farbe und Simulation bleiben unverändert.
`setEmitter` aktualisiert den visuellen Faktor auch für vorhandene
Partikel ohne Neustart, `reset` übernimmt die neue Kurve. Forward und
Deferred verwenden den gemeinsamen Alters-Sampler für CPU- und GPU-Daten
ohne zusätzliche Partikelpuffer.

Der echte Forward-Smoke prüft dasselbe lebende Partikel in verschiedenen
Altersphasen, volle, reduzierte und null Deckkraft bei gleichem Alter in
sechs Darstellungs-/Mischvarianten, leere Kurven und deterministisches
Reset/Replay. Der Deferred-Smoke prüft ausgeblendete, sichtbare und
wiederhergestellte Frames. Unit-Tests prüfen unabhängige Kurven, Validierung
und unveränderte CPU-Simulation.

Die folgenden Original-Framebuffer-Aufnahmen stammen aus dem erfolgreichen
`gl-smoke`-Job des [CI-Laufs 52015202833](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/52015202833)
(Code-Commit `4611934`, Artefakt `forward-particle-review`).
Jedes Bildpaar zeigt dasselbe lebende Partikel bei gleichem Alter, einmal
mit Faktor 0,5 und einmal mit voller Deckkraft. Die undurchsichtige Szene
bleibt unverändert. Beide Pfade ergeben hier pixelidentische Aufnahmen.

| Backend | Halbe Deckkraft | Volle Deckkraft |
| --- | --- | --- |
| GL 4.5 / GPU | ![GPU: halbe Deckkraft](../../images/g5_alpha_curve_gpu.png) | ![GPU: volle Deckkraft](../../images/g5_alpha_full_gpu.png) |
| GL 3.3 / CPU | ![CPU: halbe Deckkraft](../../images/g5_alpha_curve_cpu.png) | ![CPU: volle Deckkraft](../../images/g5_alpha_full_cpu.png) |

## RGB-Farbkurve über das Partikelalter

Die optionale `EmitterConfig::colorOverLife`-Kurve multipliziert die
fertig berechnete Partikelfarbe kanalweise mit [Rot, Grün, Blau].
Die Kurve wird für jedes einzelne Partikel anhand seines normierten
Alters (0 bei Geburt, 1 am Lebensende) linear interpoliert.
Sie ist unabhängig von Größen- und Deckkraftkurve.

```cpp
// Weißer Geburtsfarbton: die Multiplikatoren färben ihn über die Zeit.
cfg.color = {1.f, 1.f, 1.f};
const bool valid = cfg.colorOverLife.setKeys({
    {0.f,  {1.f, 0.25f, 0.f}},
    {0.5f, {0.2f, 0.7f, 1.f}},
    {1.f,  {0.2f, 0.2f, 0.2f}}
});
if (valid) system.setEmitter(cfg);
```

Zulässig sind 2 bis 16 Schlüssel mit strikt steigender Zeit, festen
Endpunkten 0 und 1 und endlichen RGB-Faktoren zwischen 0 und 1.
Eine leere Kurve bedeutet neutral (1, 1, 1). Eine ungültige Ersetzung
lässt die bisherige Kurve unverändert. Die Faktoren können die
berechnete Farbe nur abschwächen, nicht verstärken. Schwarz addiert
kein RGB-Licht; bei Alpha-Mischung kann Schwarz dagegen den Hintergrund
abdunkeln. Zum Ausblenden dient die unabhängige Deckkraftkurve.

Die Multiplikation geschieht nach der bisherigen Farbberechnung,
auch bei Flammen, glühenden Wolken und thermischen Funken, aber vor
der Mischung mit der Szene. Farbtemperatur, Deckkraft, Größe,
Lebensdauer und Simulation bleiben unverändert. `setEmitter`
aktualisiert auch bereits lebende Partikel; `reset` übernimmt die
neue Kurve. Forward/Deferred und CPU/GPU nutzen denselben Shader
ohne zusätzliche Instanzpuffer.

Unit-Tests prüfen die Validierung, Interpolation und unveränderte
Simulation. Die Forward- und Deferred-Smokes vergleichen echte
Framebuffer bei gleichem Alter, unter anderem sieben
Darstellungsvarianten, unabhängige RGB-/Alpha-Wirkung und Replay.
Die folgenden Originalaufnahmen (480 × 320) stammen aus dem erfolgreichen
[CI-Lauf 52053916142](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/52053916142)
(Code-Commit `73d5434`, Artefakt `forward-particle-review`).
Bei identischem Partikelalter reduzieren die Faktoren ausschließlich
den Rotkanal in 2780 Pixeln; Grün und Blau bleiben bytegleich.
Die CPU- und GPU-Aufnahmen sind pro Vergleich byteidentisch.

| Pfad | Neutral | RGB-Kurve |
| --- | --- | --- |
| CPU | ![Neutral](../../images/g5_color_full_cpu.png) | ![Rot reduziert](../../images/g5_color_curve_cpu.png) |
| GPU | ![Neutral](../../images/g5_color_full_gpu.png) | ![Rot reduziert](../../images/g5_color_curve_gpu.png) |

## Einmalige Spawn-Bursts

Statt die Rate kurz hochzusetzen, wird eine ganzzahlige Anzahl direkt
für genau einen Simulationsschritt angegeben:

```cpp
EmitterConfig config;
config.rate = 0.f; // keine kontinuierlichen Geburten
ParticleSystem system;
// Im eigenen aktuellen GL-Kontext:
if (system.create(256, config)) {
    system.update(1.f / 60.f, 24); // 24 Geburten, dann integrieren
    system.update(1.f / 60.f);     // nur Alterung/Bewegung
}
```

Ein Burst kann zusätzlich zur normalen Rate stattfinden; deren
Bruchteilakkumulator bleibt erhalten. Null und negative Anzahlen erzeugen
keine zusätzlichen Geburten. Ungültige/nichtpositive Zeitschritte werden
nicht nachgeholt. Bei ungültiger Lebensdauer entstehen keine neuen Partikel;
ein gültiger positiver Schritt lässt bestehende Partikel weiter altern.
Die Summe aus Rate und Burst bleibt im Kapazitätslimit. Auf der CPU werden
Geburten bei belegten Plätzen verworfen, die GPU darf lebende Plätze
wiederverwenden. Keine Warteschlange: bereits im selben Schritt abgelaufene
Partikel können den Lebendzähler verkleinern. Keine neuen Shader, Puffer
oder zweite Render-Pipeline.

Der Forward-Smoke prüft denselben Emitter bei Rate null vor dem Burst
und nach 32 Geburten, deterministisches Replay, Kapazität und Ablauf
für beide Pfade. Originale 480 × 320 Framebuffer aus dem
[erfolgreichen CI-Lauf](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/52098215646)
zeigen bei gleicher Szene den ruhigen Emitter und die sichtbare Partikelwolke
nach dem einmaligen Burst (CPU: 2558, GPU: 2520 veränderte Pixel).

| Pfad | Vor dem Burst (Rate 0) | Nach 32 Geburten |
| --- | --- | --- |
| CPU | ![Ruhiger CPU-Emitter](../../images/g5_burst_quiet_cpu.png) | ![CPU-Burst](../../images/g5_burst_cpu.png) |
| GPU | ![Ruhiger GPU-Emitter](../../images/g5_burst_quiet_gpu.png) | ![GPU-Burst](../../images/g5_burst_gpu.png) |

## Optionale Billboard-Textur

Eine vollständige, vom Aufrufer besessene RGBA8-2D-Textur lässt sich über
`system.setSpriteTexture(&texture)` auswählen. Fehler bei Texturprüfung oder
Shadererzeugung melden false; den vorhandenen Asset-/Textur-Upload verwenden.
Die Textur muss im selben GL-Kontext länger leben als ihre Auswahl und darf
kein Anhang des aktuellen Renderziels sein. `nullptr` entfernt die Auswahl.
Auch Reset entfernt sie, behält aber bereits erzeugte Shaderprogramme.

Die vorhandenen Billboard-Koordinaten [-1,1] werden auf [0,1] abgebildet.
RGB und Alpha multiplizieren Farbe und Deckkraft vor dem Mischen, auch bei
Flammen, Streifen und Wolken. Weiß ist neutral, transparente Pixel sind
unsichtbar, ohne die Simulation zu ändern. Die bisherige radiale oder
prozedurale Form bleibt erhalten; kein Atlas, Flipbook oder Materialsystem.
Ohne Textur gibt es keinen zusätzlichen Sampler. Forward-/Deferred-Smokes
vergleichen echte Pixel mit weißen, transparenten und selbst erzeugten
zweigeteilten Texturen. drawPass stellt Texturbindung und aktive Einheit wieder her.

Konventionelle UV-/RGBA-Modulation im vorhandenen Renderer, keine neue
technische Methode, keine externen Inhalte oder Abhängigkeiten.

Echte Forward-Framebuffer-Aufnahmen aus dem CI-Partikel-Smoke (480 × 320).
Die selbst erzeugte zweigeteilte Textur färbt eine Hälfte grün und macht die
andere transparent. Die untexturierte Referenz bleibt unverändert. CPU (GL
3.3) und GPU (GL 4.5) liefern pro Einstellung byteidentische Bilder. Die
zweigeteilte Textur verändert je Vergleich 2.780 Pixel, ohne die Simulation
zu ändern.

| Backend | Ohne Sprite-Textur | Mit zweigeteilter Sprite-Textur |
| --- | --- | --- |
| CPU | ![Untexturiertes CPU-Sprite](../../images/g5_texture_full_cpu.png) | ![Texturiertes CPU-Sprite](../../images/g5_texture_cpu.png) |
| GPU | ![Untexturiertes GPU-Sprite](../../images/g5_texture_full_gpu.png) | ![Texturiertes GPU-Sprite](../../images/g5_texture_gpu.png) |

## Trails und Strahlen (Bänder)

Für ein durchgehendes unbeleuchtetes Band dient
`fuhglgraphics::render::RibbonRenderer`, statt viele Streifenpartikel zu
erzeugen. Zwei Wegpunkte ergeben einen Strahl, bis zu 128 einen gebogenen
Trail. Die Anwendung liefert Weltposition, volle Breite und RGBA pro Punkt
(alle Farbkanäle 0..1). Die CPU baut ein Band aus gemeinsam genutzten
Eckpunkten mit weichem Querrand; ein fester VBO wird je Zeichnung
wiederverwendet. Der Baustein verwaltet weder Historie noch Simulation.

```cpp
#include <fuhglgraphics/render/ribbon.hpp>
using namespace fuhglgraphics::render;
RibbonRenderer ribbons; // einmal mit aktuellem GL-Kontext erzeugen
if (!ribbons.create()) { /* Rückfall wählen */ }
const RibbonPoint beam[] = {
    {{-1.f, 1.f, 0.f}, 0.1f, {1, 0.2f, 0.05f, 0.4f}},
    {{ 1.f, 2.f, 0.f}, 0.3f, {1, 0.8f, 0.1f, 1.f}}
};
// Nach den undurchsichtigen Objekten, ins vorhandene Farb-/Tiefenziel:
ribbons.draw(camera, aspect, beam, 2, RibbonBlend::Additive);
```

`RibbonBlend::Alpha` eignet sich für rauchartige farbige Bänder. Die
Tiefenprüfung bleibt aktiv, keine Tiefenschreibzugriffe; der veränderte
GL-Zustand einschließlich VAO und Array-Puffer wird wiederhergestellt.
Ohne eigene Textur kein Textur-Sampler, daher keine Rückkopplung mit dem Tiefenziel. Der
Aufrufer stellt das Forward-LDR- oder beleuchtete HDR-Ziel bereit.
Historie und Sortierung sich kreuzender transparenter
Pfade bleiben separat. Die Deferred-Integration folgt unten.
Die Bandseite orientiert sich an der Kameraachse mit deterministischem
Rückfall bei parallelem Verlauf. Scharfe Umkehrungen können überlappen;
aufeinanderfolgende gleiche Punkte werden übersprungen, ungültige oder zu
große Pfade abgewiesen, leere Pfade zeichnen keine alten Daten. Vor Ende
des GL-Kontexts freigeben; kein Compute-Shader nötig.

`test_particles.cpp` prüft die CPU-Geometrie ohne GL.
`gl_smoke_forward_particles.cpp` prüft beide Mischarten, Verdeckung,
Wiederholung, Zustand und Alpha null im echten Framebuffer. Derselbe Smoke
läuft auf nativem GL 3.3, GLES und WebGL 2. Der
[Native-CI-Lauf](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/52235701451)
prüfte beide Mischarten und die Tiefenverdeckung; die Originalaufnahme
zeigt den türkisfarbenen gebogenen Trail und den orangefarbenen Strahl
über der beleuchteten Szene. Die GL-4.5- und
[GL-3.3-Aufnahme](../../images/g5_ribbon_gl33.png) sind byteidentisch
(480 × 320), ohne Compute-Abhängigkeit dieses Passes.

![G5: gebogener Alpha-Trail und additiver Strahl (GL 4.5)](../../images/g5_ribbon_gl45.png)

Der [WebGL-2-Lauf](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/52235701448)
bestätigte den gemeinsamen Forward-Particle-Smoke mit 433 Prüfschritten.

### Deferred-HDR-Integration

Für eine Deferred-Szene dieselben Punkte über die optionale geliehene
Liste `FrameInputs::ribbons` übergeben (kein zweiter Szenenrenderer):

```cpp
const std::vector<RibbonDraw> paths{{beam, 2, RibbonBlend::Additive}};
FrameInputs inputs;
inputs.scene = &sceneView;
inputs.ribbons = &paths;
deferred.renderFrame(inputs);
```

Deskriptoren und Punkte müssen bis zum Ende des Aufrufs gültig bleiben.
`Effect::Particles` schaltet Partikel und Bänder gemeinsam; Low ignoriert
die Bänder. Pro Frame werden höchstens die ersten 64 Deskriptoren mit je
maximal 128 Punkten berücksichtigt. Bänder werden nach den Partikeln in
Aufruferreihenfolge vor Bloom gezeichnet. Der Kontext behält den
Geometriepuffer und erstellt die Tiefen-Sampler-Shader-Variante bei Bedarf.
Das reine HDR-Farbziel liest die opake G-Buffer-Tiefe an den internen
Pixelkoordinaten passend zur Jitter-Projektion. Kein Tiefen-Feedback und
keine Tiefenschreibzugriffe. Die gleich große HDR-Kopie nutzt exakte Texel
(ohne UV-Filterung), auch bei nicht-zweierpotenzigen Auflösungen.
Vollständig verdeckte Pfade ändern keine opaken Pixel. Leere Listen
zeichnen keine alten Daten.
Trail-Historie und Transparenzsortierung bleiben Aufgabe des Aufrufers.

Der erweiterte native und WebGL-2-Deferred-Smoke prüft sichtbare Bänder,
Verdeckung durch eine Wand, Wiederholung, Effektschalter, leere und zu
große Listen, gleichzeitige Partikel sowie Resize mit geteiltem G-Buffer.
Echte Framebuffer-Aufnahmen des [nativen GL-Smokes](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/52289895030)
mit normalem G-Buffer (256 × 256) und nach Resize mit geteiltem G-Buffer
(192 × 160). Der [WebGL-2-Smoke](https://github.com/FuhMhanShu/FuhGlGraphics/actions/runs/52289895031)
weist 1437 bzw. 560 sichtbare Pixel und jeweils null veränderte Pixel
bei vollständig verdecktem Pfad nach.

![Sichtbarer türkisfarbener Pfad vor der opaken Wand](../../images/g5_ribbon_deferred.png)

![Derselbe Pfad nach Resize mit geteiltem G-Buffer](../../images/g5_ribbon_deferred_split.png)

## Demo + Ergebnis

`examples/particles_screenshot` baut eine Campfire-Szene (Holzscheite, Sonne, Sky-Cubemap,
CSM-Schatten über das F45-Shadow-Kit, God Rays) mit drei Emittern, wählbar über
`--kind fire|smoke|pollen|all`, und schreibt headless ein PNG:

```bash
cmake --build build --target fuhglgraphics_particles_screenshot
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_particles_screenshot \
    --out fire.png --kind fire --width 1280 --height 720 --frames 24
```

Headless gerendert (surfaceless EGL, Mesa llvmpipe, GL 4.5 → Compute-Pfad aktiv,
`gpu=1`, ~300 lebende Funken):

![G5 Campfire: additive Funken/Flamme über den Holzscheiten](../../images/g5_particles_fire.png)

Rauchwolke (Alpha-Blend, wachsende Billboards, `--kind smoke`):

![G5 Rauchwolke](../../images/g5_particles_smoke.png)

Pollen/Staubkörner, die durch die God Rays treiben (`--kind pollen`):

![G5 Pollen in den God Rays der Sonne](../../images/g5_particles_pollen.png)

Dieselbe Szene ohne Partikel/Effekte (`--no-particles --no-shadows --no-rays`) zum Vergleich:

![G5 Szene ohne Partikel/Effekte](../../images/g5_particles_all_nofx.png)

## Tests

- `tests/test_particles.cpp` (Label `unit`, ohne GL): `CpuSim` — Emissionsrate +
  fraktionaler Akkumulator, Integration (Gravitation/Wind/Drag/Altering/Größenwachstum),
  Kompaktierung toter Partikel, Determinismus pro Seed.
- `tests/gl_smoke_particles.cpp` (Label `gl_context`, ohne GL >= 3.3 Skip mit 77): legt ein
  System auf dem GL-Kontext an, prüft `gpu()` gegen die GL-Version, simuliert 1 s
  (`aliveCount() > 50`), rendert über den G3-Renderer mit und ohne System und assertet, dass
  die Bildschirmregion des Emitters heller wird + kein GL-Fehler.


### Optionale Bandtextur

Eine vollständige RGBA8-2D-Textur im gleichen Kontext als letztes Draw-Argument
oder viertes Feld von `RibbonDraw` übergeben. Sie muss den Draw/Frame überleben
und darf kein aktives Framebuffer-Attachment sein. Ihre RGBA-Werte multiplizieren
Farbe und weiche Kanten-Deckkraft über vorhandene UVs (u = normierte Pfadlänge,
v = quer zur Breite). Weiß ist neutral, transparente Pixel tragen keine Farbe
bei. Null behält den bisherigen Pfad. Ungültige Texturen werden ohne Draw
abgewiesen. Farbe nutzt Unit 0, Textur/Sampler/aktive Unit werden restauriert;
Deferred-Tiefe bleibt auf Unit 1. Kein Upload, Atlas, Sortierung oder Historie.
Routine-UV-Modulation vorhandener Geometrie, selbst erzeugte Testpixel und keine
neuen Abhängigkeiten. Native/WebGL-Smokes prüfen Weiß, Transparenz, Muster,
ungültige Textur, Verdeckung, Replay und beide Deferred-G-Buffer-Layouts.
Die CI vergleicht weiße Texturen bitgenau mit der untexturierten Variante.
Gemeinsame Interpolanten und die Basisfarbe werden bei verfügbarer Shader-5-
Präzisionsunterstützung präzise berechnet (auch ESSL 310); der ESSL-300-Pfad
bleibt ohne diese Erweiterung nutzbar.

Originalaufnahmen der CI mit gemusterter Textur:

![Texturiertes Band im Forward-Pfad GL 4.5](../../images/g5_ribbon_texture_gl45.png)

![Texturiertes Band im Forward-Pfad GL 3.3](../../images/g5_ribbon_texture_gl33.png)

![Texturiertes Band im Deferred-Pfad](../../images/g5_ribbon_texture_deferred.png)

![Texturiertes Band nach Resize mit getrenntem G-Buffer](../../images/g5_ribbon_texture_deferred_split.png)
