# Web-Port: Stand

Dieser Stand ist für eine neue Sitzung gedacht, die hier weitermacht. Siehe auch die
`CLAUDE.md` im übergeordneten Ordner `Web Renegade/` für Ziel, Regeln und Meilensteine.

## Aktueller Meilenstein

**M0 (Referenz) – abgenommen am 2026-12-25.** Native Windows-Build (Vulkan) läuft,
Mission 1 (Intro/Kampagnenstart) wurde mit der echten Steam-Installation des Inhabers
geprüft und rendert korrekt (Video, Logo, 3D-Szene).

**M1 (Übersetzen) – abgenommen am 2026-12-25.** Das `.wasm` baut, linkt
fehlerfrei, startet im Browser und läuft bis exakt zum ersten Dateizugriff
(siehe "Erster Lauf im Browser" unten) – der Inhaber hat das im eigenen
Chrome/Edge bestätigt (gleiches "Invalid working folder"-Popup wie beim
nativen Build ohne Spieldaten).

**M2 (Dateien) – abgenommen am 2026-12-26.** Ziel:
Ordnerauswahl im Browser, Kopie in OPFS, Zugriff aus einem Worker; Abnahme ist,
dass die Engine die MIX-Archive des Inhabers liest und ein Level ohne Bild
lädt. Stand siehe Abschnitt "M2: Fortschritt" unten.

**M5 (Moderne Grafik) – in Arbeit seit 2026-12-26.** Abnahme: Vergleichsbilder und Bildrate je Effekt.
- **Erledigt, Punkt 1: Originalbild.** 3 Level mit je 8 Blicken bei 1280x720 gegen den Windows-Bau (Chromium): Zahl der
  Pixel mit mehr als 8/255 Unterschied M13 bis 0,1 %, M01 bis 0,4 %, M00 bis 1,7 % (Schriftgröße der HUD-Meldung wegen der
  Windows-Skalierung, einzelne Blattpixel). Das Web-Bild ist gleichmäßig 0,8/255 dunkler: die Gammarampe des Spiels, die
  der Windows-Bau erst nach der Aufnahme anwendet.
- **Erledigt, Punkt 2: Auflösung, Filterung, Kantenglättung.** Die Zeichenfläche liegt auf ganzen Bildschirmpixeln, das
  Spiel zeichnet genau so viele (`Commando/web/canvassize.cpp`), auch nach Größenänderung und F11. Anisotrope Filterung
  16x ist die Vorgabe (auch unter Windows, solange nichts anderes gespeichert ist); schon gespeicherte Werte gelten weiter.
  Kantenglättung: 4x MSAA nur für die 3D-Welt, mit Alpha-to-Coverage für Blätter und Zäune (`rhi/webgpu/wg_scene.cpp`);
  Schalter "Smooth edges" (`Antialiasing`, Vorgabe an, wirkt sofort).
- **Erledigt, Punkt 3: HDR, Tonemapping, Bloom** wie im Vulkan-Teil, Schalter "HDR and bloom" (Vorgabe aus, wirkt nach
  Neuladen). M00 gegen Windows mit HDR: höchstens 1,7 % der Pixel weichen um mehr als 8/255 ab.
- Bildrate ohne Bildschirmtakt, Firefox, 2560x1374, M00 am Start, RTX 5080: ohne Effekte 902, Kantenglättung 860, HDR 828,
  beides 763 Bilder/s. In Chromium zählt die Messung dabei nicht zuverlässig (Bilder stauen sich vor der Grafikkarte).
  Auf schwächeren Karten nicht gemessen.
- Das Optionsmenü graut aus, was der jeweilige Renderer nicht kann (`Rhi_Supports_*`). Noch ohne Wirkung, aber wählbar:
  Headphone 3D audio, Room reverb.
- Punkte 1 bis 3 vom Inhaber in Firefox bestätigt.
- **Erledigt, Punkt 4: Sonnenschatten und Kontaktschatten** (vom Inhaber am 2026-12-26 bestätigt). Schalter "Sun shadows" und
  "Ambient occlusion" (dieselben Einstellungen wie `RayTracedShadows`/`RayTracedAO`, Vorgabe aus, wirken sofort). Aufbau siehe
  Kopf von `rhi/webgpu/wg_shadows.cpp`: 3 Schattenkarten zu 2048² je für Level und Bewegliches, SSAO in halber Auflösung, beides nach
  der undurchsichtigen Welt aufmultipliziert. Die Schatten des Levels selbst stecken schon in seinen Farben; dazu kommen
  nur die von Figuren, Fahrzeugen und anderem Beweglichen, auch vom eigenen Körper in der Ich-Ansicht.
  - Gegen Windows mit Raytracing (je 8 Blicke, Kantenglättung im Web an): über 8/255 weichen in M00 1,2 bis 6,6 %, in M01 0,4 bis
    5,1 % der Pixel ab, die Helligkeit um höchstens etwa 1. In M01 vor allem ein dunkler Streifen im Wasser, den nur Windows zeichnet.
  - Alles aus: M01 wie vorher (bis 0,4 %). Windows-Bau mit Raytracing in M00 bitgleich zu vorher, 7 Tests bestanden.
  - Geprüft: Firefox und Chromium, Levelwechsel, Fenstergröße; Umschalten im Pausenmenü (Wirkung im Bild nur in Chromium verglichen).
  - Bildrate wie oben gemessen (neuer Lauf, 2560x1372): ohne Effekte 744, Kantenglättung 729, dazu Sonnenschatten 539,
    dazu Kontaktschatten 578, dazu beide 463 Bilder/s (2,16 statt 1,37 ms je Bild).
  - Nicht geprüft: Flimmern der Schattenkanten in Bewegung (nur Standbilder), schwächere Grafikkarten.
