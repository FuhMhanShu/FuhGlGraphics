# Anleitung für KI-Helfer (alle Modelle)

Diese Datei ist die zentrale repositoryweite Anleitung für KI-Entwicklung (Codex/GPT, Claude, Gemini, Copilot, Cursor und andere). Lies und befolge sie vor jeder Änderung. Die werkzeugspezifischen Anweisungsdateien verweisen hierher; gemeinsame Regeln nur hier pflegen. Beachte zusätzlich die vorhandene Projekt- und Lizenzdokumentation.

# Working rules

- C++17 stays the language standard (do not raise it to C++20).
- Characters are built in this order, and every change starts at the earliest layer it
  touches:
  1. **Joints / bones for animation** (rig joints in `buildHumanSkeleton`: positions, lengths,
     bind pose) - proportions come from here first.
  2. **Skeleton** (bone tissue, `addHumanAnatomy`: skull, spine, ribs, pelvis, limb bones).
  3. **Muscles** (muscle layer on the bones).
  4. **Skin** (fat + skin hull, face features, paint).
  5. **Hair** last.
  A shape problem is fixed on the layer that causes it (e.g. a wrong limb length in the
  joints, not by padding the skin).

## Schutzrechte, Herkunft und kommerzielle Nutzung — verbindlich für alle KI-Helfer

Ziel ist eine kommerziell nutzbare, eigenständige Software mit nachvollziehbarer Herkunft. Diese Regeln gelten für eigenen und KI-generierten Code, Shader, Algorithmen, Assets, Build-Werkzeuge, Bibliotheken, Beispiele und Abhängigkeiten. Sie gelten zusätzlich zu den bestehenden Architektur-, Test- und Dokumentationsregeln. Eine technische Vorprüfung ist keine rechtliche Freigabe (Freedom to Operate, FTO).

### 1. Vor der Implementierung: Prüfbedarf bestimmen

- Bei neuen oder wesentlich geänderten technischen Verfahren, insbesondere Rendering, Beleuchtung (Voxel-GI, HBAO, Raytracing), TAA, Upscaling, Culling, Kompression/Codecs, prozeduraler Generierung, Animation, Physik und GPU-Optimierungen: zuerst vorhandenen Code und die technische Literatur prüfen, dann eine gezielte Patentrecherche durchführen, **bevor** die Methode integriert wird. Gilt auch für neue Varianten, die eine KI vorschlägt.
- Bei bekannten Standardverfahren oder Routineänderungen (Bugfix, Refactoring, UI, Tests ohne neues Verfahren) genügt eine kurze nachvollziehbare Begründung; nicht jede kleine Änderung braucht eine neue Vollrecherche. Bei Unsicherheit vertieft prüfen. Wiederverwendung einer früheren Prüfung setzt unveränderte Methode, Version, Märkte und einen ausreichend aktuellen Rechtsstand voraus.
- Unabhängig davon stets prüfen, ob fremder Code, Shader, Modelle, Texturen, Fonts, Audio, Geodaten, SDKs oder andere Inhalte hinzugefügt oder deren Version, Lizenz oder Verteilung geändert werden. Herkunft und Nutzungsrechte sind unverzichtbar.

### 2. Patentrecherche und technische Abgrenzung

