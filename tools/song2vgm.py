#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Torsten Bülck und Claude
"""song2vgm.py – einfache Textnotation -> VGM für den AY-3-8910 (NKC-Soundkarte, 2 MHz).

Aufruf:  song2vgm.py music/theme.txt music/theme.vgm

Notation (eine Anweisung je Zeile; '#' am Zeilenanfang oder nach Leerzeichen = Kommentar):

  titel   <Text>                Metadaten für den GD3-Tag
  autor   <Text>
  tempo   <n>                   Bilder (1/50 s) je Sechzehntel
  takt    <n>                   Sechzehntel je Takt (Prüfung der Taktsummen)
  wiederholung <n>              Takt (ab 1), ab dem nach dem Ende wiederholt wird
  instr   <name> <v1> <v2> ...  Lautstärkeverlauf je Bild (0..15), letzter Wert bleibt
  kanal   <A|B> <instr>         Instrument für Kanal A bzw. B
  def     <name> <tokens...>    Baustein, Aufruf mit $name
  ===     <Bezeichnung>         neuer Takt
  A|B|C   <tokens...>           Inhalt des Kanals in diesem Takt (fehlt = Pause)

Tokens:  Note:Dauer   z. B. C5:2  F#4:4  Bb3:1     (Dauer in Sechzehnteln)
         R:Dauer      Pause
         ~:Dauer      vorherigen Ton halten (kein Neuanschlag)
Kanal C ist das Schlagzeug: K (Kick), S (Snare), H (Hi-Hat), R – ebenfalls mit :Dauer.
"""
import re
import struct
import sys

AY_CLOCK = 2_000_000
SAMPLES_PER_FRAME = 882          # 44100 / 50
NOTE_INDEX = {'C': 0, 'D': 2, 'E': 4, 'F': 5, 'G': 7, 'A': 9, 'B': 11}


def die(msg, line=None):
    sys.exit(f"song2vgm: {'Zeile %d: ' % line if line else ''}{msg}")


def midi(note, line):
    try:
        n = NOTE_INDEX[note[0].upper()]
        rest = note[1:]
        if rest[:1] == '#':
            n += 1
            rest = rest[1:]
        elif rest[:1] == 'b':
            n -= 1
            rest = rest[1:]
        return 12 * (int(rest) + 1) + n
    except (KeyError, ValueError, IndexError):
        die(f"unbekannte Note {note!r}", line)


def tone_period(m):
    f = 440.0 * 2 ** ((m - 69) / 12)
    return max(1, min(4095, round(AY_CLOCK / (16 * f))))


def period_hz(hz):
    return max(1, min(4095, round(AY_CLOCK / (16 * hz))))


# Schlagzeug: Bild für Bild (Tonfrequenz Hz oder 0, Rauschperiode oder 0, Lautstärke)
DRUMS = {
    'K': [(150, 0, 15), (110, 0, 14), (85, 0, 11), (65, 0, 7), (50, 0, 3)],
    'S': [(180, 6, 14), (0, 7, 12), (0, 8, 9), (0, 9, 6), (0, 10, 3)],
    'H': [(0, 1, 9), (0, 1, 5), (0, 1, 2)],
}


class Song:
    def __init__(self):
        self.title = 'Ohne Titel'
        self.author = ''
        self.tempo = 5
        self.bar_len = 16
        self.loop_bar = 1
        self.instr = {}
        self.chan_instr = {}
        self.defs = {}
        self.bars = []           # [(label, {kanal: [(token, dauer, zeile)]})]


def parse(path):
    s = Song()
    with open(path, encoding='utf-8') as f:
        lines = f.readlines()
    for no, raw in enumerate(lines, 1):
        line = re.sub(r'(^|\s)#.*', '', raw).strip()   # '#' in F#4 ist kein Kommentar
        if not line:
            continue
        word, _, rest = line.partition(' ')
        rest = rest.strip()
        if word == 'titel':
            s.title = rest
        elif word == 'autor':
            s.author = rest
        elif word == 'tempo':
            s.tempo = int(rest)
        elif word == 'takt':
            s.bar_len = int(rest)
        elif word == 'wiederholung':
            s.loop_bar = int(rest)
        elif word == 'instr':
            name, *vals = rest.split()
            s.instr[name] = [int(v) for v in vals]
        elif word == 'kanal':
            ch, name = rest.split()
            s.chan_instr[ch] = name
        elif word == 'def':
            name, _, toks = rest.partition(' ')
            s.defs[name] = toks.split()
        elif word == '===':
            s.bars.append((rest, {}))
        elif word in ('A', 'B', 'C'):
            if not s.bars:
                die("Kanalzeile vor dem ersten '==='", no)
            toks = []
            for t in rest.split():
                if t.startswith('$'):
                    if t[1:] not in s.defs:
                        die(f"unbekannter Baustein {t}", no)
                    toks += s.defs[t[1:]]
                else:
                    toks.append(t)
            events = []
            for t in toks:
                name, sep, dur = t.partition(':')
                if not sep:
                    die(f"Token ohne Dauer: {t!r}", no)
                events.append((name, int(dur), no))
            total = sum(d for _, d, _ in events)
            if total != s.bar_len:
                die(f"Kanal {word} im Takt '{s.bars[-1][0]}' hat {total} statt {s.bar_len} Sechzehntel", no)
            s.bars[-1][1][word] = events
        else:
            die(f"unbekannte Anweisung {word!r}", no)
    for ch in ('A', 'B'):
        if s.chan_instr.get(ch) not in s.instr:
            die(f"Kanal {ch} hat kein gültiges Instrument")
    if not 1 <= s.loop_bar <= len(s.bars):
        die("wiederholung liegt außerhalb des Stücks")
    return s


