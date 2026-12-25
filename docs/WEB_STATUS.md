# Web-Port: Stand

Dieser Stand ist für eine neue Sitzung gedacht, die hier weitermacht. Siehe auch die
`CLAUDE.md` im übergeordneten Ordner `Web Renegade/` für Ziel, Regeln und Meilensteine.

## Aktueller Meilenstein

**M0 (Referenz) – abgenommen am 2026-12-25.** Native Windows-Build (Vulkan) läuft,
Mission 1 (Intro/Kampagnenstart) wurde mit der echten Steam-Installation des Inhabers
geprüft und rendert korrekt (Video, Logo, 3D-Szene). Bereit für M1 nach Freigabe des
Inhabers.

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

Noch nicht eingerichtet: Emscripten-SDK (erst für M1 nötig).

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
