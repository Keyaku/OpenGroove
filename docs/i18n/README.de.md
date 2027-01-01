<p align="center"><img src="../../packaging/linux/io.github.Keyaku.OpenGroove.svg" alt="OpenGroove" width="128"></p>

<div align="center">

🇬🇧 [English](../../README.md) · 🇫🇷 [Français](README.fr.md) · 🇩🇪 **Deutsch** · 🇮🇹 [Italiano](README.it.md) · 🇪🇸 [Español](README.es.md) · 🇯🇵 [日本語](README.ja.md)

</div>

# OpenGroove

Eine quelloffene Engine für **Bust a Groove**, das Tanz-Duell-Spiel von 1998 für die PlayStation (in Japan *Bust A Move*). Sie spielt das Spiel von deiner eigenen Disc auf einem aktuellen Rechner oder Smartphone, so nah am Original wie möglich, mit den Einstellungen eines PC-Spiels obendrauf.

[![Auf GitHub holen](https://img.shields.io/badge/Holen_auf-GitHub-181717?style=for-the-badge&logo=github)](https://github.com/Keyaku/OpenGroove/releases/latest)
[![Auf Obtainium holen](https://img.shields.io/badge/Holen_auf-Obtainium-6750a4?style=for-the-badge&logo=android&logoColor=white)](https://apps.obtainium.imranr.dev/redirect?r=obtainium://add/https://github.com/Keyaku/OpenGroove)
[![Flatpak](https://img.shields.io/badge/Linux-Flatpak-4a90d9?style=for-the-badge&logo=flatpak&logoColor=white)](https://github.com/Keyaku/OpenGroove/releases/latest)

> **OpenGroove enthält keine Spieldaten.** Du brauchst dein eigenes Exemplar der Original-Disc. Abgesehen von den wenigen Screenshots auf dieser Seite ist nichts aus dem Spiel in diesem Repository oder in seinen Downloads.
>
> OpenGroove steht in keiner Verbindung zu den Rechteinhabern des Spiels und wird von ihnen nicht unterstützt. „Bust a Groove“ ist ihre Marke.

## Inhalt

- [Funktionen](#funktionen)
- [Screenshots](#screenshots)
- [Unterstützte Discs](#unterstützte-discs)
- [Systemvoraussetzungen](#systemvoraussetzungen)
- [Portierungen auf andere Hardware](#portierungen-auf-andere-hardware)
- [Erste Schritte](#erste-schritte)
- [Steuerung](#steuerung)
- [Probleme und Fragen](#probleme-und-fragen)
- [Selbst bauen](#selbst-bauen)
- [Die Forschung dahinter](#die-forschung-dahinter)
- [Mitmachen](#mitmachen)
- [Lizenz](#lizenz)

## Funktionen

OpenGroove ist eine neue Engine, geschrieben nach der Untersuchung des Originals. Sie liest die Dateien des Spiels von einer Kopie deiner Disc und spielt sie so ab, wie es die PlayStation tat.

- **Das ganze Spiel**: das Intro, der Einzelspieler-Durchgang, Versus, Training, Dance View, die Enden und der Abspann, mit der Wertung, den Gegnern, der Kameraführung, der Musik und den Klängen des Originals.
- **Drei Ausgaben**: die europäische, die amerikanische und die japanische, jede mit ihrem eigenen Tempo und Bildschirmaufbau. Englisch, Französisch, Deutsch, Italienisch und Spanisch auf der europäischen und der amerikanischen Disc.
- **Standardmäßig der Originallook**: die Auflösung der Konsole, scharfe Pixel und Farb-Dithering. Einstellungen für höhere Auflösungen, Breitbild, eine ruhigere Projektion und höhere Bildraten.
- **Drei Renderer**: Software, OpenGL und Vulkan, mit optionalen Shader-Effekten (Cel-Shading, ein Röhrenfernseher). Der Software-Renderer ist standardmäßig ausgeblendet, da er die CPU stark beansprucht, vor allem bei steigender Auflösung. Die Hardware-Renderer sind so programmiert, dass sie möglichst viel Arbeit der GPU überlassen.
- **Zum Portieren gemacht**: Eine Plattformschicht hält die Unterschiede der einzelnen Geräte aus der Engine heraus und kann auch auf Grafikchips ohne Shader zeichnen. Eine PSP-Version ist in Arbeit ([Portierungen auf andere Hardware](#portierungen-auf-andere-hardware)).
- **Jede Steuerung**: Tastatur, Maus, Touch und Controller, mit passenden Tastensymbolen und fast vollständig frei belegbar.
- **Hervorhebung beim Drücken**: eine von Bust a Groove 2 inspirierte Option dimmt die bereits eingegebenen Schritte, damit die übrigen hervortreten.
- **Sechs Speicherplätze**, mit automatischem Speichern.
- **Zwei Geräte, ein Duell (Beta)**: Versus zwischen zwei Geräten über Bluetooth, das lokale Netzwerk oder das Internet, unter Freunden und ohne Server ([Netplay](../manual/netplay.md)). Bisher nur teilweise getestet: Mit Fehlern ist zu rechnen, bitte melden.
- **RetroAchievements (Beta)**: die Achievements der Website für das Spiel, auf dem eigenen Konto im Casual-Modus verdient ([RetroAchievements](../manual/retroachievements.md)). Vorerst nur mit der amerikanischen Disc: Für die europäische und die japanische ist auf der Website noch kein Set verknüpft. Linux, Android, Windows, macOS und iOS; auf den beiden letzten noch nicht ausprobiert.
- **Mods**: eigene Tänzer und Bühnen, glTF-Modelle, Übersetzungen und Lua-Skripte.

## Screenshots

Das originale PlayStation-Spiel im Emulator pcsx-redux (links) und OpenGroove mit Grafik in höherer Wiedergabetreue (rechts) im selben Moment derselben Runde.

![Xbox-Tastensymbole](../images/compare-kity.jpg)

![Steam-Deck-Tastensymbole](../images/compare-pink.jpg)

Die Darstellungen: das Dithering der Konsole, kein Dithering und der Röhrenfernseher-Shader.

![Dithering an (links) und aus (Mitte), der Röhrenfernseher-Shader (rechts)](../images/looks.jpg)

Im Breitbild, mit einem DualSense-Controller.

![Ein Solo im Breitbild mit DualSense-Tastensymbolen](../images/dualsense.jpg)

## Unterstützte Discs

| Ausgabe | Disc-Code | Sprachen |
|---|---|---|
| Europa (PAL) | SCES-01313 | Englisch, Französisch, Deutsch, Italienisch, Spanisch |
| USA (NTSC-U) | SCUS-94263 | Englisch und Spanisch auf der Disc; die Engine bietet alle fünf europäischen Sprachen |
| Japan | SLPS-01232 | Japanisch (mit englischen Menüs) |

Andere Pressungen werden nicht unterstützt, ebenso wenig *Bust a Groove 2* (noch nicht; unklar, ob die Grundlage dieselbe ist).

Erstelle von deiner Disc ein `.cue`-/`.bin`-Abbild mit allen Spuren, wie es bei PS1-Abbildern üblich ist.
Ein reines `.iso` enthält weder die Musik noch die Videos; das Spiel läuft dann ohne sie und weist darauf hin.

## Systemvoraussetzungen

| | Minimum |
|---|---|
| **System** | Linux (x86-64), Windows 10 oder 11 (x86-64), macOS 11 (Apple Silicon oder Intel), Android 5.0, iOS 11. |
| **Grafik** | OpenGL 3.3, OpenGL ES 3.0 oder ES 2.0 (ohne Shader-Effekte unter ES 2.0) oder Vulkan 1.3. |
| **Speicher** | ~100 MB RAM. Der Grafikspeicher hängt von der Auflösung ab: 50-150 MB in 720p, 100-200 MB in 1440p, 200-300 MB in 4K und bis zu ~1 GB in 8K (getestet, wunderbar). Der Import eines Disc-Abbilds braucht beim Packen ~220 MB RAM: auf einem Gerät mit weniger als 512 MB das Pack am Computer erstellen und das Pack importieren ([wie](../manual/platforms.md#android)). |
| **Speicherplatz** | 15-35 MB für das Programm bzw. die App und ~200 MB für das importierte Spiel als Paket; 500 MB frei während des Importierens einer Disc. |
| **Disc** | Dein eigenes Abbild einer [unterstützten Disc](#unterstützte-discs). |

Die Engine ist insgesamt gut optimiert und schafft 720p60 auf Smartphones von 2016. Schwache Hardware (Einplatinencomputer, ältere Smartphones) wurde noch nicht gemessen.

| System | Stand | Getestet auf |
|---|---|---|
| Linux | Unterstützt | AMD-Grafik, dediziert und integriert, alle drei Renderer |
| Steam Deck | Sollte laufen (die Linux-Version) | Noch nicht auf einem Steam Deck |
| Windows | Experimentell, nicht signiert | Nur Proton unter Linux |
| macOS | Experimentell, nicht signiert | Apple M1 (8 GB) |
| Android | Unterstützt (arm64, armv7, x86, x86-64) | GPD XD+ (Android 16, arm64, PowerVR) |
| iOS | Experimentell, nicht signiert | iPhone 7 (iOS 15) |
| PSP | In Arbeit, [selbst zu bauen](../manual/psp.md) | Nur im Emulator PPSSPP |

Irgendwo ausprobiert, was hier nicht steht? Bitte schicke einen [Kompatibilitätsbericht](https://github.com/Keyaku/OpenGroove/issues/new?template=3_compatibility.yml), ob es läuft oder nicht. Berichte zu Intel-, NVIDIA-, Adreno- und Mali-Grafik sind besonders willkommen.

## Portierungen auf andere Hardware

Konsolen und Handhelds unterscheiden sich von Computern und Smartphones so, dass eine Portierung oft Teile des Spiels neu schreiben muss: ein Grafikchip ohne Shader, ein einzelner langsamer Prozessor, ein fester Bildschirm, keine Dateidialoge. OpenGroove fängt das in einer [Plattformschicht](../manual/porting.md) ab, sodass das Spiel selbst überall derselbe Code bleibt:

- **Eine Portierung ist ein kleiner Ordner.** Sie beantwortet eine kurze Liste von Fragen zu ihrem Gerät, und der gemeinsame Code der Engine richtet sich nach den Antworten, ohne das Gerät zu nennen.
- **Keine Shader nötig.** Die Engine bereitet jedes Bild vor, und die Portierung ergänzt einen Treiber, der es an den Grafikchip des Geräts weitergibt. Der Chip kann auch die 3D-Arbeit übernehmen.
- **Sparsam mit Speicher und Prozessor.** Musik, Töne und Filme werden beim Abspielen dekodiert, und Spielstände werden im Hintergrund geschrieben.

Die **PSP** ist die erste Portierung dieser Art: fünf Quelldateien auf der gemeinsamen Engine. Im Emulator PPSSPP hält sie in den Duellen auf jeder Bühne 60 Bilder pro Sekunde, mit dem Prozessor bei 222 von möglichen 333 MHz. Auf einer echten PSP wurde sie noch nicht getestet. [Die PSP-Seite](../manual/psp.md) (auf Englisch) erklärt, wie man sie baut und startet und wie sie die Hardware nutzt.

## Erste Schritte

### Installation

Lade die Datei für dein System von der [neuesten Version](https://github.com/Keyaku/OpenGroove/releases/latest) herunter:

| System | Download | Dann |
|---|---|---|
| Linux | `…-linux-x86_64.tar.gz` | Irgendwo entpacken, `bin/bust_a_groove` starten |
| Linux, Flatpak | `…-linux-x86_64.flatpak` | Die Datei mit `flatpak install --user` installieren |
| Windows | `…-windows-x86_64.zip` | Entpacken, `bin\bust_a_groove.exe` starten |
| macOS | `…-macos-arm64.zip` oder `…-macos-x86_64.zip` | `OpenGroove.app` in den Ordner Programme verschieben |
| Android | `…-android.apk` | Installieren oder in [Obtainium](https://obtainium.imranr.dev/) verfolgen |
| iOS | `…-ios.ipa` | Per Sideloading installieren (AltStore Classic, SideStore, TrollStore) oder die [AltStore-Quelle](https://github.com/Keyaku/OpenGroove/releases/latest/download/altstore-source.json) hinzufügen, um Updates zu erhalten |

Die Versionen für Windows, macOS und iOS sind nicht signiert, daher warnt das System beim ersten Start. [Installation](../manual/installing.md) beschreibt die Schritte für jedes System, wie man eine nicht signierte Version öffnet und wie man aus der eigenen Disc ein spielfertiges Paket für ein anderes Gerät erstellt.

### Der erste Start

1. OpenGroove starten. Ein kleines Fenster fragt nach deiner Disc; die Liste oben rechts wählt die Sprache.
2. Die `.cue` (oder `.bin`) der Disc auf das Fenster ziehen oder *Durchsuchen...* drücken.
3. Das Spiel wird einmal importiert (etwa eine Minute) und startet. Spätere Starts gehen direkt ins Spiel.

Unter Android öffnet der erste Start die Dateiauswahl: die `.bin` der Disc wählen. Unter iOS ein Paket kopieren, das die Desktop-Version erstellt hat ([Installation](../manual/installing.md)).

Jede Ausgabe, die du besitzt, lässt sich genauso importieren und unter OPTIONEN > SYSTEM > SPIELDATEN wechseln.

## Steuerung

| | |
|---|---|
| **Tastatur** | Pfeiltasten zum Bewegen; Leertaste, Z, X und C für die vier Bewegungstasten; Eingabe zum Bestätigen, Esc für zurück, P für Pause. Zwei Spieler können sich eine Tastatur teilen. |
| **Controller** | Einfach einen Controller anschließen; seine eigenen Tastensymbole sollten auf dem Bildschirm erscheinen. |
| **Maus und Touch** | Die Menüs lassen sich mit Zeiger oder Finger bedienen. |

Jede Taste lässt sich unter OPTIONEN > STEUERUNG ändern.

## Probleme und Fragen

- **Etwas funktioniert nicht oder weicht vom Original ab:** einen [Fehlerbericht](https://github.com/Keyaku/OpenGroove/issues/new?template=1_bug.yml) eröffnen.
- **Eine Idee:** einen [Verbesserungsvorschlag](https://github.com/Keyaku/OpenGroove/issues/new?template=2_improvement.yml) eröffnen.
- **Fragen und Hilfe:** die [Discussions](https://github.com/Keyaku/OpenGroove/discussions).
- **Ein Sicherheitsproblem:** privat melden, wie in [`SECURITY.md`](../../SECURITY.md) beschrieben.

Das Spiel schreibt sein Protokoll in das Terminal, aus dem es gestartet wird, und `bust_a_groove --version` zeigt die Version, die in einen Bericht gehört. Wo jedes System Einstellungen und Spielstände ablegt: [Installation](../manual/installing.md#where-things-are-kept).

## Selbst bauen

Nötig sind ein C11-Compiler, `make`, SDL3 und die Vulkan-Header; der erste Build lädt und baut außerdem glslang, den Shader-Compiler des Vulkan-Renderers, wofür CMake, ein C++17-Compiler und Python 3 nötig sind (`make VULKAN=0` braucht nichts davon).

```sh
cd engine
make -j                          # baut build/bust_a_groove
./build/bust_a_groove            # startet es
make test-nodata                 # die Tests, die keine Spieldaten brauchen
```

[Bauen](../manual/building.md) behandelt die Abhängigkeiten je System, CMake, Release-Builds und Cross-Kompilierung; [das Handbuch](../manual/README.md) den Rest.

## Die Forschung dahinter

Das Repository enthält auch die Reverse-Engineering-Arbeit, auf der die Engine beruht.

| Verzeichnis | Inhalt |
|---|---|
| [`engine/`](../../engine/README.md) | Die Engine in C11: Quellcode, Inhaltsskripte, Tests. |
| [`docs/manual/`](../manual/README.md) | Die Dokumentation der Engine: Bauen, Ausführen, Architektur, Inhalte, Mods. |
| [`.claude/docs/`](../../.claude/docs/README.md) | Das Forschungsprotokoll: wie das Spiel funktioniert und wie die Engine es nachbildet, mit den Daten hinter jeder Tatsache. |
| [`decomp/`](../../decomp/README.md) | Eine lesbare C-Rekonstruktion des Originalcodes, mit Symboltabellen und Ausgaben-Zuordnungen. |
| [`tools/`](../../tools/README.md) | Werkzeuge für Forschung und Wartung: Disc-Extraktion, Modellexport, Emulator-Tracing, Prüfungen. |

## Mitmachen

Beiträge sind willkommen: Code, Forschung, Tests auf deinem System, Übersetzungen. Lies zuerst [`CONTRIBUTING.md`](../../CONTRIBUTING.md); vor allem: Niemals etwas aus dem Spiel einchecken. Der [Verhaltenskodex](../../CODE_OF_CONDUCT.md) gilt überall.

## Lizenz

Copyright (C) 2026 António Sarmento und die OpenGroove-Mitwirkenden.

OpenGroove ist freie Software unter der [GNU General Public License, Version 3 oder neuer](../../LICENSE). Die Lizenz gilt nur für den Code und die Dokumentation dieses Repositorys, nicht für das Originalspiel oder irgendetwas daraus. Komponenten Dritter und ihre Lizenzen stehen in [`NOTICE.md`](../../NOTICE.md).
