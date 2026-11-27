#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Torsten Bülck und Claude
# emu.sh – 68k-NKCEmu (68008 + JADOS) bedienen, für Tests von Claude und Nutzer.
#
#   tools/emu.sh start            Emulator im Hintergrund starten (bootet JADOS)
#   tools/emu.sh stop             Emulator beenden
#   tools/emu.sh type 'BUGGY -M'  Zeile per Zwischenablage eintippen (+ Return)
#   tools/emu.sh key Escape       einzelne Taste (xkb-Name) kurz gedrückt halten
#   tools/emu.sh shot DATEI.png   Screenshot des GDP-Fensters
#
# Das Image (Laufwerk 1:) wird mit `make emu` bzw. jadosimg.py befüllt – vorher stoppen.
set -euo pipefail

RUN=${NKCEMU_RUN:-$HOME/Developer/toolchains/68k-NKCEmu-extra/jados}
EMU=${NKCEMU_BIN:-$HOME/Developer/toolchains/68k-NKCEmu/build/68k-nkcemu}
# Lage des GDP-Fensters nach dem Start (512×512 + Titelleiste) auf dem Pi-Desktop
GEOM=${NKCEMU_GEOM:-200,75 512x540}

# Taste kurz halten (der Emulator vergisst Tasten beim Loslassen) und danach ein
# zweites Mal loslassen: Ein verlorenes Loslassen ließ sonst die Taste in der
# automatischen Wiederholung hängen.
press() {
	wtype -P "$1" -s 80 -p "$1" -s 50
	wtype -p "$1"
}

case "${1:-}" in
start)
	pgrep -x 68k-nkcemu >/dev/null && { echo "läuft bereits"; exit 0; }
	cd "$RUN"
	cp config.yaml.orig config.yaml
	setsid nohup timeout 3600 "$EMU" > emu.log 2>&1 < /dev/null &
	echo "gestartet (Log: $RUN/emu.log)"
	;;
stop)
	pkill -x 68k-nkcemu || true
	for _ in $(seq 20); do pgrep -x 68k-nkcemu >/dev/null || break; sleep 0.25; done
	;;
type)
	printf '%s' "$2" | wl-copy
	sleep 0.5            # Emulator (XWayland) sieht die neue Zwischenablage erst verzögert
	press Insert
	sleep 0.3
	press Return
	;;
key)
	press "$2"
	;;
shot)
	grim -g "$GEOM" "$2"
	;;
*)
	sed -n '2,11p' "$0"
	exit 1
	;;
esac
