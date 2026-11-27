#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Torsten Bülck und Claude
"""vgm2c.py – AY-3-8910-VGM in eine kompakte Bildliste für src/sound.c umsetzen.

Aufruf:  vgm2c.py EINGABE.vgm AUSGABE.c

Damit lässt sich die Spielmusik austauschen: jede VGM mit AY-8910-Befehlen (0xA0)
funktioniert. Andere Chips werden mit Warnung übersprungen.

- Die Zeit wird auf Bilder (1/50 s = 882 Samples) gerastert; das passt zu Musik, die
  wie üblich bildweise geschrieben wurde.
- Hat die VGM einen anderen AY-Takt als die NKC-Soundkarte (2 MHz), werden Ton-,
  Rausch- und Hüllkurvenperioden umgerechnet, damit die Tonhöhe stimmt.
- Der Loop-Punkt der VGM wird übernommen. Vor dem Rücksprung werden alle Register
  auf den Stand am Loop-Punkt gebracht.

Ausgabeformat (Bytefolge music_data[]):
  0x00..0x0D, Wert   Register schreiben
  0x80 + n           n Bilder (1..127) warten
  0xFE               Rücksprung zu music_data[music_loop]
  0xFF               Ende (ohne Loop)
"""
import struct
import sys

NKC_AY_CLOCK = 2_000_000
SPF = 882

# Operandenlängen anderer VGM-Befehle zum Überspringen
def other_len(c):
    if 0x30 <= c <= 0x3F: return 1
    if 0x40 <= c <= 0x4E: return 2
    if c in (0x4F, 0x50): return 1
    if 0x51 <= c <= 0x5F: return 2
    if 0xA1 <= c <= 0xBF: return 2
    if 0xC0 <= c <= 0xDF: return 3
    if 0xE0 <= c <= 0xFF: return 4
    return None


def die(msg):
    sys.exit(f"vgm2c: {msg}")


def parse(path):
    d = open(path, 'rb').read()
    if d[:4] != b'Vgm ':
        die(f"{path}: keine VGM-Datei")
    ver = struct.unpack_from('<I', d, 0x08)[0]
    data_ofs = 0x40
    if ver >= 0x150:
        rel = struct.unpack_from('<I', d, 0x34)[0]
        if rel:
            data_ofs = 0x34 + rel
    clock = struct.unpack_from('<I', d, 0x74)[0] & 0x3FFFFFFF if ver >= 0x151 and len(d) > 0x78 else 0
    if not clock:
        die(f"{path}: kein AY-8910 im Header (Version {ver:#x})")
    loop_rel = struct.unpack_from('<I', d, 0x1C)[0]
    loop_pos = 0x1C + loop_rel if loop_rel else None

    events = []          # (sample, reg, wert)
    t = 0
    loop_sample = None
    i = data_ofs
    skipped = set()
    while i < len(d):
        if loop_pos is not None and i == loop_pos:
            loop_sample = t
        c = d[i]
        if c == 0xA0:
            reg, val = d[i + 1], d[i + 2]
            if reg & 0x80:
                skipped.add('zweiter AY')
            elif reg <= 13:
                events.append((t, reg, val))
            i += 3
        elif c == 0x61:
            t += struct.unpack_from('<H', d, i + 1)[0]; i += 3
        elif c == 0x62:
            t += 735; i += 1
        elif c == 0x63:
            t += 882; i += 1
        elif 0x70 <= c <= 0x7F:
            t += (c & 0x0F) + 1; i += 1
        elif 0x80 <= c <= 0x8F:
            t += c & 0x0F; i += 1
        elif c == 0x66:
            break
        elif c == 0x67:
            size = struct.unpack_from('<I', d, i + 3)[0]
            i += 7 + size
        else:
            n = other_len(c)
            if n is None:
                die(f"unbekannter VGM-Befehl {c:#04x} bei {i:#x}")
            skipped.add(f"Befehl {c:#04x}")
            i += 1 + n
    for s in sorted(skipped):
        print(f"vgm2c: Warnung: übersprungen: {s}", file=sys.stderr)
    return events, t, loop_sample, clock


