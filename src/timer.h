// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * timer.h – FPGA-Timer des Tang Nano (Port 0xF4–0xF6, Timer.vhd).
 *
 * Zählt mit Pixeltakt/40 = 1 MHz abwärts, 16 Bit, läuft nach 65,5 ms über. Genutzt von
 * der Zeitmessung (-P, -B) und als Ersatztakt, wenn kein VSync gefunden wird. Den Timer
 * gibt es nur in der FPGA-Fassung (nicht auf originaler Hardware, nicht im Emulator).
 */
#ifndef TIMER_H
#define TIMER_H

#include <stdbool.h>
#include <stdint.h>

void timer_run(void);         /* frei laufend starten (Nachladewert 0xFFFF); nur einmal */
void timer_halt(void);
bool timer_running(void);
uint16_t timer_read(void);    /* Zählerstand in µs, abwärts: vergangen = alt - neu */
bool timer_detect(void);      /* starten und prüfen, ob er zählt */

#endif
