#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Torsten Bülck und Claude
# video.sh – Video der Vorführung im Tang-Nano-Emulator (Farbe, ruckelfrei) aufnehmen.
#
#   tools/video.sh [-o DATEI.mp4] [-p 'PARAMETER'] [-H BUGGY.HS] [-s 2|4]
#
#   -o  Ausgabe (Standard ~/Videos/mondbuggy-demo-1024x768.mp4 bzw. -2048x1536)
#   -p  Parameter für BUGGY (Standard '-c'); das Programm muss in der Schleife
#       Titel – LOS GEHT'S – Demo – Bestenliste – Spielangaben bleiben (kein -a/-f/-l)
#   -H  diese Bestenliste auf die Diskette legen (sonst ohne → Startliste)
#   -s  Vergrößerung: 2 = 1024×768 (Standard), 4 = 2048×1536 (4:3, ohne Unschärfe)
#
# Ergebnis: Spielangaben (Copyright) → Titel → LOS GEHT'S → Demo → Bestenliste.
#
# Statt den Bildschirm abzufilmen, schreibt der Emulator bei jeder Seitenumschaltung
# genau ein Bild (ffmpeg, FFV1) und protokolliert die AY-Register je Bild; tools/ay2wav
# rechnet daraus den Ton. Ein Bild = 1/50 s, Hänger des Emulators fallen dadurch heraus
# und Bild und Ton passen bildgenau. Voraussetzung: Andis Tang-Nano-Emulator mit dem
# Mitschnitt-Patch ~/Developer/toolchains/68k-nkcemu-tang-capture.patch
# (Umgebungsvariable NKCEMU_CAPTURE). Der Desktop wird für das Emulatorfenster gebraucht.
set -euo pipefail

cd "$(dirname "$0")/.."
TC=$HOME/Developer/toolchains
EMU_SRC=${NKCEMU_SRC:-$TC/68k-NKCEmu-tang}
export NKCEMU_BIN=${NKCEMU_BIN:-$EMU_SRC/build/68k-nkcemu}
export NKCEMU_RUN=${NKCEMU_RUN:-$TC/68k-NKCEmu-extra/tang}
SYS=$NKCEMU_RUN/disks/jadossys68000.raw
DISK=$NKCEMU_RUN/disks/buggy_tang.img
JIMG=${JADOSIMG:-$HOME/Developer/NKC/jadosimg/jadosimg.py}
W=build/video

OUT= PARAMS=-c HS= SCALE=2
while getopts "o:p:H:s:" opt; do
	case $opt in
	o) OUT=$OPTARG ;;
	p) PARAMS=$OPTARG ;;
	H) HS=$OPTARG ;;
	s) SCALE=$OPTARG ;;
	*) sed -n '4,15p' "$0"; exit 1 ;;
	esac
done
case $SCALE in 2|4) ;; *) echo "-s nur 2 oder 4" >&2; exit 1 ;; esac
VW=$((512 * SCALE)) VH=$((384 * SCALE))
OUT=${OUT:-$HOME/Videos/mondbuggy-demo-${VW}x${VH}.mp4}

grep -q NKCEMU_CAPTURE "$NKCEMU_BIN" 2>/dev/null ||
	{ echo "Emulator ohne Mitschnitt: $NKCEMU_BIN (Patch siehe Kopf)" >&2; exit 1; }
pgrep -x 68k-nkcemu >/dev/null && { echo "Emulator läuft schon – erst beenden" >&2; exit 1; }

mkdir -p "$W"
make -s
[ "$W/ay2wav" -nt tools/ay2wav.c ] ||
	gcc -O2 -Wall -I "$EMU_SRC/ayumi" -o "$W/ay2wav" tools/ay2wav.c "$EMU_SRC/ayumi/ayumi.c" -lm

# Diskette 2: aktuelles BUGGY.68K und gewünschte Bestenliste
cp build/cpu2/buggy.68k "$W/BUGGY.68K"
python3 "$JIMG" "$DISK" rm BUGGY.68K >/dev/null 2>&1 || true
python3 "$JIMG" "$DISK" put "$W/BUGGY.68K" >/dev/null
python3 "$JIMG" "$DISK" rm BUGGY.HS >/dev/null 2>&1 || true
if [ -n "$HS" ]; then
	cp "$HS" "$W/BUGGY.HS"
	python3 "$JIMG" "$DISK" put "$W/BUGGY.HS" >/dev/null