- Suche nach Funktionsprinzip, wesentlichen Merkmalen, Synonymen, englischen Fachbegriffen, Patentfamilien und relevanten Patentinhabern. Beginne mit Deutschland (DPMA), europäischen Patenten (EPA) und USA (USPTO); berücksichtige zusätzlich die tatsächlichen Zielmärkte und Vertriebswege. Bei einem weltweiten Store-Release sind weitere Länder nicht automatisch abgedeckt.
- Nutze insbesondere [DPMAregister](https://register.dpma.de/DPMAregister/), [Espacenet](https://worldwide.espacenet.com/), das [Europäische Patentregister](https://register.epo.org/), [USPTO](https://www.uspto.gov/patents/search) und [WIPO PATENTSCOPE](https://patentscope.wipo.int/). Suchmaschinen und wissenschaftliche Veröffentlichungen dürfen die Suche ergänzen, ersetzen aber nicht die Anspruchs- und Rechtsstandsprüfung.
- Lies die relevanten unabhängigen Patentansprüche und bei Bedarf abhängige Ansprüche. Vergleiche die Merkmale mit der konkreten Implementierung (Datenstrukturen, Shader, Schritte, Schnittstellen). Ein ähnlicher Titel oder dieselbe Technologiebezeichnung ist keine ausreichende Begründung für eine Verletzung oder Entwarnung.
- Prüfe pro relevanter Patentfamilie, wo ein Schutzrecht erteilt, anhängig, erloschen oder noch unklar ist und ob es im jeweiligen Zielmarkt wirkt. Insbesondere nationale Wirksamkeit europäischer Patente prüfen. Eine Anmeldung ist nicht mit einem erteilten Patent gleichzusetzen. Keine Treffer bedeuten nicht, dass keine Rechte existieren; unveröffentlichte Anmeldungen und Suchlücken bleiben möglich.
- Bekannte Publikationen, eigenständige Implementierung, KI-generierter Code, alte Algorithmen oder eine permissive Softwarelizenz sind für sich allein kein Nachweis der Patentfreiheit. Keine rechtlichen Garantien abgeben und keine angeblichen Quellen, Prüfungen oder Freigaben erfinden.

### 3. Entscheidung und Eskalation vor Integration

- **Keine konkrete Kollision in der Vorprüfung erkennbar:** die dokumentierte, eigenständige Variante kann technisch umgesetzt werden; die Aussage ist ausdrücklich vorläufig.
- **Unklarer oder relevanter Treffer, fehlender Recherchezugang oder nicht prüfbarer Rechtsstand:** den Eigentümer unverzüglich informieren. Eingrenzen, welche Merkmale offen sind; eine funktional gleichwertige, unabhängig recherchierte Alternative vorschlagen. Keine ungeprüfte Variante als produktionsreif integrieren, aktivieren oder verteilen.
- **Plausibler Anspruchstreffer oder ungeklärte Nutzungsrechte:** nicht übernehmen oder ausliefern; die betroffene Änderung zurückstellen und Rechteklärung bzw. eine Prüfung durch einen qualifizierten Patentanwalt/Rechtsanwalt empfehlen. Ein technischer Unterschied ist keine verbindliche rechtliche Bewertung.
- Experimente nur nach Abstimmung und getrennt vom kommerziellen Release (z. B. getrenntes Build-Target, isolierter, bei ungeklärten Rechten nicht öffentlicher Entwicklungszweig und getesteter Fallback). Die Auslieferung ungeklärter Verfahren einschließlich eingebetteter Shader, Binärdateien und Assets muss ausgeschlossen werden; ein standardmäßig ausgeschalteter Schalter reicht dafür allein nicht. Keine bestehende Funktion pauschal löschen oder reduzieren; Alternativen und Auswirkungen mit dem Eigentümer abstimmen.

### 4. Lizenz- und Herkunftsprüfung

- Verwende bevorzugt eigenständig implementierten Code oder nachweislich kompatible permissive Lizenzen (z. B. MIT, BSD, zlib, Apache-2.0), jeweils anhand der tatsächlichen Lizenz der konkreten Version überprüfen. Bei Apache-2.0 und anderen Lizenzen auch Patentklauseln, NOTICE und weitere Pflichten beachten. Keine Lizenz als pauschale Patentfreigabe behandeln.
- Version/Commit, Upstream-Quelle, Lizenz/SPDX-Kennung soweit verfügbar, Copyright, erforderliche Notices, transitive Abhängigkeiten und Umfang der Verteilung (statisch/dynamisch, Build-Zeit/Laufzeit, SDK/Assets) dokumentieren. Lizenztexte und Credits im bestehenden Inventar pflegen; bei Bedarf SBOM/Lizenzscanner verwenden und Ergebnisse manuell prüfen.
- Bei Copyleft, nichtkommerzieller oder unbekannter Lizenz, proprietären SDKs, Codec-/Patentpoolbedingungen oder nicht nachweisbaren Asset-Rechten: vor der Übernahme den Eigentümer und gegebenenfalls einen Rechtsberater einbeziehen. Keine Rechte stillschweigend annehmen, keine fremden proprietären Implementierungen oder Assets rekonstruieren, keine Lizenzhinweise entfernen. Die repositoryeigenen Lizenztexte bleiben unverändert, sofern nicht ausdrücklich anders beauftragt.
- KI-generierte Ergebnisse ebenfalls auf auffällige Übereinstimmungen, fremde Lizenzhinweise, Abhängigkeiten und Herkunft prüfen. Herkunft eines externen Bausteins nicht als eigene Entwicklung ausgeben. Keine vertraulichen Projektinhalte an externe Recherche- oder Analyse-Dienste übertragen.

### 5. Nachweis und kommerzielle Release-Freigabe

- Für jede prüfpflichtige Änderung einen technischen Nachweis führen: Datum, Repository/Commit und betroffene Dateien, Verfahren/Version, Zielmärkte, tatsächlich verwendete Quellen und Suchbegriffe, relevante Patentnummern/Ansprüche mit Rechtsstandsquelle, Merkmalsvergleich, Lizenzprüfung, offene Punkte, gewählte Variante, Tests/Fallback und nächste Prüfschritte. Bei Routineänderung "nicht prüfpflichtig" begründen.
- In PR/ADR nur sachliche, nicht vertrauliche Verfahrens- und Lizenznachweise und den Prüfstatus festhalten. Detaillierte potenzielle Anspruchskollisionen, rechtliche Bewertungen, vertrauliche Kommunikation und unveröffentlichte Erfindungen dem Eigentümer über einen nicht öffentlichen Kanal melden; nicht ins öffentliche Repository oder öffentliche Issues schreiben. Eine fehlende Prüfung ausdrücklich als offen markieren.
- Vor kommerziellem Release (auch Update, DLC, SDK oder Weitergabe): die exakten auszuliefernden Versionen aller eigenen und fremden Komponenten, Binärdateien, eingebetteten Shader, Assets, Codec-Nutzung und Zielmärkte erneut abgleichen; Lizenzinventar, Notices, SBOM soweit vorhanden sowie offene Prüfpunkte prüfen. Bei ungeklärtem Risiko die betroffene Auslieferung blockieren und mit dem Eigentümer eine geprüfte Alternative oder fachkundige Rechteklärung vereinbaren. Keine eigenmächtige kommerzielle Freigabe; der Eigentümer entscheidet nach angemessener fachlicher Prüfung. Tests und Builds ersetzen diese Prüfung nicht.

### Anwendung in FuhGlGraphics

- Prüfe die konkrete Shader-/Renderpass-Implementierung, nicht nur den Namen eines Effekts. Priorität haben GI/Beleuchtung (inkl. Voxel-GI), HBAO, TAA/History-Filter, Upscaler, Schatten, Culling/Hi-Z sowie Änderungen an Voxel-, SDF- oder Datenstrukturen. Voxel-GI bleibt ein legitimes Entwicklungsziel; wähle eine eigenständige und geprüfte Variante statt die Technik pauschal zu streichen.
- Prüfe mit FuhGLCore genutzte Funktionen und bei Release-Builds eingebettete Shader, Renderpfade, Fallbacks und Abhängigkeiten. Eigene generische Bezeichnungen statt fremder Produktnamen für nicht lizenzierte Implementierungen. Lizenzangaben: [LICENSING.md](LICENSING.md), `LICENSE` und vorhandene Drittanbieter-/Geodatenhinweise.