def render(s):
    """Liefert eine Liste von Registerständen (14 Register) je Bild und das Loop-Bild."""
    fpb = s.tempo * s.bar_len                 # Bilder je Takt
    nframes = fpb * len(s.bars)
    # je Kanal: Liste (Tonperiode oder 0, Rauschperiode oder 0, Lautstärke) je Bild
    chans = {}
    for ch in ('A', 'B'):
        env = s.instr[s.chan_instr[ch]]
        out = [(0, 0, 0)] * nframes
        events = []
        for b, (_, content) in enumerate(s.bars):
            t = b * fpb
            for name, dur, no in content.get(ch, [('R', s.bar_len, 0)]):
                events.append((t, dur * s.tempo, name, no))
                t += dur * s.tempo
        period, start = 0, 0
        for i, (t, length, name, no) in enumerate(events):
            if name == 'R':
                period = 0
                continue
            if name != '~':
                period, start = tone_period(midi(name, no)), t
            elif period == 0:
                continue
            nxt = events[i + 1][2] if i + 1 < len(events) else 'R'
            for k in range(length):
                age = t + k - start
                vol = env[min(age, len(env) - 1)]
                if k == length - 1 and nxt not in ('~',):
                    vol = 0                    # kurze Lücke vor dem nächsten Anschlag
                out[t + k] = (period, 0, vol)
        chans[ch] = out
    # Schlagzeug
    out = [(0, 0, 0)] * nframes
    for b, (_, content) in enumerate(s.bars):
        t = b * fpb
        for name, dur, no in content.get('C', [('R', s.bar_len, 0)]):
            if name != 'R':
                if name not in DRUMS:
                    die(f"unbekanntes Schlagzeug {name!r}", no)
                for k, (hz, noise, vol) in enumerate(DRUMS[name][:dur * s.tempo]):
                    out[t + k] = (period_hz(hz) if hz else 0, noise, vol)
            t += dur * s.tempo
    chans['C'] = out

    frames = []
    for f in range(nframes):
        r = [0] * 14
        mixer = 0
        noise = 0
        for i, ch in enumerate(('A', 'B', 'C')):
            tp, npd, vol = chans[ch][f]
            r[2 * i] = tp & 0xFF
            r[2 * i + 1] = tp >> 8
            r[8 + i] = vol
            if not tp:
                mixer |= 1 << i               # Ton aus
            if npd:
                noise = npd
            else:
                mixer |= 1 << (3 + i)         # Rauschen aus
        r[6] = noise
        r[7] = mixer
        frames.append(r)
    return frames, (s.loop_bar - 1) * fpb


def write_vgm(s, frames, loop_frame, path):
    data = bytearray()
    state = [None] * 14
    loop_offset = None
    for f, regs in enumerate(frames):
        if f == loop_frame:
            loop_offset = len(data)
            state = [None] * 14                # am Loop-Punkt alle Register schreiben
        for reg in range(14):
            if regs[reg] != state[reg]:
                data += bytes((0xA0, reg, regs[reg]))
                state[reg] = regs[reg]
        data.append(0x63)                      # 1/50 s warten
    data.append(0x66)

    def utf16(t):
        return t.encode('utf-16-le') + b'\0\0'
    fields = [s.title, '', 'Mondbuggy', '', 'NDR-Klein-Computer (AY-3-8910)', '',
              s.author, '', '2026', 'song2vgm.py', 'Eigenes Stück für das Projekt Mondbuggy']
    gd3body = b''.join(utf16(t) for t in fields)
    gd3 = b'Gd3 ' + struct.pack('<II', 0x100, len(gd3body)) + gd3body

    header = bytearray(0x100)
    data_start = 0x100
    gd3_start = data_start + len(data)
    total = len(frames) * SAMPLES_PER_FRAME
    header[0:4] = b'Vgm '
    struct.pack_into('<I', header, 0x04, gd3_start + len(gd3) - 4)
    struct.pack_into('<I', header, 0x08, 0x151)
    struct.pack_into('<I', header, 0x14, gd3_start - 0x14)
    struct.pack_into('<I', header, 0x18, total)
    struct.pack_into('<I', header, 0x1C, data_start + loop_offset - 0x1C)
    struct.pack_into('<I', header, 0x20, total - loop_frame * SAMPLES_PER_FRAME)
    struct.pack_into('<I', header, 0x24, 50)
    struct.pack_into('<I', header, 0x34, data_start - 0x34)
    struct.pack_into('<I', header, 0x74, AY_CLOCK)
    header[0x78] = 0x00                        # AY8910
    header[0x79] = 0x01                        # Legacy Output
    with open(path, 'wb') as f:
        f.write(header + data + gd3)
    return len(header) + len(data) + len(gd3)


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 1
    s = parse(argv[1])
    frames, loop_frame = render(s)
    size = write_vgm(s, frames, loop_frame, argv[2])
    print(f"{argv[2]}: {len(s.bars)} Takte, {len(frames) / 50:.1f} s, "
          f"Wiederholung ab {loop_frame / 50:.1f} s, {size} Byte")
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
