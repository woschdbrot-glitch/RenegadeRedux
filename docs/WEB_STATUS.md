# Web-Port: Stand

Dieser Stand ist für eine neue Sitzung gedacht, die hier weitermacht. Siehe auch die
`CLAUDE.md` im übergeordneten Ordner `Web Renegade/` für Ziel, Regeln und Meilensteine.

## Aktueller Meilenstein

**M0 (Referenz)** – noch nicht abgenommen. Werkzeuge sind eingerichtet, der native
Windows-Build (Vulkan) steht noch aus.

## Repository

- Fork: `https://github.com/woschdbrot-glitch/RenegadeRedux` (Remote `origin`)
- Oberstrom: `https://github.com/Falkenbach636/RenegadeRedux.git` (Remote `upstream`)
- Engine-Basis: `https://github.com/w3dhub/OpenW3D.git` (Remote `openw3d`)
- Lokaler Checkout: `E:\Projekte\Web Renegade\engine`
- Dieser Stand liegt auf dem Branch `web-port` (nicht `main`), wie von `CLAUDE.md`
  verlangt: `main` muss immer bauen, Web-Arbeiten laufen auf eigenen Branches.

## Werkzeuge auf diesem PC (Stand 2026-12-25)

Eingerichtet, mit Zustimmung des Inhabers:

- Visual Studio 2022 Build Tools, Workload "C++" (MSVC 14.44, Windows-SDK 10.0.26100)
- CMake, Ninja (beide über winget)
- vcpkg, geklont und bootstrapped unter `E:\Projekte\Web Renegade\vcpkg`
- Git war bereits vorhanden (2.54)
- GitHub-CLI (`gh`) ist eingeloggt als `woschdbrot-glitch`

Noch nicht eingerichtet: Emscripten-SDK (erst für M1 nötig).

Grafikkarte dieses PCs: RTX 5080, Vulkan 1.3 mit Raytracing (Ray Query) – reicht für
den vollen nativen Referenzbau.

## Build-Befehl für M0 (laut Haupt-README, noch nicht ausgeführt)

```
cmake --preset win -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows -DW3D_TOOLS=OFF -DW3D_BUILD_OPTION_FFMPEG=ON -DW3D_BUILD_OPTION_OPENAL=ON -DW3D_BUILD_OPTION_MILES=OFF
cmake --build --preset win
```

Achtung: `vcpkg.json` installiert auch Qt6 (qtbase/qttools/qtimageformats/qtsvg), obwohl
der `win`-Preset kein Qt braucht – das macht den ersten `vcpkg`-Lauf deutlich länger
(geschätzt 2–5 Stunden Rechenzeit, 15–25 GB zusätzlicher Plattenplatz). Dafür liegt die
Zustimmung des Inhabers vor; der Lauf selbst stand bei diesem Stand noch aus.

Auf diesem PC wurde keine C&C-Renegade-Installation gefunden. Für die Abnahme von M0
("Mission 1 startet") braucht der Inhaber seine eigene, gekaufte Installation – das Projekt
liefert keine Spieldaten.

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
