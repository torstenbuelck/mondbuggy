# Mondbuggy

Ein Actionspiel für den **NDR-Klein-Computer (NKC)** mit 68000 unter JADOS. Man fährt
mit einem Mondbuggy über eine Mondlandschaft und springt über Krater und Felsen. Mit
dem Geschütz schießt man nach vorn und nach oben. Von oben greifen Untertassen,
Kreisel, Jäger und Mutterschiffe an, von hinten rammt ein feindlicher Buggy. Die Idee
geht auf den Spielhallenklassiker *Moon Patrol* (Irem, 1982) zurück. Grafik, Gegner,
Strecke und Musik sind eigene Arbeit.

(C) 2026 Torsten Bülck und Claude – *tuti* im [nkcforum.de](https://nkcforum.de)

*English version: [README.md](README.md)*

| | |
|---|---|
| ![Titelbild](docs/screenshots/title.png) | ![Flaggschiff schießt eine Rakete](docs/screenshots/flagship.png) |
| Titelbild | Abschnitt 4: Das Flaggschiff schießt eine Rakete |
| ![Sprung über den feindlichen Buggy](docs/screenshots/rammer.png) | ![Schwarzweiß](docs/screenshots/mono.png) |
| Abschnitt 6: Sprung über den rammenden feindlichen Buggy | Dasselbe Spiel in Schwarzweiß (originale GDP) |

Bilder aus dem Emulator von Andis Tang-Nano-NKC. Video der Vorführung:
[youtu.be/QFtpQ30_fPA](https://youtu.be/QFtpQ30_fPA)

## Was man braucht

- NKC mit **68000** unter **JADOS** (3.50) und dem Grundprogramm 7.10
- **GDP64HS/GDP64K** oder die **FPGA-GDP** (z. B. der NKC im Tang Nano 20K von Andi).
  Mit der Farberweiterung der FPGA-GDP läuft das Spiel in Farbe, sonst in Schwarzweiß.
  Es ist in beiden Fassungen vollständig spielbar.
- Wahlweise: Soundkarte mit AY-3-8910 (Musik und Effekte), IOE mit Joystick,
  Echtzeituhr (zum Messen der Bildrate)

Das Spiel zeichnet flackerfrei mit zwei Bildseiten und richtet sich nach dem VSync
der GDP. Spiellogik und Musik laufen intern mit 50 Takten je Sekunde, die Bewegung ist
auch auf der 60-Hz-GDP des Tang Nano flüssig.

## Welches Programm für welchen Rechner?

| Rechner | Programm |
|---|---|
| 68000-CPU-Karte mit FPGA-GDP, Tang Nano (68000, 68000 FAST, **auch 68020**) | `make` → `build/cpu2/buggy.68k` |
| 68000-CPU-Karte mit originaler GDP64 (EF9366) | `make CPU=2 REC=1` → `build/cpu2r/buggy.68k` |
| 68008 (und der Emulator 68k-NKCEmu) | `make CPU=1` → `build/cpu1/buggy.68k` |
| echter 68020 in Hardware | `make CPU=4` → `build/cpu4/buggy.68k` |

Fertige Programme hängen an den
[Releases](https://github.com/torstenbuelck/mondbuggy/releases): eine Zip-Datei mit den
Ordnern `cpu2`, `cpu2r` und `cpu1`, darin jeweils eine `BUGGY.68K`.

Die 68020-Fassung des Tang Nano spricht die Ein-/Ausgabe wie der 68000 an. Dort ist
also das normale Programm (`CPU=2`) richtig. `CPU=4` gilt nur für eine echte
68020-Karte. Diese Fassung ist bisher nicht auf Hardware erprobt.

Auf einem echten 68008 mit originaler GDP (`build/cpu1/buggy.68k`) läuft das Spiel
flackerfrei und im richtigen Tempo, aber deutlich ruckeliger: Jedes Bild steht drei bis
vier VSyncs lang (gut 12 Bilder/s, fester Bildtakt siehe unten). Wie auf dem 68000
beginnt es ohne Musik. Erprobt auf einem echten 68008 mit originaler GDP.

Eine FPGA-GDP (z. B. ein Tang Nano als GDP-Karte in einem echten NKC) erkennt das Spiel
über die Einstellung des Grundprogramms: DIL-Schalter 6 (0x40) auf der KEY-Karte muss an
sein. Sonst behandelt es sie wie eine originale GDP.

Auf einer originalen GDP64 (EF9366, schwarzweiß) gehört `build/cpu2r/buggy.68k` dazu.
Der EF9366 zeichnet deutlich langsamer und kann die unsichtbare Seite nur bei
abgeschaltetem Bild löschen. Das Spiel radiert deshalb das vorige Bild Strich für Strich.
Auf einem 68000 steht jedes Bild zwei VSyncs lang (25 Bilder/s), das Spieltempo bleibt
gleich. Die Musik klingt dort nicht sauber, deshalb beginnt das Spiel ohne sie; `M`
schaltet sie ein. Erprobt auf einem echten 68000 mit originaler GDP, mit
und ohne Uhr-Baugruppe.

Auf schnellen Rechnern (z. B. Tang Nano 68000 FAST oder 68020) misst das Spiel beim
Start die Rechenleistung. Ab der 1,5-fachen Leistung eines 68000 mit 10 MHz verdecken
die Gegner die Berge hinter sich. Das gilt auch für einen 68000 mit 10 MHz, wenn die
GDP-FPGA eine Seite in höchstens 3,2 ms löscht (z. B. ältere GDP-FPGA-Karten mit SRAM).
Sonst sind die Gegner durchsichtig.

## Aufruf

```
BUGGY [-C | -M] [-S] [-J | -JN | -JA]
```

| Schalter | Wirkung |
|---|---|
| `-C` | Farbe |
| `-M` | Schwarzweiß, ohne Test der Farbregister. **Auf einer originalen GDP empfohlen.** |
| *(ohne)* | Das Spiel sucht die Farb-GDP und fragt nach: `F` Farbe, `S` Schwarzweiß, Return übernimmt den Vorschlag |
| `-S` | ohne Musik beginnen (`M` schaltet sie im Spiel ein und aus; auf einer originalen GDP ist sie ohnehin zunächst aus) |
| `-J` | Joystick an IOE-Port A, Belegung wie an der IOE des Autors (Bit 0–4: links, rechts, hoch, runter, Feuer) |
| `-JN` | Joystick, Belegung wie im NKC-Buch bzw. im Emulator (rechts, links, hoch, runter, Feuer) |
| `-JA` | Joystick, Atari-Belegung (hoch, runter, links, rechts, Feuer) |

Beim Start mit Joystick den Stick nicht bewegen, das Spiel liest dann seine Ruhelage.
Groß- und Kleinschreibung ist egal.

## Steuerung

| | Tastatur | Joystick |
|---|---|---|
| schneller | Cursor rechts, `D` | rechts |
| langsamer | Cursor links, `A` | links |
| springen | Cursor hoch, `W`, Leertaste | hoch |
| schießen (nach vorn und oben zugleich) | Return, `F` | Feuerknopf |
| Pause (mit Tastenhilfe) | `P` | |
| Musik an/aus | `M` | |
| Ende | `ESC` | |

Losgelassen gleitet der Buggy zurück auf normales Tempo. Gebremst rückt er im Bild
nach links, mit Gas nach rechts.

## Spielablauf

Nach dem Start erscheint das **Titelbild**. Danach folgen eine **Vorführung** (der
Autopilot spielt), die **Bestenliste** und die Seite mit den Spielangaben. Feuer oder
Sprung startet jederzeit ein Spiel.

Die Strecke ist in **Abschnitte** von etwa einer Minute geteilt. Am Ende jedes
Abschnitts steht ein **Schild** im Boden. Wer es erreicht, bekommt einen Bonus. Nach
einem Absturz geht es am letzten Schild weiter. Ein Abschnitt sieht dabei wieder
genauso aus wie beim ersten Mal. Die Leiste ganz unten zeigt, wie weit man im
Abschnitt ist.

| Abschnitt | Gegner |
|---|---|
| 1 | Untertassen: werfen Bomben senkrecht |
| 2 | Kreisel: werfen Bomben schräg dem Buggy entgegen |
| 3 | Jäger: schießen nach einer Vorwarnung (blinkendes Licht) Raketen |
| 4 | Mutterschiff, danach Flaggschiffe: Bomben und Raketen, sehr zäh |
| 5–7 | wie 2–4, dazu der **feindliche Buggy**: Er schleicht sich von hinten an, blinkt zur Warnung und rammt. Nur ein Sprung rettet. |
| ab 8 | Runden: 5–7 wiederholen sich, jede Runde etwas schneller |

Bomben reißen Krater in die Strecke, auch in Felsen. Bomben und Raketen trifft man
mit beiden Schüssen, Bomben mit dem waagerechten aber erst kurz vor dem Einschlag.

### Punkte

| | Punkte |
|---|---|
| Krater oder Felsen überwunden | 50 |
| Felsen getroffen (der große braucht zwei Treffer) | je 100 |
| Bombe abgeschossen | 50 |
| Rakete abgeschossen | 100 |
| Untertasse / Kreisel / Jäger | 200 / 250 / 300 |
| Mutterschiff (5 Treffer) / Flaggschiff (16 Treffer) | 500 / 1000 |
| feindlicher Buggy | 400 |
| Abschnitt geschafft (ohne Absturz) | 1000 (2000) |

Man beginnt mit 3 Leben. Alle 10000 Punkte gibt es ein Extraleben (höchstens 9).

### Bestenliste

Die zehn besten Spiele stehen in der Datei **`BUGGY.HS`** auf dem Laufwerk, von dem
das Programm geladen wurde. Namen haben bis zu 8 Zeichen. Neben den Punkten steht als
Schild der erreichte Abschnitt; bei gleichen Punkten liegt der höhere Abschnitt vorn.
Einträge aus älteren Fassungen haben keinen Abschnitt („-“).
- Mit der Tastatur tippt man den Namen einfach.
- Mit dem Joystick wählt man mit hoch/runter das Zeichen und mit links/rechts die
  Stelle. Feuer auf einer Leerstelle und noch einmal Feuer beenden die Eingabe.

Lässt sich die Datei nicht schreiben, gilt die Liste nur bis zum Programmende.

## Für Entwickler und Tester

| Schalter | Wirkung |
|---|---|
| `-I` | Entwickler-Info oben rechts: Farbe/SW, CPU, Bildtakt (`60HZ`, `TIMER` oder `SCHLEIFE`), Eingabe, Leistung |
| `-A[n]` | Autopilot (mit n nur für die ersten n Takte) |
| `-F<n>` | nach n Takten (1/50 s) beenden |
| `-T` | mit dem Titelbild beginnen (sonst starten `-A`/`-F` das Spiel direkt) |
| `-L<n>` | im Abschnitt n beginnen. Das ist ein Testspiel und kommt nicht in die Bestenliste. |
| `-U` | unverwundbar. Das ist ein Testspiel und kommt nicht in die Bestenliste. |
| `-P` | Zeitmessung je Bildabschnitt mit dem FPGA-Timer (nur FPGA-GDP) |
| `-B` | Messlauf: Kosten von Linien, Zeichen und Löschen |
| `-H<n>` | Bildrate n (50/60) vorgeben statt messen |
| `-R` / `-O` | Gegner verdecken die Berge erzwingen bzw. abschalten |
| `-V` | VSync nicht nutzen (Ersatztakt über den FPGA-Timer testen) |
| `-W` / `-K` | originale GDP: letztes Bild radieren statt die Seite zu löschen (`-W` erzwingt es, auch mit FPGA-GDP; `-K` löscht mit abgeschaltetem Bild, flackert). Eingebaut mit `REC=1`. |
| `-X` | jeden Startschritt auf der Konsole melden (Fehlersuche) |
| `-N<n>` | originale GDP: fester Bildtakt, jedes Bild steht n VSyncs, die Spiellogik rechnet n Schritte je Bild – so behält das Spiel auf langsameren Rechnern sein Tempo. Wird automatisch gewählt (steigt nur); `-N` gibt n vor. Die 68008-Fassung (`cpu1`) nimmt ohne Angabe 3 (spielt sich dort am ruhigsten), `-N0` schaltet auf automatisch. Eingebaut mit `REC=1`. |

Am Ende nennt das Programm die Punkte und den erreichten Abschnitt. Mit `-I`, `-P` und
bei Testläufen (`-A`, `-F`, `-X`) folgt die ganze Endmeldung: Statistik, Laufzeit,
Bildtakt und gemessene Leistung. Beispiel für einen Test ohne Eingaben:
`BUGGY -M -S -A -F2500`.

Weitere Programme:
- `IOETEST.68K` (`make ioetest`) zeigt die IOE-Ports an, um die Joystick-Belegung zu
  ermitteln.
- `FORMEN.68K` (`make formen`) ist ein Probebild aller Gegnerformen.

## Bauen

Man braucht Andis GCC-Toolchain für m68k-elf (gcc 6.3.0, binutils 2.34, newlib 3.3.0)
mit `nkc_common` und `libnkc.a`, siehe nkcforum.de, Forum „Crosscompiler“.

```
make                      # CPU=2 -> build/cpu2/buggy.68k
make CPU=1                # 68008 / Emulator
make CPU=2 REC=1          # 68000 mit originaler GDP -> build/cpu2r
make TOOLCHAIN=/pfad/zu/m68k-gcc
make transfer PORT=/dev/ttyUSB1   # bauen und seriell übertragen, siehe unten
make sim                  # Spiellogik ohne Grafik auf dem PC (tools/sim)
make music                # music/theme.txt -> music/theme.vgm
make MUSIC=andere.vgm     # andere AY-VGM als Spielmusik
```

`make transfer` benutzt Andis RS232-Up/Downloader aus
[Andis NKC-Repository](https://github.com/avg67/nkc), `SW/Python_dl/`: `dl.py` nach
`tools/dl.py` legen (gehört nicht zu diesem Projekt) und vorher auf dem NKC `rs232d`
starten (115200 Baud mit der FPGA-GDP, sonst höchstens 19200; Ende mit `x`). Die Datei
landet im aktuellen Laufwerk.

Aufbau der Quellen:

| Datei | Inhalt |
|---|---|
| `src/main.c` | Ablauf |
| `src/game.c` | Spiellogik |
| `src/gfx.c` | Grafik mit Rollen statt fester Farben, Doppelpufferung |
| `src/gdp.c` | GDP-Befehle |
| `src/shapes.c` | Gegnerformen |
| `src/sound.c` | AY-Player |
| `src/input.c` | Tastatur und Joystick |
| `src/hiscore.c` | Bestenliste |

## Lizenz

Mondbuggy ist freie Software: Man darf es unter den Bedingungen der **GNU General
Public License**, Version 3 oder (nach Wahl) jeder späteren Version, weitergeben und
verändern. Den Wortlaut enthält [LICENSE](LICENSE). Das gilt auch für die Musik
(`music/`).

Das fertige Programm enthält Teile von Andis `nkc_common` (`crt0`, `libnkc.a`) aus
seinem [NKC-Repository](https://github.com/avg67/nkc), das ebenfalls unter der GPLv3
steht, sowie Bibliotheken der Toolchain (newlib, libgcc) unter deren eigenen Lizenzen.

## Dank

- **Andreas Voggeneder** (*Andi*, avg67) für den NKC im FPGA, die Farb-GDP, die
  Toolchain, `nkc_common` und den Up/Downloader – und fürs Testen.
- **Martin Merck** für den Emulator 68k-NKCEmu, mit GDP-Emulation von Torsten Evers.
- **smed** für `xmas.c`, unsere Vorlage für den direkten GDP-Zugriff und die
  Seitenumschaltung, und für die Bestätigung, dass man auf der originalen GDP bewegte
  Objekte radiert statt die Seite zu löschen.
- Dem **nkcforum.de** für Unterlagen, Software und Austausch.