- **In Arbeit, Punkt 5** (seit 2026-12-26). Gebaut und geprüft: **weiche Partikel** (Bestätigung des Inhabers steht aus). Schalter
  "Soft, lit particles" (Vorgabe aus, wirkt nach Neuladen), Aufbau siehe Kopf von `rhi/webgpu/wg_particles.cpp`: Rauch, Staub und
  Feuer laufen auf den letzten 0,75 m vor Wand und Boden aus, statt hart abzuschneiden.
  - Geprüft mit Dauerrauch (`OPENW3D_CAPTURE_EMITTER=e_dsp_smokebig`) im Tutorial, 3 Blicke: Chromium mit und ohne
    Kantenglättung sowie mit HDR und Schatten zusammen, Firefox mit Kantenglättung; keine WebGPU-Fehler. M01 gegen Windows
    mit Schalter aus wie an 0,3 % der Pixel über 8/255. Einschalten über das Menü geprüft (Chromium, bleibt nach Neuladen an).
  - Bildrate (Firefox, 2560x1348, RTX 5080, Kamera vor dem Rauch, je zwei Läufe): ohne 707/698, mit 690/694 Bilder/s.
  - **Fehler in der Windows-Version, nicht behoben:** Dort ändert der Schalter das Bild nicht (0,00 % der Pixel, laut Log an).
    Vermutete Ursache: `ffp.frag` rechnet die Tiefe für `_34 = +1` um, die Engine benutzt -1; `Behind()` hat dieselbe Formel.
  - **Wasser** gebaut und geprüft (Bestätigung des Inhabers steht aus). Schalter "Water" (Vorgabe aus, wirkt nach Neuladen), Aufbau siehe
    Köpfe von `rhi/webgpu/wg_water.cpp` und `wg_water_shader.h`: Wellen, sichtbarer Grund, Spiegelungen, Schaum am Ufer, Sonnenglanz.
    Ohne Raytracing: gespiegelt wird nur, was im Bild zu sehen ist. Wasserfälle und Bäche bleiben wie im Original.
    - Geprüft: M01 (4 Blicke, auch mit HDR, Schatten und weichen Partikeln zusammen), Tutorial-Becken (2), M03 (8, nur im Test
      geladen; die Seite lädt bisher nur M00, M01, M13) in Chromium, M01 auch in Firefox; keine WebGPU-Fehler. Menü geprüft
      (Chromium). M01 mit Schalter aus gegen Windows wie zuvor 0,3 bis 0,4 % der Pixel über 8/255. Windows-Bau und 7 Tests in Ordnung.
    - Bildrate (Firefox, 2560x1348, RTX 5080, Kamera am Strand, je zwei Läufe): ohne 961/962, mit 734/738 Bilder/s (+0,3 ms).
    - Nicht geprüft: Sonnenglanz (kein geprüfter Blick zeigt ihn), Kamera unter Wasser, Bewegung (nur Standbilder), schwächere Grafikkarten.
    - Kein direkter Vergleich mit dem Raytracing-Wasser von Windows: Das greift in M01 und M03 nicht (in C&C_Islands schon, Ursache
      ungeklärt), und C&C_Islands stürzt im Browser beim Start ab ("memory access out of bounds", auch ohne Wassereffekt; Mehrspieler).
  - **Wetter** gebaut und geprüft (Bestätigung des Inhabers steht aus). Schalter "Weather" (Vorgabe aus, wirkt nach Neuladen; im Menü an
    der Stelle von "RT level lighting", in der ini `Weather`), Aufbau siehe Köpfe von `rhi/webgpu/wg_weather.cpp` und
    `wg_weather_shader.h`: ziehende Wolken, ihre Schatten am Boden, bei Regen nasser Boden mit Pfützen. Ohne Raytracing: ob ein
    Dach darüber ist, sagt die Karte aus `Combat/skyweather.cpp` (48 m um die Kamera, danach gilt alles als offen).
    - Geprüft: M01 (4 Blicke, auch alle Effekte zusammen), Tutorial (3 und 8), M13 (8, nur Testansicht) in Chromium, Tutorial auch in
      Firefox; keine WebGPU-Fehler. Menü geprüft (Chromium). Himmel, Pfützen und Lage der Wolkenschatten gleichen nach Augenschein
      Windows (`--water on --volumetric-fog on`). Schalter aus: M01 gegen Windows wie zuvor 0,3 %. Windows-Bau und 7 Tests in Ordnung.
    - Bildrate (Firefox, 2560x1348, RTX 5080, Strand, Regen erzwungen, je zwei Läufe): ohne 1005/990, mit 740/720 Bilder/s (+0,4 ms).
    - Regen nur erzwungen geprüft (`OPENW3D_CAPTURE_RAIN=1`), nicht an einer Stelle, an der das Spiel ihn selbst auslöst. Nicht
      geprüft: Bewegung, Innenräume bei Regen, schwächere Grafikkarten. Pfützen liegen auch auf Gras; nach einem Kamerasprung wird
      der Boden in der Ferne erst nach und nach nass (die Dachkarte füllt sich über rund 75 Bilder).
  - **Gras und Bäume** gebaut und geprüft (Bestätigung des Inhabers steht aus). Schalter "Grass" (Vorgabe **an**, wie bei Windows; wirkt
    nach Neuladen; in der ini `Grass`), Aufbau siehe Köpfe von `rhi/webgpu/wg_grass.cpp`, `wg_trees.cpp`, `wg_plant_shaders.h`:
    Halme auf Grastexturen, dichtere Baumkronen, beides im Wind, Schatten der vollen Krone. Regeln wie im Vulkan-Teil.
    - Geprüft in Chromium neben Windows (`--grass on`): Tutorial, M01, M02 (Nadelbäume), M03 (Palmen), M06, M07, M08: gleicht nach
      Augenschein; M04, M09, M10, M11 nur auf Fehler (dort kam in den Blicken kein Gras oder Baum vor). Alle Effekte zusammen und mit
      Regen (Chromium), Tutorial in Firefox: keine WebGPU-Fehler. Menü geprüft (Chromium). Schalter aus: M01 gegen Windows wie zuvor
      0,3 %. Windows-Bau und 7 Tests in Ordnung. Bepflanzen einer Fläche dauert höchstens 1 ms.
    - Bildrate (Firefox, 2560x1348, RTX 5080, Wiese in M01, je ein Lauf): ohne 708, mit 659 Bilder/s (+0,1 ms); alle Effekte 406 zu 381.
    - Fehlt gegenüber Windows: Tiberium-Kristalle samt rissigem Boden und Dunst, von Fahrzeugen flachgedrücktes Gras.
    - Nicht geprüft: Bewegung im Wind (nur Standbilder), schwächere Grafikkarten. Das Gras in M03 lag in keinem Vergleichsbild.
  - **Behoben (2026-12-26): Mission 5 stürzte im Browser beim Start ab**, sobald eine Kugel eine Scheibe traf (`Shatter_Mesh`). Ursache:
    Der Lader für die Kurven in den `.tbl`-Dateien (`wwmath`) fehlte im Web-Programm, wie früher schon andere Lader; `wwmath` steht
    jetzt in `whole_libs` (`Code/Commando/CMakeLists.txt`). Dadurch fehlten auch die Motorkurven der Fahrzeuge, die mit einer
    Ersatzkurve fuhren. Geprüft: M05 in Chromium und Firefox, alle übrigen Missionen starten (Chromium), Windows-Bau und 7 Tests.
    Nicht geprüft: Fahrgefühl der Fahrzeuge, das Zersplittern im Bild. C&C_Islands ist etwas anderes (Übungsspiel, siehe unten bei M2).
  - **Alle Einzelspieler-Missionen auf der Seite (2026-12-26).** Die Seite kopiert jetzt auch M02 bis M11 (rund 235 MB mehr im
    Browser-Speicher, der Ordner muss dafür einmal neu gewählt werden) und hat oben die Auswahl "Mission starten…". Missionsdateien
    liest die Engine stückweise (1-MB-Blöcke, höchstens 64 im Speicher, `addFileReadInPieces` in `shell.html`), nur Always.dat usw.
    liegen ganz im Arbeitsspeicher. Geprüft in Firefox und Chromium: alle 13 Dateien bytegleich mit dem Original; Kampagne vom Auftakt
    bis nach Mission 11 mit künstlich ausgelöstem Missionserfolg, ohne Fehler, Speicher der Engine bleibt bei 155 MB. In Firefox:
    Auswahl, Speichern in M02, Seite neu laden, Spielstand laden. Nicht geprüft: Missionen wirklich durchspielen, Ruckler beim
    Nachladen während des Spiels. Zwischenfilme fehlen (Bink), sie werden übersprungen.
  - **Beleuchteter Rauch** gebaut und geprüft (Bestätigung des Inhabers steht aus). Gleicher Schalter "Soft, lit particles", Aufbau
    siehe Kopf von `rhi/webgpu/wg_smoke.cpp`: Rauch, Staub und Trümmer werden im Schatten dunkler und von Lampen, Mündungsfeuer und
    Explosionen aufgehellt. Regeln der Windows-Version, statt eines Strahls zur Sonne die Schattenkarten. Ist "Sun shadows" aus, fehlt
    nur das Dunkelwerden im Schatten. Heller Dampf und Feuer (aufhellend gemischt) bleiben wie unter Windows unbeleuchtet.
    Für Tests einzeln aus: `OPENW3D_PARTICLE_LIGHT=0`; `OPENW3D_PARTICLE_LOG=1` schreibt die Lichter ins Log.
    - Geprüft im Tutorial mit `e_dsp_smokebig` und `E_DSP_TibGas` in Sonne und Schatten: Chromium wie Windows (siehe nächster Punkt),
      Firefox auch mit allen Effekten zusammen, M01 und M02 mit allen Effekten (Chromium); keine WebGPU-Fehler. M01 mit allem aus
      gegen Windows weiter 0,3 bis 0,4 % der Pixel über 8/255. Bildrate Firefox, Kamera vor Rauch, ein Lauf: Schalter aus 566, an 541.
    - **Zwei Fehler in der Windows-Version, nicht behoben** (`vk_draw.cpp`): Die Rauchbeleuchtung greift nie, weil sie Punkte ohne
      Normalen verlangt, Partikel aber immer das Feld haben; und sie nähme die falsche Kamera (`Rigid_Inverse(view)`, Partikel kommen
      mit Einheitsmatrix; richtig: `WorldView`). Verglichen wurde mit einem Testbau, der beides berichtigt.
    - Nicht geprüft: die Färbung durch Explosionsblitze (sie kommen laut Log an, im Standbild überdeckt sie der Feuerball), schwächere Karten.
  - Punkt 5 ist damit gebaut.