def to_frames(events, total, loop_sample, clock):
    """Registerstand je Bild; Perioden auf den NKC-Takt umrechnen."""
    nframes = max(1, -(-total // SPF))
    scale = NKC_AY_CLOCK / clock
    raw = [0] * 14               # Registerwerte laut VGM
    raw[7] = 0x3F
    frames = []
    ei = 0
    reg13_writes = set()
    for f in range(nframes):
        while ei < len(events) and events[ei][0] < (f + 1) * SPF:
            _, reg, val = events[ei]
            raw[reg] = val
            if reg == 13:
                reg13_writes.add(f)
            ei += 1
        r = list(raw)
        if scale != 1.0:
            for ch in range(3):
                p = raw[2 * ch] | (raw[2 * ch + 1] & 0x0F) << 8
                p = max(1, min(4095, round(p * scale))) if p else 0
                r[2 * ch], r[2 * ch + 1] = p & 0xFF, p >> 8
            n = raw[6] & 0x1F
            r[6] = max(1, min(31, round(n * scale))) if n else 0
            e = raw[11] | raw[12] << 8
            e = max(1, min(65535, round(e * scale))) if e else 0
            r[11], r[12] = e & 0xFF, e >> 8
        r[7] &= 0x3F             # IO-Ports A/B als Eingang lassen
        frames.append(r)
    loop_frame = None if loop_sample is None else min(nframes - 1, round(loop_sample / SPF))
    return frames, loop_frame, reg13_writes


def serialize(frames, loop_frame, reg13_writes):
    out = bytearray()
    state = [None] * 14
    loop_ofs = None
    pending = 0                  # noch auszugebende Wartebilder

    def flush():
        nonlocal pending
        while pending:
            n = min(pending, 127)
            out.append(0x80 + n)
            pending -= n

    loop_state = None
    for f, r in enumerate(frames):
        if f == loop_frame:
            flush()
            loop_ofs = len(out)
            loop_state = list(r)
        writes = [(reg, r[reg]) for reg in range(14)
                  if reg != 13 and r[reg] != state[reg]]
        if f in reg13_writes:
            writes.append((13, r[13]))
        if writes:
            flush()
            for reg, val in writes:
                out += bytes((reg, val))
                state[reg] = val
        pending += 1
    # vor dem Rücksprung den Registerstand des Loop-Punkts herstellen
    if loop_ofs is not None:
        flush()
        for reg in range(13):
            if loop_state[reg] != state[reg]:
                out += bytes((reg, loop_state[reg]))
        out.append(0xFE)
    else:
        flush()
        out.append(0xFF)
    return out, loop_ofs or 0


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 1
    events, total, loop_sample, clock = parse(argv[1])
    frames, loop_frame, r13 = to_frames(events, total, loop_sample, clock)
    data, loop_ofs = serialize(frames, loop_frame, r13)
    with open(argv[2], 'w') as f:
        f.write(f"/* Erzeugt von tools/vgm2c.py aus {argv[1]} – nicht von Hand ändern. */\n")
        f.write(f"/* {len(frames)} Bilder ({len(frames) / 50:.1f} s), AY-Takt der Quelle {clock} Hz, "
                f"Loop {'ab Bild %d' % loop_frame if loop_frame is not None else 'keiner'} */\n")
        f.write("#include <stdint.h>\n\n")
        f.write(f"const uint16_t music_loop = {loop_ofs};\n")
        f.write(f"const uint16_t music_size = {len(data)};\n")
        f.write("const uint8_t music_data[] = {\n")
        for k in range(0, len(data), 16):
            f.write("    " + ", ".join(f"0x{b:02x}" for b in data[k:k + 16]) + ",\n")
        f.write("};\n")
    print(f"{argv[2]}: {len(data)} Byte, {len(frames)} Bilder, "
          f"Loop {loop_frame if loop_frame is not None else '-'}, Quelltakt {clock} Hz")
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