fi

# AUTOEXEC.BAT der Systemdiskette vorübergehend ersetzen, am Ende zurück
python3 "$JIMG" "$SYS" get AUTOEXEC.BAT "$W/AUTOEXEC.orig" >/dev/null
restore() {
	"$(dirname "$0")/emu.sh" stop
	python3 "$JIMG" "$SYS" rm AUTOEXEC.BAT >/dev/null
	cp "$W/AUTOEXEC.orig" "$W/AUTOEXEC.BAT"
	python3 "$JIMG" "$SYS" put "$W/AUTOEXEC.BAT" >/dev/null
}
trap restore EXIT
printf 'dpath 0,1\r\n2:buggy %s\r\n\0' "$PARAMS" > "$W/AUTOEXEC.BAT"
python3 "$JIMG" "$SYS" rm AUTOEXEC.BAT >/dev/null
python3 "$JIMG" "$SYS" put "$W/AUTOEXEC.BAT" >/dev/null

# Bilder im AY-Protokoll zählen (Paare Register/Wert, 0xFF = Bild)
frames() {
	python3 -c '
import sys
d = open(sys.argv[1], "rb").read(); i = n = 0
while i < len(d):
    if d[i] == 0xFF: n += 1; i += 1
    else: i += 2
print(n)' "$1" 2>/dev/null || echo 0
}

# Zwei volle Durchläufe (je höchstens ~3225 Bilder) plus Spielangaben zur Erkennung
NEED=6800
rm -f "$W/cap.mkv" "$W/cap.ay"
NKCEMU_CAPTURE=$PWD/$W/cap tools/emu.sh start
echo "Aufnahme läuft (bis $NEED Bilder, gut 2 Minuten) …"
for _ in $(seq 120); do
	sleep 5
	n=$(frames "$W/cap.ay")
	printf '\r  %5d Bilder' "$n"
	[ "$n" -ge $NEED ] && break
done
echo
restore
trap - EXIT
sleep 1

"$W/ay2wav" "$W/cap.ay" "$W/cap.wav"

# Schnitt: Spielangaben = einzige Szene mit ≥ 200 gleichen Bildern in Folge.
# Von ihrem ersten Beginn bis zum zweiten (= Ende der Bestenliste).
read -r A B < <(python3 - "$W/cap.mkv" <<'EOF'
import subprocess, sys, numpy as np
p = subprocess.Popen(["ffmpeg", "-v", "error", "-i", sys.argv[1], "-f", "rawvideo",
                      "-pix_fmt", "rgb24", "-"], stdout=subprocess.PIPE)
N = 512 * 256 * 3; prev = None; i = 0; run = 0; starts = []
while True:
    b = p.stdout.read(N)
    if len(b) < N: break
    run = run + 1 if prev is not None and b == prev else 0
    if run == 200: starts.append(i - 200)
    prev = b; i += 1
if len(starts) < 2:
    sys.exit("Spielangaben nicht zweimal gefunden (%d Bilder)" % i)
print(starts[0], starts[1])
EOF
)
D=$(( (B - A) * 2 ))   # Dauer in 1/100 s
dur() { printf '%d.%02d' $(( $1 / 100 )) $(( $1 % 100 )); }
echo "Schnitt: Bild $A bis $B ($(dur $D) s)"

ffmpeg -v error -y -i "$W/cap.mkv" -i "$W/cap.wav" -filter_complex "\
[0:v]trim=start_frame=$A:end_frame=$B,setpts=PTS-STARTPTS,\
scale=$VW:$VH:flags=neighbor,fade=t=out:st=$(dur $((D - 60))):d=0.6,format=yuv420p[v];\
[1:a]atrim=start=$(dur $((A * 2))):end=$(dur $((B * 2))),asetpts=PTS-STARTPTS,\
afade=t=in:d=0.4,afade=t=out:st=$(dur $((D - 120))):d=1.2[a]" \
	-map "[v]" -map "[a]" -c:v libx264 -preset slow -crf 16 -r 50 \
	-c:a aac -b:a 160k -movflags +faststart "$OUT"
echo "fertig: $OUT ($(du -h "$OUT" | cut -f1))"