- Vorgemerkt auf seinen Wunsch: die Schatten in einem späteren Schritt noch einmal verschönern (was genau, dann mit ihm klären).
- **Punkt 6, HD-Texturen** (2026-12-26) gebaut und geprüft (Bestätigung des Inhabers steht aus). Dieselben Dateien wie unter Windows,
  vom Spieler selbst erzeugt (`setup/hd/make_hd.py`, dort `Data/HD`). In der Leiste der Seite: "HD-Texturen hinzufügen" kopiert sie
  als ein Paket in den Browser-Speicher (OPFS, Ordner `HD`), "HD-Texturen entfernen" löscht sie dort wieder; Schalter "HD textures" im Spiel
  (Vorgabe an, ohne Paket wirkungslos, wirkt nach Neuladen). Gelesen wird stückweise nach Bedarf (`addFileReadInPieces`).
  - Große komprimierte Texturen gehen sofort zur Grafikkarte, die Kopie im Speicher der Engine wird frei (`Texture::Drop_Cpu_Copy`),
    auch ohne HD-Paket. Speicher der Engine mit HD und allen Effekten: 107 bis 223 MB je Mission.
  - Auf dem Entwicklungsrechner erzeugt nach `E:\Projekte\WebRenegade\hdgen\game\Data\HD` (1239 Texturen, 632 MB, knapp 4 Minuten auf
    einer RTX 5080). Nicht einchecken, nicht hochladen.
  - Geprüft: M01 mit HD gegen Windows mit HD 0,4 bis 0,5 % der Pixel über 8/255 (Chromium); Firefox M01; alle Missionen mit HD und allen
    Effekten (Chromium), keine Fehler; Hinzufügen, falscher Ordner, Entfernen in beiden Browsern; ohne HD unverändert. Bildrate Firefox
    2560x1348, Tutorial: ohne 816/792, mit 809/787 Bilder/s, Ladezeit etwa gleich.
  - Nicht geprüft: Ruckler beim Nachladen im Spiel, Karten mit wenig Speicher oder ohne BC-Kompression, der Ordnerdialog von Chrome und
    Edge (`showDirectoryPicker`, lässt sich nicht automatisch bedienen).
  - Materialkarten (`HD/materials`) nutzt nur das Raytracing der Windows-Version; sie kommen erst mit den Reflexionen (Punkt 7).
- **Punkt 7, volumetrischer Nebel** (2026-12-26) gebaut und geprüft (Bestätigung des Inhabers steht aus). `wg_fog.cpp`,
  `wg_fog_shader.h`; Schalter "Volumetric fog" (Off, Low, Medium, High; Vorgabe aus, wirkt nach Neuladen), Prüfausgabe `OPENW3D_FOG_LOG=1`.
  Dichte, Farbe und Streuung wie in der Windows-Version (`rt_volumetric.comp`).
  - Sonne: aus den Schattenkarten statt mit Strahlen; sie entstehen dafür auch bei ausgeschalteten Schatten.
  - Lampen: alle (bis 1024), ohne Schatten, ihr Schein geht also durch Wände. Das Bild ist in 16 x 9 Felder geteilt, jedes mit eigener
    Lampenliste.
  - Unter Windows schaltet der Nebelschalter auch gezeichnete Wolken und deren Schatten ein; im Browser gehören die zu "Weather".
  - Geprüft gegen Windows (`--volumetric-fog on`, `OPENW3D_CLOUDS=0`), Pixel über 8/255: M01 0,3 %, Tutorial 0,3 bis 1,5 %, M08 0,6 bis
    0,8 %, M11 0,5 bis 5,4 % (bewegte Figuren; Lampenschein im Überblick ist unter Windows fleckiger). Aus: M01 0,3 bis 0,4 % wie zuvor.
    Alle 13 Missionen mit allen Effekten (Chromium) und M02, M11 in Firefox ohne Fehler; Umschalten im Menü (Firefox); Windows-Bau, 7 Tests.
  - Bildrate Firefox 2560x1348, Tutorial, RTX 5080, ein Lauf: aus 1154, Low 814, Medium 730, High 725 (rund 0,5 ms je Bild, mit den Schattenkarten).
  - Nicht geprüft: schwächere Karten, Explosionsblitze im Nebel, Flimmern in Bewegung. Deutlich abgegrenzte Lichtbahnen waren in den
    geprüften Ansichten nicht zu sehen, auch unter Windows nicht; der Nebel wirkt vor allem als Dunst, heller zur Sonne hin.
- **Punkt 7, Reflexionen** (2026-12-26) gebaut und geprüft (Bestätigung des Inhabers steht aus). `wg_reflections.cpp`,
  `wg_reflections_shader.h`; Schalter "Reflections" (Einstellung `RayTracedReflections`, Vorgabe aus, wirkt nach Neuladen), Prüfbild
  `OPENW3D_REFLECTION_DEBUG=1`. Auf Metall, glatten Böden und Glas, erkannt am Namen der Textur; Wörter und Stärken wie in der
  Windows-Version (`rt_reflect.comp`). Wasser und Pfützen haben ihre eigenen Spiegelungen.
  - Gesucht wird im fertigen Bild, halbe Größe. Was nicht im Bild ist, fehlt (unter Windows ist es da). Rauch, Feuer und anderes
    Durchsichtiges spiegelt sich nicht.
  - Die Oberfläche steht in `a` von `SceneMarks` (`Surface_Mark`).
  - **Materialkarten werden nicht benutzt.** Auch die Windows-Version nimmt sie nur mit `OPENW3D_RT_MATERIALS=1`, ohne Menüpunkt, weil die
    meisten Böden damit zu matt für Spiegelungen werden. Die Browser-Seite kopiert `HD/materials` daher nicht.
  - Geprüft gegen Windows (`--rt-reflections on`), Anteil des Bildes, den der Effekt ändert, Windows / Browser: M08 Blick auf die Konsolen
    9,3 / 5,1 %, M08 Nord 2,6 / 1,5 %; M11 Ost (Felsen, Umgebung außerhalb des Bildes) 2,4 / 0,2 %; im Tutorial beide 0.
    Aus: M01 0,3 bis 0,4 % wie zuvor. Alle 13 Missionen mit allen Effekten (Chromium), M08 und M11 in Firefox ohne Fehler;
    Umschalten im Menü (Firefox); Windows-Bau, 7 Tests.
  - Bildrate Firefox 2560x1348, M08, RTX 5080, ein Lauf: allein 1105 zu 856, mit allen Effekten 407 zu 350 (0,3 bis 0,4 ms je Bild).
  - Nicht geprüft: schwächere Karten, Flimmern in Bewegung.
