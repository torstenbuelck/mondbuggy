# Mondbuggy

An action game for the **NDR-Klein-Computer (NKC)** with a 68000 running JADOS. You
drive a moon buggy across a lunar landscape, jump over craters and rocks, and fire
forward and upward at the same time. Saucers, spinners, hunters and motherships attack
from above, and an enemy buggy tries to ram you from behind. The idea goes back to
the arcade classic *Moon Patrol* (Irem, 1982); graphics, enemies, track and music are
original work. The game's on-screen texts are in German.

(C) 2026 Torsten Bülck and Claude – *tuti* on [nkcforum.de](https://nkcforum.de)

*Deutsche Fassung: [LIESMICH.md](LIESMICH.md)*

| | |
|---|---|
| ![Title screen](docs/screenshots/title.png) | ![Flagship firing a rocket](docs/screenshots/flagship.png) |
| Title screen | Section 4: the flagship fires a rocket |
| ![Jumping over the enemy buggy](docs/screenshots/rammer.png) | ![Black and white](docs/screenshots/mono.png) |
| Section 6: jumping over the ramming enemy buggy | The same game in black and white (original GDP) |

Screenshots from the emulator of Andi's Tang Nano NKC. Demo video:
[youtu.be/QFtpQ30_fPA](https://youtu.be/QFtpQ30_fPA)

## Requirements

- NKC with a **68000** running **JADOS** (3.50) and Grundprogramm 7.10
- **GDP64HS/GDP64K** or the **FPGA GDP** (e.g. Andi's NKC on the Tang Nano 20K). With
  the FPGA GDP's colour extension the game runs in colour, otherwise in black and
  white. It is fully playable either way.
- Optional: AY-3-8910 sound card (music and effects), IOE with joystick, real-time
  clock (used to measure the frame rate)

The game draws flicker-free using two video pages and is synchronised to the GDP's
VSync. Game logic and music run at 50 ticks per second internally; movement stays
smooth on the Tang Nano's 60 Hz GDP as well.

## Which binary for which machine?

| Machine | Binary |
|---|---|
| 68000 CPU card with FPGA GDP, Tang Nano (68000, 68000 FAST, **including 68020**) | `make` → `build/cpu2/buggy.68k` |
| 68000 CPU card with original GDP64 (EF9366) | `make CPU=2 REC=1` → `build/cpu2r/buggy.68k` |
| 68008 (and the 68k-NKCEmu emulator) | `make CPU=1` → `build/cpu1/buggy.68k` |
| a real 68020 in hardware | `make CPU=4` → `build/cpu4/buggy.68k` |

Ready-made programs are attached to the
[releases](https://github.com/torstenbuelck/mondbuggy/releases): a zip file with the
folders `cpu2`, `cpu2r` and `cpu1`, each containing a `BUGGY.68K`.

The Tang Nano's 68020 build decodes I/O addresses like the 68000, so the normal
binary (`CPU=2`) is the right one there. `CPU=4` is only for a real 68020 card and has
not been tried on hardware yet.

On a real 68008 with original GDP (`build/cpu1/buggy.68k`) the game runs flicker-free
and at the right speed, but noticeably less smoothly: each picture stays for three to
four vertical syncs (a little over 12 pictures per second, fixed frame rate see below).
As on the 68000 it starts without music. Tested on a real 68008 with original GDP.

An FPGA GDP (e.g. a Tang Nano used as a GDP card in a real NKC) is recognised through
the operating system's setting: DIL switch 6 (0x40) on the KEY card must be on. Otherwise
the game treats it like an original GDP.

On an original GDP64 (EF9366, black and white) use `build/cpu2r/buggy.68k`. The EF9366
draws much more slowly and cannot clear the hidden page without blanking the picture, so
the game erases the previous picture line by line instead. On a 68000 each picture
stays for two vertical syncs (25 pictures per second); the game itself keeps its normal
speed. The music does not sound clean there, so the game starts without it; `M`
switches it on. Tested on a real 68000 with original GDP, with and
without a real-time clock card.

On fast machines (e.g. Tang Nano 68000 FAST or 68020) the game measures the available
computing power at startup. From 1.5 times the speed of a 10 MHz 68000 on, enemies
hide the mountains behind them. The same applies to a 10 MHz 68000 if the GDP-FPGA
clears a page in 3.2 ms or less (e.g. older GDP-FPGA cards with SRAM). Otherwise
enemies are drawn transparent.

## Usage

```
BUGGY [-C | -M] [-S] [-J | -JN | -JA]
```

| Option | Effect |
|---|---|
| `-C` | colour |
| `-M` | black and white, without probing the colour registers. **Recommended on an original GDP.** |
| *(none)* | The game looks for the colour GDP and asks: `F` colour, `S` black and white, Return accepts the suggestion |
| `-S` | start without music (`M` toggles it during the game; on an original GDP the music starts switched off anyway) |
| `-J` | joystick on IOE port A, layout of the author's IOE (bits 0–4: left, right, up, down, fire) |
| `-JN` | joystick, layout as in the NKC book and the emulator (right, left, up, down, fire) |
| `-JA` | joystick, Atari layout (up, down, left, right, fire) |

When starting with a joystick, leave the stick centred so the game can read its rest
position. Options are case-insensitive.

## Controls

| | Keyboard | Joystick |
|---|---|---|
| faster | cursor right, `D` | right |
| slower | cursor left, `A` | left |
| jump | cursor up, `W`, space | up |
| fire (forward and upward at once) | Return, `F` | fire button |
| pause (with key help) | `P` | |
| music on/off | `M` | |
| quit | `ESC` | |

When released, the buggy glides back to normal speed. Braking moves it to the left of
the screen, accelerating moves it to the right.

## How the game goes

After starting, the **title screen** appears. It is followed by a **demo** (the
autopilot plays), the **high score table** and the credits page. Fire or jump starts a
game at any time.

The track is divided into **sections** of about one minute. At the end of each
section there is a **sign** in the ground. Reaching it earns a bonus, and after a
crash you continue from the last sign. A section looks exactly the same as it did the
first time. The bar at the very bottom shows your progress through the current
section.

| Section | Enemies |
|---|---|
| 1 | saucers: drop bombs straight down |
| 2 | spinners: throw bombs diagonally towards the buggy |
| 3 | hunters: fire rockets after a warning (flashing light) |
| 4 | a mothership, then flagships: bombs and rockets, very tough |
| 5–7 | as 2–4, plus the **enemy buggy**: it creeps up from behind, flashes a warning and rams. Only a jump saves you. |
| 8 on | rounds: sections 5–7 repeat, each round a little faster |

Bombs blast craters into the track, even into rocks. Bombs and rockets can be shot
down with either shot; the horizontal shot only catches bombs just before they land.

### Scoring

| | Points |
|---|---|
| crater or rock passed | 50 |
| rock hit (the large one takes two hits) | 100 each |
| bomb shot down | 50 |
| rocket shot down | 100 |
| saucer / spinner / hunter | 200 / 250 / 300 |
| mothership (5 hits) / flagship (16 hits) | 500 / 1000 |
| enemy buggy | 400 |
| section completed (without crashing) | 1000 (2000) |

You start with 3 lives and get an extra life every 10000 points (up to 9).

### High scores

The ten best games are stored in the file **`BUGGY.HS`** on the drive the program was
loaded from. Names have up to 8 characters. Next to the score, a sign shows the section
reached; with equal scores the higher section ranks first. Entries from older versions
have no section ("-").
- With the keyboard, simply type the name.
- With the joystick, up/down selects the character and left/right moves to the next
  position. Fire on an empty position, then fire again, finishes the entry.

If the file cannot be written, the table is kept only until the program ends.

## For developers and testers

| Option | Effect |
|---|---|
| `-I` | developer info at the top right: colour/mono, CPU, frame timing (`60HZ`, `TIMER` or `SCHLEIFE`), input, measured performance |
| `-A[n]` | autopilot (for the first n ticks only, if n is given) |
| `-F<n>` | quit after n ticks (1/50 s) |
| `-T` | start with the title screen (otherwise `-A`/`-F` start the game directly) |
| `-L<n>` | start in section n. This is a test game and does not enter the high score table. |
| `-U` | invulnerable. This is a test game and does not enter the high score table. |
| `-P` | per-frame timing profile using the FPGA timer (FPGA GDP only) |
| `-B` | benchmark: cost of lines, characters and page clearing |
| `-H<n>` | assume frame rate n (50/60) instead of measuring it |
| `-R` / `-O` | force or disable enemies hiding the mountains |
| `-V` | ignore VSync (tests the fallback frame timing via the FPGA timer) |
| `-W` / `-K` | original GDP: erase the last picture instead of clearing the page (`-W` forces it, also on the FPGA GDP; `-K` clears with the picture switched off, flickers). Built in with `REC=1`. |
| `-X` | report each start-up step on the console (troubleshooting) |
| `-N<n>` | original GDP: fixed frame rate, each picture stays n vertical syncs and the game logic runs n steps per picture, so the game keeps its speed on slower machines. Chosen automatically (only goes up); `-N` sets it. The 68008 version (`cpu1`) uses 3 by default (smoothest to play there), `-N0` switches to automatic. Built in with `REC=1`. |

When the program ends, it prints the score and the section reached. With `-I`, `-P`
and in test runs (`-A`, `-F`, `-X`) the full report follows: statistics, run time,
frame timing and measured performance. Example of a test without any input:
`BUGGY -M -S -A -F2500`.

Additional programs:
- `IOETEST.68K` (`make ioetest`) shows the IOE ports, to find out a joystick's layout.
- `FORMEN.68K` (`make formen`) is a test picture of all enemy shapes.

## Building

You need Andi's GCC toolchain for m68k-elf (gcc 6.3.0, binutils 2.34, newlib 3.3.0)
with `nkc_common` and `libnkc.a`; see nkcforum.de, forum "Crosscompiler".

```
make                      # CPU=2 -> build/cpu2/buggy.68k
make CPU=1                # 68008 / emulator
make CPU=2 REC=1          # 68000 with original GDP -> build/cpu2r
make TOOLCHAIN=/path/to/m68k-gcc
make transfer PORT=/dev/ttyUSB1   # build and upload serially, see below
make sim                  # game logic without graphics on the PC (tools/sim)
make music                # music/theme.txt -> music/theme.vgm
make MUSIC=other.vgm      # use another AY VGM as game music
```

`make transfer` uses Andi's RS232 up/downloader from
[Andi's NKC repository](https://github.com/avg67/nkc), `SW/Python_dl/`: put `dl.py` at
`tools/dl.py` (it is not part of this project) and start `rs232d` on the NKC first
(115200 baud with the FPGA GDP, otherwise at most 19200; quit with `x`). The file
lands in the current drive.

Source layout (comments are in German):

| File | Contents |
|---|---|
| `src/main.c` | program flow |
| `src/game.c` | game logic |
| `src/gfx.c` | graphics with roles instead of fixed colours, double buffering |
| `src/gdp.c` | GDP commands |
| `src/shapes.c` | enemy shapes |
| `src/sound.c` | AY player |
| `src/input.c` | keyboard and joystick |
| `src/hiscore.c` | high score table |

## License

Mondbuggy is free software: you can redistribute it and/or modify it under the terms
of the **GNU General Public License**, version 3 or (at your option) any later
version. See [LICENSE](LICENSE) for the full text. This includes the music (`music/`).

The finished program contains parts of Andi's `nkc_common` (`crt0`, `libnkc.a`) from
his [NKC repository](https://github.com/avg67/nkc), which is also licensed under the
GPLv3, as well as toolchain libraries (newlib, libgcc) under their own licenses.

## Thanks

- **Andreas Voggeneder** (*Andi*, avg67) for the NKC on FPGA, the colour GDP, the toolchain, `nkc_common`
  and the up/downloader – and for testing.
- **Martin Merck** for the 68k-NKCEmu emulator, with GDP emulation by Torsten Evers.
- **smed** for `xmas.c`, our template for direct GDP access and page flipping, and for
  confirming that on an original GDP you erase moving objects instead of clearing the
  page.
- **nkcforum.de** for documentation, software and discussion.
