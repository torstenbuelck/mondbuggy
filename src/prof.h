// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * prof.h – Zeitmessung je Bildabschnitt mit dem FPGA-Timer (nur Tang Nano).
 *
 * Mit Option -P aktiv. prof_mark(P_x) schreibt die Zeit seit der letzten Marke dem
 * Abschnitt P_x gut. Vor jeder Marke wird auf die GDP gewartet, damit ihre Zeichenzeit
 * dem Abschnitt zugeschlagen wird, der sie verursacht hat.
 * Der Timer (Port 0xF4–0xF6, Timer.vhd) zählt mit Pixeltakt/40 = 1 MHz abwärts.
 * Im Emulator gibt es ihn nicht, dort sind die Werte bedeutungslos.
 * Zusätzlich wird jedes Bild einem Zustand (tag, z. B. Titel, Demo, Spiel) zugeordnet;
 * der Bericht zeigt je Zustand Mittel, Spitze und Bilder über der Bilddauer.
 */
#ifndef PROF_H
#define PROF_H

#include <stdbool.h>

typedef enum {
    P_LOGIC,        /* Eingabe, Spiellogik */
    P_AUTO,         /* Autopilot (Demo, -A); wie P_LOGIC ohne Warten auf die GDP */
    P_CLEAR,        /* Schreibseite löschen (GDP-Befehl 0x04) */
    P_MTN_FAR,      /* ferne Berge */
    P_MTN_NEAR,     /* nahe Berge */
    P_GROUND,       /* Boden mit Kratern */
    P_OBJECTS,      /* Felsen, Buggy, Teile, Schüsse, Trümmer */
    P_HUD,          /* Punkte/Leben/Tempo */
    P_DEVTEXT,      /* Texte über der Szene: Titel, DEMO, Bestenliste, Pause, Entw.-Info */
    P_VSYNC,        /* Warten auf VSync + Seitenwechsel (Leerlauf) */
    P_SOUND,        /* snd_frame */
    P_COUNT
} prof_part_t;

extern bool prof_on;

#define PROF_TAGS 13
/* Namen der Zustände (höchstens PROF_TAGS), vor prof_report() setzen */
void prof_set_tags(const char *const *names, int n);
void prof_start(void);
void prof_mark_(prof_part_t p);
void prof_frame_end(int tag);    /* nach dem letzten Abschnitt eines Bildes */
void prof_report(void);          /* Ausgabe auf der Konsole (nach gfx_shutdown) */
void prof_stop(void);
/* Messlauf -B: Grundkosten von Linien, Zeichen und Löschen; Ausgabe auf der Konsole.
 * gfx_init() muss gelaufen sein, gfx_shutdown() danach aufrufen. */
void prof_bench(void);
void prof_bench_report(void);

static inline void prof_mark(prof_part_t p)
{
    if (prof_on)
        prof_mark_(p);
}

#endif /* PROF_H */