- Offen: Punkt 7 (nur noch zeitliches Upscaling).

**M4 (Spielbar) – abgenommen am 2026-12-26** (Mission 1 vom Inhaber ohne Probleme durchgespielt). Ziel: Eingabe, Ton, Speichern; Abnahme:
Mission 1 von Anfang bis Ende im Browser.
- **Erledigt: Steuerung.** Die Maus wird im Level gehalten (Pointer Lock, `Update_Mouse_Lock`
  in `sdlevents.cpp`, Browserteil in `Commando/web/mouselock.cpp`) und in Menüs freigegeben.
  Mit Escape beendet der Browser die Sperre selbst, ohne die Taste zu melden; das Spiel
  behandelt das wie Escape. In Firefox und Chromium geprüft: Umsehen, Laufen, Schießen,
  Nachladen, Pausenmenü, Resume. Der Druck auf Escape ist nur nachgestellt
  (`document.exitPointerLock()`), eine echte Taste kann Playwright hier nicht prüfen.
- `?level=...` übergibt das Level jetzt dem Spieler (`--capture-hand-over`).
- **Erledigt: Ton.** Dieselbe OpenAL-Anbindung wie unter Windows, im Browser über Emscriptens
  OpenAL (Web Audio). Statt FFmpeg liest `WWAudio/openal/SoundFile.cpp` die Tondateien: WAV (PCM,
  IMA ADPCM; 35 Proben bitgenau gegen Pythons `audioop` geprüft) und MP3 über Emscriptens Port von
  mpg123 1.26.2 (LGPL 2.1, https://www.mpg123.de). Signal in Firefox und Chromium gemessen (Menü,
  Tutorial, M01), aber nicht angehört. Browser geben Ton erst nach dem ersten Klick oder
  Tastendruck frei. Es fehlen der zuschaltbare Raumhall und der Kopfhörermodus (kann der Browser so nicht).
  Falle: `BufferedFileClass::Seek` springt bei negativen Schritten mit `SEEK_CUR` falsch;
  `SoundFile.cpp` umgeht das.
- **Erledigt: Speichern.** `shell.html` kopiert `Data/save`, `Data/config` und die
  Einstellungsdatei (`/libsdl/W3DHub/OpenW3D`) bei jeder Änderung (Prüfung alle 0,5 s) nach OPFS
  (`Saved/`) und vor dem Start zurück. Schließen in dieser halben Sekunde: Der Browser fragt nach.
  Export und Import als eine JSON-Datei über die Links oben. Geprüft: Quicksave, Neuladen, Laden,
  Löschen, Lautstärke, Export/Import. Die Uhrzeit in der Liste ist UTC (derselbe Code wie unter Windows),
  nach einem Import zählt der Zeitpunkt des Imports. Der Browser darf OPFS bei knapper Festplatte
  leeren (`navigator.storage.persist()` wird nicht angefragt, Firefox fragt dafür nach).
- Der Inhaber hat Ton und Speichern am 2026-12-26 in Firefox bestätigt ("funktioniert").
- Videos fehlen (Bink), das gehört zu M6.

**M3 (Erstes Bild) – abgenommen am 2026-12-26** (der Inhaber hat auch das Tutorial
gestartet). Ziel: WebGPU-Backend mit Fixed-Function-Shader; Abnahme: Hauptmenü sichtbar und
bedienbar.

### M3: Fortschritt (2026-12-26)

**Ergebnis:** Das Hauptmenü ist in Firefox 162 und Chromium sichtbar und mit Maus und
Tastatur bedienbar, 165 Bilder pro Sekunde, keine WebGPU-Fehler. Darüber hinaus zeigen auch
die Level schon ein Bild (M01, M13 mit Zwischensequenz, Tutorial).

- **Backend** `Code/ww3d2/rhi/webgpu/` (`wg_*.cpp`): ein WGSL-Shader für die feste
  D3D9-Pipeline (`wg_shaders.h`), Aufbau siehe Kommentare in `wg_device.h`. Formate und
  Gerätefähigkeiten teilt es sich mit Vulkan (`rhi/rhi_format.*`, `rhi/rhi_reference*`).
  Das Null-Backend gibt es weiter mit `-DW3D_WEB_NULL_RHI=ON`.
- **Eingabe:** `Code/Commando/sdlevents.cpp` (was unter Windows `Main_Window_Proc` macht),
  `Code/wwlib/sdlkeys.cpp` (Tastencodes), `Code/Combat/directinput_sdl3.cpp` (neu
  geschrieben). SDL-Tastencodes enthalten die Umschalttaste nicht; Text kommt deshalb aus
  `SDL_EVENT_TEXT_INPUT`, eingeschaltet nur solange ein Textfeld den Fokus hat.
- **Schrift:** FreeType (Emscripten-Port) mit denselben Maßen wie Windows. Die Seite kopiert
  dafür die zwei Schriftdateien aus dem Hauptordner des Spiels und `Data/stylemgr.ini`.
- **Seite:** `shell.html` holt die Grafikkarte vor `main()`; die Auflösung ist die Größe der
  Zeichenfläche beim Start, danach wird das Bild mit festem Seitenverhältnis skaliert.
  F5, F11 und F12 bleiben beim Browser.

**Vergleich mit der Windows-Version** (2560x1440, Hauptmenü). Zwei erklärte Unterschiede:
1. Farben: `--capture-menu-shot` speichert das Bild vor der Gammakurve, der Browser zeigt es
   danach. Mit Gamma 0,9 / Kontrast 1,3 umgerechnet stimmen die Stichproben (8→7, 40→42,
   159→195).
2. Schriftgröße: Windows nimmt die DPI-Einstellung des PCs (hier 110), der Browser immer 96
   wie im Original.

Windows-Menübilder ohne Startvideo: `OPENW3D_CAPTURE_MOVIE=1
OPENW3D_CAPTURE_TOUR="shot=menu*300" renegade.exe --capture-mission M01.mix
--capture-menu-shot --capture-out <Ordner>`.

**Bekannte Lücken nach M3:**
- Level sind nur angeschaut, nicht mit Windows verglichen. Kein Ton, keine Videos.
- "Multiplayer Practice" tut nichts (keine Skirmish-Karte kopiert), "Multiplay Internet/LAN"
  haben keine Funktion (M7); LAN versucht vergeblich, Rundrufe zu senden.
- "Enhancements" zeigt auch Schalter der Windows-Version (Raytracing, DLSS, ...), die im
  Browser nichts bewirken.
- Einstellungen überleben ein Neuladen der Seite nicht (nicht geprüft, Speicher ist flüchtig).
- Playwright-Firefox gibt WebGPU nur mit sichtbarem Fenster frei.

### M2: Fortschritt (2026-12-25)

**Neu:** `Code/Commando/web/shell.html` – eigene Startseite für den Web-Build
(ersetzt Emscriptens generische Vorlage, über `--shell-file` eingebunden,
erzeugt jetzt `renegade.html` statt nur `.js`/`.wasm`). Ablauf: Knopf "Ordner
auswählen" → Inhaber wählt seinen Renegade-Datenordner im Browser (File System
Access API) → die vier für diesen Test nötigen Dateien (`Always.dat`,
`Always.dbs`, `Always2.dat`, `M01.mix` – absichtlich nicht die ganze 1,3-GB-
Installation, siehe unten) werden in den privaten Browser-Speicher (OPFS)
kopiert und danach in die Engine geladen; bei einem erneuten Aufruf prüft die
Seite zuerst, ob die Daten schon in OPFS liegen, und überspringt dann die
Ordnerauswahl.

