// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * hiscore.h – Bestenliste: 10 Einträge mit Namen (bis 8 Zeichen) und Punkten.
 * Ohne gültige Datei beginnt die Liste mit CLAUDE und 10000 Punkten.
 *
 * Gespeichert in BUGGY.HS auf dem Laufwerk, von dem das Programm gestartet wurde
 * (Laufwerk aus der Befehlszeile, z. B. „2:BUGGY“; sonst das aktuelle Laufwerk bzw. das
 * Laufwerk des Suchpfads, auf dem das Programm liegt – siehe find_drive()).
 * Zugriff über die JADOS-Traps FILEINFO/FILELOAD/FILESAVE wie in Andis Tetris.
 * Lässt sich die Datei nicht schreiben (Schreibschutz, Diskette voll …), lebt die
 * Liste nur im Speicher weiter und geht mit dem Programmende verloren.
 */
#ifndef HISCORE_H
#define HISCORE_H

#include <stdbool.h>
#include <stdint.h>

#define HS_COUNT 10
#define HS_NAME  8

typedef struct {
    char     name[HS_NAME + 1];     /* mit 0 abgeschlossen */
    uint32_t score;
} hs_entry_t;

/* params: argv[0] von crt0 (Parameterzeile von JADOS), darf NULL sein. Daraus und aus
 * dem JADOS-Zeilenpuffer davor wird das Laufwerk des Programms bestimmt. */
void hs_init(const char *params);
const char *hs_path(void);         /* z. B. „2:BUGGY.HS“ */
bool hs_loaded(void);              /* Datei vorhanden und gültig gelesen */
bool hs_ram_only(void);            /* Speichern ist fehlgeschlagen */

int      hs_count(void);
uint32_t hs_best(void);            /* 0 bei leerer Liste */
const hs_entry_t *hs_get(int i);

int  hs_rank(uint32_t score);      /* Platz 0..9, den score bekäme, sonst -1 */
int  hs_add(uint32_t score, const char *name);   /* einfügen (ohne Speichern), Platz */
void hs_set_name(int rank, const char *name);
bool hs_save(void);                /* false: nicht gespeichert, Liste bleibt im RAM */

/* Zeile für die Anzeige, z. B. „ 1.  CLAUDE     10000“ (HS_LINE_LEN Zeichen) */
#define HS_LINE_LEN   21
#define HS_LINE_NAME   5            /* Spalte des Namens */
const char *hs_line(int i);

#endif /* HISCORE_H */