**Automatisiert getestet** (Playwright/Chromium, die Ordnerauswahl kann ein
Testskript nicht wirklich bedienen – deshalb wird `showDirectoryPicker` darin
durch eine Testversion ersetzt, die lokal gespiegelte Dateien aus der
Steam-Installation liefert; der Kopiervorgang in OPFS und in die Engine läuft
unverändert über den echten Code):

1. Ordnerauswahl, Kopie nach OPFS, Laden in die Engine – funktioniert, auch
   mit den echten, großen Dateien (Always.dat allein ist 558 MB).
2. Zwei echte Fehler dabei gefunden und behoben:
   - Die eigene "ist der Datenordner richtig"-Prüfung aus M1 suchte nach
     `data/always.dat` (klein geschrieben) – der echte Ordner heißt aber
     `Data` (großes D). Jetzt behoben: Die Prüfung schaut (wie der Rest der
     Engine es für Dateinamen auch tut) ohne Rücksicht auf Groß-/
     Kleinschreibung nach.
   - Die Fenstererzeugung (`Create_Main_Window` in `WINMAIN.CPP`) verlangte
     einen echten Windows-Fenster-Handle (HWND) von SDL3, den es unter
     Emscripten nicht gibt – das SDL-Fenster wurde zwar erzeugt, aber die
     Funktion brach danach sofort und ohne sichtbare Meldung ab, bevor
     irgendetwas anderes passierte. Jetzt behoben: Unter Emscripten wird das
     SDL-Fenster selbst als Platzhalter-Handle benutzt; die echte
     Maus-Sperre (Pointer Lock) wird dort nicht versucht, das ist ohnehin erst
     Teil von M4.
3. Nach diesen zwei Korrekturen läuft die Engine erkennbar viel weiter:
   Sprachdateien werden geladen (11654 Texte Englisch, Deutsch, Französisch,
   Spanisch), die Verzeichnisse `Data/save` und `Data/config` werden richtig
   angelegt, Vorschaubilder (`Always.thu`) werden erzeugt, und ein fehlendes
   Intro-Video wird korrekt als "nicht gefunden, übersprungen" erkannt (die
   Filme waren absichtlich nicht Teil dieses Tests).
4. **Absturz beim Hauptmenü – behoben am 2026-12-26.** Früherer Verdacht war
   der Schrift-Platzhalter; der war es nicht. Ursache: Die Spieldaten speichern
   Text mit 2 Byte pro Zeichen (UTF-16, siehe `READ_WIDESTRING_CHUNK` in
   `Code/wwlib/chunkio.h`), `wchar_t` hat unter Emscripten aber 4 Byte. Je zwei
   Buchstaben landeten so in einem unsinnigen Zeichen, und
   `FontCharsClass::Get_Char_Data` griff damit neben seine Tabelle. Jetzt
   benutzt der Web-Build `Code/wwlib/utf16/unichar.h` (`char16_t`, gleiche
   Schnittstelle wie die Windows- und die ICU-Variante). Test dazu:
   `tests/wwlib/Utf16UnicharTests.cpp` (`wwlib_utf16_unichar_tests`).
5. **Stand danach:** Die Engine erreicht das Hauptmenü und bleibt stabil in
   dessen Schleife (40 s im Browser-Test mit echten Daten, Stack-Proben zeigen
   laufend `MenuDialogClass::Render`, `MenuBackDropClass::Render`, ...). Zu
   sehen ist nichts, das Bild kommt mit M3.

6. **Firefox (2026-12-26):** Der Inhaber benutzt Firefox. Dort gibt es
   `showDirectoryPicker` nicht; `shell.html` nimmt dann ein Ordner-Feld
   (`<input webkitdirectory>`). Mit Firefox 162 (Playwright) und dem echten
   Steam-Ordner geprüft: Auswahl, Kopie nach OPFS, Neustart ohne Auswahl, die
   Engine läuft in ihrer Hauptschleife. Private Fenster haben evtl. kein OPFS,
   die Seite meldet das. Neue Web-Funktionen immer auch in Firefox testen.
   Achtung: Emscripten verkleinert die fertige `renegade.html`; Tests, die
   Text darin ersetzen, müssen die verkleinerte Fassung treffen.

7. **Tab friert nicht mehr ein (2026-12-26).** Entscheidung Worker oder
   Asyncify: vorerst keins von beiden. Der Browser ruft die Engine einmal pro
   Bild auf (`Browser_Frame` in `Code/Commando/mainloop.cpp`,
   `emscripten_set_main_loop`). Grund: Auch in einem Worker zeigt WebGPU ein
   Bild erst, wenn der Code die Kontrolle abgibt, der Umbau ist also ohnehin
   nötig. Gemessen im Hauptmenü ohne Grafik (Firefox 162, Chromium): 165 Bilder
   pro Sekunde (Monitortakt), Antwortzeit der Seite im Mittel 1 ms, höchstens
   4 ms. Mit M3 (echte Grafik) und beim Laden von Leveln neu messen; ein Worker
   bleibt dann möglich. Die Seite zeigt "Engine läuft: ... Bilder pro Sekunde".
8. **Textzahlen stimmen mit Windows überein:** 3817 / 3720 / 3640 / 0 Texte
   (en/de/fr/es), genau wie in `_logfile.txt` der Windows-Version. Die 11654
   unter Punkt 3 waren eine Folge des Textfehlers aus Punkt 4.

9. **Level laden (2026-12-26): geht.** `renegade.html?level=M01.mix` (Link auf
   der Seite) lädt M01 als Kampagnenmission und lässt sie laufen. Ergebnis in
   Firefox 162 und Chromium: 446 Spielobjekte, 2405 feste Objekte, exakt wie die
   Windows-Version (`renegade.exe --capture-mission M01.mix --capture-play 3
   --capture-out <Ordner>`). Danach 165 Bilder pro Sekunde ohne Grafik. Während
   des Ladens steht der Tab rund 2 Sekunden. Dafür nötig:
   - **Keine Threads im Web-Build:** `ThreadClass::Execute` führt die Arbeit
     direkt aus (`OPENW3D_NO_THREADS`), der Textur-Lader arbeitet in
     `TextureLoader::Update` pro Bild etwa 4 ms ab. Echte Threads bräuchten
     `-pthread` und die Header COOP/COEP.
   - **Missionsskripte fehlten komplett:** Sie melden sich nur in statischen
     Konstruktoren an, der Linker ließ sie weg. `scripts` ist im Web-Build jetzt
     eine OBJECT-Bibliothek. Außerdem rief `ScriptManager::Create_Script` sich
     selbst auf statt das der Skripte.
   - **15 Objekttypen fehlten** (u. a. alle Radfahrzeuge), gleicher Grund;
     `FORCE_LINK` hilft bei wasm-ld nicht. Die Engine-Bibliotheken werden jetzt
     mit `--whole-archive` eingebunden (`Code/Commando/CMakeLists.txt`).
   - Der Modus "WOL" ist als leerer, nie aktiver Modus angemeldet, weil das
     Spiel ihn an vielen Stellen ungeprüft abfragt.

**M2 ist damit erfüllt und vom Inhaber abgenommen (2026-12-26).**

**Bekannte Lücken:**

- Dateizugriff aus einem Worker (Ziel von M2) ist nicht umgesetzt; alles läuft im
  Hauptthread. Vorschlag: erst angehen, wenn die 2 Sekunden Ladepause stören.
- Übungsspiele (Skirmish) stürzen beim Start ab: `cGameDataSkirmish::
  Save_To_Server_Config` findet seine Konfigurationsdatei nicht.
- Mehrspielerkarten kopiert die Seite nicht (nur `DATA_FILES` und `LEVELS` in `shell.html`).

**Fehlersuche mit Zeilennummern:** `cmake --build build/web --config
RelWithDebInfo --target renegade` (Umgebung wie in `build_web.bat`), dann die
Adressen aus dem Absturz mit `emsymbolizer.exe -s dwarf renegade.wasm 0x...`
auflösen.

**Zum Debuggen eingebaut, noch im Code:** `--emit-symbol-map` im Web-Link
(erzeugt `renegade.html.symbols`, übersetzt die kryptischen
"wasm-function[NNN]"-Stellen in echte Funktionsnamen). Harmlos, kann vorerst
bleiben, für die endgültige Veröffentlichung aber irrelevant/entfernbar.

**Noch nicht angefasst:** Der Zugriff aus einem Worker (Architektur-Tabelle in
`CLAUDE.md`) – dieser erste Durchlauf läuft komplett im Hauptfenster-Thread,
was für diesen einmaligen Dateizugriff unkritisch ist, aber für M4 (Hauptschleife
darf den Browser nicht blockieren) noch entschieden werden muss.

**Speicherbudget, erste echte Messung:** Die vier für diesen Test geladenen
Dateien zusammen sind rund 598 MB; mit Reserve ist `-sMAXIMUM_MEMORY=2048MB`
gesetzt. Die komplette Installation ohne Filme ist rund 950 MB, mit Filmen
1,3 GB – weit mehr, als man für eine einzelne Mission braucht. Für später
wichtig: die Engine muss wohl nicht die ganze Installation auf einmal im
Speicher halten, sondern immer nur das, was die aktuelle Mission braucht
(genau wie unter Windows auch).

### Commando linkt jetzt für Emscripten (2026-12-25)

Das Hauptprogramm ("Commando", 211 Dateien) hing an rund 60 Stellen am
GameSpy/WOL-Mehrspielercode (dem alten Online-Dienst von Renegade, für den es
keine Web-taugliche Bibliothek gibt). Lösung, Datei für Datei: jede Stelle
geprüft, ob sie nur bei echtem Mehrspieler erreicht wird (z. B. hinter einer
Prüfung wie "ist WOL gerade aktiv" oder "ist das überhaupt ein GameSpy-Spiel") –
wenn ja, mit `#ifdef OPENW3D_GAMESPY` eingeklammert (neuer Schalter, aus für den
Web-Build, an für den nativen Windows-Build). Nichts wurde gelöscht, nur für den
Web-Build vorerst abgeschaltet – passt zu `CLAUDE.md`s Reihenfolge, dass
Mehrspieler (M7) erst nach der spielbaren Kampagne kommt.

Dabei kamen auch einige fehlklassifizierte Dateien ans Licht: rund 50 Dateien
(das komplette Netzwerk-"Event"-System, Bandbreiten-/Ping-Verwaltung,
Server-Einstellungen und mehr) sahen wegen ihres Namens nach Mehrspieler aus,
gehören aber tatsächlich zum Kern bzw. zur gemeinsam genutzten Netzwerk-Schicht
und brauchen keine echte GameSpy-Bibliothek – die wurden jetzt doch mitgebaut.
Umgekehrt brauchten zwei Dateien (`AutoStart.cpp`, der automatische
Neustart-nach-Absturz; die GameSpy-CD-Key-Bestätigung) trotz unauffälliger
Includes beim Linken doch die echte Online-Bibliothek – die bleiben
ausgeschlossen, ersetzt durch eine neue, immer "nein"-antwortende Ersatzdatei
(Stub) wo nötig.

**Ergebnis:** `cmake --build --preset web --target renegade` läuft mit 0
Fehlern durch (vorher rund 60 Linker-Fehler). Der native Windows-Build wurde
danach ebenfalls neu gebaut und läuft weiterhin fehlerfrei (0 Fehler) –
`CLAUDE.md`s Regel "Hauptbranch/native Build bleibt lauffähig" ist eingehalten.

### Erster Lauf im Browser (2026-12-25, automatisiert geprüft)

Mit Playwright (Chromium, im Testordner installiert, nicht Teil des Projekts)
automatisiert geprüft, nicht im echten Browser des Inhabers:

- `renegade.wasm`/`renegade.js` über einen lokalen Webserver geladen.
- Keine JavaScript-Fehler, keine fehlgeschlagenen Netzwerk-Anfragen.
- Das Programm läuft tatsächlich im Kern des Spiels (bestätigt über einen
  Zusatztest mit Node.js, wo derselbe Lauf tief im Programm an einer Stelle
  scheitert, die eine Browser-Funktion abfragt, die es unter Node nicht gibt –
  im echten Browser gibt es diese Funktion, der Lauf kommt also weiter).
- Kein sichtbares Bild (erwartet – das Null-Grafik-Backend für M1 zeichnet
  absichtlich noch nichts, richtiges Bild kommt erst mit M3/WebGPU).

**Im echten Browser des Inhabers bestätigt (2026-12-25):** Chrome/Edge zeigt
beim Aufruf von `localhost` ein Popup: "Set working folder and try again... /
Invalid working folder" – dieselbe Meldung wie beim nativen Windows-Build ohne
Spieldaten (M0-Test). Das ist kein Fehler, sondern genau der erwartete
Haltepunkt: das Programm läuft durch den Start, sucht zum ersten Mal nach einer
echten Spieldatei (`data/always.dat`), findet sie nicht (im Browser gibt es
noch keine Spieldaten – das kommt erst mit M2) und meldet das ehrlich, genau
wie das native Programm es in derselben Lage tut.

**M1 ist damit erreicht:** Das `.wasm` lädt, startet im Browser und läuft bis
exakt zum ersten Dateizugriff, nicht weiter und nicht eher.

Bisher (vor dem 2026-12-25-Durchbruch oben, weiterhin gültig):

- Emscripten-SDK 3.1.6 installiert unter `E:\Projekte\WebRenegade\emsdk` (gleiche
  Version wie in der "Bekannter Stand"-Prüfung in `CLAUDE.md`). Falle dabei: frisch
  installierte Werkzeuge (Python, Node) waren in laufenden Shells nicht im PATH
  sichtbar; `emsdk_env.bat` erkennt diese Git-Bash-Umgebung fälschlich und gibt
  Bash-Syntax statt `set`-Befehlen aus – PATH deshalb direkt von Hand gesetzt (siehe
  `build_web.bat`).
- Neuer CMake-Preset `web` (`CMakePresets.json`) mit dem Emscripten-Toolchain-File.
  FFmpeg, Freetype, Mod-Tools und der Server (`W3D_FDS`) sind für den ersten Versuch
  abgeschaltet; Ton/Video kommen laut `CLAUDE.md`-Reihenfolge später.
- D3D9-"Vokabular" (nur Enums/Structs, siehe `docs/RHI_DESIGN.md`) baut für Emscripten
  jetzt auf geholten Headern auf: DXVK's eigene portable Windows-Kompatibilitätsheader
  plus MinGWs D3D9-Header (`cmake/dx9.cmake`), keine echte D3D9-Bibliothek nötig.
- Neues Null-Grafik-Backend `Code/ww3d2/rhi/null/rhi_null.cpp`: lässt die Engine
  starten, ohne dass etwas gezeichnet wird – reicht für M1 (Bild kommt erst in M3 mit
  WebGPU). Vulkan-Backend bleibt für den nativen Windows-Build unverändert.
- ICU ist für Emscripten jetzt abschaltbar (nutzt stattdessen den schon vorhandenen
  `wwlib/wchar`-Pfad), genau wie FFmpeg/Freetype – sonst hätte vcpkg diese für
  wasm32 erst zeitaufwändig mitbauen müssen.
- Das Skript-Modul (`Code/Scripts`) ist bisher eine Laufzeit-DLL/​.so; Emscripten kann
  sowas nicht linken. Für den Web-Build wird es jetzt fest einprogrammiert
  ("statisch eingebunden", wie in `CLAUDE.md`s Architektur-Tabelle vorgesehen) über
  eine neue, plattformneutrale Datei `Code/Scripts/scripts_static_exports.cpp`.
- `BandTest` (ein Windows-only Bandbreitentest-Werkzeug, nicht das eigentliche Spiel)
  wird für den Web-Build übersprungen.
- Erste echte Konfiguration (`cmake --preset web`) ist am 2026-12-25 durchgelaufen.
- **Wichtiger Fund:** Emscripten 3.1.6 (aus `CLAUDE.md`s "Bekannter Stand", einer
  älteren Prüfung) kennt kein SDL3 – dessen eingebautes SDL-Paket unterstützt nur
  SDL2. Dieses Projekt braucht aber SDL3 (`OPENW3D_SDL3=1`). Emscripten hat SDL3
  erst mit Version **4.0.5** (Februar 2025) bekommen. Deshalb wird jetzt die
  aktuelle Emscripten-Version installiert statt 3.1.6 – eine bewusste, begründete
  Abweichung von `CLAUDE.md`s altem Stand, der vor der SDL3-Umstellung dieses Forks
  geprüft wurde.
- GameSpy-SDK (Mehrspieler-Matchmaking, Milestone M7) lässt sich für Emscripten
  nicht übersetzen (seine Header kennen nur Windows/Unix/Mac). Für M1 abgeschaltet
  (neue Option `W3D_BUILD_OPTION_GAMESPY`, Standard: aus für Emscripten) – passt zu
  `CLAUDE.md`s Reihenfolge (Mehrspieler kommt nach der spielbaren Kampagne).
- **Emscripten-Version korrigiert:** Die SDL3-Lücke oben wurde isoliert bestätigt (ein
  Test ganz ohne CMake, nur `emcc -sUSE_SDL=3`, scheitert unter 3.1.6, klappt mit
  `-sUSE_SDL=2`). Emscripten `latest` installiert/aktiviert → Version **7.0.5** (weit
  über den nötigen 4.0.5). Das ist jetzt die Version unter
  `E:\Projekte\WebRenegade\emsdk`.
- Mit 7.0.5 wurden die 13 wiederverwendbaren Engine-Module (ohne "Commando") Datei für
  Datei durchgebaut und alle bisher gefundenen echten Compiler-Fehler einzeln
  behoben – durchweg nach demselben Muster: eine Windows-Funktion/einen Windows-Typ
  (`#ifdef _WIN32`) absichern und eine einfache, plattformneutrale Alternative
  daneben schreiben, nie die Funktion weglassen. Betroffen u. a.: fehlende
  `<algorithm>`/`<new>`-Includes, Zeitmessung (`QueryPerformanceCounter` →
  `std::chrono`, `timeGetTime` → das Projekt hat dafür schon einen portablen
  Ersatz in `systimer.h`), Pfadlängen-Konstanten (`_MAX_PATH` & Co., jetzt global
  definiert wie Windows sie kennt), Fenstergrößen-/Vollbild-Code in
  `dx8wrapper.cpp` und `ww3d.cpp` (nur für M1 ohne Wirkung, da das Null-Backend
  noch gar kein echtes Fenster bespielt – echtes Fenster-Handling kommt in M3 mit
  WebGPU), und tote/abgeschaltete Altlasten wie das AVI-Kinomitschnitt-Feature
  (`framgrab.cpp`, Video-für-Windows) und die alte MSVC-Stack-Walk-Debughilfe, die
  für den Web-Build einfach nicht mitgebaut werden.
  **Bestätigt durch echten Build:** 12 der 13 Module plus `scripts` (statisch) bauen
  und linken jetzt fehlerfrei zu `.a`-Dateien unter `build/web/Release/` – nur `wwui`
  bleibt wegen des IME-Fundes (nächster Punkt) noch offen.
- **`wwui` (Dialoge/Menüs) jetzt ebenfalls gelöst – auch hier war IME (ostasiatische
  Texteingabe) die Hürde**, war aber harmloser als zuerst befürchtet: Die drei
  echten Windows-IME-Dateien (`IMECandidate.cpp`, `IMEManager.cpp`,
  `IMECandidateCtrl.cpp`, zusammen über 3000 Zeilen reiner Windows-API-Code) werden
  für den Web-Build einfach nicht mitgebaut; eine neue, drei Zeilen kurze Datei
  `IMEManager_stub.cpp` sorgt dafür, dass "IME anfordern" ehrlich mit "nicht
  verfügbar" beantwortet wird – genau das Verhalten, das der restliche Code ohnehin
  schon für den Fall vorsieht, dass Windows selbst kein IME bereitstellt. Die
  Klassen-*Typen* bleiben erhalten (sie werden von `dialogmgr.h`/`editctrl.h`
  gebraucht), nur ihre Windows-Implementierung fehlt – kein Stub-Nachbau einer
  ganzen Teilfunktion wie bei GameSpy nötig. Dazu kamen rund 50 weitere kleine
  Windows-Stilkonstanten (Knopf-/Textfeld-/Bildlaufleisten-Flags, Tastencodes wie
  `VK_RETURN`) und ein paar echte, aber folgenlose Windows-Funktionsaufrufe
  (Tastatur-/Mausabfrage, Systemeinstellung) – auch hier: Wert erhalten (z. B. ein
  plausibler Vorgabewert), nie eine Funktion stillschweigend weggelassen. Echte
  Tastatur-/Mauseingabe kommt ohnehin erst in M4 über SDL3.
  **Ergebnis: alle 13 Module plus `scripts` bauen jetzt vollständig für Emscripten
  (0 Fehler, geprüft mit einem echten, kompletten Build).**
- Das Hauptprogramm "Commando" (211 Dateien, wird zu `renegade.exe`) hing an
  rund 60 Stellen direkt am GameSpy/WOL-Mehrspielercode, auch in Kerndateien wie
  `gameinitmgr.cpp` (Spielstart) – nicht nur in den reinen Mehrspieler-Dialog-
  Dateien. Gelöst, siehe Abschnitt "Commando linkt jetzt für Emscripten" oben.
- **Jetzt erledigt (2026-12-25):** Commando selbst gebaut (0 Linker-Fehler), ein
  erster Lauf im (automatisiert gesteuerten) Browser bestätigt, alle Änderungen
  in sechs nachvollziehbaren Commits auf Branch `web-port` gesichert.
- **Weiterhin offen:** derselbe Lauf im Browser des Inhabers selbst (siehe unten,
  "So prüft der Inhaber es selbst"); danach M2 (Dateizugriff/Ordnerauswahl).

## Repository

- Fork: `https://github.com/woschdbrot-glitch/RenegadeRedux` (Remote `origin`)
- Oberstrom: `https://github.com/Falkenbach636/RenegadeRedux.git` (Remote `upstream`)
- Engine-Basis: `https://github.com/w3dhub/OpenW3D.git` (Remote `openw3d`)
- Lokaler Checkout: `E:\Projekte\WebRenegade\engine` (umgezogen von `E:\Projekte\Web
  Renegade\engine` am 2026-12-25, siehe Hinweis zu Pfad-Leerzeichen unten)
- Dieser Stand liegt auf dem Branch `web-port` (nicht `main`), wie von `CLAUDE.md`
  verlangt: `main` muss immer bauen, Web-Arbeiten laufen auf eigenen Branches.

## Werkzeuge auf diesem PC (Stand 2026-12-25)

Eingerichtet, mit Zustimmung des Inhabers:

- Visual Studio 2022 Build Tools, Workload "C++" (MSVC 14.44, Windows-SDK 10.0.26100)
- CMake, Ninja (beide über winget; nach Installation braucht ein neues Shell/`cmd.exe`
  den aktualisierten PATH, laufende Sitzungen sehen ihn nicht automatisch)
- vcpkg, geklont und bootstrapped unter `E:\Projekte\WebRenegade\vcpkg`
- Git war bereits vorhanden (2.54)
- GitHub-CLI (`gh`) ist eingeloggt als `woschdbrot-glitch`

- Emscripten-SDK 7.0.5 unter `E:\Projekte\WebRenegade\emsdk` (für M1, siehe unten –
  nicht die 3.1.6 aus `CLAUDE.md`s "Bekannter Stand", siehe Begründung oben)

Grafikkarte dieses PCs: RTX 5080, Vulkan 1.3 mit Raytracing (Ray Query) – reicht für
den vollen nativen Referenzbau.

## Wichtige Falle: Leerzeichen im Pfad

`vcpkg`s `ffmpeg`-Port bricht hart ab, wenn irgendein Ordner im Pfad ein Leerzeichen
enthält ("ffmpeg will not build with spaces in the path"). Der ursprüngliche Ordner
`E:\Projekte\Web Renegade` hat eines. Deshalb liegen `engine/` und `vcpkg/` jetzt unter
`E:\Projekte\WebRenegade` (ohne Leerzeichen); nur `CLAUDE.md` und diese Planungs-Notizen
blieben im alten Ordner. Bei einem Neuaufsatz immer einen Pfad ganz ohne Leerzeichen
verwenden.

## Build-Befehl für M0 (ausgeführt und erfolgreich am 2026-12-25)

```
cmake --preset win -DCMAKE_TOOLCHAIN_FILE=E:/Projekte/WebRenegade/vcpkg/scripts/buildsystems/vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows -DW3D_TOOLS=OFF -DW3D_BUILD_OPTION_FFMPEG=ON -DW3D_BUILD_OPTION_OPENAL=ON -DW3D_BUILD_OPTION_MILES=OFF
cmake --build --preset win
```

(Siehe auch `E:\Projekte\WebRenegade\build_m0.bat` – ruft `vcvars64.bat` auf und setzt
PATH für cmake/ninja, dann obige zwei Befehle.)

`vcpkg.json` installiert auch Qt6 (qtbase/qttools/qtimageformats/qtsvg), obwohl der
`win`-Preset kein Qt braucht – das machte den ersten `vcpkg`-Lauf deutlich länger als
ein reiner `win`-Build gebraucht hätte.

`renegade.exe` und `renegadeserver.exe` liegen danach in
`E:\Projekte\WebRenegade\engine\build\win\Release\` (von `.gitignore` ausgeschlossen,
`/build*`).

## Build-Befehl für M1 (Web/Emscripten, baut jetzt fehlerfrei, siehe oben)

```
build_web.bat
```

(Das Preset baut seit 2026-12-26 nur noch das Ziel `renegade`; vorher versuchte es
auch den reinen Windows-Launcher zu bauen und brach dort ab.)

(unter `E:\Projekte\WebRenegade\build_web.bat` – setzt `EMSDK` und den PATH für
cmake/ninja/emcc/node/python von Hand, siehe Falle oben, dann `cmake --preset web`
und `cmake --build --preset web`.)

Ergebnis liegt danach unter
`E:\Projekte\WebRenegade\engine\build\web\Release\renegade.js` /
`renegade.wasm` (von `.gitignore` ausgeschlossen, wie bei M0).

### So prüft der Inhaber den Browser-Lauf selbst

1. PowerShell öffnen und ausführen:
   ```
   cd E:\Projekte\WebRenegade\engine\build\web\Release
   python -m http.server 8842
   ```
2. In Firefox `http://localhost:8842/renegade.html` öffnen, `Strg+F5` drücken.
3. "Ordner auswählen" und den Hauptordner des Spiels wählen (nicht den Ordner `Data`).
4. **Erwartet:** Das Hauptmenü erscheint und lässt sich mit der Maus bedienen.
5. Mit `Strg+C` in der PowerShell den Server wieder beenden.

## Spieldaten für den Test

Der Inhaber hat C&C Renegade über Steam installiert:
`E:\SteamLibrary\steamapps\common\Command & Conquer Renegade` (App-ID 2229890, Build
17427416). Die 93 Originaldateien, die `setup/installer/origfiles.txt` im Hauptrepo
auflistet (Mix-Archive, Movies, Schriften, …), wurden von dort in
`engine\build\win\Release\` kopiert – **nicht** ins Git-Repository, nur in den
(ignorierten) Build-Ordner. So sieht `renegade.exe` sein `Data`-Verzeichnis.

**M0-Abnahme bestätigt:** `renegade.exe` mit kopierten Daten gestartet, Fenstertitel
wechselt von der Fehlermeldung ("Invalid working folder" ohne Daten) zu "Renegade" (mit
Daten), Prozess bleibt reaktionsfähig. Ein fensterbeschränkter Screenshot (kein
Vollbild-Screenshot!) zeigt die Intro-Kinematik und den C&C-Renegade-Logo-Übergang
korrekt gerendert (Bink-Video über FFmpeg, Vulkan-Renderer). Das Bild liegt lokal
unter `E:\Projekte\WebRenegade\local_captures\m0\intro_logo.png` – **bewusst außerhalb
des Git-Repos**, weil es Spielinhalte zeigt (siehe Rechtliche Grenzen in `CLAUDE.md`:
niemals Spieldaten oder Screenshots mit Spielinhalten einchecken oder hochladen).

## Geplanter Hosting-Ort (für später, ab etwa M3/M4)

Der Inhaber möchte das fertige Browser-Spiel über seine eigene Website anbieten, gehostet
auf einem eigenen Linux-VPS. Die Zugangsdaten dafür liegen in einem anderen Projektordner
und wurden dieser Sitzung nicht gegeben und nicht angefragt.

Für jetzt (M0, M1) ohne Bedeutung: M1 wird zum Testen auf `localhost` geprüft, nicht auf
dem VPS.

Relevant erst ab echtem Online-Betrieb:

- Der Webserver auf dem VPS muss HTTPS anbieten und die HTTP-Header `Cross-Origin-Opener-Policy: same-origin`
  und `Cross-Origin-Embedder-Policy: require-corp` setzen (COOP/COEP), sonst funktioniert
  `SharedArrayBuffer` nicht und die Hauptschleife kann keinen Worker-Thread nutzen.
- Auf dem VPS dürfen nie Dateien von C&C Renegade liegen. Jeder Besucher wählt seine eigene
  Installation per Ordnerauswahl im eigenen Browser aus (OPFS, siehe M2); nichts davon geht
  an den Server.
- Wird das Spiel öffentlich angeboten, muss der zugehörige Quellcode öffentlich sein (GPL v3
  mit EA-Zusatzbedingungen). Der GitHub-Fork erfüllt das bereits.
